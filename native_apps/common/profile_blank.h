/* profile_blank.h - the screen blank delay (config key blank_minutes) follows the active profile, as the lock delay does.
 *
 * With a profile active the value lives in that profile's own <home>/profiles/<id>/.config/arca/blank.conf (the
 * arca_pconfig_path resolver).  Until the profile has saved one, the account's blank_minutes (arca_config.conf) applies,
 * so a unit from before profiles, or a profile never changed, keeps the delay it had.  With no profile the account file
 * is the only store and nothing here writes elsewhere.  Header-only: hardware.c (the reader) and the Control Panel
 * display page (the writer) both include it. */
#ifndef PROFILE_BLANK_H
#define PROFILE_BLANK_H
#include "arca_user.h"
#include "config.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* The profile's own file for writing (never the account fallback); false when there is no profile or it does not fit. */
static inline bool profile_blank_path(char *out, size_t cap) {
    const char *id = arca_profile_id();
    return id && arca_profile_join(out, cap, id, ".config/arca/blank.conf") == 0 && strlen(out) < sizeof(((Config *)0)->filepath);
}

/* The delay in minutes (0 = never) that applies now: the active profile's when it has saved one, else the account's
 * value in acct (which may be an empty Config: the default then). */
static inline int profile_blank_minutes(const Config *acct) {
    char p[512];
    if (profile_blank_path(p, sizeof p)) {
        Config c;
        config_init_path(&c, p);
        if (config_load(&c) == 0) {
            int m = config_get_int(&c, "blank_minutes", -1);
            if (m >= 0) return m;
        }
    }
    return config_blank_minutes(acct);
}

/* Saves minutes for the active profile.  0, or -1 on failure or when there is no profile (the caller then saves the
 * account file as before). */
static inline int profile_blank_save(int minutes) {
    char p[512];
    if (!profile_blank_path(p, sizeof p)) return -1;
    char dir[512];
    snprintf(dir, sizeof dir, "%s", p);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; if (arca_mkdirs(dir) != 0) return -1; }
    Config c;
    config_init_path(&c, p);
    config_load(&c);                    /* a missing file starts empty */
    config_set_int(&c, "blank_minutes", minutes);
    return config_save(&c);
}

/* RESET DEFAULTS: the profile goes back to following the account's value. */
static inline void profile_blank_forget(void) {
    char p[512];
    if (profile_blank_path(p, sizeof p)) unlink(p);
}
#endif
