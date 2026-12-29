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

static int ext_start(const char *t)    /* index of the extension dot when it is a 1..5 alnum suffix, else strlen */
{
    const char *dot = strrchr(t, '.');
    size_t len = strlen(t);
    if (!dot || dot == t) return (int)len;
    size_t k = strlen(dot + 1);
    if (k < 1 || k > 5) return (int)len;
    for (size_t i = 1; i <= k; i++) if (!isalnum((unsigned char)dot[i])) return (int)len;
    return (int)(dot - t);
}

int add_disc_key(const char *name, char *out, size_t n)
{
    char t[300];
    snprintf(t, sizeof t, "%s", name);
    t[ext_start(t)] = 0;
    int len = (int)strlen(t), ms = -1, me = 0, no = 0;
    for (int i = 0; i < len && ms < 0; i++) {
        if (i && isalnum((unsigned char)t[i - 1])) continue;
        int w = !strncasecmp(t + i, "disc", 4) || !strncasecmp(t + i, "disk", 4) ? 4 : !strncasecmp(t + i, "cd", 2) ? 2 : 0;
        if (!w) continue;
        int j = i + w;
        while (t[j] == ' ' || t[j] == '_' || t[j] == '-') j++;
        if (!isdigit((unsigned char)t[j])) continue;
        int v = 0, d = 0;
        while (isdigit((unsigned char)t[j]) && d < 3) { v = v * 10 + (t[j] - '0'); j++; d++; }
        if (d > 2 || isalnum((unsigned char)t[j])) continue;
        if (v < 1) continue;
        ms = i; no = v; me = j;
        int q = me;
        while (t[q] == ' ') q++;
        if (!strncasecmp(t + q, "of", 2) && t[q + 2] == ' ') {          /* "of N" */
            int r = q + 3;
            while (t[r] == ' ') r++;
            if (isdigit((unsigned char)t[r])) { while (isdigit((unsigned char)t[r])) r++; me = r; }
        }
    }
    size_t o = 0;
    if (n) out[0] = 0;
    if (ms < 0) {
        if (n) snprintf(out, n, "%s", t);
        return 0;
    }
    char r[300];
    snprintf(r, sizeof r, "%.*s%s", ms, t, t + me);
    char c[300];
    size_t k = 0;
    for (const char *p = r; *p && k + 1 < sizeof c; p++) {            /* emptied brackets go, runs of blanks collapse */
        if ((*p == '(' && p[1] == ')') || (*p == '[' && p[1] == ']')) { p++; continue; }
        if (*p == ' ' && (k == 0 || c[k - 1] == ' ')) continue;
        c[k++] = *p;
    }
    c[k] = 0;
    while (k && (c[k - 1] == ' ' || c[k - 1] == '-' || c[k - 1] == '_')) c[--k] = 0;
    for (const char *p = c; *p && o + 1 < n; p++) out[o++] = *p;
    if (n) out[o] = 0;
    return no;
}

int add_disc_groups(const char *const *names, int n, int *group, int *disc)
{
    int groups = 0;
    for (int i = 0; i < n; i++) group[i] = -1;
    for (int i = 0; i < n; i++) {
        char ki[300];
        disc[i] = add_disc_key(names[i], ki, sizeof ki);
    }
    for (int i = 0; i < n; i++) {
        if (disc[i] <= 0 || group[i] >= 0) continue;
        char ki[300], kj[300];
        add_disc_key(names[i], ki, sizeof ki);
        int cnt = 0, dup = 0;
        for (int j = i; j < n; j++) {
            if (disc[j] <= 0) continue;
            add_disc_key(names[j], kj, sizeof kj);
            if (strcasecmp(ki, kj)) continue;
            cnt++;
            for (int m = i; m < j; m++) {
                char km[300];
                if (disc[m] != disc[j]) continue;
                add_disc_key(names[m], km, sizeof km);
                if (!strcasecmp(km, ki)) dup = 1;
            }
        }
        if (cnt < 2 || dup) continue;
        for (int j = i; j < n; j++) {
            if (disc[j] <= 0) continue;
            add_disc_key(names[j], kj, sizeof kj);
            if (!strcasecmp(ki, kj)) group[j] = i;
        }
        groups++;
    }
    return groups;
}

static int name_is_m3u(const char *nm)
{
    const char *d = strrchr(nm, '.');
    return d && !strcasecmp(d, ".m3u");
}

int add_disc_m3u(const char *const *names, const int *disc, int n, const int *group, int g,
                 char *m3u, size_t cap, char *title, size_t tn)
{
    size_t o = 0;
    int cnt = 0, last = 0;
    if (cap) m3u[0] = 0;
    if (!cap) return -1;
    for (;;) {
        int best = -1;
        for (int i = 0; i < n; i++)
            if (group[i] == g && !name_is_m3u(names[i]) && disc[i] > last && (best < 0 || disc[i] < disc[best])) best = i;
        if (best < 0) break;
        size_t l = strlen(names[best]);
        if (o + l + 2 > cap) { m3u[0] = 0; return -1; }
        memcpy(m3u + o, names[best], l);
        o += l;
        m3u[o++] = '\n';
        m3u[o] = 0;
        last = disc[best];
        cnt++;
    }
    if (cnt && tn) add_disc_key(names[g], title, tn);
    return cnt;
}

/* Bundle formats: how the discs of one game become one library entry, per system.  The table is the extension
 * point (a system whose core wants another container adds a row); a system that lists m3u and has no row gets
 * a plain playlist.  Amiga: the uae4arm core reads no playlist (it mounts the .m3u as floppy0), so ADD writes a
 * .uae config with one floppyN line per drive, absolute paths (retro/README.md, Amiga: 4 drives, no swapping). */
static int render_m3u(const char *dir, const char *ordered, char *out, size_t cap)
{
    (void)dir;
    if (strlen(ordered) + 1 > cap) return -1;
    strcpy(out, ordered);
    return 0;
}

static int render_uae(const char *dir, const char *ordered, char *out, size_t cap)
{
    const char *p = ordered;
    char ln[512], body[8192];
    int n = 0;
    size_t o = 0;
    body[0] = 0;
    while (n < 4 && add_m3u_next(&p, ln, sizeof ln)) {
        int w = snprintf(body + o, sizeof body - o, "floppy%d=%s/%s\n", n, dir, ln);
        if (w < 0 || (size_t)w >= sizeof body - o) return -1;
        o += (size_t)w;
        n++;
    }
    int w = snprintf(out, cap, "nr_floppies=%d\n%s", n, body);
    return (w < 0 || (size_t)w >= cap) ? -1 : 0;
}

static const AddBundleFmt bundle_fmts[] = {
    { "amiga", "adf,dms", "uae", render_uae },
};
static const AddBundleFmt bundle_m3u = { NULL, NULL, "m3u", render_m3u };

const AddBundleFmt *add_bundle_fmt(const AddSys *s, const char *disc_name)
{
    const char *dot = strrchr(disc_name, '.');
    for (size_t i = 0; i < sizeof bundle_fmts / sizeof *bundle_fmts; i++) {
        const AddBundleFmt *f = &bundle_fmts[i];
        if (strcmp(f->sys, s->id)) continue;
        if (!add_sys_has_ext(s, f->ext)) return NULL;      /* the system cannot list what we would write */
        AddSys d = { "", "", "", "" };
        snprintf(d.exts, sizeof d.exts, "%s", f->disc_exts);
        return dot && dot[1] && add_sys_has_ext(&d, dot + 1) ? f : NULL;
    }
    return add_sys_has_ext(s, "m3u") ? &bundle_m3u : NULL;
}

int add_bundle_write(const AddBundleFmt *f, const char *dir, const char *const *names, const int *disc, int n,
                     const int *group, int g, char *out, size_t cap, char *title, size_t tn)
{
    char ord[8192];
    int cnt = add_disc_m3u(names, disc, n, group, g, ord, sizeof ord, title, tn);
    if (cnt <= 0) { if (cap) out[0] = 0; return cnt; }
    if (!cap || f->render(dir, ord, out, cap) != 0) { if (cap) out[0] = 0; return -1; }
    return cnt;
}

int add_uae_image_next(const char **p, char *out, size_t n)
{
    const char *s = *p;
    while (*s) {
        const char *e = s;
        while (*e && *e != '\n') e++;
        const char *a = s, *b = e;
        s = *e ? e + 1 : e;
        while (a < b && (*a == ' ' || *a == '\t')) a++;
        while (b > a && (b[-1] == ' ' || b[-1] == '\t' || b[-1] == '\r')) b--;
        if (b - a < 8 || strncasecmp(a, "floppy", 6) || !isdigit((unsigned char)a[6]) || a[7] != '=') continue;
        if (b - a == 8) continue;
        snprintf(out, n, "%.*s", (int)(b - a - 8), a + 8);
        *p = s;
        return 1;
    }
    *p = s;
    return 0;
}

int add_m3u_next(const char **p, char *out, size_t n)
{
    const char *s = *p;
    while (*s) {
        const char *e = s;
        while (*e && *e != '\n') e++;
        const char *a = s, *b = e;
        while (a < b && (*a == ' ' || *a == '\t' || *a == '\r')) a++;
        while (b > a && (b[-1] == ' ' || b[-1] == '\t' || b[-1] == '\r')) b--;
        s = *e ? e + 1 : e;
        if (a == b || *a == '#') continue;
        snprintf(out, n, "%.*s", (int)(b - a), a);
        *p = s;
        return 1;
    }
    *p = s;
    return 0;
}

int add_rel_safe(const char *rel)
{
    if (!rel[0] || rel[0] == '/') return 0;
    for (const char *p = rel; *p; ) {
        const char *e = strchr(p, '/');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == 2 && p[0] == '.' && p[1] == '.') return 0;
        p += l;
        if (*p == '/') p++;
    }
    return 1;
}

int add_sys_has_ext(const AddSys *s, const char *ext)
{
    size_t k = strlen(ext);
    const char *p = s->exts;
    while (*p) {
        const char *e = strchr(p, ',');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == k && strncasecmp(p, ext, k) == 0) return 1;
        p += l;
        if (*p == ',') p++;
    }
    return 0;
}

void add_opt_sources(const char *name, char *a, size_t na, char *b, size_t nb)
{
    snprintf(a, na, "%s.opt", name);
    snprintf(b, nb, "%.*s.opt", ext_start(name), name);
}

void add_opt_target(const char *final_name, char *out, size_t n)
{
    snprintf(out, n, "%s.opt", final_name);
}

/* ---- an unpacked archive settles to what adding its content would give ---- */
static int sole_child(const char *dir, char *name, size_t nn, int *is_dir)
{
    DIR *d = opendir(dir);
    if (!d) return -1;
    struct dirent *e;
    int cnt = 0;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (++cnt == 1) {
            char p[1024]; struct stat st;
            snprintf(name, nn, "%s", e->d_name);
            snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
            *is_dir = lstat(p, &st) == 0 && S_ISDIR(st.st_mode);
        }
    }
    closedir(d);
    return cnt;
}

/* A top-level file that is a note from the download site, not game data: it is left out of the game. */
static int is_side_file(const char *nm)
{
    static const char *const ex[] = { "txt", "nfo", "url", "htm", "html", "diz", "jpg", "jpeg", "png", "gif", "pdf" };
    if (!strncasecmp(nm, "readme", 6)) return 1;
    const char *dot = strrchr(nm, '.');
    if (!dot || !dot[1]) return 0;
    for (size_t i = 0; i < sizeof ex / sizeof ex[0]; i++)
        if (!strcasecmp(dot + 1, ex[i])) return 1;
    return 0;
}

/* The top level of dir holds exactly one directory (name) and nothing but side files: 1, else 0.
 * With rm set the side files are deleted. */
static int lone_dir_with_notes(const char *dir, char *name, size_t nn, int rm)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    int dirs = 0, notes = 0, other = 0;
    char side[64][256];
    while ((e = readdir(d))) {
        char p[1024]; struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (lstat(p, &st) != 0) { other++; continue; }
        if (S_ISDIR(st.st_mode)) { if (++dirs == 1) snprintf(name, nn, "%s", e->d_name); }
        else if (S_ISREG(st.st_mode) && is_side_file(e->d_name) && notes < 64) snprintf(side[notes++], 256, "%s", e->d_name);
        else other++;
    }
    closedir(d);
    if (dirs != 1 || other || !notes) return 0;
    if (rm)
        for (int i = 0; i < notes; i++) {
            char p[1024];
            snprintf(p, sizeof p, "%s/%s", dir, side[i]);
            unlink(p);
        }
    return 1;
}

static int flatten_one(const char *dest)           /* 1 when a single wrapping folder was removed */
{
    char nm[256], a[1024], t[1024];
    int isd = 0;
    if (!(sole_child(dest, nm, sizeof nm, &isd) == 1 && isd) && !lone_dir_with_notes(dest, nm, sizeof nm, 1)) return 0;
    snprintf(a, sizeof a, "%s/%s", dest, nm);
    snprintf(t, sizeof t, "%s/.flat-wrap", dest);
    if (rename(a, t) != 0) return 0;
    DIR *d = opendir(t);
    struct dirent *e;
    if (!d) { rename(t, a); return 0; }
    while ((e = readdir(d))) {
        char from[1400], to[1400];
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(from, sizeof from, "%s/%s", t, e->d_name);
        snprintf(to, sizeof to, "%s/%s", dest, e->d_name);
        if (rename(from, to) != 0) { /* leave the rest where it is */ }
    }
    closedir(d);
    return rmdir(t) == 0;
}

int add_settle_unpacked(const char *stg, const char *dname, const AddSys *s, char *out, size_t n)
{
    char dest[1024], nm[256];
    int isd = 0;
    snprintf(dest, sizeof dest, "%s/%s", stg, dname);
    for (int i = 0; i < 8 && flatten_one(dest); i++) { }
    snprintf(out, n, "%s", dest);
    if (sole_child(dest, nm, sizeof nm, &isd) == 1 && !isd) {
        const char *dot = strrchr(nm, '.');
        if (dot && dot[1] && add_sys_has_ext(s, dot + 1)) {
            char from[1400], to[1400];
            snprintf(from, sizeof from, "%s/%s", dest, nm);
            snprintf(to, sizeof to, "%s/%s", stg, nm);
            if (access(to, F_OK) == 0 || rename(from, to) != 0) return 0;
            rmdir(dest);
            snprintf(out, n, "%s", to);
            return 1;
        }
    }
    return 0;
}

int add_disc_sibling(const char *name, const char *other)
{
    char a[300], b[300];
    int da = add_disc_key(name, a, sizeof a), db = add_disc_key(other, b, sizeof b);
    return da > 0 && db > 0 && da != db && !strcasecmp(a, b);
}

/* ---- track files named by a .cue (FILE "x" TYPE) or a .gdi (track lba type size file offset) ---- */
static const char *ref_tok(const char *s, const char *e, char *out, size_t n, const char **end)
{
    while (s < e && (*s == ' ' || *s == '\t')) s++;
    if (s >= e) return NULL;
    const char *a, *b;
    if (*s == '"') { a = s + 1; b = a; while (b < e && *b != '"') b++; s = b < e ? b + 1 : b; }
    else { a = s; b = a; while (b < e && *b != ' ' && *b != '\t') b++; s = b; }
    snprintf(out, n, "%.*s", (int)(b - a), a);
    *end = s;
    return a;
}

int add_ref_next(const char **p, int gdi, char *out, size_t n)
{
    const char *s = *p;
    while (*s) {
        const char *e = s;
        while (*e && *e != '\n') e++;
        const char *ln = s, *en = e;
        s = *e ? e + 1 : e;
        while (en > ln && en[-1] == '\r') en--;
        char t[300];
        const char *c = ln;
        if (!gdi) {
            while (c < en && (*c == ' ' || *c == '\t')) c++;
            if (en - c < 5 || strncasecmp(c, "FILE", 4) != 0 || (c[4] != ' ' && c[4] != '\t')) continue;
            c += 4;
            if (!ref_tok(c, en, out, n, &c) || !out[0]) continue;
        } else {
            int i;
            for (i = 0; i < 4; i++) if (!ref_tok(c, en, t, sizeof t, &c)) break;
            if (i < 4 || !ref_tok(c, en, out, n, &c) || !out[0]) continue;
        }
        *p = s;
        return 1;
    }
    *p = s;
    return 0;
}

int add_ref_safe(const char *name)
{
    if (!name[0] || !strcmp(name, ".") || !strcmp(name, "..")) return 0;
    return !strchr(name, '/') && !strchr(name, '\\');
}

/* ---- sibling discs must share the extension: a .cue next to another disc's .bin is no sibling ---- */
static int same_ext(const char *a, const char *b)
{
    const char *ea = strrchr(a, '.'), *eb = strrchr(b, '.');
    if (!ea || !eb) return !ea && !eb;
    return !strcasecmp(ea, eb);
}

int add_disc_find_sibling(const char *name, const char *const *lib, int n)
{
    for (int i = 0; i < n; i++) if (same_ext(name, lib[i]) && add_disc_sibling(name, lib[i])) return i;
    return -1;
}

int add_disc_members(const char *name, const char *const *lib, int n, const char **mem, int max)
{
    int k = 0;
    if (max < 1) return 0;
    mem[k++] = name;
    for (int i = 0; i < n && k < max; i++) {
        const char *dt = strrchr(lib[i], '.');
        if (strcmp(lib[i], name) && !(dt && !strcasecmp(dt, ".m3u")) && same_ext(name, lib[i]) && add_disc_sibling(name, lib[i])) mem[k++] = lib[i];
    }
    return k;
}

int add_sidecar_name(const char *name, char *out, size_t n)
{
    const char *e = strrchr(name, '.');
    if (!e || e == name || strcasecmp(e, ".mdf")) return 0;
    size_t l = (size_t)(e - name);
    if (l + 5 > n) return 0;
    memcpy(out, name, l);
    memcpy(out + l, ".mds", 5);
    if (e[1] == 'M') memcpy(out + l + 1, "MDS", 3);
    return 1;
}
