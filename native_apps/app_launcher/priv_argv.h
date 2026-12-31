/* priv_argv.h - the argv a privileged tile is started with.
 * A Wine Cellar tile (privileged=yes, shortcut or not) goes through the helper's wine-launch verb, which
 * takes exactly one word, the tile's stem; the helper's own table decides everything else, so the
 * framebuffer and touch devices do not travel.  Kept as a pure function so a host test can see the argv. */
#ifndef PRIV_ARGV_H
#define PRIV_ARGV_H

#include <string.h>
#include <sys/wait.h>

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

/* The Game settings page (`control_panel --game-settings`) has a START button: it ends the process with this code
 * and the launcher then starts the very tile the settings belong to.  Any other end (the back arrow, 0) is cancel.
 * 75 is taken (win.sh: a lab job runs). */
#define LAUNCHER_SETTINGS_START_CODE 76

/* 1 when a raw waitpid status of the settings screen is a clean exit with the START code. */
static inline int launcher_settings_start(int raw_status) {
    return raw_status != -1 && WIFEXITED(raw_status) && WEXITSTATUS(raw_status) == LAUNCHER_SETTINGS_START_CODE;
}

#endif
