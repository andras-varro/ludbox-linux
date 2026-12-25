/* Host regression for common/priv_ui.c: the helper's exit code and stderr line become one page state,
 * and priv_call() prompts once, retries with the password, and wipes it.  A fake helper script stands
 * in for /opt/games/arca_priv.
 *
 *   cd native_apps && gcc -Wall -Wextra -I. -Icommon -o build/priv_ui_test tests/priv_ui_test.c \
 *       common/priv_ui.c common/priv_client.c && ./build/priv_ui_test
 *
 * A  priv_state(): every exit code and stderr text maps to its state, and has a failure line;
 * B  priv_run() hands the helper's stderr back (priv_client_last_error);
 * C  priv_call(): an open verb never prompts; an admin verb prompts and retries with the typed
 *    password; a wrong password reopens the prompt (red line, empty field) and a lockout closes it;
 *    cancel is PRIV_CANCEL and runs nothing more;
 *    "no admin password set" and a missing helper are reported without a second run;
 * G  the Control Panel system-key writer prompts instead of failing, and the session cache asks once per visit. */
#include "priv_ui.h"
#include "priv_client.h"
#include "keyboard.h"
#include "config.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

static volatile int sigpipes;
static void on_sigpipe(int s) { (void)s; sigpipes++; }
static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* Scripted keyboard: kb_script[] is what the operator types, one entry per prompt; when it runs out the
 * operator cancels.  kb_msgs records the red line each prompt opened with, kb_filled whether the field
 * was non-empty on entry.  keyboard_enter_masked (no line) must no longer be what priv_ui.c calls. */
static int prompts, old_api_calls, kb_filled;
static const char *kb_script[8];
static int kb_nscript;
static const char *kb_msgs[8];
static void kb_reset(const char *a, const char *b, const char *c) {
    kb_nscript = 0; prompts = 0; old_api_calls = 0; kb_filled = 0;
    memset(kb_msgs, 0, sizeof kb_msgs);
    if (a) kb_script[kb_nscript++] = a;
    if (b) kb_script[kb_nscript++] = b;
    if (c) kb_script[kb_nscript++] = c;
}
int keyboard_enter_masked_msg(Framebuffer *fb, TouchInput *t, GamepadManager *g, const char *title, const char *msg,
                              char *buf, int max_len, KeyboardLayout l) {
    (void)fb; (void)t; (void)g; (void)title; (void)max_len; (void)l;
    if (prompts < 8) kb_msgs[prompts] = msg;
    if (buf[0]) kb_filled = 1;
    if (prompts >= kb_nscript) { prompts++; return KB_RESULT_CANCEL; }
    strcpy(buf, kb_script[prompts++]);
    return KB_RESULT_OK;
}
int keyboard_enter_masked(Framebuffer *fb, TouchInput *t, GamepadManager *g, const char *title, char *buf,
                          int max_len, KeyboardLayout l) {
    (void)fb; (void)t; (void)g; (void)title; (void)buf; (void)max_len; (void)l;
    old_api_calls++;
    return KB_RESULT_CANCEL;
}
static int (*captured_writer)(const char *, const char *);
void config_set_system_writer(int (*w)(const char *, const char *)) { captured_writer = w; }

int main(void) {
    char fake[] = "/tmp/priv_ui_fake_XXXXXX";
    int fd = mkstemp(fake);
    const char *script =
        "#!/bin/sh\n"
        "case \"$1\" in\n"
        "open) exit 0;;\n"
        "fdecho) IFS= read -r pw <&3 2>/dev/null || pw=; d=$(cat); echo \"junk-$d\"\n"
        "  if [ \"$pw\" = pw ]; then echo \"ok-$d\"; exit 0; fi\n"
        "  exit 2;;\n"
        "closein) exec <&-; sleep 1; exit 0;;\n"
        "refuse) exit 1;;\n"
        "fail) exit 3;;\n"
        "lock) IFS= read -r pw <&3 2>/dev/null || pw=\n"
        "  if [ -n \"$pw\" ]; then echo 'arca_priv: locked, try later' >&2; fi\n"
        "  exit 2;;\n"
        "noadmin) echo 'arca_priv: no admin password set' >&2; exit 2;;\n"
        "setting-set) IFS= read -r pw <&3 2>/dev/null || pw=\n"
        "  if [ \"$pw\" = pw ]; then exit 0; fi\n"
        "  if [ -n \"$pw\" ]; then echo 'arca_priv: wrong password' >&2; fi\n"
        "  exit 2;;\n"
        "admin) IFS= read -r pw <&3 2>/dev/null || pw=\n"
        "  if [ \"$pw\" = pw ]; then echo done; exit 0; fi\n"
        "  if [ -n \"$pw\" ]; then echo 'arca_priv: wrong password' >&2; fi\n"
        "  exit 2;;\n"
        "admin2) IFS= read -r pw <&3 2>/dev/null || pw=\n"
        "  if [ \"$pw\" = pw2 ]; then echo done2; exit 0; fi\n"
        "  if [ -n \"$pw\" ]; then echo 'arca_priv: wrong password' >&2; fi\n"
        "  exit 2;;\n"
        "esac\nexit 1\n";
    CHECK(write(fd, script, strlen(script)) == (ssize_t)strlen(script));
    close(fd);
    chmod(fake, 0700);
    priv_client_set_helper_path(fake);

    CHECK(priv_state(0, "") == PRIV_OK);
    CHECK(priv_state(1, "") == PRIV_REFUSED);
    CHECK(priv_state(3, "") == PRIV_FAILED);
    CHECK(priv_state(-1, "") == PRIV_NO_HELPER);
    CHECK(priv_state(2, "") == PRIV_AUTH);
    CHECK(priv_state(2, "arca_priv: wrong password\n") == PRIV_BAD_PASSWORD);
    CHECK(priv_state(2, "arca_priv: no admin password set\n") == PRIV_NO_ADMIN);
    CHECK(priv_state(2, "arca_priv: locked, try later\n") == PRIV_LOCKED);
    CHECK(priv_state(2, "arca_priv: admin password needed\n") == PRIV_AUTH);
    for (int s = PRIV_AUTH; s <= PRIV_CANCEL; s++) CHECK(priv_state_text((PrivState)s)[0] != '\0');
    CHECK(priv_state_text(PRIV_OK)[0] == '\0');

    char out[64];
    const char *const v_noadmin[] = { "noadmin", NULL };
    CHECK(priv_run(v_noadmin, NULL, 0, NULL, out, sizeof out) == 2);
    CHECK(strstr(priv_client_last_error(), "no admin password") != NULL);
    const char *const v_open[] = { "open", NULL };
    CHECK(priv_run(v_open, NULL, 0, NULL, out, sizeof out) == 0);
    CHECK(priv_client_last_error()[0] == '\0');

    const char *const v_admin[] = { "admin", NULL };
    const char *const v_refuse[] = { "refuse", NULL };
    const char *const v_fail[] = { "fail", NULL };
    kb_reset("pw", NULL, NULL);
    CHECK(priv_call(NULL, NULL, NULL, v_open, NULL, 0, out, sizeof out) == PRIV_OK && prompts == 0);
    CHECK(priv_call(NULL, NULL, NULL, v_refuse, NULL, 0, out, sizeof out) == PRIV_REFUSED && prompts == 0);
    CHECK(priv_call(NULL, NULL, NULL, v_fail, NULL, 0, out, sizeof out) == PRIV_FAILED && prompts == 0);
    CHECK(priv_call(NULL, NULL, NULL, v_noadmin, NULL, 0, out, sizeof out) == PRIV_NO_ADMIN && prompts == 0);
    CHECK(priv_call(NULL, NULL, NULL, v_admin, NULL, 0, out, sizeof out) == PRIV_OK && prompts == 1);
    CHECK(strcmp(out, "done\n") == 0);
    /* C2 a wrong password keeps the prompt open: red line, empty field, second try; locked out closes it. */
    kb_reset("nope", "pw", NULL);
    CHECK(priv_call(NULL, NULL, NULL, v_admin, NULL, 0, out, sizeof out) == PRIV_OK && prompts == 2);
    CHECK(kb_msgs[0] == NULL && kb_msgs[1] && strstr(kb_msgs[1], "WRONG PASSWORD") != NULL && !kb_filled);
    kb_reset("nope", "nope2", "pw");
    CHECK(priv_call(NULL, NULL, NULL, v_admin, NULL, 0, out, sizeof out) == PRIV_OK && prompts == 3);
    CHECK(kb_msgs[2] && strstr(kb_msgs[2], "WRONG PASSWORD") != NULL);
    kb_reset("nope", "nope2", NULL);   /* wrong twice, then the operator cancels the reopened prompt */
    CHECK(priv_call(NULL, NULL, NULL, v_admin, NULL, 0, out, sizeof out) == PRIV_CANCEL && prompts == 3);
    const char *const v_lock[] = { "lock", NULL };
    kb_reset("nope", "pw", NULL);      /* the helper answers locked: no second prompt, the page gets PRIV_LOCKED */
    CHECK(priv_call(NULL, NULL, NULL, v_lock, NULL, 0, out, sizeof out) == PRIV_LOCKED && prompts == 1);
    CHECK(!priv_pw_retry(PRIV_LOCKED) && !priv_pw_retry(PRIV_OK) && !priv_pw_retry(PRIV_NO_ADMIN) && priv_pw_retry(PRIV_BAD_PASSWORD));
    CHECK(old_api_calls == 0);

    /* G  the Control Panel's system-key writer (config_save of a non-root caller): with an admin password set the
     *    helper answers `auth`, and the writer must prompt and retry rather than fail silently; a cancelled or
     *    wrong password is a failed write whose state the page can show; the session cache asks once per visit. */
    {
        kb_reset("pw", NULL, NULL);
#ifdef PRE_FIX
        priv_client_register();
#else
        priv_ui_register_config(NULL, NULL, NULL);
#endif
        CHECK(captured_writer != NULL);
        CHECK(captured_writer && captured_writer("screen_mirror", "on") == 0);
        CHECK(prompts == 1);
        kb_reset("nope", NULL, NULL);   /* wrong, then the operator cancels the reopened prompt */
        CHECK(captured_writer && captured_writer("screen_mirror", "on") != 0);
        CHECK(prompts == 2 && kb_msgs[1] && strstr(kb_msgs[1], "WRONG PASSWORD") != NULL);
        kb_reset("nope", "pw", NULL);   /* the writer shares the retry loop: a wrong one then the right one saves */
        CHECK(captured_writer && captured_writer("screen_mirror", "on") == 0);
        CHECK(prompts == 2);
        kb_reset(NULL, NULL, NULL);     /* cancelled */
        CHECK(captured_writer && captured_writer("wifi", "on") != 0);
        CHECK(prompts == 1);
#ifndef PRE_FIX
        CHECK(priv_ui_system_last() == PRIV_CANCEL);
        CHECK(priv_ui_system_last() == PRIV_OK);   /* read once, cleared */

        kb_reset("pw", NULL, NULL);
        priv_ui_session_cache(1);
        CHECK(priv_call(NULL, NULL, NULL, v_admin, NULL, 0, out, sizeof out) == PRIV_OK && prompts == 1);
        CHECK(priv_call(NULL, NULL, NULL, v_admin, NULL, 0, out, sizeof out) == PRIV_OK && prompts == 1);
        CHECK(captured_writer("screen_mirror", "off") == 0 && prompts == 1);
        kb_reset("pw", "pw", NULL);
        priv_ui_forget();                          /* a new page visit asks again */
        CHECK(priv_call(NULL, NULL, NULL, v_admin, NULL, 0, out, sizeof out) == PRIV_OK && prompts == 1);
        /* a cached password that comes back wrong: wiped, then asked through the retry loop */
        const char *const v_admin2[] = { "admin2", NULL };
        kb_reset("nope", "pw2", NULL);
        CHECK(priv_call(NULL, NULL, NULL, v_admin2, NULL, 0, out, sizeof out) == PRIV_OK && prompts == 2);
        CHECK(strcmp(out, "done2\n") == 0);
        CHECK(kb_msgs[0] == NULL && kb_msgs[1] && strstr(kb_msgs[1], "WRONG PASSWORD") != NULL);
        kb_reset(NULL, NULL, NULL);                /* the new password is cached now */
        CHECK(priv_call(NULL, NULL, NULL, v_admin2, NULL, 0, out, sizeof out) == PRIV_OK && prompts == 0);
        kb_reset(NULL, NULL, NULL);                /* stale again (admin takes pw), operator cancels: cache gone */
        CHECK(priv_call(NULL, NULL, NULL, v_admin, NULL, 0, out, sizeof out) == PRIV_CANCEL && prompts == 1);
        kb_reset("pw", NULL, NULL);
        CHECK(priv_call(NULL, NULL, NULL, v_admin, NULL, 0, out, sizeof out) == PRIV_OK && prompts == 1);
        priv_ui_session_cache(0);                  /* off: wiped, and every call asks */
        kb_reset("pw", "pw", NULL);
        CHECK(priv_call(NULL, NULL, NULL, v_admin, NULL, 0, out, sizeof out) == PRIV_OK && prompts == 1);
        CHECK(priv_call(NULL, NULL, NULL, v_admin, NULL, 0, out, sizeof out) == PRIV_OK && prompts == 2);
#endif
        kb_reset("pw", NULL, NULL);
    }

    /* D  priv_call_fds(): the retry after the prompt sees the whole stdin again and an empty stdout. */
    {
        char inp[] = "/tmp/priv_ui_in_XXXXXX", outp[] = "/tmp/priv_ui_out_XXXXXX";
        int in_fd = mkstemp(inp), out_fd = mkstemp(outp);
        CHECK(write(in_fd, "DATA", 4) == 4);
        lseek(in_fd, 0, SEEK_SET);
        const char *const v_fd[] = { "fdecho", NULL };
        kb_reset("pw", NULL, NULL);
        CHECK(priv_call_fds(NULL, NULL, NULL, v_fd, in_fd, out_fd) == PRIV_OK && prompts == 1);
        char got[64] = "";
        lseek(out_fd, 0, SEEK_SET);
        ssize_t n = read(out_fd, got, sizeof got - 1);
        got[n > 0 ? n : 0] = '\0';
        CHECK(strcmp(got, "junk-DATA\nok-DATA\n") == 0);
        kb_reset("bad", "pw", NULL);   /* a wrong one reopens the prompt, and the retry sees the whole stdin again */
        CHECK(priv_call_fds(NULL, NULL, NULL, v_fd, in_fd, out_fd) == PRIV_OK && prompts == 2 && kb_msgs[1] != NULL);
        kb_reset("bad", NULL, NULL);
        CHECK(priv_call_fds(NULL, NULL, NULL, v_fd, in_fd, out_fd) == PRIV_CANCEL && prompts == 2);
        const char *const v_lockfd[] = { "lock", NULL };   /* streaming verb: its stderr line is read too, so a lockout closes the prompt */
        kb_reset("bad", "pw", NULL);
        CHECK(priv_call_fds(NULL, NULL, NULL, v_lockfd, in_fd, out_fd) == PRIV_LOCKED && prompts == 1);
        close(in_fd); close(out_fd); unlink(inp); unlink(outp);
    }

    /* D  a write to a helper that closed stdin must not leave a SIGPIPE to be delivered when the mask is restored; */
    {
        struct sigaction sa = { 0 };
        sa.sa_handler = on_sigpipe;
        sigaction(SIGPIPE, &sa, NULL);
        static char big[1 << 17];
        const char *const v_closein[] = { "closein", NULL };
        CHECK(priv_run(v_closein, big, sizeof big, NULL, out, sizeof out) == 0);
        CHECK(sigpipes == 0);
        signal(SIGPIPE, SIG_DFL);

    /* E2 a password the page already proved (known_pw) is tried first: no prompt; a stale one falls back to one prompt. */
    {
        char inp[] = "/tmp/priv_ui_in2_XXXXXX", outp[] = "/tmp/priv_ui_out2_XXXXXX";
        int in_fd = mkstemp(inp), out_fd = mkstemp(outp);
        CHECK(write(in_fd, "DATA", 4) == 4);
        lseek(in_fd, 0, SEEK_SET);
        const char *const v_fd[] = { "fdecho", NULL };
        kb_reset("pw", NULL, NULL);
        CHECK(priv_call_fds_pw(NULL, NULL, NULL, v_fd, in_fd, out_fd, "pw\n") == PRIV_OK && prompts == 0);
        kb_reset("pw", NULL, NULL);
        CHECK(priv_call_fds_pw(NULL, NULL, NULL, v_fd, in_fd, out_fd, "old\n") == PRIV_OK && prompts == 1);
        kb_reset("pw", NULL, NULL);
        CHECK(priv_call_fds_pw(NULL, NULL, NULL, v_fd, in_fd, out_fd, "") == PRIV_OK && prompts == 1);
        close(in_fd); close(out_fd); unlink(inp); unlink(outp);
    }
    }
    /* H  with the session cache on, priv_call_fds_pw() with no known password asks once for two calls in a row (a
     * system export fetches the archive part and the files part as two helper calls). */
    {
        char inp[] = "/tmp/priv_ui_in3_XXXXXX", outp[] = "/tmp/priv_ui_out3_XXXXXX";
        int in_fd = mkstemp(inp), out_fd = mkstemp(outp);
        CHECK(write(in_fd, "DATA", 4) == 4);
        lseek(in_fd, 0, SEEK_SET);
        const char *const v_fd[] = { "fdecho", NULL };
        priv_ui_session_cache(0);
        priv_ui_session_cache(1);
        kb_reset("pw", "pw", NULL);
        CHECK(priv_call_fds_pw(NULL, NULL, NULL, v_fd, in_fd, out_fd, "") == PRIV_OK && prompts == 1);
        CHECK(priv_call_fds_pw(NULL, NULL, NULL, v_fd, in_fd, out_fd, "") == PRIV_OK && prompts == 1);
        priv_ui_session_cache(0);
        kb_reset("pw", "pw", NULL);
        CHECK(priv_call_fds_pw(NULL, NULL, NULL, v_fd, in_fd, out_fd, "") == PRIV_OK && prompts == 1);
        CHECK(priv_call_fds_pw(NULL, NULL, NULL, v_fd, in_fd, out_fd, "") == PRIV_OK && prompts == 2);
        close(in_fd); close(out_fd); unlink(inp); unlink(outp);
    }
    /* E  more argv words than the helper line holds is refused, not cut; */
    {
        const char *const many[] = { "open", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", NULL };
        CHECK(priv_run(many, NULL, 0, NULL, out, sizeof out) == -1);
        const char *const fits[] = { "open", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", NULL };
        CHECK(priv_run(fits, NULL, 0, NULL, out, sizeof out) == 0);
    }
    /* F  a process started with fd 0 closed still runs the helper (its pipe may land on fd 0). */
    {
        close(0);
        CHECK(priv_run(v_open, NULL, 0, NULL, out, sizeof out) == 0);
        const char *const v_ad[] = { "admin", NULL };
        CHECK(priv_run(v_ad, NULL, 0, "pw\n", out, sizeof out) == 0 && strstr(out, "done"));
        int z = open("/dev/null", O_RDONLY); (void)z;
    }

    priv_client_set_helper_path("/nonexistent/helper");
    CHECK(priv_call(NULL, NULL, NULL, v_open, NULL, 0, out, sizeof out) == PRIV_NO_HELPER);
    unlink(fake);
    printf("%s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
