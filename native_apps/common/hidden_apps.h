/* hidden_apps.h — the launcher's hidden-apps list: which manifests get no tile.
 *
 * Its own file (HIDDEN_APPS_PATH), one manifest STEM per line: the .app file
 * name without ".app", which is stable where the display name is not.
 * app_launcher skips a listed manifest when it scans; the Control Panel's Apps
 * page edits the list.  There is no length limit: the list is read into a heap
 * string of whatever size the file has, which is why it is not a key of
 * arca_config.conf (a value there holds 63 bytes, CONFIG_VAL_LEN).  A missing
 * file is the empty list; saving an empty list deletes the file.
 *
 * Header-only, so both programs and a host test (tests/hidden_apps_test.c)
 * share the one implementation without a new object to link.  The Control
 * Panel may be hidden like any tile; the rules (fallback, pinned) are in tile_set.h.
 * The same file also holds the order list (app_order_* at the end): see there.
 */
#ifndef HIDDEN_APPS_H
#define HIDDEN_APPS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

#define HIDDEN_APPS_DIR         "/var/lib/arca"
#define HIDDEN_APPS_PATH        HIDDEN_APPS_DIR "/hidden_apps.list"
/* The pre-move home (not writable by the app user): read when HIDDEN_APPS_PATH is absent. */
#define HIDDEN_APPS_LEGACY_PATH "/opt/games/hidden_apps.list"

static inline bool hidden_apps__blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }

/* Next entry of list at *pos, trimmed of blanks: *s and *n; false at the end. */
static inline bool hidden_apps__next(const char *list, size_t *pos, const char **s, size_t *n) {
    while (list && list[*pos]) {
        size_t a = *pos;
        while (list[*pos] && list[*pos] != '\n') (*pos)++;
        size_t b = *pos;
        if (list[*pos] == '\n') (*pos)++;
        while (a < b && hidden_apps__blank(list[a])) a++;
        while (b > a && hidden_apps__blank(list[b - 1])) b--;
        if (b == a) continue;                       /* empty line */
        *s = list + a;
        *n = b - a;
        return true;
    }
    return false;
}

/* A stem the list can hold: not empty, one line, no leading or trailing blank. */
static inline bool hidden_apps__valid(const char *stem) {
    size_t len = stem ? strlen(stem) : 0;
    return len && !strpbrk(stem, "\n\r") && !hidden_apps__blank(stem[0]) &&
           !hidden_apps__blank(stem[len - 1]);
}

static inline bool hidden_apps__has_n(const char *list, const char *stem, size_t len) {
    size_t pos = 0, n;
    const char *s;
    while (hidden_apps__next(list, &pos, &s, &n))
        if (n == len && memcmp(s, stem, len) == 0) return true;
    return false;
}

/* True when stem is an entry of list (whole entries only: "lud" is not "ludfin"). */
static inline bool hidden_apps_has(const char *list, const char *stem) {
    return stem && *stem && hidden_apps__has_n(list, stem, strlen(stem));
}

/* A new heap list: list with stem added (hide) or removed (!hide), one entry
 * per line, each ended by '\n', blanks and duplicate and empty lines dropped.
 * NULL when stem is not valid or memory runs out; the caller frees. */
static inline char *hidden_apps_with(const char *list, const char *stem, bool hide) {
    if (!hidden_apps__valid(stem)) return NULL;
    size_t slen = strlen(stem);
    char *out = (char *)malloc((list ? strlen(list) : 0) + slen + 2);
    if (!out) return NULL;
    size_t o = 0, pos = 0, n;
    const char *s;
    bool found = false;
    out[0] = '\0';
    while (hidden_apps__next(list, &pos, &s, &n)) {
        bool same = n == slen && memcmp(s, stem, n) == 0;
        if ((same && !hide) || hidden_apps__has_n(out, s, n)) continue;
        if (same) found = true;
        memcpy(out + o, s, n);
        o += n;
        out[o++] = '\n';
        out[o] = '\0';
    }
    if (hide && !found) {
        memcpy(out + o, stem, slen);
        o += slen;
        out[o++] = '\n';
        out[o] = '\0';
    }
    return out;
}

/* True when list holds no entry. */
static inline bool hidden_apps_empty(const char *list) {
    size_t pos = 0, n;
    const char *s;
    return !hidden_apps__next(list, &pos, &s, &n);
}

/* The list in path as a heap string ("" when the file is missing); NULL only
 * when memory runs out.  The caller frees. */
static inline char *hidden_apps_load(const char *path) {
    size_t cap = 256, len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) return NULL;
    FILE *f = fopen(path, "r");
    /* An unmigrated unit keeps the list at the old path: only the default list
     * falls back, and only when the new file is absent. */
    if (!f && errno == ENOENT && strcmp(path, HIDDEN_APPS_PATH) == 0)
        f = fopen(HIDDEN_APPS_LEGACY_PATH, "r");
    if (f) {
        size_t got;
        while ((got = fread(buf + len, 1, cap - 1 - len, f)) > 0) {
            len += got;
            if (cap - 1 - len == 0) {
                char *g = (char *)realloc(buf, cap * 2);
                if (!g) { fclose(f); free(buf); return NULL; }
                buf = g;
                cap *= 2;
            }
        }
        fclose(f);
    }
    buf[len] = '\0';
    return buf;
}

/* Writes list to path through a temporary file and a rename, so a power cut
 * leaves the old list or the new one; an empty list deletes the file.
 * 0 on success, -1 on failure (path untouched). */
static inline int hidden_apps_save(const char *path, const char *list) {
    if (hidden_apps_empty(list)) return (unlink(path) == 0 || access(path, F_OK) != 0) ? 0 : -1;
    char tmp[512];
    if (strcmp(path, HIDDEN_APPS_PATH) == 0) mkdir(HIDDEN_APPS_DIR, 0775);   /* EEXIST is fine */
    if ((size_t)snprintf(tmp, sizeof tmp, "%s.tmp", path) >= sizeof tmp) return -1;
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    bool ok = fputs(list, f) >= 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok = (fclose(f) == 0) && ok;
    if (!ok || rename(tmp, path) != 0) { unlink(tmp); return -1; }
    return 0;
}

/* The stem of a manifest file name ("ludfin.app" -> "ludfin"); false when it is
 * not a .app name, has no stem, or the stem does not fit. */
static inline bool hidden_apps_stem(const char *filename, char *out, size_t cap) {
    size_t len = filename ? strlen(filename) : 0;
    if (len < 5 || strcmp(filename + len - 4, ".app") != 0 || len - 4 >= cap) return false;
    memcpy(out, filename, len - 4);
    out[len - 4] = '\0';
    return true;
}

/* Does the Control Panel's Apps page list this manifest?  Not one the launcher already
 * omits for a missing capability (requires=touch on a unit with no touchscreen): an
 * absent option is removed, not greyed. */
static inline bool hidden_apps_listed(const char *stem, bool needs_touch, bool has_touch) {
    if (!stem || !*stem) return false;
    return !needs_touch || has_touch;
}

/* ── The order list ─────────────────────────────────────────────────────────
 * Beside each grid's hidden list sits an order list in the same format and with the same
 * load/save/with functions above (one stem per line, temp file + rename, empty deletes the
 * file): APP_ORDER_FILE in the directory of the hidden list.  Stems it names come first in
 * list order; every other tile follows in the order it already had.  A stem in the file
 * that matches no tile is ignored and stays in the file. */
#define APP_ORDER_FILE "app_order.list"

/* The order list's path for the hidden list at list_path (same directory); false when it does not fit. */
static inline bool app_order_path(const char *list_path, char *out, size_t cap) {
    const char *slash = list_path ? strrchr(list_path, '/') : NULL;
    size_t dir = slash ? (size_t)(slash - list_path) + 1 : 0;
    if (dir + sizeof APP_ORDER_FILE > cap) return false;
    memcpy(out, list_path, dir);
    memcpy(out + dir, APP_ORDER_FILE, sizeof APP_ORDER_FILE);
    return true;
}

/* Position of stem in order (0 first), or -1. */
static inline int app_order_rank(const char *order, const char *stem) {
    size_t pos = 0, n, len = stem ? strlen(stem) : 0;
    const char *s;
    for (int i = 0; len && hidden_apps__next(order, &pos, &s, &n); i++)
        if (n == len && memcmp(s, stem, len) == 0) return i;
    return -1;
}

/* Stable-sorts the n elements of size bytes at base: those whose stem (a NUL-terminated
 * string at byte offset stem_off) is in order come first by position in order, the rest
 * after them in their present order.  An empty order leaves the array as it is. */
static inline void app_order_sort(void *base, size_t n, size_t size, size_t stem_off, const char *order) {
    if (n < 2 || hidden_apps_empty(order)) return;
    char *a = (char *)base;
    int *rank = (int *)malloc(n * sizeof *rank);
    char *tmp = (char *)malloc(n * size);
    size_t *idx = (size_t *)malloc(n * sizeof *idx);
    if (rank && tmp && idx) {
        for (size_t i = 0; i < n; i++) {
            int r = app_order_rank(order, a + i * size + stem_off);
            rank[i] = r < 0 ? 0x7fffffff : r;
            idx[i] = i;
        }
        for (size_t i = 1; i < n; i++) {            /* insertion sort on the index: stable */
            size_t k = idx[i], j = i;
            for (; j > 0 && rank[idx[j - 1]] > rank[k]; j--) idx[j] = idx[j - 1];
            idx[j] = k;
        }
        for (size_t i = 0; i < n; i++) memcpy(tmp + i * size, a + idx[i] * size, size);
        memcpy(a, tmp, n * size);
    }
    free(rank); free(tmp); free(idx);
}

/* Moves the element at index from to index to (both below n), the ones between shifting by one
 * place; false (nothing changed) when either is out of range or they are equal. */
static inline bool app_order_move(void *base, size_t n, size_t size, size_t from, size_t to) {
    if (from >= n || to >= n || from == to) return false;
    char *a = (char *)base;
    char *tmp = (char *)malloc(size);
    if (!tmp) return false;
    memcpy(tmp, a + from * size, size);
    if (from < to) memmove(a + from * size, a + (from + 1) * size, (to - from) * size);
    else           memmove(a + (to + 1) * size, a + to * size, (from - to) * size);
    memcpy(a + to * size, tmp, size);
    free(tmp);
    return true;
}

/* The order list that puts the n tiles (stem at byte offset stem_off, a tile with an empty stem is
 * skipped) in their present order, then every stem of old (the file as it was, may be NULL) that
 * matches no tile, so a hidden app keeps its place.  Heap string for hidden_apps_save(); NULL when
 * out of memory. */
static inline char *app_order_text(const void *base, size_t n, size_t size, size_t stem_off, const char *old) {
    const char *a = (const char *)base;
    size_t cap = 1 + (old ? strlen(old) + 1 : 0);
    for (size_t i = 0; i < n; i++) cap += strlen(a + i * size + stem_off) + 1;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    size_t len = 0;
    for (size_t i = 0; i < n; i++) {
        const char *s = a + i * size + stem_off;
        size_t l = strlen(s);
        if (!l) continue;
        memcpy(out + len, s, l);
        out[len + l] = '\n';
        len += l + 1;
    }
    size_t pos = 0, k;
    const char *s;
    while (old && hidden_apps__next(old, &pos, &s, &k)) {
        bool tile = false;
        for (size_t i = 0; i < n && !tile; i++) {
            const char *t = a + i * size + stem_off;
            tile = strlen(t) == k && memcmp(t, s, k) == 0;
        }
        if (tile) continue;
        memcpy(out + len, s, k);
        out[len + k] = '\n';
        len += k + 1;
    }
    out[len] = '\0';
    return out;
}

#endif
