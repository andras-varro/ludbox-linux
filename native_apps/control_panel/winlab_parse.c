/* winlab_parse.c — see winlab_parse.h. */
#include "winlab_parse.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct { const char *name; WlState s; const char *label; } T[] = {
    { "idle",        WL_IDLE,        "" },
    { "downloading", WL_DOWNLOADING, "DOWNLOADING" },
    { "verifying",   WL_VERIFYING,   "VERIFYING" },
    { "installing",  WL_INSTALLING,  "INSTALLING" },
    { "removing",    WL_REMOVING,    "REMOVING" },
    { "resetting",   WL_RESETTING,   "RESETTING" },
    { "done",        WL_DONE,        "" },
    { "failed",      WL_FAILED,      "FAILED" },
};
#define NT ((int)(sizeof T / sizeof T[0]))

static void clear(WlStatus *out) {
    memset(out, 0, sizeof *out);
    out->percent = -1;
    out->got = out->total = -1;
}

static void copy(char *dst, size_t cap, const char *v) {
    strncpy(dst, v, cap - 1);
    dst[cap - 1] = '\0';
}

bool wl_parse_status(const char *text, WlStatus *out) {
    clear(out);
    if (!text) return false;
    bool have = false;
    const char *p = text;
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        size_t adv = e ? n + 1 : n;
        char line[512];
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, p, n);
        line[n] = '\0';
        while (n && line[n - 1] == '\r') line[--n] = '\0';
        p += adv;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *k = line, *v = eq + 1;
        if (strcmp(k, "installed") == 0) {
            if (strcmp(v, "yes") == 0)     { out->installed = true;  have = true; }
            else if (strcmp(v, "no") == 0) { out->installed = false; have = true; }
        } else if (strcmp(k, "id") == 0) {
            copy(out->id, sizeof out->id, v);
        } else if (strcmp(k, "latest") == 0) {
            copy(out->latest, sizeof out->latest, v);
        } else if (strcmp(k, "update") == 0) {
            out->update = strcmp(v, "yes") == 0;
        } else if (strcmp(k, "board") == 0) {
            out->board = strcmp(v, "supported") == 0   ? WL_BOARD_SUPPORTED
                       : strcmp(v, "untested") == 0    ? WL_BOARD_UNTESTED
                       : strcmp(v, "unsupported") == 0 ? WL_BOARD_UNSUPPORTED : WL_BOARD_UNKNOWN;
        } else if (strcmp(k, "state") == 0) {
            out->state = WL_UNKNOWN;
            for (int i = 0; i < NT; i++) if (strcmp(v, T[i].name) == 0) out->state = T[i].s;
        } else if (strcmp(k, "message") == 0) {
            copy(out->message, sizeof out->message, v);
        } else if (strcmp(k, "percent") == 0) {
            char *end;
            long x = strtol(v, &end, 10);
            out->percent = (*v && *end == '\0' && x >= 0) ? (int)(x > 100 ? 100 : x) : -1;
        } else if (strcmp(k, "got") == 0 || strcmp(k, "total") == 0) {
            char *end;
            long long x = strtoll(v, &end, 10);
            long long r = (*v && *end == '\0' && x >= 0) ? x : -1;
            if (k[0] == 'g') out->got = r; else out->total = r;
        }
    }
    if (!have) clear(out);
    return have;
}

bool wl_state_active(WlState s) { return s >= WL_DOWNLOADING && s <= WL_RESETTING; }

int wl_download_percent(const WlStatus *st) {
    if (!st || st->got < 0 || st->total <= 0) return -1;
    long long p = st->got * 100 / st->total;
    return p > 100 ? 100 : (int)p;
}

WlDialog wl_dialog_for(WlState s, bool cancelling) {
    if (s == WL_DOWNLOADING) return cancelling ? WL_DLG_CANCELLING : WL_DLG_DOWNLOAD;
    if (s == WL_VERIFYING || s == WL_INSTALLING || s == WL_REMOVING || s == WL_RESETTING) return WL_DLG_INSTALL;
    return WL_DLG_NONE;
}

const char *wl_state_label(WlState s) {
    for (int i = 0; i < NT; i++) if (T[i].s == s) return T[i].label;
    return "";
}

void wl_short_id(const char *id, char *out, size_t n) {
    if (!n) return;
    size_t m = id ? strlen(id) : 0;
    if (m > 8) m = 8;
    if (m > n - 1) m = n - 1;
    if (m) memcpy(out, id, m);
    out[m] = '\0';
}

/* ---- bottles ---- */

static bool name_char(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '_' || c == '-';
}

bool wl_name_valid(const char *name) {
    if (!name) return false;
    size_t n = strlen(name);
    if (n < 1 || n > WL_NAME_MAX) return false;
    if (name[0] == '-' || name[0] == ' ' || name[n - 1] == ' ') return false;
    for (size_t i = 0; i < n; i++) if (!name_char(name[i])) return false;
    return true;
}

void wl_name_clean(const char *in, char *out, size_t n) {
    if (!n) return;
    size_t m = 0;
    for (; in && *in && m < WL_NAME_MAX && m < n - 1; in++) {
        if (!name_char(*in)) continue;
        if (m == 0 && (*in == '-' || *in == ' ')) continue;   /* '.' never passes name_char */
        out[m++] = *in;
    }
    while (m && out[m - 1] == ' ') m--;
    out[m] = '\0';
}

int wl_parse_bottles(const char *text, WlBottle *out, int max) {
    int cnt = 0;
    const char *p = text;
    while (p && *p && cnt < max) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        char line[256];
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, p, n);
        line[n] = '\0';
        p += e ? n + 1 + 0 : n;
        while (n && line[n - 1] == '\r') line[--n] = '\0';
        if (strncmp(line, "bottle=", 7) != 0) continue;
        char *act = strstr(line, " active=");
        if (!act) continue;
        *act = '\0';
        const char *name = line + 7;
        if (!wl_name_valid(name)) continue;
        const char *v = act + 8;
        WlBottle *b = &out[cnt];
        memset(b, 0, sizeof *b);
        strcpy(b->name, name);
        b->active = strncmp(v, "yes", 3) == 0 && (v[3] == '\0' || v[3] == ' ');
        const char *kb = strstr(v, " kb=");
        if (kb) {
            char *end;
            long x = strtol(kb + 4, &end, 10);
            b->kb = (end != kb + 4 && x > 0) ? x : 0;
        }
        cnt++;
    }
    return cnt;
}

bool wl_last_message(const char *text, char *out, size_t n) {
    static const char tag[] = "arca-winlab: ";
    const char *found = NULL;
    for (const char *p = text; p && *p;) {
        if (strncmp(p, tag, sizeof tag - 1) == 0) found = p + sizeof tag - 1;
        const char *e = strchr(p, '\n');
        if (!e) break;
        p = e + 1;
    }
    if (n) out[0] = '\0';
    if (!found || !n) return false;
    size_t m = strcspn(found, "\r\n");
    if (m > n - 1) m = n - 1;
    memcpy(out, found, m);
    out[m] = '\0';
    return true;
}

void wl_format_mb(long kb, char *out, size_t n) {
    long mb = kb > 0 ? (kb + 1023) / 1024 : 0;
    snprintf(out, n, "%ld MB", mb);
}

bool wl_is_stick_asset(const char *name) {
    static const char suffix[] = "-winlab-rpi4.tar.gz";
    size_t n = name ? strlen(name) : 0, s = sizeof suffix - 1;
    return n > s && strcmp(name + n - s, suffix) == 0;
}

/* ---- IMPORT scan ---- */
#include <dirent.h>
#include <sys/stat.h>

static bool wl_has_prefix(const char *dir) {
    char p[300];
    struct stat s;
    snprintf(p, sizeof p, "%s/prefix/drive_c", dir);
    return stat(p, &s) == 0 && S_ISDIR(s.st_mode);
}

static void wl_add(const char *dir, const char *label, WlImport *out, int *n, int max) {
    if (*n >= max || strlen(dir) >= sizeof out[0].path || !wl_has_prefix(dir)) return;
    snprintf(out[*n].path, sizeof out[*n].path, "%s", dir);
    snprintf(out[*n].label, sizeof out[*n].label, "%s", label);
    (*n)++;
}

/* The backup export's files folder: <files>/home/<account>/bottles/<name>, exactly three levels, each listed once.
 * from is the files folder's own name, put in the label so an export bottle is told apart from a folder
 * of the same name ("<name> (<from>)"); wl_add cuts the label to its buffer. */
static void wl_scan_export(const char *files, const char *from, WlImport *out, int *n, int max) {
    char hd[300];
    if (snprintf(hd, sizeof hd, "%s/home", files) >= (int)sizeof hd) return;
    DIR *h = opendir(hd);
    struct dirent *a;
    while (h && (a = readdir(h))) {
        if (a->d_name[0] == '.' || strlen(hd) + strlen(a->d_name) + 9 > sizeof hd) continue;
        char bd[300];
        if (snprintf(bd, sizeof bd, "%s/%s/bottles", hd, a->d_name) >= (int)sizeof bd) continue;
        DIR *b = opendir(bd);
        struct dirent *e;
        while (b && (e = readdir(b))) {
            if (e->d_name[0] == '.' || strlen(bd) + strlen(e->d_name) + 2 > sizeof out[0].path) continue;
            char bot[300];
            if (snprintf(bot, sizeof bot, "%s/%s", bd, e->d_name) >= (int)sizeof bot) continue;
            char lab[300];
            snprintf(lab, sizeof lab, "%s (%s)", e->d_name, from);
            wl_add(bot, lab, out, n, max);
        }
        if (b) closedir(b);
    }
    if (h) closedir(h);
}

static bool wl_is_files_dir(const char *name) {
    return strncmp(name, "ludbox-files-", 13) == 0;
}

void wl_scan_imports(const char *root, const char *stick, WlImport *out, int *n, int max) {
    wl_add(root, stick, out, n, max);
    DIR *d = opendir(root);
    struct dirent *f;
    while (d && (f = readdir(d))) {
        if (f->d_name[0] == '.' || strlen(root) + strlen(f->d_name) + 2 > sizeof out[0].path) continue;
        char sub[300];
        if (snprintf(sub, sizeof sub, "%s/%s", root, f->d_name) >= (int)sizeof sub) continue;
        wl_add(sub, f->d_name, out, n, max);
        if (wl_is_files_dir(f->d_name)) {
            wl_scan_export(sub, f->d_name, out, n, max);
        } else {
            /* one folder around the export (the folder the backup was written to) */
            DIR *s = opendir(sub);
            struct dirent *g;
            while (s && (g = readdir(s))) {
                if (!wl_is_files_dir(g->d_name) || strlen(sub) + strlen(g->d_name) + 2 > sizeof sub) continue;
                char ex[300];
                if (snprintf(ex, sizeof ex, "%s/%s", sub, g->d_name) >= (int)sizeof ex) continue;
                wl_scan_export(ex, g->d_name, out, n, max);
            }
            if (s) closedir(s);
        }
    }
    if (d) closedir(d);
}
