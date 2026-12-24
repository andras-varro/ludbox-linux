/* profiles_logic.h - the pure decisions of the Profiles page (host-testable): which authorization an edit needs,
 * and which add or delete is refused before any password is asked. */
#ifndef PROFILES_LOGIC_H
#define PROFILES_LOGIC_H
#include <stdbool.h>
#include <stddef.h>
#include "../common/profiles.h"

typedef enum { PROF_EDIT_NAME, PROF_EDIT_AVATAR, PROF_EDIT_KIND, PROF_EDIT_LOCK } ProfEdit;
/* PROF_AUTH_PARENT is the unresolved "the parent must agree" (profiles_edit_auth); profiles_resolve_auth turns it into
 * what is actually asked.  PROF_AUTH_PARENT_PIN: the parent PIN prompt (the admin password is accepted too, as the
 * way back when the PIN is forgotten).  PROF_AUTH_PROFILE_PIN: the acting profile's own PIN prompt (admin password
 * also accepted).  PROF_AUTH_ROOT: the admin password only. */
typedef enum { PROF_AUTH_NONE, PROF_AUTH_PARENT, PROF_AUTH_ROOT, PROF_AUTH_PARENT_PIN, PROF_AUTH_PROFILE_PIN } ProfAuth;

/* Who must authorize an edit.  A person may change their own name and avatar freely; the kind, and the name or
 * avatar of someone else, need the parent.  The lock delay follows name and avatar: one's own is free, another's needs the parent. */
ProfAuth profiles_edit_auth(ProfEdit what, bool target_is_own);

/* Resolves PROF_AUTH_PARENT: PROF_AUTH_PARENT_PIN when a parent PIN is set, else PROF_AUTH_ROOT when a restricted
 * profile exists (someone needs protecting from), else PROF_AUTH_NONE.  Every other value passes through. */
ProfAuth profiles_resolve_auth(ProfAuth need, bool parent_pin_set, bool restricted_exists);
/* The same decision for "the parent agrees", spelled out.  root_set does not change it: with no admin password a
 * root prompt cannot succeed and the page says so, which keeps the gate closed rather than open. */
ProfAuth profiles_parent_auth(bool parent_pin_set, bool root_set, bool restricted_exists);

/* Setting the parent PIN the first time needs the admin password; changing an existing one the old PIN (or admin);
 * removing it, or resetting a forgotten one, the admin password. */
ProfAuth profiles_parent_pin_change_auth(bool parent_pin_set);
ProfAuth profiles_parent_pin_reset_auth(void);
/* A profile's own PIN: the first one is free to set, changing or clearing an existing one asks the current PIN. */
ProfAuth profiles_own_pin_auth(bool own_pin_set);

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


/* Who must authorize setting, changing or clearing a profile's PIN.  One's own: free while none is set, else the
 * current PIN.  Another person's (a reset by the parent): the parent. */
ProfAuth profiles_pin_edit_auth(bool target_is_own, bool target_pin_set);

/* The picker lets anyone choose any profile that has no PIN, so once a restricted profile exists every NORMAL
 * profile without a PIN is a way round the restriction.  Fills idx[] (at most max) with the registry indices of
 * those profiles and returns how many; 0 when no profile is restricted or every normal one has a PIN.
 * has_pin[i] says whether reg->p[i] has a PIN. */
int profiles_unprotected(const ProfileRegistry *reg, const bool *has_pin, int *idx, int max);

/* The warning line for those profiles: "NO PIN: ANNA, BEN" and, when it does not
 * fit max_chars, as many names as fit then " +N MORE" (the first name is cut if even it does not fit).  An empty string when n is 0. */
void profiles_unprotected_text(const ProfileRegistry *reg, const int *idx, int n, int max_chars, char *out, size_t cap);
/* True when ADD PROFILE should explain itself first: no profile exists yet, so this add migrates the unit's shared
 * games, saves and settings into profile 1 and the unit can never go back to having none. */
bool profiles_add_note_needed(int count);

/* Which lines the page shows under its title.  Several can hold at once: admin mode lets any normal profile change
 * system settings (the Control Panel is closed to restricted ones, so they are not affected), and that matters
 * whether or not an admin password exists. */
typedef struct { bool helper_missing, no_root, add_delete, admin_warn; } ProfilesHints;
ProfilesHints profiles_hints(bool helper_ok, bool root_set, bool admin_mode);
/* The colour key the Profiles editor passes when it blits an avatar.  ppm_load returns every pixel as 0xFF000000 | rgb,
 * so pure white is 0xFFFFFFFF: using that as the key (as the code once did) cut holes where the artwork is white,
 * while the launcher picker draws the same files opaque.  Zero has a zero alpha byte, which no loaded pixel has: nothing is keyed out. */
#define PROFILES_AVATAR_COLOR_KEY 0x00000000u
#endif
