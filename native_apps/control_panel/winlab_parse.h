/* winlab_parse.h — the pure half of the WINE CELLAR page: reading what
 * `arca-update component status winlab` prints.  libc only, no I/O, so a host
 * test drives it (tests/winlab_parse_test.c).
 *
 * key=value lines, any order, unknown keys ignored, a missing key is empty:
 *   installed=yes|no   id=<installed id>   latest=<id>   update=yes|no
 *   board=supported|untested|unsupported
 *   state=idle|downloading|verifying|installing|removing|resetting|done|failed
 *   message=<one line>   percent=<0-100 or empty>
 *   got=<bytes> total=<bytes>   (downloading only; total=-1 when the server did not announce a size)
 * An updater that predates the `component` verb prints no installed= line (or
 * exits non-zero); that is "not available", not "not installed".
 */
#ifndef WINLAB_PARSE_H
#define WINLAB_PARSE_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    WL_UNKNOWN, WL_IDLE, WL_DOWNLOADING, WL_VERIFYING, WL_INSTALLING,
    WL_REMOVING, WL_RESETTING, WL_DONE, WL_FAILED
} WlState;

typedef enum { WL_BOARD_UNKNOWN, WL_BOARD_SUPPORTED, WL_BOARD_UNTESTED, WL_BOARD_UNSUPPORTED } WlBoard;

#define WL_MSG_MAX 120
#define WL_ID_MAX  72

typedef struct {
    bool    installed;
    char    id[WL_ID_MAX];       /* "" when not reported */
    char    latest[WL_ID_MAX];
    bool    update;              /* update=yes */
    WlBoard board;               /* WL_BOARD_UNKNOWN when absent or unrecognised */
    WlState state;               /* WL_UNKNOWN when absent or unrecognised */
    char    message[WL_MSG_MAX];
    int     percent;             /* 0..100, -1 when empty or not a number */
    long long got, total;        /* download bytes from got=/total=, -1 each when not reported (total -1: size unannounced) */
} WlStatus;

/* Parses status text into *out (always cleared first).  Returns true only when
 * an installed=yes|no line is present: that line is what tells a component-aware
 * updater from an old one.  CR is stripped, a later line wins. */
bool wl_parse_status(const char *text, WlStatus *out);

/* True while a run is in progress (downloading .. resetting): the page polls. */
bool wl_state_active(WlState s);

/* Download progress 0..100 from got/total; -1 when either is unknown or total is not positive. */
int wl_download_percent(const WlStatus *st);

/* Which modal a component run shows: the cancellable download (or CANCELLING once
 * CANCEL was taken), the buttonless "do not switch off" for every later state, or
 * none.  The page is locked exactly while this is not WL_DLG_NONE. */
typedef enum { WL_DLG_NONE, WL_DLG_DOWNLOAD, WL_DLG_CANCELLING, WL_DLG_INSTALL } WlDialog;
WlDialog wl_dialog_for(WlState s, bool cancelling);

/* Upper-case label for the page; "" for idle, done and unknown. */
const char *wl_state_label(WlState s);

/* The first 8 characters of an id, for display. */
void wl_short_id(const char *id, char *out, size_t n);

/* ---- bottles: what `arca-winlab bottle list` prints, and the name rules ----
 * One line per bottle: `bottle=<name> active=yes|no kb=<n>`; a name may hold
 * spaces, so it is the text between "bottle=" and " active=".  Lines without
 * " active=" (the `bottle=<name>` of `status`, Wine's own output) are skipped. */
#define WL_NAME_MAX    32
#define WL_BOTTLES_MAX 32

typedef struct {
    char name[WL_NAME_MAX + 1];
    bool active;
    long kb;                     /* 0 when missing or not a number */
} WlBottle;

/* Fills out (at most max), returns the count.  A name that breaks wl_name_valid()
 * is skipped (the CLI would refuse it). */
int wl_parse_bottles(const char *text, WlBottle *out, int max);

/* The CLI's name rule: 1..32 of [A-Za-z0-9 _-], no leading '.', '-' or space,
 * no trailing space. */
bool wl_name_valid(const char *name);

/* Typed or folder text made into a valid name where possible: drops disallowed
 * characters, strips leading '.', '-', ' ' and trailing ' ', cuts to 32.  out is
 * "" when nothing is left. */
void wl_name_clean(const char *in, char *out, size_t n);

/* A file name that is the Wine Cellar asset on a stick: "<stem>-winlab-rpi4.tar.gz"
 * with a non-empty stem (its .sig and .sig2 are checked by the caller). */
bool wl_is_stick_asset(const char *name);

/* A bottle folder offered by IMPORT: where it is and what to call it. */
typedef struct {
    char path[200];
    char label[WL_NAME_MAX + 1];
} WlImport;

/* Appends to out[*n] (at most max) every bottle (a folder holding prefix/drive_c) found on one stick: the
 * stick root itself (labelled stick), each folder directly in it, and the backup export layout
 * [<folder>/]ludbox-files-<host>/home/<account>/bottles/<name>.  Bounded: fixed depth,
 * no recursion.  Never writes. */
void wl_scan_imports(const char *root, const char *stick, WlImport *out, int *n, int max);

/* Text after "arca-winlab: " on the LAST such line (CR/newline cut); false
 * and "" when none.  Wine's own output around it is ignored. */
bool wl_last_message(const char *text, char *out, size_t n);

/* "<ceil(kb/1024)> MB" ("0 MB" for 0). */
void wl_format_mb(long kb, char *out, size_t n);

#endif
