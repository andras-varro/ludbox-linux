#include "add_logic.h"
#include <ctype.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <strings.h>
#include <sys/stat.h>

void add_title_key(const char *name, char *out, size_t n)
{
    char t[300];
    size_t len = strlen(name);
    if (len >= sizeof t) len = sizeof t - 1;
    memcpy(t, name, len);
    t[len] = 0;
    char *dot = strrchr(t, '.');
    if (dot && dot != t) {
        size_t k = strlen(dot + 1);
        int ok = k >= 1 && k <= 5;
        for (size_t i = 1; ok && i <= k; i++) if (!isalnum((unsigned char)dot[i])) ok = 0;
        if (ok) *dot = 0;
    }
    size_t o = 0;
    int depth = 0;
    for (const char *p = t; *p && o + 1 < n; p++) {
        if (*p == '(' || *p == '[') depth++;
        else if (*p == ')' || *p == ']') { if (depth) depth--; }
        else if (!depth && isalnum((unsigned char)*p)) out[o++] = (char)tolower((unsigned char)*p);
    }
    if (n) out[o] = 0;
}

int add_guess_system(const AddSys *s, int n, const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot || !dot[1]) return -1;
    size_t k = strlen(dot + 1);
    for (int i = 0; i < n; i++) {
        const char *p = s[i].exts;
        while (*p) {
            const char *e = strchr(p, ',');
            size_t l = e ? (size_t)(e - p) : strlen(p);
            if (l == k && strncasecmp(p, dot + 1, k) == 0) return i;
            p += l;
            if (*p == ',') p++;
        }
    }
    return -1;
}

AddDecision add_decide(const char *key, const char *const *names, const int *identical, int n, int *clash)
{
    for (int i = 0; i < n; i++) if (identical && identical[i]) return ADD_SKIP_IDENTICAL;
    for (int i = 0; i < n; i++) {
        char k[300];
        add_title_key(names[i], k, sizeof k);
        if (key[0] && strcmp(k, key) == 0) { if (clash) *clash = i; return ADD_ASK_SAME_TITLE; }
    }
    return ADD_GO;
}

static int hash_file(const char *path, uint64_t *h, long long *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    unsigned char b[8192];
    size_t r;
    uint64_t x = 1469598103934665603ULL;
    long long tot = 0;
    while ((r = fread(b, 1, sizeof b, f)) > 0) {
        for (size_t i = 0; i < r; i++) { x ^= b[i]; x *= 1099511628211ULL; }
        tot += (long long)r;
    }
    fclose(f);
    *h = x; *size = tot;
    return 0;
}

static int same_depth(const char *a, const char *b, int depth)
{
    struct stat sa, sb;
    if (stat(a, &sa) != 0 || stat(b, &sb) != 0) return -1;
    if (S_ISDIR(sa.st_mode) != S_ISDIR(sb.st_mode)) return 0;
    if (!S_ISDIR(sa.st_mode)) {
        if (sa.st_size != sb.st_size) return 0;
        uint64_t ha, hb; long long za, zb;
        if (hash_file(a, &ha, &za) != 0 || hash_file(b, &hb, &zb) != 0) return -1;
        return ha == hb && za == zb;
    }
    if (depth > 8) return 0;
    DIR *d = opendir(a);
    if (!d) return -1;
    int res = 1, na = 0;
    struct dirent *e;
    while (res == 1 && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char pa[600], pb[600];
        snprintf(pa, sizeof pa, "%s/%s", a, e->d_name);
        snprintf(pb, sizeof pb, "%s/%s", b, e->d_name);
        na++;
        if (access(pb, F_OK) != 0) { res = 0; break; }
        res = same_depth(pa, pb, depth + 1);
    }
    closedir(d);
    if (res != 1) return res;
    d = opendir(b);                       /* the same count of entries: nothing extra on the other side */
    if (!d) return -1;
    int nb = 0;
    while ((e = readdir(d))) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) nb++;
    closedir(d);
    return na == nb;
}

int add_path_same(const char *a, const char *b) { return same_depth(a, b, 0); }

void add_unique_name(const char *name, int is_dir, const char *const *taken, int n, char *out, size_t cap)
{
    if (!cap) return;
    int clash = 0;
    for (int i = 0; i < n; i++) if (!strcmp(taken[i], name)) clash = 1;
    if (!clash) { snprintf(out, cap, "%s", name); return; }
    const char *dot = strrchr(name, '.');
    size_t stem = (!is_dir && dot && dot != name && dot[1]) ? (size_t)(dot - name) : strlen(name);
    for (int k = 2; k < 10000; k++) {
        snprintf(out, cap, "%.*s (%d)%s", (int)stem, name, k, name + stem);
        int used = 0;
        for (int i = 0; i < n; i++) if (!strcmp(taken[i], out)) used = 1;
        if (!used) return;
    }
}

int add_chooser_start(int pre, int n)
{
    return pre >= 0 && pre < n ? pre : 0;
}

int add_chooser_marked(int i, int cursor)
{
    return i == cursor;
}
