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
 * Panel can never be hidden: it is the only way back to this setting.
 */
#ifndef HIDDEN_APPS_H
#define HIDDEN_APPS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define HIDDEN_APPS_PATH "/opt/games/hidden_apps.list"
#define HIDDEN_APPS_CP   "control_panel"   /* the stem that is never hidden */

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

/* The launcher's question: does this manifest get no tile?  The Control Panel never. */
static inline bool hidden_apps_hides(const char *list, const char *stem) {
    return stem && strcmp(stem, HIDDEN_APPS_CP) != 0 && hidden_apps_has(list, stem);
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

/* Does the Control Panel's Apps page list this manifest?  Not the Control Panel,
 * and not one the launcher already omits for a missing capability (requires=touch
 * on a unit with no touchscreen): an absent option is removed, not greyed. */
static inline bool hidden_apps_listed(const char *stem, bool needs_touch, bool has_touch) {
    if (!stem || !*stem || strcmp(stem, HIDDEN_APPS_CP) == 0) return false;
    return !needs_touch || has_touch;
}

#endif
