/* priv_ui.h - what a page does with the privileged helper's answer: the exit-code to state mapping
 * (pure, host-tested) and priv_call(), which asks for the admin password on the on-screen keyboard
 * when the helper wants one.  One implementation for every page and tool that calls the helper. */
#ifndef ARCA_PRIV_UI_H
#define ARCA_PRIV_UI_H
#include <stdbool.h>
#include <stddef.h>
#include "framebuffer.h"
#include "touch_input.h"
#include "gamepad.h"

typedef enum {
    PRIV_OK = 0,        /* exit 0 */
    PRIV_AUTH,          /* exit 2, no reason given: a password is needed */
    PRIV_BAD_PASSWORD,  /* exit 2, "wrong password" (a guess was made and counted) */
    PRIV_NO_ADMIN,      /* exit 2, "no admin password set" */
    PRIV_LOCKED,        /* exit 2, "locked": too many wrong passwords */
    PRIV_REFUSED,       /* exit 1: the helper refused the verb or its words */
    PRIV_FAILED,        /* exit 3: the action ran and failed */
    PRIV_NO_HELPER,     /* -1: the helper could not be run */
    PRIV_CANCEL         /* the operator cancelled the password prompt */
} PrivState;

/* rc: priv_run()'s return; err: priv_client_last_error() (may be NULL). */
PrivState priv_state(int rc, const char *err);
/* Short failure line for a page's status bar (upper case, no trailing stop); "" for PRIV_OK. */
const char *priv_state_text(PrivState s);
/* true: the typed password was wrong, so the prompt stays open (red WRONG PASSWORD line, empty field).
 * false for every other state: the prompt closes and the page shows priv_state_text() (lockout included). */
bool priv_pw_retry(PrivState s);

/* Runs the verb.  On PRIV_AUTH asks for the password once (masked keyboard, pad and keyboard work; Esc or
 * pad B cancels = PRIV_CANCEL), retries with it and wipes the buffer.  A wrong password keeps the prompt open
 * with a red line and an empty field; a lockout (PRIV_LOCKED) or any other failure closes it and is returned.
 * gm may be NULL (touch only).  Other arguments as priv_run(). */
PrivState priv_call(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, const char *const argv[],
                    const void *in, size_t in_len, char *out, size_t out_cap);

/* Session cache (off by default, so a game or tool asks every time).  With it on, the password the helper last
 * accepted is tried before the prompt, and kept until priv_ui_forget() or the cache is switched off (both wipe
 * it); a stale one falls back to the prompt.  The Control Panel switches it on and forgets on every page change. */
void priv_ui_session_cache(int on);
void priv_ui_forget(void);

/* Makes config_save() of a non-root caller hand each changed system key to `setting-set` through priv_call, so the
 * password is asked for (and cached when the cache is on) instead of the save failing silently.  The writer
 * replaces priv_client_register()'s non-prompting one.  priv_ui_system_last() returns the state of the last such
 * write and clears it, for the page's failure line. */
void priv_ui_register_config(Framebuffer *fb, TouchInput *touch, GamepadManager *gm);
PrivState priv_ui_system_last(void);

/* priv_call() for a verb that streams: the helper reads in_fd (-1: none) and writes out_fd (-1: dropped) as its
 * stdin and stdout.  Same prompt-once flow; before the retry in_fd is rewound and out_fd emptied, so the
 * refused first try leaves nothing behind.  Both must be seekable files when given. */
PrivState priv_call_fds(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, const char *const argv[],
                        int in_fd, int out_fd);

/* priv_call_fds() that first tries known_pw (a password frame, "<pw>\n", already verified by the caller; NULL or
 * "" = none), so a page that proved the password earlier in its visit does not ask again.  If the helper still
 * refuses it, the prompt runs as in priv_call_fds(). */
PrivState priv_call_fds_pw(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, const char *const argv[],
                           int in_fd, int out_fd, const char *known_pw);
#endif
