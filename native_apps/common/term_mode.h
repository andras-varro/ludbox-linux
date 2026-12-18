/*
 * term_mode.h -- the pure decisions behind terminal's two shells, host-tested
 * (tests/term_mode_test.c).
 *
 * The terminal runs as the normal user.  "User shell" starts that user's own shell from the
 * passwd entry; "Root shell" runs the privileged helper's terminal-root verb in the pty, with
 * the admin password on fd 3 unless the unit is in admin mode.  A wrong password makes the
 * helper exit 2, and the terminal asks once more.
 */
#ifndef TERM_MODE_H
#define TERM_MODE_H

#include <stdio.h>
#include <string.h>

#define TERM_CHOICE_USER 0
#define TERM_CHOICE_ROOT 1
#define TERM_CHOICE_N    2

/* The shell to start: the passwd shell when it is an absolute path, else /bin/sh. */
static inline void term_pick_shell(const char *pw_shell, char *out, size_t cap) {
    snprintf(out, cap, "%s", (pw_shell && pw_shell[0] == '/') ? pw_shell : "/bin/sh");
}

/* The home directory: the passwd one, else $HOME, each only when absolute, else "/". */
static inline void term_pick_home(const char *pw_dir, const char *env_home, char *out, size_t cap) {
    const char *h = (pw_dir && pw_dir[0] == '/') ? pw_dir : (env_home && env_home[0] == '/') ? env_home : "/";
    snprintf(out, cap, "%s", h);
}

/* argv[0] that makes a shell a login shell: "-" plus the shell's base name. */
static inline void term_login_argv0(const char *shell, char *out, size_t cap) {
    const char *b = strrchr(shell, '/');
    snprintf(out, cap, "-%s", b ? b + 1 : shell);
}

/* The users-status line (`... admin=on|off ...`): 1 on, 0 off, -1 unknown (then ask for the password:
 * the helper ignores one it does not need). */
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

/* True when the root shell's helper exit status says "wrong password" (exit 2) and no retry was spent. */
static inline int term_root_retry(int exit_code, int attempts) {
    return exit_code == 2 && attempts < 1;
}

/* The start screen's selection after a step of delta (wraps). */
static inline int term_choice_move(int sel, int delta) {
    return ((sel + delta) % TERM_CHOICE_N + TERM_CHOICE_N) % TERM_CHOICE_N;
}

#endif
