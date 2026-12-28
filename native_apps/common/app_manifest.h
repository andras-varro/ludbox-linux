/* app_manifest.h — one reader for a launcher `.app` manifest, shared by app_launcher (the
 * tiles) and control_panel's Apps page (the rows), so the two cannot disagree about
 * which manifest is usable.  Header-only: no new object for vnc_client or ScummVM to link.
 *
 * Keys: name, exec, icon, args (fb,touch|none), requires=touch, pinned=yes, cpu=max, keep=yes, privileged=yes (needs root: a launcher that is not root starts it through arca_priv).
 * settings=<command> [args]: the tile's "GAME SETTINGS..." menu item (tile_set.h).  The launcher runs it in
 * the foreground like exec (same args= device paths), then `[args] <the grid's apps dir> <tile stem>`, and
 * returns to the grid.  At most three words; no key, no item.
 * shortcut=yes: a tile the user added from a game's menu (shortcut.h); the only kind tile_set.h can remove.
 * target=<path>: the file a shortcut starts (a ROM); no file, no tile.  target=scummvm:<name>: a ScummVM game, a tile only while
 * its [<name>] section is in the account's scummvm.ini (app_manifest_target_gone_ini).  The rules are in app_manifest_load.
 * A manifest needs a name and an exec that is a runnable file.
 */
#ifndef APP_MANIFEST_H
#define APP_MANIFEST_H

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "arca_user.h"
#include "scummvm_pin.h"

typedef enum { ARG_NONE = 0, ARG_FB = 1, ARG_TOUCH = 2, ARG_FB_TOUCH = 3 } ArgMode;

typedef struct {
    char    name[64];
    char    exec_path[256];
    char    icon_path[256];
    ArgMode args;
    bool    needs_touch;   /* requires=touch: no place on a unit without a touchscreen */
    bool    pinned;        /* pinned=yes: before the other tiles (order only, see tile_set.h) */
    bool    cpu_max;       /* cpu=max */
    bool    keep;          /* keep=yes: shown anyway when its grid would show no tile (grid_menu.h) */
    bool    privileged;    /* privileged=yes: needs root, started through the arca_priv helper when the launcher is not root */
    char    settings[160]; /* settings=: "<command> [args]" of the tile's settings screen; "" = none */
    bool    shortcut;      /* shortcut=yes: a tile the user added (removable), see shortcut.h */
    char    remove_verb[32]; /* removeverb=<verb>: REMOVE runs `arca_priv <verb> <stem>` (the helper owns the tile's files); "" = none */
    char    remove_hint[96]; /* removehint=<text>: shown in the tile menu in place of REMOVE when the tile cannot be removed here */
    char    target[256];   /* target=<path>: a shortcut is no tile while this file is missing */
    bool    unstartable;   /* set only by app_manifest_load_lenient: the exec is not runnable or the target is gone (see app_manifest_startable) */
} AppManifest;

static inline void app_manifest__trim(char *s) {
    int len = (int)strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' || s[len - 1] == ' ' || s[len - 1] == '\t'))
        s[--len] = '\0';
}

static inline ArgMode parse_args(const char *s) {
    if (!s || !*s)              return ARG_FB_TOUCH;
    if (strcmp(s, "none") == 0) return ARG_NONE;
    ArgMode m = ARG_NONE;
    if (strstr(s, "fb"))    m |= ARG_FB;
    if (strstr(s, "touch")) m |= ARG_TOUCH;
    return m ? m : ARG_FB_TOUCH;
}

/* The file a tile starts is gone.  A pinned ScummVM game names `scummvm:<target>` (scummvm_pin.h): gone when that
 * target is no longer a section of the scummvm.ini at `ini` (the test seam; the next function passes the account's). */
static inline bool app_manifest_target_gone_ini(const AppManifest *m, const char *ini) {
    struct stat st;
    if (!m->shortcut || !m->target[0]) return false;
    const char *pin = scummvm_pin_target_of(m->target);
    if (pin) return !scummvm_pin_target_in_ini(ini, pin);
    return stat(m->target, &st) != 0;
}
static inline bool app_manifest_target_gone(const AppManifest *m) {
    return app_manifest_target_gone_ini(m, arca_config_path("scummvm.ini"));
}

/* Can the program start?  The exec is a runnable file and its target (above) still exists. */
static inline bool app_manifest_startable(const AppManifest *m) {
    struct stat st;
    if (!m->exec_path[0] || stat(m->exec_path, &st) != 0 || !(st.st_mode & S_IXUSR)) return false;
    if (app_manifest_target_gone(m)) return false;
    return true;
}

static inline int app_manifest__load(const char *path, AppManifest *m, bool lenient) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    memset(m, 0, sizeof *m);
    m->args = ARG_FB_TOUCH;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        app_manifest__trim(line);
        if (line[0] == '#' || line[0] == '\0') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *key = line, *val = eq + 1;
        if (strcmp(key, "name") == 0)          strncpy(m->name, val, sizeof m->name - 1);
        else if (strcmp(key, "exec") == 0)     strncpy(m->exec_path, val, sizeof m->exec_path - 1);
        else if (strcmp(key, "icon") == 0)     strncpy(m->icon_path, val, sizeof m->icon_path - 1);
        else if (strcmp(key, "args") == 0)     m->args = parse_args(val);
        else if (strcmp(key, "requires") == 0) m->needs_touch = strstr(val, "touch") != NULL;
        else if (strcmp(key, "pinned") == 0)   m->pinned = strcmp(val, "yes") == 0;
        else if (strcmp(key, "cpu") == 0)      m->cpu_max = strcmp(val, "max") == 0;
        else if (strcmp(key, "keep") == 0)     m->keep = strcmp(val, "yes") == 0;
        else if (strcmp(key, "privileged") == 0) m->privileged = strcmp(val, "yes") == 0;
        else if (strcmp(key, "settings") == 0) strncpy(m->settings, val, sizeof m->settings - 1);
        else if (strcmp(key, "shortcut") == 0) m->shortcut = strcmp(val, "yes") == 0;
        else if (strcmp(key, "removeverb") == 0) strncpy(m->remove_verb, val, sizeof m->remove_verb - 1);
        else if (strcmp(key, "removehint") == 0) strncpy(m->remove_hint, val, sizeof m->remove_hint - 1);
        else if (strcmp(key, "target") == 0)   strncpy(m->target, val, sizeof m->target - 1);
    }
    fclose(f);
    if (!m->name[0] || !m->exec_path[0]) return -1;
    m->unstartable = !app_manifest_startable(m);
    if (m->unstartable && !lenient) return -1;   /* the program or the game is gone: no dead tile */
    return 0;
}

/* 0 when path is a usable manifest, -1 otherwise (unreadable, no name or exec, exec not runnable). */
static inline int app_manifest_load(const char *path, AppManifest *m) { return app_manifest__load(path, m, false); }

/* As app_manifest_load, but a manifest whose program cannot start still loads, with unstartable set: the
 * user's own pins (tile_set.h), so the launcher can offer to remove one instead of hiding it for ever. */
static inline int app_manifest_load_lenient(const char *path, AppManifest *m) { return app_manifest__load(path, m, true); }

#endif
