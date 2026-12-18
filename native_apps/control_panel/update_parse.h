/* update_parse.h — the pure half of the UPDATE page: reading what
 * device-files/arca-update prints.  libc only, no I/O, so a host test drives it
 * (tests/update_parse_test.c).
 *
 * `arca-update status` prints key=value lines:
 *   state=idle|checking|downloading|verifying|backing-up|applying|rebooting|done|failed
 *   message=<one line>   ts=<epoch>   available=<yes|no>   latest=<tag>   (after a check)
 *   got=<bytes> total=<bytes>   (downloading only; total=-1 when the server did not announce a size)
 * `arca-update check` prints a line starting "available=yes|no".
 */
#ifndef UPDATE_PARSE_H
#define UPDATE_PARSE_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    UP_UNKNOWN, UP_IDLE, UP_CHECKING, UP_DOWNLOADING, UP_VERIFYING,
    UP_BACKING_UP, UP_APPLYING, UP_REBOOTING, UP_FAILED, UP_DONE
} UpState;

#define UP_MSG_MAX 120
#define UP_LATEST_MAX 48

typedef struct {
    UpState state;
    char    message[UP_MSG_MAX];
    long    ts;
    int     available;   /* -1 not reported, 0 no, 1 yes */
    char    latest[UP_LATEST_MAX];   /* release tag from latest=, "" when not reported; display only */
    long long got, total;    /* download bytes from got=/total=, -1 each when not reported (total -1: size unannounced) */
} UpStatus;

/* Parses status text.  Unknown keys are ignored, a later line wins, CR is
 * stripped, the message is cut to fit.  Returns false (out cleared, state
 * UP_UNKNOWN) when there is no recognisable state= line. */
bool up_parse_status(const char *text, UpStatus *out);

/* The "available=" answer in a `check` output: 1, 0, or -1 when absent/garbled. */
int up_parse_available(const char *text);

/* True while a run is in progress (checking .. rebooting): the page polls. */
bool up_state_active(UpState s);

/* Upper-case label for the page. */
const char *up_state_label(UpState s);

/* Progress 0..100 by stage (a bar, not a measurement); 0 for idle/failed/unknown. */
int up_state_percent(UpState s);

/* Download progress 0..100 from got/total; -1 when either is unknown or total is not positive. */
int up_download_percent(const UpStatus *st);


/* `arca-update preflight` prints key=value lines (all sizes in MB):
 *   size=real|estimate needed_mb free_mb short_mb (with a rollback copy)
 *   shadow_ok=yes|no (room for the rollback copy) noroll_needed_mb noroll_short_mb kernel=unknown */
typedef struct {
    int  real;                         /* size=real 1, estimate 0 */
    long needed_mb, free_mb, short_mb;
    int  shadow_ok;                    /* -1 not reported, 0 no, 1 yes */
    long noroll_needed_mb, noroll_short_mb;
} UpPreflight;

typedef enum {
    UP_PLAN_PROCEED,     /* go on to the backup question */
    UP_PLAN_ASK_NOROLL,  /* no room for a rollback copy: ask about a final update */
    UP_PLAN_BLOCK        /* not even a final update fits: title says how much to free */
} UpPlan;

/* Parses preflight text; false (out zeroed, shadow_ok -1) when no known key is present. */
bool up_parse_preflight(const char *text, UpPreflight *out);

/* What the page does next.  An unreadable preflight (all zero) proceeds: `start` checks again. */
UpPlan up_plan(const UpPreflight *p);

/* The amount to show: noroll_short_mb for UP_PLAN_BLOCK (the least that lets an update run at all),
 * short_mb otherwise (what keeping a rollback copy needs). */
long up_plan_mb(const UpPreflight *p);

/* "FREE UP <mb> MB STORAGE TO UPDATE" (at most 32 chars for a 5-digit number). */
void up_free_msg(char *buf, size_t len, long mb);



/* The boot-loader word for `update apply`.  capable: the board's updater can write a boot loader at all
 * (the RW20; a Pi never) - without that the question is not asked and the record says "none".  Otherwise
 * answer_yes picks "yes" or "no". */
const char *up_bootloader_word(bool capable, bool answer_yes);

/* The page line for a failed `update apply` from the helper's relayed stderr: the updater's own first line
 * without its "arca-update: " prefix ("Free up 40 MB storage to update"), "ALREADY RUNNING" for its
 * already-running / locked refusals.  false (out untouched) when err holds no updater line, e.g. a refusal by
 * the helper itself or nothing. */
bool up_apply_fail_text(const char *err, char *out, size_t len);

#endif
