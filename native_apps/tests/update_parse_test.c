/* Host test for control_panel/update_parse.c.  Build line:
 *   cd native_apps && gcc -Wall -Wextra -I. -o /tmp/update_parse_test tests/update_parse_test.c control_panel/update_parse.c && /tmp/update_parse_test
 *
 *   A  status text: every state, message, ts, available
 *   B  refusals: no state line, unknown state, empty, NULL (out left clean)
 *   C  tolerance: CRLF, unknown keys, later line wins, long message cut
 *   D  check output: available=yes|no, garbage, a prefix that is not the key
 *   E  active / percent / label helpers
 *   F  preflight text and the decision it drives
 */
#include "control_panel/update_parse.h"
#include <stdio.h>
#include <string.h>

static int fails, total;
#define CHECK(c) do { total++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(void) {
    UpStatus s;
    const char *names[] = { "idle", "checking", "downloading", "verifying", "backing-up", "applying", "rebooting", "failed" };
    UpState want[] = { UP_IDLE, UP_CHECKING, UP_DOWNLOADING, UP_VERIFYING, UP_BACKING_UP, UP_APPLYING, UP_REBOOTING, UP_FAILED };
    for (int i = 0; i < 8; i++) {
        char t[64];
        snprintf(t, sizeof t, "state=%s\nts=5\n", names[i]);
        CHECK(up_parse_status(t, &s) && s.state == want[i] && s.ts == 5 && s.available == -1);
    }
    CHECK(up_parse_status("state=idle\nmessage=up to date\nts=1700000000\navailable=yes\n", &s));
    CHECK(strcmp(s.message, "up to date") == 0 && s.ts == 1700000000L && s.available == 1);
    CHECK(up_parse_status("state=failed\nmessage=a=b c\navailable=no", &s) && strcmp(s.message, "a=b c") == 0 && s.available == 0);

    CHECK(!up_parse_status("message=hi\nts=3\n", &s) && s.state == UP_UNKNOWN && s.message[0] == '\0' && s.ts == 0 && s.available == -1);
    CHECK(!up_parse_status("state=bogus\nmessage=x\n", &s) && s.state == UP_UNKNOWN && s.message[0] == '\0');
    CHECK(!up_parse_status("", &s));
    CHECK(!up_parse_status(NULL, &s));
    CHECK(!up_parse_status("state=idle extra\n", &s));

    CHECK(up_parse_status("state=idle\r\nmessage=ok\r\navailable=no\r\n", &s) && strcmp(s.message, "ok") == 0 && s.available == 0);
    CHECK(up_parse_status("junk\nfoo=bar\nstate=applying\n", &s) && s.state == UP_APPLYING);
    CHECK(up_parse_status("state=checking\nstate=downloading\n", &s) && s.state == UP_DOWNLOADING);
    char big[600] = "state=failed\nmessage=";
    memset(big + strlen(big), 'x', 400);
    strcpy(big + strlen(big), "\n");
    CHECK(up_parse_status(big, &s) && strlen(s.message) == UP_MSG_MAX - 1);

    CHECK(up_parse_available("available=yes\n") == 1);
    CHECK(up_parse_available("available=no latest=3.2\n") == 0);
    CHECK(up_parse_available("available=yes version=3.2") == 1);
    /* latest= : the release tag, display only */
    CHECK(up_parse_status("state=idle\nmessage=check done\navailable=yes\nlatest=v3.2.3\n", &s) && strcmp(s.latest, "v3.2.3") == 0 && s.available == 1);
    CHECK(up_parse_status("state=idle\navailable=no\n", &s) && s.latest[0] == 0);
    CHECK(up_parse_status("state=idle\nlatest=v1\r\n", &s) && strcmp(s.latest, "v1") == 0);
    CHECK(up_parse_status("state=idle\nlatest=v1\nlatest=v2\n", &s) && strcmp(s.latest, "v2") == 0);
    CHECK(up_parse_status("state=idle\nlatest=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n", &s) && strlen(s.latest) == UP_LATEST_MAX - 1);
    CHECK(!up_parse_status("latest=v9\n", &s) && s.latest[0] == 0);
    /* got=/total= : download bytes, -1 when not reported */
    CHECK(up_parse_status("state=downloading\ngot=1000\ntotal=4000\n", &s) && s.got == 1000 && s.total == 4000 && up_download_percent(&s) == 25);
    CHECK(up_parse_status("state=downloading\nmessage=x\n", &s) && s.got == -1 && s.total == -1 && up_download_percent(&s) == -1);
    CHECK(up_parse_status("state=downloading\ngot=500\ntotal=-1\n", &s) && s.got == 500 && s.total == -1 && up_download_percent(&s) == -1);
    CHECK(up_parse_status("state=downloading\ngot=0\ntotal=4000\n", &s) && up_download_percent(&s) == 0);
    CHECK(up_parse_status("state=downloading\ngot=4000\ntotal=4000\n", &s) && up_download_percent(&s) == 100);
    CHECK(up_parse_status("state=downloading\ngot=9000\ntotal=4000\n", &s) && up_download_percent(&s) == 100);   /* never above 100 */
    CHECK(up_parse_status("state=downloading\ngot=5000000000\ntotal=10000000000\n", &s) && s.got == 5000000000LL && up_download_percent(&s) == 50);   /* beyond 32 bits */
    CHECK(up_parse_status("state=downloading\ngot=1\ntotal=0\n", &s) && up_download_percent(&s) == -1);
    CHECK(!up_parse_status("got=5\ntotal=9\n", &s) && s.got == -1 && s.total == -1);
    CHECK(up_download_percent(NULL) == -1);

    CHECK(up_parse_available("") == -1);
    CHECK(up_parse_available(NULL) == -1);
    CHECK(up_parse_available("available=maybe\n") == -1);
    CHECK(up_parse_available("available=yesterday\n") == -1);
    CHECK(up_parse_available("xavailable=yes\n") == -1);
    CHECK(up_parse_available("error: download failed\n") == -1);

    CHECK(!up_state_active(UP_IDLE) && !up_state_active(UP_FAILED) && !up_state_active(UP_UNKNOWN));
    CHECK(up_state_active(UP_CHECKING) && up_state_active(UP_DOWNLOADING) && up_state_active(UP_BACKING_UP) && up_state_active(UP_REBOOTING));
    CHECK(strcmp(up_state_label(UP_BACKING_UP), "BACKING UP") == 0 && strcmp(up_state_label(UP_UNKNOWN), "UNKNOWN") == 0);
    CHECK(up_state_percent(UP_IDLE) == 0 && up_state_percent(UP_DOWNLOADING) > up_state_percent(UP_CHECKING));
    CHECK(up_state_percent(UP_REBOOTING) == 100);
    CHECK(up_parse_status("state=done\n", &s) && s.state == UP_DONE && !up_state_active(UP_DONE));

    /* F  preflight text and the decision it drives */
    UpPreflight pf;
    char msg[80];
    CHECK(up_parse_preflight("size=real\nneeded_mb=900\nfree_mb=1200\nshort_mb=0\nshadow_ok=yes\nnoroll_needed_mb=400\nnoroll_short_mb=0\nkernel=unknown\n", &pf));
    CHECK(pf.real == 1 && pf.needed_mb == 900 && pf.free_mb == 1200 && pf.short_mb == 0 && pf.shadow_ok == 1 && pf.noroll_short_mb == 0);
    CHECK(up_plan(&pf) == UP_PLAN_PROCEED);
    CHECK(up_parse_preflight("size=estimate\r\nshort_mb=120\r\nshadow_ok=no\r\nnoroll_short_mb=0\r\n", &pf) && pf.real == 0 && pf.short_mb == 120 && pf.shadow_ok == 0);
    CHECK(up_plan(&pf) == UP_PLAN_ASK_NOROLL);
    CHECK(up_parse_preflight("shadow_ok=no\nshort_mb=300\nnoroll_short_mb=57\n", &pf));
    CHECK(up_plan(&pf) == UP_PLAN_BLOCK && up_plan_mb(&pf) == 57);
    CHECK(up_parse_preflight("shadow_ok=yes\nshort_mb=0\nnoroll_short_mb=5\n", &pf) && up_plan(&pf) == UP_PLAN_BLOCK);
    CHECK(up_parse_preflight("shadow_ok=no\nshort_mb=210\nnoroll_short_mb=0\n", &pf) && up_plan_mb(&pf) == 210);   /* "No" to the final update: the amount to keep a rollback copy */
    CHECK(!up_parse_preflight("", &pf) && up_plan(&pf) == UP_PLAN_PROCEED);   /* unreadable: let start decide */
    CHECK(!up_parse_preflight(NULL, &pf) && !up_parse_preflight("hello\n", &pf));
    CHECK(up_parse_preflight("short_mb=abc\nshadow_ok=maybe\n", &pf) && pf.short_mb == 0 && pf.shadow_ok == -1 && up_plan(&pf) == UP_PLAN_PROCEED);
    up_free_msg(msg, sizeof msg, 57);
    CHECK(strcmp(msg, "FREE UP 57 MB STORAGE TO UPDATE") == 0);
    CHECK(strlen(msg) <= 32);

    /* G  the boot-loader word and the failure line of `update apply` */
    char fl[80];
    CHECK(strcmp(up_bootloader_word(false, true), "none") == 0 && strcmp(up_bootloader_word(false, false), "none") == 0);
    CHECK(strcmp(up_bootloader_word(true, true), "yes") == 0 && strcmp(up_bootloader_word(true, false), "no") == 0);
    CHECK(up_apply_fail_text("arca-update: already running (pid 123)\n", fl, sizeof fl) && strcmp(fl, "ALREADY RUNNING") == 0);
    CHECK(up_apply_fail_text("arca-update: locked\n", fl, sizeof fl) && strcmp(fl, "ALREADY RUNNING") == 0);
    CHECK(up_apply_fail_text("arca-update: Free up 40 MB storage to update\nmore\n", fl, sizeof fl) && strcmp(fl, "Free up 40 MB storage to update") == 0);
    CHECK(up_apply_fail_text("arca-update: a very long refusal that cannot possibly fit", fl, 20) && strlen(fl) == 19);
    fl[0] = 'x'; fl[1] = '\0';
    CHECK(!up_apply_fail_text("arca_priv: wrong password\n", fl, sizeof fl) && !up_apply_fail_text("", fl, sizeof fl));
    CHECK(!up_apply_fail_text(NULL, fl, sizeof fl) && !up_apply_fail_text("arca-update: \n", fl, sizeof fl) && fl[0] == 'x');

    printf("%d passed, %d failed\n", total - fails, fails);
    return fails != 0;
}
