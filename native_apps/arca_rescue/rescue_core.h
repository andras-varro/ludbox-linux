/* rescue_core.h - the pure and hook-driven parts of the rescue screen (arca_rescue), kept free of
 * the framebuffer so a host test can drive them.
 *
 * The rescue screen is a fixed root binary the respawn loop starts when the launcher keeps
 * failing.  A game can make it appear, so it must run nothing a user wrote and read nothing a user
 * can write: its only inputs are root-owned files, and the one action on user data (resetting the
 * launcher settings) forks and drops to the user BEFORE the first path is opened.
 *
 * EXIT CODES (the contract with the respawn loop that started it)
 *   0   RESCUE_EXIT_RETRY     clear the failure counter and start the launcher again
 *   1   RESCUE_EXIT_ERROR     the screen itself could not start (no framebuffer ...): the loop counts
 *                             it as a failure and must not spin on it
 *   10  RESCUE_EXIT_REBOOT    a reboot was requested and issued: the loop only waits
 *   11  RESCUE_EXIT_POWEROFF  a power-off was requested and issued: the loop only waits
 *   12  RESCUE_EXIT_ROLLBACK  an update rollback was started (arca-update reboots the unit): the
 *                             loop only waits
 * Any other value (a signal, a crash) is treated by the loop like 1.
 */
#ifndef RESCUE_CORE_H
#define RESCUE_CORE_H

#include <stddef.h>
#include <sys/types.h>
#include <pwd.h>

#define RESCUE_EXIT_RETRY     0
#define RESCUE_EXIT_ERROR     1
#define RESCUE_EXIT_REBOOT    10
#define RESCUE_EXIT_POWEROFF  11
#define RESCUE_EXIT_ROLLBACK  12

typedef enum {
    RESCUE_WHY, RESCUE_RETRY, RESCUE_RESET, RESCUE_ROLLBACK, RESCUE_SSH, RESCUE_REBOOT, RESCUE_POWEROFF,
    RESCUE_ACTION_COUNT
} RescueAction;

/* The process exit code an action ends the screen with, or -1 when the screen stays up (Show why,
 * Reset, Enable SSH, and a Roll back that failed).  `ok` is whether the action succeeded. */
int rescue_exit_for(RescueAction a, int ok);

#define RESCUE_TAIL_LINES 15
#define RESCUE_LINE_MAX   96

/* The last `max_lines` lines of the text in raw[0..n), each as plain printable ASCII: every control
 * character and every byte >= 0x7f is replaced by '?', tabs by a space, and a line is cut at
 * RESCUE_LINE_MAX-1.  Empty lines are skipped.  Returns the number of lines written to out. */
int rescue_tail(const char *raw, size_t n, int max_lines, char out[][RESCUE_LINE_MAX]);

/* root's password field from shadow-file text (malloc-free: copies into field[cap]).  Returns 0 and
 * the field, or -1 when there is no root line. */
int rescue_shadow_field(const char *shadow, const char *user, char *field, size_t cap);

/* A field that no password can match: empty, or starting with '!' or '*'. */
int rescue_field_locked(const char *field);

/* The password check.  `verify` is sha512crypt_verify in production (in-process, rounds= handled), a stub
 * in the test.  Returns 1 on a match, 0 on a wrong password or a locked field. */
int rescue_password_ok(const char *field, const char *password,
                       int (*verify)(const char *pw, const char *field));

/* The wrong-password counter, a root-owned file in /run so a restart of the screen does not reset it.  Same
 * format as the privileged helper's counter ("<count> <CLOCK_BOOTTIME seconds>"): five failures lock for 60 s.
 * rescue_lock_active: 1 while locked; an unreadable file, a stamp in the future or an old stamp is no lock.
 * rescue_lock_fail records one wrong password at `now`; rescue_lock_clear forgets them. */
int rescue_lock_active(const char *path, long now);
void rescue_lock_fail(const char *path, long now);
void rescue_lock_clear(const char *path);

/* One guess under the lock: the counter file is held from the check through the verify to the update, the way the
 * helper holds it, so guesses made at the same moment by this screen and the helper cannot both slip under the
 * limit.  Pass the password after it was typed (the lock is not held while the user types).
 * RESCUE_GUESS_OK (counter cleared), _WRONG (recorded), _LOCKED (verify not called), _NOLOCK (the counter could not
 * be opened or locked: no guess is made). */
enum { RESCUE_GUESS_OK = 1, RESCUE_GUESS_WRONG = 0, RESCUE_GUESS_LOCKED = -1, RESCUE_GUESS_NOLOCK = -2 };
int rescue_lock_guess(const char *path, long now, const char *field, const char *password,
                      int (*verify)(const char *pw, const char *field));

/* Everything the privilege-dropping reset does to the system goes through these hooks, so the test
 * can record the order.  Real implementations are in arca_rescue.c. */
typedef struct {
    struct passwd *(*lookup)(const char *user);          /* getpwnam */
    int (*drop)(const struct passwd *pw);                /* initgroups, setgid, setuid; 0 ok, verifies root cannot be regained */
    int (*exists)(const char *path);                     /* lstat, 1 if there */
    int (*rename_to)(const char *from, const char *to);  /* rename(2) */
    int (*profile_ids)(const char *dir, char ids[][8], int max);  /* the profile folders (pN) directly in dir: count written to ids, 0 for none; a NULL hook means none */
    void *ctx;
} RescueOps;

/* Result of the reset (runs in a forked child). */
#define RESCUE_RESET_OK        0
#define RESCUE_RESET_NO_USER   1
#define RESCUE_RESET_DROP_FAIL 2
#define RESCUE_RESET_NOTHING   3   /* no launcher settings to move aside: not an error */
#define RESCUE_RESET_FAIL      4

/* Look the user up, drop to it, and only then name any path: rename
 * <home>/.config/arca/launcher to launcher.bad-<stamp>.  Nothing is looked at, opened or renamed
 * before drop() has returned 0, and a failed drop ends the reset with no path touched.
 * Launcher settings are per person once profiles exist, so the same rename is done for each
 * <home>/profiles/<id>/.config/arca/launcher.  Nothing else is ever renamed or removed: profiles/
 * (saved games, states, sign-ins, PINs) is user data and the reset only puts launcher folders aside.
 * OK when at least one folder was moved and none failed, NOTHING when there was none, FAIL otherwise. */
int rescue_reset_launcher(const RescueOps *ops, const char *user, const char *stamp);

#endif
