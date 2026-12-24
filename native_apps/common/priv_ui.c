/* priv_ui.c - see priv_ui.h. */
#include "priv_ui.h"
#include "priv_client.h"
#include "keyboard.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define PRIV_PW_MAX 64

PrivState priv_state(int rc, const char *err) {
    switch (rc) {
    case 0: return PRIV_OK;
    case 1: return PRIV_REFUSED;
    case 3: return PRIV_FAILED;
    case 2:
        if (err && strstr(err, "no admin password")) return PRIV_NO_ADMIN;
        if (err && strstr(err, "locked")) return PRIV_LOCKED;
        if (err && strstr(err, "wrong password")) return PRIV_BAD_PASSWORD;
        /* "admin password needed" is the probe answer: PRIV_AUTH, so the caller opens its prompt */
        return PRIV_AUTH;
    default: return PRIV_NO_HELPER;
    }
}

const char *priv_state_text(PrivState s) {
    switch (s) {
    case PRIV_OK: return "";
    case PRIV_AUTH: return "ADMIN PASSWORD NEEDED";
    case PRIV_BAD_PASSWORD: return "WRONG PASSWORD";
    case PRIV_NO_ADMIN: return "NO ADMIN PASSWORD SET - SEE USERS PAGE";
    case PRIV_LOCKED: return "TOO MANY TRIES, WAIT A MINUTE";
    case PRIV_REFUSED: return "NOT ALLOWED";
    case PRIV_FAILED: return "FAILED";
    case PRIV_NO_HELPER: return "PRIVILEGE HELPER MISSING";
    case PRIV_CANCEL: return "CANCELLED";
    }
    return "FAILED";
}

/* The helper reads the password as a LINE: it counts newlines to tell a password from none, so a frame
 * without one is read as no password at all (and counts as a wrong try).  Builds "<pw>\n". */
static void pw_frame(char *dst, size_t cap, const char *pw)
{
    snprintf(dst, cap, "%s\n", pw);
}

static void wipe_buf(void *p, size_t n) { volatile char *v = p; for (size_t i = 0; i < n; i++) v[i] = 0; }

/* What the prompt does with the helper's answer to a typed password (pure, host-tested): a wrong password
 * keeps the dialog open (red line, empty field) so the operator can retype; anything else ends it: OK is
 * done, LOCKED and the rest go back to the page, which shows the line at the top. */
bool priv_pw_retry(PrivState s) { return s == PRIV_BAD_PASSWORD; }

/* Asks for the password until the helper takes it, the operator cancels, or the helper stops answering with
 * "wrong password" (locked out, no admin password, ...).  try_pw runs the verb with the frame and returns the
 * state.  A wrong password reopens the keyboard with an empty field and a red WRONG PASSWORD line. */
static PrivState ask_loop(Framebuffer *fb, TouchInput *touch, GamepadManager *gm,
                          PrivState (*try_pw)(void *ctx, const char *frame), void *ctx) {
    char pw[PRIV_PW_MAX + 1] = "", frame[PRIV_PW_MAX + 4];
    const char *msg = NULL;
    for (;;) {
        pw[0] = '\0';
        if (keyboard_enter_masked_msg(fb, touch, gm, "ADMIN PASSWORD", msg, pw, PRIV_PW_MAX, KB_LAYOUT_FULL) != KB_RESULT_OK) {
            wipe_buf(pw, sizeof pw);
            return PRIV_CANCEL;
        }
        pw_frame(frame, sizeof frame, pw);
        PrivState s = try_pw(ctx, frame);
        wipe_buf(pw, sizeof pw); wipe_buf(frame, sizeof frame);
        if (s == PRIV_AUTH) s = PRIV_BAD_PASSWORD;
        if (!priv_pw_retry(s)) return s;
        msg = "WRONG PASSWORD";
    }
}

typedef struct { const char *const *argv; const void *in; size_t in_len; char *out; size_t out_cap; } CallCtx;
static PrivState try_call(void *c, const char *frame) {
    CallCtx *k = c;
    return priv_state(priv_run(k->argv, k->in, k->in_len, frame, k->out, k->out_cap), priv_client_last_error());
}

PrivState priv_call(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, const char *const argv[],
                    const void *in, size_t in_len, char *out, size_t out_cap) {
    CallCtx k = { argv, in, in_len, out, out_cap };
    PrivState s = priv_state(priv_run(argv, in, in_len, NULL, out, out_cap), priv_client_last_error());
    if (s != PRIV_AUTH) return s;
    return ask_loop(fb, touch, gm, try_call, &k);
}

typedef struct { const char *const *argv; int in_fd, out_fd; } FdCtx;
static PrivState try_fds(void *c, const char *frame) {
    FdCtx *k = c;
    /* The refused earlier try may have read part of in_fd or written to out_fd: start both over. */
    if (k->in_fd >= 0) (void)lseek(k->in_fd, 0, SEEK_SET);
    if (k->out_fd >= 0) { (void)lseek(k->out_fd, 0, SEEK_SET); if (ftruncate(k->out_fd, 0)) { /* best effort */ } }
    return priv_state(priv_run_fds(k->argv, k->in_fd, k->out_fd, frame), priv_client_last_error());
}

/* One try of priv_call_fds: the helper reads in_fd and writes out_fd from their current offsets. */
PrivState priv_call_fds_pw(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, const char *const argv[],
                           int in_fd, int out_fd, const char *known_pw) {
    PrivState s = priv_state(priv_run_fds(argv, in_fd, out_fd, known_pw && *known_pw ? known_pw : NULL),
                             priv_client_last_error());
    if (s != PRIV_AUTH) return s;
    FdCtx k = { argv, in_fd, out_fd };
    return ask_loop(fb, touch, gm, try_fds, &k);
}

PrivState priv_call_fds(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, const char *const argv[],
                        int in_fd, int out_fd) {
    return priv_call_fds_pw(fb, touch, gm, argv, in_fd, out_fd, NULL);
}
