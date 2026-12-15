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

#endif
