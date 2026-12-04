/* update_trial.h — the on-device update trial's state, as the launcher reads it.
 *
 * Pure: file text in, words and booleans out; no framebuffer.  The writer is
 * device-files/arca-update, which keeps /opt/arca/update-trial/state (one word)
 * and, after a rollback only, revert-notice (one sentence the launcher shows
 * once and deletes).
 */
#ifndef UPDATE_TRIAL_H
#define UPDATE_TRIAL_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    TRIAL_NONE = 0,        /* file missing, empty or an unknown word */
    TRIAL_INSTALLING,
    TRIAL_PENDING,
    TRIAL_PASSED,          /* "trial-passed": waiting for the operator to keep it */
    TRIAL_KEPT,
    TRIAL_REVERTED,
    TRIAL_REVERT_FAILED
} UpdateTrialState;

/* The word, with trailing CR / LF / space / tab ignored. */
UpdateTrialState update_trial_parse(const char *text);

/* First line of `path`, trailing CR/LF/space/tab trimmed, into buf.  Returns
 * the length, or -1 when the file cannot be read (buf is then ""). */
int update_trial_read_line(const char *path, char *buf, size_t n);

/* Test hook: the state directory (default /opt/arca/update-trial).  NULL
 * restores the default.  The string is copied. */
void update_trial_set_dir(const char *dir);

/* The state file's state; TRIAL_NONE when unreadable. */
UpdateTrialState update_trial_read(void);

/* The revert notice into buf; true when the file exists and is non-empty. */
bool update_trial_read_notice(char *buf, size_t n);
/* Delete it; true when it is gone afterwards (an absent file counts). */
bool update_trial_remove_notice(void);

/* Word-wrap in place for ModalDialog's "\n" lines: a space becomes "\n" where
 * the line would pass `cols`.  A word longer than cols stays whole. */
void update_trial_wrap(char *s, int cols);

/* The top-bar banner is wanted, and so is the Keep button: only TRIAL_PASSED. */
bool update_trial_banner_wanted(UpdateTrialState s);
bool update_trial_keep_wanted(UpdateTrialState s);

#endif
