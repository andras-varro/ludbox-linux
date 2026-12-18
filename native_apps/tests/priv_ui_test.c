/* Host regression for common/priv_ui.c: the helper's exit code and stderr line become one page state,
 * and priv_call() prompts once, retries with the password, and wipes it.  A fake helper script stands
 * in for /opt/games/arca_priv.
 *
 *   cd native_apps && gcc -Wall -Wextra -I. -Icommon -o build/priv_ui_test tests/priv_ui_test.c \
 *       common/priv_ui.c common/priv_client.c && ./build/priv_ui_test
 *
 * A  priv_state(): every exit code and stderr text maps to its state, and has a failure line;
 * B  priv_run() hands the helper's stderr back (priv_client_last_error);
 * C  priv_call(): an open verb never prompts; an admin verb prompts once and retries with the typed
 *    password; a wrong password is PRIV_BAD_PASSWORD; cancel is PRIV_CANCEL and runs nothing more;
 *    "no admin password set" and a missing helper are reported without a second run. */
#include "priv_ui.h"
#include "priv_client.h"
#include "keyboard.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static int prompts, kb_result = KB_RESULT_OK;
static const char *kb_text = "pw";
int keyboard_enter_masked(Framebuffer *fb, TouchInput *t, GamepadManager *g, const char *title, char *buf,
                          int max_len, KeyboardLayout l) {
    (void)fb; (void)t; (void)g; (void)title; (void)max_len; (void)l;
    prompts++;
    if (kb_result == KB_RESULT_OK) strcpy(buf, kb_text);
    return kb_result;
}
void config_set_system_writer(int (*w)(const char *, const char *)) { (void)w; }

int main(void) {
    char fake[] = "/tmp/priv_ui_fake_XXXXXX";
    int fd = mkstemp(fake);
    const char *script =
        "#!/bin/sh\n"
        "case \"$1\" in\n"
        "open) exit 0;;\n"
        "fdecho) pw=$(cat <&3 2>/dev/null); d=$(cat); echo \"junk-$d\"\n"
        "  if [ \"$pw\" = pw ]; then echo \"ok-$d\"; exit 0; fi\n"
        "  exit 2;;\n"
        "refuse) exit 1;;\n"
        "fail) exit 3;;\n"
        "noadmin) echo 'arca_priv: no admin password set' >&2; exit 2;;\n"
        "admin) pw=$(cat <&3 2>/dev/null)\n"
        "  if [ \"$pw\" = pw ]; then echo done; exit 0; fi\n"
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
    prompts = 0;
    CHECK(priv_call(NULL, NULL, NULL, v_open, NULL, 0, out, sizeof out) == PRIV_OK && prompts == 0);
    CHECK(priv_call(NULL, NULL, NULL, v_refuse, NULL, 0, out, sizeof out) == PRIV_REFUSED && prompts == 0);
    CHECK(priv_call(NULL, NULL, NULL, v_fail, NULL, 0, out, sizeof out) == PRIV_FAILED && prompts == 0);
    CHECK(priv_call(NULL, NULL, NULL, v_noadmin, NULL, 0, out, sizeof out) == PRIV_NO_ADMIN && prompts == 0);
    CHECK(priv_call(NULL, NULL, NULL, v_admin, NULL, 0, out, sizeof out) == PRIV_OK && prompts == 1);
    CHECK(strcmp(out, "done\n") == 0);
    kb_text = "nope"; prompts = 0;
    CHECK(priv_call(NULL, NULL, NULL, v_admin, NULL, 0, out, sizeof out) == PRIV_BAD_PASSWORD && prompts == 1);
    kb_result = KB_RESULT_CANCEL; prompts = 0;
    CHECK(priv_call(NULL, NULL, NULL, v_admin, NULL, 0, out, sizeof out) == PRIV_CANCEL && prompts == 1);

    /* D  priv_call_fds(): the retry after the prompt sees the whole stdin again and an empty stdout. */
    {
        char inp[] = "/tmp/priv_ui_in_XXXXXX", outp[] = "/tmp/priv_ui_out_XXXXXX";
        int in_fd = mkstemp(inp), out_fd = mkstemp(outp);
        CHECK(write(in_fd, "DATA", 4) == 4);
        lseek(in_fd, 0, SEEK_SET);
        const char *const v_fd[] = { "fdecho", NULL };
        kb_result = KB_RESULT_OK; kb_text = "pw"; prompts = 0;
        CHECK(priv_call_fds(NULL, NULL, NULL, v_fd, in_fd, out_fd) == PRIV_OK && prompts == 1);
        char got[64] = "";
        lseek(out_fd, 0, SEEK_SET);
        ssize_t n = read(out_fd, got, sizeof got - 1);
        got[n > 0 ? n : 0] = '\0';
        CHECK(strcmp(got, "junk-DATA\nok-DATA\n") == 0);
        kb_text = "bad"; prompts = 0;
        CHECK(priv_call_fds(NULL, NULL, NULL, v_fd, in_fd, out_fd) == PRIV_BAD_PASSWORD && prompts == 1);
        kb_result = KB_RESULT_CANCEL; prompts = 0;
        CHECK(priv_call_fds(NULL, NULL, NULL, v_fd, in_fd, out_fd) == PRIV_CANCEL && prompts == 1);
        close(in_fd); close(out_fd); unlink(inp); unlink(outp);
    }

    priv_client_set_helper_path("/nonexistent/helper");
    CHECK(priv_call(NULL, NULL, NULL, v_open, NULL, 0, out, sizeof out) == PRIV_NO_HELPER);
    unlink(fake);
    printf("%s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
