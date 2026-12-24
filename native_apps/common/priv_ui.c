/* priv_ui.c - see priv_ui.h. */
#include "priv_ui.h"
#include "priv_client.h"
#include "keyboard.h"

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

PrivState priv_call(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, const char *const argv[],
                    const void *in, size_t in_len, char *out, size_t out_cap) {
    PrivState s = priv_state(priv_run(argv, in, in_len, NULL, out, out_cap), priv_client_last_error());
    if (s != PRIV_AUTH) return s;
    char pw[PRIV_PW_MAX + 1] = "", frame[PRIV_PW_MAX + 4];
    if (keyboard_enter_masked(fb, touch, gm, "ADMIN PASSWORD", pw, PRIV_PW_MAX, KB_LAYOUT_FULL) != KB_RESULT_OK) {
        wipe_buf(pw, sizeof pw);
        return PRIV_CANCEL;
    }
    pw_frame(frame, sizeof frame, pw);
    s = priv_state(priv_run(argv, in, in_len, frame, out, out_cap), priv_client_last_error());
    wipe_buf(pw, sizeof pw); wipe_buf(frame, sizeof frame);
    return s == PRIV_AUTH ? PRIV_BAD_PASSWORD : s;
}

/* One try of priv_call_fds: the helper reads in_fd and writes out_fd from their current offsets. */
PrivState priv_call_fds_pw(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, const char *const argv[],
                           int in_fd, int out_fd, const char *known_pw) {
    PrivState s = priv_state(priv_run_fds(argv, in_fd, out_fd, known_pw && *known_pw ? known_pw : NULL),
                             priv_client_last_error());
    if (s != PRIV_AUTH) return s;
    char pw[PRIV_PW_MAX + 1] = "", frame[PRIV_PW_MAX + 4];
    if (keyboard_enter_masked(fb, touch, gm, "ADMIN PASSWORD", pw, PRIV_PW_MAX, KB_LAYOUT_FULL) != KB_RESULT_OK) {
        wipe_buf(pw, sizeof pw);
        return PRIV_CANCEL;
    }
    /* The refused first try may have read part of in_fd or written to out_fd: start both over. */
    if (in_fd >= 0) (void)lseek(in_fd, 0, SEEK_SET);
    if (out_fd >= 0) { (void)lseek(out_fd, 0, SEEK_SET); if (ftruncate(out_fd, 0)) { /* best effort */ } }
    pw_frame(frame, sizeof frame, pw);
    s = priv_state(priv_run_fds(argv, in_fd, out_fd, frame), priv_client_last_error());
    wipe_buf(pw, sizeof pw); wipe_buf(frame, sizeof frame);
    return s == PRIV_AUTH ? PRIV_BAD_PASSWORD : s;
}

PrivState priv_call_fds(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, const char *const argv[],
                        int in_fd, int out_fd) {
    return priv_call_fds_pw(fb, touch, gm, argv, in_fd, out_fd, NULL);
}
