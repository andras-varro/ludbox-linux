/* priv_argv.h - the argv a privileged tile is started with when the launcher is not root.
 * A Wine Cellar tile (privileged=yes, shortcut or not) goes through the helper's wine-launch verb, which
 * takes exactly one word, the tile's stem; the helper's own table decides everything else, so the
 * framebuffer and touch devices do not travel.  Kept as a pure function so a host test can see the argv. */
#ifndef PRIV_ARGV_H
#define PRIV_ARGV_H

#include <string.h>

/* Fills out (NULL-terminated, at most cap entries including the terminator) with
 * "arca_priv", "wine-launch", stem.  Returns the entry count excluding the terminator, or -1 when stem is
 * empty or cap is too small. */
static inline int launcher_priv_argv(const char *stem, const char **out, int cap) {
    if (!stem || !stem[0] || !out || cap < 4) return -1;
    out[0] = "arca_priv";
    out[1] = "wine-launch";
    out[2] = stem;
    out[3] = (const char *)0;
    return 3;
}

/* 1 when tapping the tile opens its settings screen before starting it: the Wine Cellar Install tile with a
 * settings= command, whose choices (Windows version, screen size, pad) are the install session's. */
static inline int launcher_settings_first(const char *stem, int privileged, const char *settings) {
    return stem && privileged && settings && settings[0] && strcmp(stem, "install") == 0;
}

#endif
