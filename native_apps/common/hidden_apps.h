/* hidden_apps.h — the launcher's "hidden_apps" setting: which manifests get no tile.
 *
 * One config key (HIDDEN_APPS_KEY, /opt/games/arca_config.conf) holds a
 * comma-separated list of manifest STEMS: the .app file name without ".app",
 * which is stable where the display name is not.  app_launcher skips a listed
 * manifest when it scans; the Control Panel's Apps page edits the list.  A
 * value is at most CONFIG_VAL_LEN-1 bytes (config.h), so hidden_apps_set()
 * refuses an edit that would not fit rather than store a cut list.
 *
 * Header-only and pure (no file, no framebuffer), so both programs and a host
 * test (tests/hidden_apps_test.c) share the one implementation without a new
 * object to link.  The Control Panel can never be hidden: it is the only way
 * back to this setting.
 */
#ifndef HIDDEN_APPS_H
#define HIDDEN_APPS_H

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#define HIDDEN_APPS_KEY  "hidden_apps"
#define HIDDEN_APPS_CP   "control_panel"   /* the stem that is never hidden */

/* Next token of list at *pos: trimmed of blanks, copied into out; false at the end. */
static inline bool hidden_apps__next(const char *list, size_t *pos, char *out, size_t cap) {
    while (list && list[*pos]) {
        size_t a = *pos;
        while (list[*pos] && list[*pos] != ',') (*pos)++;
        size_t b = *pos;
        if (list[*pos] == ',') (*pos)++;
        while (a < b && (list[a] == ' ' || list[a] == '\t')) a++;
        while (b > a && (list[b - 1] == ' ' || list[b - 1] == '\t')) b--;
        if (b == a) continue;                       /* empty entry */
        if (b - a >= cap) continue;                 /* cannot be a stem we wrote */
        memcpy(out, list + a, b - a);
        out[b - a] = '\0';
        return true;
    }
    return false;
}

/* True when stem is an entry of list (whole entries only: "lud" is not "ludfin"). */
static inline bool hidden_apps_has(const char *list, const char *stem) {
    char tok[96];
    size_t pos = 0;
    if (!stem || !*stem) return false;
    while (hidden_apps__next(list, &pos, tok, sizeof tok))
        if (strcmp(tok, stem) == 0) return true;
    return false;
}

/* The launcher's question: does this manifest get no tile?  The Control Panel never. */
static inline bool hidden_apps_hides(const char *list, const char *stem) {
    return stem && strcmp(stem, HIDDEN_APPS_CP) != 0 && hidden_apps_has(list, stem);
}

/* Rewrites list (capacity cap, NUL included) with stem added (hide) or removed
 * (!hide), blanks and duplicate and empty entries dropped.  False, list untouched,
 * when stem is empty or holds a comma, or the result would not fit. */
static inline bool hidden_apps_set(char *list, size_t cap, const char *stem, bool hide) {
    char out[256], tok[96];
    size_t n = 0, pos = 0;
    bool found = false;
    if (!list || !stem || !*stem || strchr(stem, ',') || strlen(stem) >= sizeof tok) return false;
    out[0] = '\0';
    while (hidden_apps__next(list, &pos, tok, sizeof tok)) {
        size_t len = strlen(tok);
        bool same = strcmp(tok, stem) == 0;
        if ((same && !hide) || hidden_apps_has(out, tok)) continue;
        if (same) found = true;
        if (n + len + 2 > sizeof out) return false;
        if (n) out[n++] = ',';
        memcpy(out + n, tok, len + 1);
        n += len;
    }
    if (hide && !found) {
        size_t len = strlen(stem);
        if (n + len + 2 > sizeof out) return false;
        if (n) out[n++] = ',';
        memcpy(out + n, stem, len + 1);
        n += len;
    }
    if (n >= cap) return false;
    memcpy(list, out, n + 1);
    return true;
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
