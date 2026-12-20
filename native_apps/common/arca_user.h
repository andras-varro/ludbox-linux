/* arca_user.h: the one home of the default user's name for C code, and of the user's directories.
 * Everything else (uid, gid, home) comes from the passwd database, so a second user later needs no
 * edit here. Header-only.
 *
 * User files live under the account's home: data/ (saves, scores, pictures), .config/arca/ (settings),
 * .config/arca/launcher/ (tile lists, shortcuts), log/ (the app logs).  A root process (an old-model
 * unit, a daemon) resolves to root's home, /home/root, which is where those files always were. */
#ifndef ARCA_USER_H
#define ARCA_USER_H
#include <errno.h>
#include <pwd.h>
#include <stdio.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#define ARCA_DEFAULT_USER "arca"
/* Used only when no passwd entry and no usable $HOME exist. */
#define ARCA_FALLBACK_HOME "/home/root"

/* The user that runs the launcher and apps: $ARCA_USER when set, else the default. */
static inline const char *arca_user_name(void)
{
    const char *u = getenv("ARCA_USER");
    return (u && *u) ? u : ARCA_DEFAULT_USER;
}

/* Its passwd entry, or NULL when the account does not exist (an old-model unit). */
static inline struct passwd *arca_user_pw(void) { return getpwnam(arca_user_name()); }

/* The home rule as a pure function (host-testable): $HOME only for an ordinary user running as itself
 * (root's environment is not trusted), else the passwd directory of the effective user, else $HOME of
 * a non-root process, else the fallback. */
static inline const char *arca_home_pick(uid_t uid, uid_t euid, const char *env_home, const char *pw_dir)
{
    int env_ok = env_home && env_home[0] == '/';
    if (euid != 0 && uid == euid && env_ok) return env_home;
    if (pw_dir && pw_dir[0] == '/') return pw_dir;
    if (env_ok && euid != 0) return env_home;
    return ARCA_FALLBACK_HOME;
}

/* The running user's home directory (static buffer; not thread-safe). */
static inline const char *arca_home(void)
{
    static char buf[256];
#ifdef ARCA_HOME_TEST_OVERRIDE   /* host tests only: a home they can write whatever the account running them */
    if (getenv("ARCA_TEST_HOME")) return getenv("ARCA_TEST_HOME");
#endif
    uid_t eu = geteuid();
    struct passwd *pw = getpwuid(eu);
    const char *h = arca_home_pick(getuid(), eu, getenv("HOME"), pw ? pw->pw_dir : NULL);
    if (snprintf(buf, sizeof buf, "%s", h) >= (int)sizeof buf) snprintf(buf, sizeof buf, "%s", ARCA_FALLBACK_HOME);
    return buf;
}

/* "<home>/<rel>" into out (rel may be ""); 0, or -1 when it does not fit (out then holds the home alone). */
static inline int arca_home_join(char *out, size_t cap, const char *rel)
{
    int n = snprintf(out, cap, "%s%s%s", arca_home(), (rel && *rel) ? "/" : "", rel ? rel : "");
    if (n < 0 || (size_t)n >= cap) { if (cap) snprintf(out, cap, "%s", arca_home()); return -1; }
    return 0;
}

/* A path inside one of the user's directories, in one of four rotating static buffers (so several
 * may be live in one expression).  dir is "data", "log", ".config/arca" or ".config/arca/launcher"
 * (see the helpers below); name may be "". */
static inline const char *arca_user_path(const char *dir, const char *name)
{
    static char ring[4][512];
    static unsigned idx;
    char *b = ring[idx++ & 3u];
    int n = snprintf(b, sizeof ring[0], "%s/%s%s%s", arca_home(), dir, (name && *name) ? "/" : "", name ? name : "");
    if (n < 0 || (size_t)n >= sizeof ring[0]) b[0] = '\0';
    return b;
}
static inline const char *arca_data_path(const char *name)     { return arca_user_path("data", name); }
static inline const char *arca_log_path(const char *name)      { return arca_user_path("log", name); }
static inline const char *arca_config_path(const char *name)   { return arca_user_path(".config/arca", name); }
static inline const char *arca_launcher_path(const char *name) { return arca_user_path(".config/arca/launcher", name); }

/* Create `path` and any missing parent, as mkdir -p (existing directories are fine). 0, or -1 on the first failure. */
static inline int arca_mkdirs(const char *path)
{
    char buf[512];
    if (!path || !*path || snprintf(buf, sizeof buf, "%s", path) >= (int)sizeof buf) return -1;
    for (char *p = buf + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(buf, 0755) != 0 && errno != EEXIST) return -1;
        *p = '/';
    }
    if (mkdir(buf, 0755) != 0 && errno != EEXIST) return -1;
    return 0;
}

/* Copy new_path into out, or old_path when new_path is not readable and old_path is (a unit that signed in before
 * the user model keeps its file there until the next save).  Both paths are read before the copy. */
static inline void arca_pick_readable(char *out, size_t cap, const char *new_path, const char *old_path)
{
    const char *p = (access(new_path, R_OK) != 0 && access(old_path, R_OK) == 0) ? old_path : new_path;
    snprintf(out, cap, "%s", p);
}
#endif
