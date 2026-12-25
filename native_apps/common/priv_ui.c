/* priv_ui.c - see priv_ui.h. */
#include "priv_ui.h"
#include "priv_client.h"
#include "keyboard.h"
#include "config.h"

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

/* The session cache: a password the helper accepted, kept only while a caller has switched the cache on, so one
 * visit to a page asks once however many privileged steps it takes. */
static char cache_frame[PRIV_PW_MAX + 4];
static int  cache_on;

void priv_ui_session_cache(int on) {
    cache_on = on;
    if (!on) wipe_buf(cache_frame, sizeof cache_frame);
}

void priv_ui_forget(void) { wipe_buf(cache_frame, sizeof cache_frame); }

/* What the prompt does with the helper's answer to a typed password (pure, host-tested): a wrong password
 * keeps the dialog open (red line, empty field) so the operator can retype; anything else ends it: OK is
 * done, LOCKED and the rest go back to the page, which shows the line at the top. */
bool priv_pw_retry(PrivState s) { return s == PRIV_BAD_PASSWORD; }

/* Asks for the password until the helper takes it, the operator cancels, or the helper stops answering with
 * "wrong password" (locked out, no admin password, ...).  try_pw runs the verb with the frame and returns the
 * state.  A wrong password reopens the keyboard with an empty field and a red WRONG PASSWORD line. */
static PrivState ask_loop(Framebuffer *fb, TouchInput *touch, GamepadManager *gm,
                          PrivState (*try_pw)(void *ctx, const char *frame), void *ctx, int cacheable) {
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
        if (cacheable && cache_on && s != PRIV_AUTH && s != PRIV_BAD_PASSWORD) memcpy(cache_frame, frame, sizeof cache_frame);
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
    if (cache_on && cache_frame[0]) {
        s = priv_state(priv_run(argv, in, in_len, cache_frame, out, out_cap), priv_client_last_error());
        if (s != PRIV_AUTH && s != PRIV_BAD_PASSWORD) return s;
        priv_ui_forget();   /* stale (the password changed): wipe it, then ask with the retry loop */
    }
    return ask_loop(fb, touch, gm, try_call, &k, 1);
}

typedef struct { const char *const *argv; int in_fd, out_fd; } FdCtx;
static PrivState try_fds(void *c, const char *frame) {
    FdCtx *k = c;
    /* The refused earlier try may have read part of in_fd or written to out_fd: start both over. */
    if (k->in_fd >= 0) (void)lseek(k->in_fd, 0, SEEK_SET);
    if (k->out_fd >= 0) { (void)lseek(k->out_fd, 0, SEEK_SET); if (ftruncate(k->out_fd, 0)) { /* best effort */ } }
    return priv_state(priv_run_fds(k->argv, k->in_fd, k->out_fd, frame), priv_client_last_error());
}

/* The system-key writer of a non-root app with a screen: config_save() hands each changed system key here, and it
 * goes through priv_call, so a password is asked for instead of the save failing without a word. */
static Framebuffer *wr_fb;
static TouchInput *wr_touch;
static GamepadManager *wr_gm;
static PrivState wr_last = PRIV_OK;

PrivState priv_ui_system_last(void) { PrivState s = wr_last; wr_last = PRIV_OK; return s; }

static int ui_system_writer(const char *key, const char *value) {
    const char *const av[] = { "setting-set", key, value, NULL };
    char out[256];
    wr_last = priv_call(wr_fb, wr_touch, wr_gm, av, NULL, 0, out, sizeof out);
    return wr_last == PRIV_OK ? 0 : -1;
}

void priv_ui_register_config(Framebuffer *fb, TouchInput *touch, GamepadManager *gm) {
    wr_fb = fb; wr_touch = touch; wr_gm = gm;
    config_set_system_writer(ui_system_writer);
}

/* One try of priv_call_fds: the helper reads in_fd and writes out_fd from their current offsets. */
PrivState priv_call_fds_pw(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, const char *const argv[],
                           int in_fd, int out_fd, const char *known_pw) {
    /* No password from the caller: use the session cache (a password the helper took earlier in this visit), so a
     * system export that runs several helper calls asks once, and the first typed password is cached for the next. */
    if (!(known_pw && *known_pw) && cache_on && cache_frame[0]) known_pw = cache_frame;
    PrivState s = priv_state(priv_run_fds(argv, in_fd, out_fd, known_pw && *known_pw ? known_pw : NULL),
                             priv_client_last_error());
    if (known_pw == cache_frame) {
        if (s != PRIV_AUTH && s != PRIV_BAD_PASSWORD) return s;
        priv_ui_forget();   /* stale: wiped, then ask */
    } else if (s != PRIV_AUTH) return s;
    FdCtx k = { argv, in_fd, out_fd };
    return ask_loop(fb, touch, gm, try_fds, &k, 1);
}

PrivState priv_call_fds(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, const char *const argv[],
                        int in_fd, int out_fd) {
    return priv_call_fds_pw(fb, touch, gm, argv, in_fd, out_fd, NULL);
}
