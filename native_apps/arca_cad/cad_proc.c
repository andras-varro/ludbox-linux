/* cad_proc.c: see cad_proc.h. */
#include "cad_proc.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int read_status(const char *root, int pid, CadProc *p)
{
    char path[320], line[256];
    snprintf(path, sizeof path, "%s/%d/status", root, pid);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    memset(p, 0, sizeof *p);
    p->pid = pid; p->uid = CAD_UID_NONE; p->state = '?';
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "Name:", 5)) {
            const char *v = line + 5; while (*v == ' ' || *v == '\t') v++;
            snprintf(p->comm, sizeof p->comm, "%s", v);
            p->comm[strcspn(p->comm, "\r\n")] = '\0';
        } else if (!strncmp(line, "State:", 6)) {
            const char *v = line + 6; while (*v == ' ' || *v == '\t') v++;
            p->state = *v;
        } else if (!strncmp(line, "PPid:", 5)) p->ppid = atoi(line + 5);
        else if (!strncmp(line, "Uid:", 4)) p->uid = strtol(line + 4, NULL, 10);
    }
    fclose(f);
    snprintf(path, sizeof path, "%s/%d/exe", root, pid);
    ssize_t n = readlink(path, p->exe, sizeof p->exe - 1);
    p->exe[n > 0 ? n : 0] = '\0';
    return 0;
}

int cad_proc_list(const char *root, CadProc *out, int max)
{
    DIR *d = opendir(root);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while (n < max && (e = readdir(d)) != NULL) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        char *end; long pid = strtol(e->d_name, &end, 10);
        if (*end || pid <= 0) continue;
        if (read_status(root, (int)pid, &out[n]) == 0) n++;
    }
    closedir(d);
    return n;
}

int cad_has_comm(const CadProc *p, int n, const char *comm)
{
    for (int i = 0; i < n; i++) if (!strcmp(p[i].comm, comm)) return 1;
    return 0;
}

int cad_freeze_set(const CadProc *p, int n, long user_uid, long wine_uid, int self, int *pids, int max)
{
    int k = 0;
    for (int i = 0; i < n && k < max; i++) {
        if (p[i].pid == self) continue;
        int mine = (user_uid != CAD_UID_NONE && p[i].uid == user_uid) || (wine_uid != CAD_UID_NONE && p[i].uid == wine_uid);
        if (mine || !strcmp(p[i].comm, "Xorg")) {
            if (p[i].uid == 0 && strcmp(p[i].comm, "Xorg") != 0) continue;   /* a uid-0 user entry would be a config error: never */
            pids[k++] = p[i].pid;
        }
    }
    return k;
}

static const CadProc *find(const CadProc *p, int n, int pid)
{
    for (int i = 0; i < n; i++) if (p[i].pid == pid) return &p[i];
    return NULL;
}

int cad_enter_targets(const CadProc *p, int n, long user_uid, int self, CadTargetMode *mode, int *main_pid, int *pids, int max)
{
    int launcher = 0, k = 0;
    *main_pid = 0;
    for (int i = 0; i < n; i++)
        if (p[i].uid == user_uid && !strcmp(p[i].exe, CAD_LAUNCHER_EXE) && (!launcher || p[i].pid < launcher)) launcher = p[i].pid;
    int first_child = 0;
    if (launcher)
        for (int i = 0; i < n; i++) if (p[i].ppid == launcher && p[i].pid != self && (!first_child || p[i].pid < first_child)) first_child = p[i].pid;
    if (launcher && first_child) {
        /* the descendant tree: grow the set until no process has a parent in it (pids are not ordered by ancestry) */
        *mode = CAD_TARGET_TREE; *main_pid = first_child;
        char in[CAD_MAX_PROCS]; memset(in, 0, sizeof in);
        int grew = 1;
        while (grew) {
            grew = 0;
            for (int i = 0; i < n && i < CAD_MAX_PROCS; i++) {
                if (in[i] || p[i].pid == self) continue;
                if (p[i].ppid == launcher) { in[i] = 1; grew = 1; continue; }
                for (int j = 0; j < n && j < CAD_MAX_PROCS; j++)
                    if (in[j] && p[j].pid == p[i].ppid) { in[i] = 1; grew = 1; break; }
            }
        }
        for (int i = 0; i < n && i < CAD_MAX_PROCS && k < max; i++) if (in[i]) pids[k++] = p[i].pid;
        return k;
    }
    *mode = CAD_TARGET_USER;
    int oldest = 0;
    for (int i = 0; i < n && k < max; i++) {
        if (p[i].uid != user_uid || p[i].pid == self) continue;
        pids[k++] = p[i].pid;
        const CadProc *par = find(p, n, p[i].ppid);
        if (!(par && par->uid == user_uid) && (!oldest || p[i].pid < oldest)) oldest = p[i].pid;
    }
    *main_pid = launcher ? launcher : oldest;
    return k;
}

static void trim(char *s)
{
    size_t l = strlen(s);
    while (l && (s[l - 1] == '\r' || s[l - 1] == '\n' || s[l - 1] == ' ')) s[--l] = '\0';
}

void cad_app_name(const char *appdir, const char *exe, char *out, int len)
{
    const char *base = strrchr(exe, '/');
    snprintf(out, len, "%s", (base ? base + 1 : exe)[0] ? (base ? base + 1 : exe) : "The app");
    DIR *d = opendir(appdir);
    if (!d || !exe[0]) { if (d) closedir(d); return; }
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        size_t l = strlen(e->d_name);
        if (l < 5 || strcmp(e->d_name + l - 4, ".app")) continue;
        char path[512], line[512], name[128] = "", ex[256] = "";
        snprintf(path, sizeof path, "%s/%s", appdir, e->d_name);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        while (fgets(line, sizeof line, f)) {
            trim(line);
            if (!strncmp(line, "name=", 5)) snprintf(name, sizeof name, "%s", line + 5);
            else if (!strncmp(line, "exec=", 5)) { snprintf(ex, sizeof ex, "%s", line + 5); ex[strcspn(ex, " \t")] = '\0'; }
        }
        fclose(f);
        if (name[0] && !strcmp(ex, exe)) { snprintf(out, len, "%s", name); break; }
    }
    closedir(d);
}
