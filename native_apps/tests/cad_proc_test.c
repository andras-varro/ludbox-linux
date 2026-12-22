/* cad_proc_test: freeze set and Enter targets from a fixture /proc. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "arca_cad/cad_proc.h"
static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)
static char root[256];
static void mk(int pid, const char *name, char st, int ppid, int uid, const char *exe)
{
    char d[300], f[340], body[256];
    snprintf(d, sizeof d, "%s/%d", root, pid); mkdir(d, 0755);
    snprintf(f, sizeof f, "%s/status", d);
    FILE *fp = fopen(f, "w");
    snprintf(body, sizeof body, "Name:\t%s\nState:\t%c (x)\nPPid:\t%d\nUid:\t%d\t%d\t%d\t%d\n", name, st, ppid, uid, uid, uid, uid);
    fputs(body, fp); fclose(fp);
    if (exe) { snprintf(f, sizeof f, "%s/exe", d); symlink(exe, f); }
}
static int has(const int *a, int n, int v) { for (int i = 0; i < n; i++) if (a[i] == v) return 1; return 0; }
static void fixture(int xorg, int with_launcher_child)
{
    char cmd[600]; snprintf(cmd, sizeof cmd, "rm -rf %s && mkdir -p %s", root, root); if (system(cmd)) exit(2);
    mk(1, "init", 'S', 0, 0, "/sbin/init");
    mk(50, "sshd", 'S', 1, 0, "/usr/sbin/sshd");
    mk(100, "app_launcher", 'S', 1, 1000, CAD_LAUNCHER_EXE);
    if (with_launcher_child) {
        mk(110, "pong", 'T', 100, 1000, "/opt/games/pong");
        mk(111, "arca_priv", 'S', 110, 0, "/usr/bin/arca_priv");   /* setuid helper: real uid root? no: real uid is the user */
        mk(112, "wineboot", 'S', 111, 1001, "/opt/wine/wine");
    }
    mk(200, "bash", 'S', 1, 1000, "/bin/bash");
    mk(300, "wineserver", 'S', 1, 1001, "/opt/wine/wineserver");
    if (xorg) mk(400, "Xorg", 'S', 1, 0, "/usr/bin/Xorg");
    mk(999, "arca_cad", 'S', 1, 0, "/opt/games/arca_cad");
}
int main(void)
{
    snprintf(root, sizeof root, "/tmp/cad_proc_test.%d", (int)getpid());
    static CadProc p[CAD_MAX_PROCS]; int pids[64], tg[64], main_pid; CadTargetMode mode;
    fixture(1, 1);
    int n = cad_proc_list(root, p, CAD_MAX_PROCS);
    CHECK(n == 10, "fixture lists ten processes");
    int k = cad_freeze_set(p, n, 1000, 1001, 999, pids, 64);
    CHECK(has(pids, k, 100) && has(pids, k, 110) && has(pids, k, 200) && has(pids, k, 300) && has(pids, k, 112), "user and wine processes frozen");
    CHECK(has(pids, k, 110), "an already stopped process is in the set");
    CHECK(has(pids, k, 400), "Xorg frozen");
    CHECK(!has(pids, k, 1) && !has(pids, k, 50), "root processes excluded");
    CHECK(!has(pids, k, 999), "self excluded");
    CHECK(cad_has_comm(p, n, "Xorg"), "Xorg seen");
    int t = cad_enter_targets(p, n, 1000, 999, &mode, &main_pid, tg, 64);
    CHECK(mode == CAD_TARGET_TREE && main_pid == 110, "launcher with a child: tree mode, main is the child");
    CHECK(t == 3 && has(tg, t, 110) && has(tg, t, 111) && has(tg, t, 112) && !has(tg, t, 100) && !has(tg, t, 200), "targets are the whole subtree, any uid, not the launcher");
    fixture(0, 0);
    n = cad_proc_list(root, p, CAD_MAX_PROCS);
    CHECK(!cad_has_comm(p, n, "Xorg"), "no Xorg");
    t = cad_enter_targets(p, n, 1000, 999, &mode, &main_pid, tg, 64);
    CHECK(mode == CAD_TARGET_USER && main_pid == 100 && has(tg, t, 100) && has(tg, t, 200) && !has(tg, t, 300) && !has(tg, t, 1), "launcher alone: all default-user processes");
    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf %s", root); if (system(cmd)) return 2;
    printf(fails ? "cad_proc_test: %d FAILED\n" : "cad_proc_test: all passed\n", fails);
    return fails != 0;
}
