/* allowed_logic.c - see allowed_logic.h. */
#include "allowed_logic.h"
#include "../common/app_manifest.h"
#include "../common/hidden_apps.h"
#include "../common/profile_access.h"
#include "../common/profiles.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PATH_MAX_L 640
#define TEXT_MAX 4096

static int name_cmp(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        int d = tolower((unsigned char)*a) - tolower((unsigned char)*b);
        if (d) return d;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static int item_cmp(const void *a, const void *b) {
    const AllowedItem *x = a, *y = b;
    int d = name_cmp(x->name, y->name);
    return d ? d : strcmp(x->stem, y->stem);
}

static bool stem_ok(const char *s) {
    if (!s || !s[0] || s[0] == '.' || strlen(s) >= 60) return false;
    for (; *s; s++) if (*s == '/' || *s == '\n' || *s == '\r') return false;
    return true;
}

/* Every usable, non-denied manifest of dir, appended to out as pin or system rows; returns the new count. */
static int scan(const char *dir, bool pin, bool has_touch, AllowedItem *out, int n, int max) {
    DIR *d = dir && dir[0] ? opendir(dir) : NULL;
    if (!d) return n;
    int first = n;
    struct dirent *e;
    while (n < max && (e = readdir(d)) != NULL) {
        size_t len = strlen(e->d_name);
        char path[PATH_MAX_L];
        AppManifest m;
        if (len < 5 || len - 4 >= sizeof out[0].stem || strcmp(e->d_name + len - 4, ".app") != 0 || e->d_name[0] == '.') continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (app_manifest_load(path, &m) != 0) continue;
        char stem[64];
        memcpy(stem, e->d_name, len - 4);
        stem[len - 4] = '\0';
        if (!stem_ok(stem) || profile_access_denied(stem, &m)) continue;
        if (!hidden_apps_listed(stem, m.needs_touch, has_touch)) continue;   /* the home grid's rule: absent, not greyed */
        snprintf(out[n].stem, sizeof out[n].stem, "%s", stem);
        snprintf(out[n].name, sizeof out[n].name, "%s", m.name);
        out[n].pin = pin;
        out[n].on = false;
        n++;
    }
    closedir(d);
    qsort(out + first, (size_t)(n - first), sizeof out[0], item_cmp);
    return n;
}

static bool exists(const char *path) { struct stat st; return stat(path, &st) == 0; }

int allowed_build(const AllowedCtx *c, AllowedItem *out, int max) {
    char allowed[PROFILE_ALLOWED_MAX][PROFILE_STEM_MAX];
    int na = profiles_allowed_load(c->target_id, allowed, PROFILE_ALLOWED_MAX);
    if (na < 0) na = 0;
    int n = scan(c->sys_dir, false, c->has_touch, out, 0, max);
    for (int i = 0; i < n; i++) out[i].on = profile_access_listed((const char (*)[64])allowed, na, out[i].stem);
    int pins = n;
    n = scan(c->mgr_pin_dir, true, c->has_touch, out, n, max);
    for (int i = pins; i < n; i++) {
        char p[PATH_MAX_L];
        snprintf(p, sizeof p, "%s/%s.app", c->tgt_pin_dir, out[i].stem);
        out[i].on = exists(p);
    }
    /* COPIED PINS FOLLOW THE ALLOWED LIST, NOT THE MANAGER'S LATER UNPINS: a copy is the target's own file, so when the
     * managing profile unpins the original its row would vanish and the copy could never be unticked.  The target's
     * copies with no original are therefore listed too, ticked, and unticking removes them.  The only way a pin leaves
     * the target is this checklist. */
    int mine = n;
    n = scan(c->tgt_pin_dir, true, c->has_touch, out, n, max);
    int keep = mine;
    for (int i = mine; i < n; i++) {
        bool dup = false;
        for (int j = pins; j < mine && !dup; j++) dup = strcmp(out[j].stem, out[i].stem) == 0;
        if (dup) continue;
        out[i].on = true;
        if (keep != i) out[keep] = out[i];
        keep++;
    }
    n = keep;
    qsort(out + pins, (size_t)(n - pins), sizeof out[0], item_cmp);
    return n;
}

/* The path inside root ("<root>/rest"), no "..": a pointer to "rest", else NULL. */
static const char *under(const char *path, const char *root) {
    size_t rl = strlen(root);
    while (rl > 1 && root[rl - 1] == '/') rl--;
    if (!rl || strncmp(path, root, rl) != 0 || path[rl] != '/' || !path[rl + 1]) return NULL;
    const char *rest = path + rl + 1;
    for (const char *p = rest; *p; p++)
        if (p[0] == '.' && p[1] == '.' && (p == rest || p[-1] == '/') && (p[2] == '/' || p[2] == '\0')) return NULL;
    return rest;
}

static int mkparents(const char *path) {
    char d[PATH_MAX_L];
    if ((size_t)snprintf(d, sizeof d, "%s", path) >= sizeof d) return -1;
    char *slash = strrchr(d, '/');
    if (!slash || slash == d) return 0;
    *slash = '\0';
    for (char *p = d + 1; *p; p++)
        if (*p == '/') { *p = '\0'; (void)mkdir(d, 0755); *p = '/'; }
    (void)mkdir(d, 0755);
    struct stat st;
    return stat(d, &st) == 0 && S_ISDIR(st.st_mode) ? 0 : -1;
}

/* Copies src to dst through a temp file and a rename, keeping the execute bit. */
static int copy_file(const char *src, const char *dst) {
    struct stat st;
    char tmp[PATH_MAX_L];
    if (stat(src, &st) != 0 || !S_ISREG(st.st_mode) || mkparents(dst) != 0) return -1;
    if ((size_t)snprintf(tmp, sizeof tmp, "%s.tmp", dst) >= sizeof tmp) return -1;
    FILE *in = fopen(src, "rb"), *out = in ? fopen(tmp, "wb") : NULL;
    int rc = out ? 0 : -1;
    char buf[4096];
    size_t k;
    while (rc == 0 && (k = fread(buf, 1, sizeof buf, in)) > 0)
        if (fwrite(buf, 1, k, out) != k) rc = -1;
    if (in) fclose(in);
    if (out && fclose(out) != 0) rc = -1;
    if (rc == 0) chmod(tmp, (st.st_mode & S_IXUSR) ? 0755 : 0644);
    if (rc == 0 && rename(tmp, dst) != 0) rc = -1;
    if (rc != 0) unlink(tmp);
    return rc;
}

static bool path_key(const char *line) { return strncmp(line, "exec=", 5) == 0 || strncmp(line, "icon=", 5) == 0; }

static int read_text(const char *path, char *text, size_t cap) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    size_t n = fread(text, 1, cap - 1, f);
    bool more = fgetc(f) != EOF;
    fclose(f);
    text[n] = '\0';
    return more ? -1 : 0;
}

static int pin_copy(const AllowedCtx *c, const char *stem) {
    char src[PATH_MAX_L], dst[PATH_MAX_L], tmp[PATH_MAX_L], text[TEXT_MAX], outt[TEXT_MAX + 512];
    char made[8][PATH_MAX_L];
    int nmade = 0;
    AppManifest m;
    snprintf(src, sizeof src, "%s/%s.app", c->mgr_pin_dir, stem);
    snprintf(dst, sizeof dst, "%s/%s.app", c->tgt_pin_dir, stem);
    if (exists(dst)) return 0;   /* already there: never overwrite the target's own file */
    if (app_manifest_load(src, &m) != 0 || profile_access_denied(stem, &m) || read_text(src, text, sizeof text) != 0) return -1;
    size_t o = 0;
    int rc = 0;
    for (char *line = text, *next; *line && rc == 0; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = '\0'; else next = line + strlen(line);
        const char *rest = path_key(line) ? under(line + 5, c->mgr_root) : NULL;
        int w;
        if (rest) {
            char from[PATH_MAX_L], to[PATH_MAX_L];
            snprintf(from, sizeof from, "%s", line + 5);
            snprintf(to, sizeof to, "%s/%s", c->tgt_root, rest);
            if (nmade >= 8 || copy_file(from, to) != 0) { rc = -1; break; }
            snprintf(made[nmade++], sizeof made[0], "%s", to);
            w = snprintf(outt + o, sizeof outt - o, "%.5s%s\n", line, to);
        } else
            w = snprintf(outt + o, sizeof outt - o, "%s\n", line);
        if (w < 0 || (size_t)w >= sizeof outt - o) rc = -1; else o += (size_t)w;
    }
    if (rc == 0) {
        /* the manifest goes last, by rename, so a half-written pin never shows as a tile */
        snprintf(tmp, sizeof tmp, "%s/.%s.tmp", c->tgt_pin_dir, stem);
        FILE *f = mkparents(dst) == 0 ? fopen(tmp, "w") : NULL;
        if (!f) rc = -1;
        else {
            if (fwrite(outt, 1, o, f) != o) rc = -1;
            if (fclose(f) != 0) rc = -1;
            if (rc == 0 && rename(tmp, dst) != 0) rc = -1;
            if (rc != 0) unlink(tmp);
        }
    }
    if (rc != 0) for (int i = 0; i < nmade; i++) unlink(made[i]);
    return rc;
}

static int pin_remove(const AllowedCtx *c, const char *stem) {
    char dst[PATH_MAX_L], text[TEXT_MAX];
    snprintf(dst, sizeof dst, "%s/%s.app", c->tgt_pin_dir, stem);
    if (!exists(dst)) return 0;
    if (read_text(dst, text, sizeof text) == 0)
        for (char *line = text, *next; *line; line = next) {
            next = strchr(line, '\n');
            if (next) *next++ = '\0'; else next = line + strlen(line);
            if (path_key(line) && under(line + 5, c->tgt_root)) unlink(line + 5);
        }
    return unlink(dst) == 0 ? 0 : -1;
}

int allowed_apply(const AllowedCtx *c, const AllowedItem *it, bool on) {
    if (!stem_ok(it->stem)) return -1;
    if (!it->pin) return profiles_allowed_set(c->target_id, it->stem, on ? 1 : 0) == 0 ? 0 : -1;
    return on ? pin_copy(c, it->stem) : pin_remove(c, it->stem);
}
