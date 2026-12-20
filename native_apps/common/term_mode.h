/*
 * term_mode.h -- the pure decisions behind terminal's login prompt, host-tested
 * (tests/term_mode_test.c).
 *
 * The terminal runs as the normal user and asks "login:" like a classic console.  The name typed
 * decides which privileged-helper verb fills the pty: `root` while admin mode is on goes to
 * terminal-root (no password, the helper allows it in admin mode); any other name, and root
 * without admin mode, goes to terminal-login <name>, where BusyBox login asks for and checks the
 * password itself.
 */
#ifndef TERM_MODE_H
#define TERM_MODE_H

#include <stdio.h>
#include <string.h>

#define TERM_NAME_MAX 32

#define TERM_VERB_BAD   0   /* not a login name the helper would accept: ask again */
#define TERM_VERB_ROOT  1   /* arca_priv terminal-root */
#define TERM_VERB_LOGIN 2   /* arca_priv terminal-login <name> */

/* The home directory: the passwd one, else $HOME, each only when absolute, else "/". */
static inline void term_pick_home(const char *pw_dir, const char *env_home, char *out, size_t cap) {
    const char *h = (pw_dir && pw_dir[0] == '/') ? pw_dir : (env_home && env_home[0] == '/') ? env_home : "/";
    snprintf(out, cap, "%s", h);
}

/* The users-status line (`... admin=on|off ...`): 1 on, 0 off, -1 unknown (treated as off). */
static inline int term_admin_mode(const char *status) {
    if (!status) return -1;
    for (const char *p = status; (p = strstr(p, "admin=")) != NULL; p += 6) {
        if (p != status && p[-1] != ' ' && p[-1] != '\n') continue;
        size_t n = strcspn(p + 6, " \n\r");
        if (n == 2 && strncmp(p + 6, "on", 2) == 0) return 1;
        if (n == 3 && strncmp(p + 6, "off", 3) == 0) return 0;
        return -1;
    }
    return -1;
}

/* A login name the helper accepts: [a-z_][a-z0-9_-]{0,31} (never a leading '-', so no login option). */
static inline int term_name_ok(const char *n) {
    size_t len = n ? strlen(n) : 0;
    if (len < 1 || len > TERM_NAME_MAX || !((n[0] >= 'a' && n[0] <= 'z') || n[0] == '_')) return 0;
    for (size_t k = 1; k < len; k++)
        if (!((n[k] >= 'a' && n[k] <= 'z') || (n[k] >= '0' && n[k] <= '9') || n[k] == '_' || n[k] == '-')) return 0;
    return 1;
}

/* Which verb a typed name leads to, given the users-status admin state (1 on; 0 and -1 count as off). */
static inline int term_login_verb(const char *name, int admin) {
    if (!term_name_ok(name)) return TERM_VERB_BAD;
    return (strcmp(name, "root") == 0 && admin == 1) ? TERM_VERB_ROOT : TERM_VERB_LOGIN;
}

#endif
