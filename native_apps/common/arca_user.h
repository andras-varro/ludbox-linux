/* arca_user.h: the one home of the default user's name for C code. Everything else (uid, gid, home)
 * comes from the passwd database, so a second user later needs no edit here. Header-only. */
#ifndef ARCA_USER_H
#define ARCA_USER_H
#include <pwd.h>
#include <stdlib.h>

#define ARCA_DEFAULT_USER "arca"

/* The user that runs the launcher and apps: $ARCA_USER when set, else the default. */
static inline const char *arca_user_name(void)
{
    const char *u = getenv("ARCA_USER");
    return (u && *u) ? u : ARCA_DEFAULT_USER;
}

/* Its passwd entry, or NULL when the account does not exist (an old-model unit). */
static inline struct passwd *arca_user_pw(void) { return getpwnam(arca_user_name()); }
#endif
