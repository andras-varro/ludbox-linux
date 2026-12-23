/* winadd_logic.c — see winadd_logic.h. */
#include "winadd_logic.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

bool wa_is_exe(const char *name) {
    size_t n = strlen(name);
    return n > 4 && strcasecmp(name + n - 4, ".exe") == 0;
}

bool wa_entry_visible(const char *name, bool is_dir) {
    if (!name[0] || name[0] == '.') return false;
    return is_dir || wa_is_exe(name);
}

int wa_entry_cmp(const WaEntry *a, const WaEntry *b) {
    if (a->is_dir != b->is_dir) return a->is_dir ? -1 : 1;
    int c = strcasecmp(a->name, b->name);
    return c ? c : strcmp(a->name, b->name);
}

void wa_default_name(const char *exe, char *out, size_t n) {
    if (!n) return;
    size_t len = strlen(exe);
    if (wa_is_exe(exe)) len -= 4;
    if (len >= n) len = n - 1;
    memcpy(out, exe, len);
    out[len] = '\0';
}

bool wa_path_join(const char *dir, const char *name, char *out, size_t n) {
    if (!name[0] || strchr(name, '/')) return false;
    int w = snprintf(out, n, "%s%s%s", dir, strcmp(dir, "/") == 0 ? "" : "/", name);
    return w > 0 && (size_t)w < n;
}

bool wa_path_parent(const char *path, char *out, size_t n) {
    if (path[0] != '/' || !path[1]) return false;
    const char *s = strrchr(path, '/');
    size_t len = (size_t)(s - path);
    if (len == 0) len = 1;
    if (len >= n) return false;
    memcpy(out, path, len);
    out[len] = '\0';
    return true;
}

/* One non-negative decimal at *p, then the cursor moves past it. */
static bool num(const char **p, long long *v) {
    char *end;
    if (!isdigit((unsigned char)**p)) return false;
    *v = strtoll(*p, &end, 10);
    *p = end;
    return true;
}

bool wa_parse_size(const char *line, long long *need_kb, long long *free_kb, bool *copy) {
    const char *p = line;
    long long a, b;
    if (strncmp(p, "need ", 5) != 0) return false;
    p += 5;
    if (!num(&p, &a) || strncmp(p, " free ", 6) != 0) return false;
    p += 6;
    if (!num(&p, &b) || strncmp(p, " copy ", 6) != 0) return false;
    p += 6;
    bool yes = strncmp(p, "yes", 3) == 0, no = strncmp(p, "no", 2) == 0;
    if (!yes && !no) return false;
    p += yes ? 3 : 2;
    if (*p && *p != '\n' && *p != '\r') return false;
    *need_kb = a; *free_kb = b; *copy = yes;
    return true;
}

bool wa_parse_progress(const char *line, long long *done_kb, long long *total_kb) {
    const char *p = line;
    long long a, b;
    if (strncmp(p, "progress ", 9) != 0) return false;
    p += 9;
    if (!num(&p, &a) || *p++ != ' ' || !num(&p, &b) || b <= 0) return false;
    *done_kb = a; *total_kb = b;
    return true;
}

/* Calls fn(line, len, ctx) for every line of text, CR and LF stripped. */
static void each_line(const char *text, void (*fn)(const char *, size_t, void *), void *ctx) {
    while (*text) {
        const char *e = text;
        while (*e && *e != '\n') e++;
        size_t len = (size_t)(e - text);
        while (len && text[len - 1] == '\r') len--;
        fn(text, len, ctx);
        text = *e ? e + 1 : e;
    }
}

typedef struct { long long a, b; bool ok; char *out; size_t n; bool added; } Scan;

static void scan_progress(const char *l, size_t len, void *ctx) {
    Scan *s = ctx;
    char buf[96];
    if (len >= sizeof buf) return;
    memcpy(buf, l, len); buf[len] = '\0';
    long long a, b;
    if (wa_parse_progress(buf, &a, &b)) { s->a = a; s->b = b; s->ok = true; }
}

bool wa_last_progress(const char *text, long long *done_kb, long long *total_kb) {
    Scan s = { 0, 0, false, NULL, 0, false };
    each_line(text, scan_progress, &s);
    if (s.ok) { *done_kb = s.a; *total_kb = s.b; }
    return s.ok;
}

static void scan_error(const char *l, size_t len, void *ctx) {
    Scan *s = ctx;
    if (!len || strncmp(l, "progress ", 9) == 0 || strncmp(l, "added ", 6) == 0) return;
    if (len >= s->n) len = s->n - 1;
    memcpy(s->out, l, len);
    s->out[len] = '\0';
    s->ok = true;
}

bool wa_last_error(const char *text, char *out, size_t n) {
    Scan s = { 0, 0, false, out, n, false };
    if (!n) return false;
    each_line(text, scan_error, &s);
    return s.ok;
}

static void scan_added(const char *l, size_t len, void *ctx) {
    (void)len;
    if (strncmp(l, "added ", 6) == 0) ((Scan *)ctx)->added = true;
}

bool wa_has_added(const char *text) {
    Scan s = { 0, 0, false, NULL, 0, false };
    each_line(text, scan_added, &s);
    return s.added;
}

bool wa_usb_from_mounts_line(const char *line, char *root, size_t rn, char *label, size_t ln) {
    const char *sp = strchr(line, ' ');
    if (!sp) return false;
    sp++;
    const char *end = strchr(sp, ' ');
    if (!end || strncmp(sp, "/media/usb", 10) != 0) return false;
    size_t len = (size_t)(end - sp);
    if (len == 10 || memchr(sp + 10, '/', len - 10) || len >= rn) return false;
    memcpy(root, sp, len);
    root[len] = '\0';
    snprintf(label, ln, "USB stick (%s)", root + 7);
    return true;
}

bool wa_parse_ls_line(const char *line, char *name, size_t n, bool *is_dir) {
    if ((line[0] != 'd' && line[0] != 'f') || line[1] != ' ') return false;
    size_t len = strcspn(line + 2, "\r\n");
    if (len == 0 || len >= n || memchr(line + 2, '/', len)) return false;
    memcpy(name, line + 2, len);
    name[len] = '\0';
    *is_dir = line[0] == 'd';
    return true;
}

bool wa_path_within(const char *root, const char *path) {
    size_t rl = strlen(root);
    return rl > 0 && strncmp(path, root, rl) == 0 && (path[rl] == '\0' || path[rl] == '/');
}
