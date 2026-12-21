/* profiles_logic.h - the pure decisions of the Profiles page (host-testable): which authorization an edit needs,
 * and which add or delete is refused before any password is asked. */
#ifndef PROFILES_LOGIC_H
#define PROFILES_LOGIC_H
#include <stdbool.h>

typedef enum { PROF_EDIT_NAME, PROF_EDIT_AVATAR, PROF_EDIT_KIND } ProfEdit;
typedef enum { PROF_AUTH_NONE, PROF_AUTH_PARENT, PROF_AUTH_ROOT } ProfAuth;

/* Who must authorize an edit.  A person may change their own name and avatar freely; the kind, and the name or
 * avatar of someone else, need the parent. */
ProfAuth profiles_edit_auth(ProfEdit what, bool target_is_own);

/* Adding and deleting always need the admin (root) password. */
ProfAuth profiles_add_auth(void);
ProfAuth profiles_delete_auth(void);

/* 0 when a delete may go on to the confirmation and the password, else PROFILES_E_ACTIVE (the target is the active
 * profile; active_id may be NULL) or PROFILES_E_LAST (only one profile is left).  The active profile is judged first. */
int profiles_delete_check(int count, const char *target_id, const char *active_id);

/* 0 when an add may go on, else PROFILES_E_FULL (count >= PROFILES_MAX).  An unset root password is the page's own
 * check (the helper cannot authorize without one). */
int profiles_add_check(int count);

/* The root password gate: true when ADD and DELETE are offered, i.e. a root password exists.  Admin mode and the
 * undecided first boot are NOT a bypass. */
bool profiles_admin_ops_enabled(bool root_set);
#endif
