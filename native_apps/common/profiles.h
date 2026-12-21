/* profiles.h: the profile registry and its files, as plain file logic (no UI, no hashing).
 *
 * On disk, under <home>/profiles/ (home = arca_home(), or profiles_set_home()):
 *   profiles.conf     the registry.  Line 1 "next_id=N" (the number the next new profile gets; never lowered, so a
 *                     deleted id is never reused); then one line per profile: id TAB name TAB avatar TAB kind,
 *                     kind = normal | restricted, avatar 1..12.  Written by write-temp-and-rename.
 *   parent.pin        the parent PIN string (hashing is the caller's business); absent = none.
 *   .migrating        present while the first add is moving the account's data into p1.
 *   <id>/profile.conf key=value lines: pin=<string or empty>, lock_min=<n>, pin_fails=<n>, pin_locked_until=<s>.
 *   parent.lock       "fails=N" and "locked_until=T" lines: the parent PIN's lockout state; absent = none.
 *   <id>/allowed      the stems a restricted profile may show, one per line.
 *   <id>/<rel>        the profile-owned items of profile_items.h, at the same relative paths as under the home.
 * No profiles.conf means no profiles: every unit today.  The first profiles_add() migrates (see there). */
#ifndef ARCA_PROFILES_H
#define ARCA_PROFILES_H
#include <stddef.h>

#define PROFILES_MAX 12
#define PROFILE_NAME_MAX 24          /* bytes */
#define PROFILE_PIN_MAX 160
#define PROFILE_STEM_MAX 64
#define PROFILE_ALLOWED_MAX 128

typedef enum { PROFILE_NORMAL = 0, PROFILE_RESTRICTED = 1 } ProfileKind;

enum {
    PROFILES_OK = 0,
    PROFILES_E_IO = -1,
    PROFILES_E_BAD_NAME = -2,
    PROFILES_E_BAD_AVATAR = -3,
    PROFILES_E_BAD_ID = -4,
    PROFILES_E_NOT_FOUND = -5,
    PROFILES_E_FULL = -6,            /* PROFILES_MAX reached */
    PROFILES_E_ACTIVE = -7,          /* delete refused: it is the active profile */
    PROFILES_E_LAST = -8,            /* delete refused: it is the last profile */
    PROFILES_E_BAD_PATH = -9,        /* delete refused: the folder does not resolve under profiles/ */
    PROFILES_E_BAD_VALUE = -10
};

typedef struct {
    char id[8];
    char name[PROFILE_NAME_MAX + 1];
    int avatar;
    ProfileKind kind;
} Profile;

typedef struct {
    int next_id;
    int count;
    Profile p[PROFILES_MAX];
} ProfileRegistry;

typedef struct {
    char pin[PROFILE_PIN_MAX];
    int lock_min;                    /* lock delay, lock_decide.h: -1 off, 0 immediately, else minutes; default LOCK_MIN_DEFAULT */
    int pin_fails;                   /* wrong tries so far; with pin_locked_until it is the pair a PinLock (pin_lock.h) loads and saves */
    long pin_locked_until;           /* wall-clock seconds, 0 = not locked */
} ProfileConf;

/* Use `home` instead of arca_home() (the admin CLI's --home; NULL restores the default). */
void profiles_set_home(const char *home);

/* 1..PROFILE_NAME_MAX bytes, printable (no control byte, no tab or newline; bytes >= 0x80 are allowed so UTF-8 names
 * work), and not only blanks. */
int profiles_name_valid(const char *name);

/* 0 loaded, 1 no registry (no profiles), -1 unreadable or malformed. */
int profiles_load(ProfileRegistry *reg);
int profiles_save(const ProfileRegistry *reg);
const Profile *profiles_find(const ProfileRegistry *reg, const char *id);

/* Folder and file paths ("" when they do not fit or the id is invalid).  Static ring buffers. */
const char *profiles_dir_path(void);
const char *profiles_id_path(const char *id, const char *rel);
const char *profiles_parent_pin_path(void);
const char *profiles_parent_lock_path(void);

/* Add a profile; its id goes to out_id (cap >= 8).  The first add, with no registry, is the migration: p1 takes over
 * the account's per-person items (profile_items.h, each moved by rename(), so same filesystem and atomic per item) and
 * is named first_name with avatar 1 and kind normal; the new profile is p2.  An interrupted migration (the
 * .migrating marker, no registry yet) is resumed by calling again.  The registry is written last.  Every profile gets
 * data/retro, data/scummvm-saves and .config/arca/launcher.  first_name is ignored once a registry exists. */
int profiles_add(const char *name, int avatar, ProfileKind kind, const char *first_name, char *out_id, size_t cap);

/* Refuses the active profile (active_id may be NULL), the last profile, a bad id, and a folder that does not resolve
 * under profiles/.  Removes only <home>/profiles/<id>/; shared data is never touched. */
int profiles_delete(const char *id, const char *active_id);

int profiles_set_name(const char *id, const char *name);
int profiles_set_avatar(const char *id, int avatar);
int profiles_set_kind(const char *id, ProfileKind kind);

int profiles_conf_load(const char *id, ProfileConf *c);      /* a missing file gives the defaults (no pin, lock delay 5, 0 fails); a stored lock_min that is not a lock_min_valid() choice gives 5 */
int profiles_conf_save(const char *id, const ProfileConf *c);
int profiles_set_lock(const char *id, int minutes);          /* a lock_min_valid() choice, else PROFILES_E_BAD_VALUE */
/* Sets the stored PIN hash (pin_hash.h form, "" clears) and resets that profile's lockout; lock_min is kept. */
int profiles_set_pin(const char *id, const char *hash);

/* The lowest avatar 1..12 no profile uses; with all twelve taken, 1 + count % 12. */
int profiles_lowest_free_avatar(const ProfileRegistry *reg);

/* The allowed stems of a restricted profile.  load returns the count (>= 0, 0 for a missing file) or a negative error. */
int profiles_allowed_load(const char *id, char out[][PROFILE_STEM_MAX], int max);
int profiles_allowed_save(const char *id, const char stems[][PROFILE_STEM_MAX], int n);
/* Adds (on) or removes (off) one stem and saves; adding a stem already there, or removing one that is not, is a success
 * that writes nothing.  Full list: PROFILES_E_FULL.  0 or a negative error. */
int profiles_allowed_set(const char *id, const char *stem, int on);

/* The parent PIN string: get copies it (0, or 1 when none is set); set with "" removes it. */
int profiles_parent_pin_get(char *out, size_t cap);
/* set with a hash, or with "", also clears the parent lockout (a new PIN starts with fresh tries). */
int profiles_parent_pin_set(const char *pin);
/* The parent PIN lockout (parent.lock): 0 loaded (a missing file gives 0 and 0), else a negative error.  save with
 * fails 0 and locked_until 0 removes the file. */
int profiles_parent_lock_load(int *fails, long *locked_until);
int profiles_parent_lock_save(int fails, long locked_until);
#endif
