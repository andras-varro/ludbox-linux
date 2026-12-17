/* Host test for control_panel/winlab_parse.c.  Build line:
 *   cd native_apps && gcc -Wall -Wextra -I. -o /tmp/winlab_parse_test tests/winlab_parse_test.c control_panel/winlab_parse.c && /tmp/winlab_parse_test
 *
 *   A  full output of an installed unit, and of a not-installed one
 *   B  missing keys read as empty
 *   C  unknown keys, CRLF, later line wins, long values cut
 *   D  garbage and old-updater output are refused (no installed= line)
 *   E  state names, board names, percent forms
 *   F  active / label / short id helpers
 */
#include "control_panel/winlab_parse.h"
#include <stdio.h>
#include <string.h>

static int fails, total;
#define CHECK(c) do { total++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(void) {
    WlStatus s;

    /* A */
    CHECK(wl_parse_status("installed=yes\nid=0123456789abcdef\nlatest=fedcba9876543210\nupdate=yes\n"
                          "board=supported\nstate=downloading\nmessage=Downloading\npercent=42\n", &s));
    CHECK(s.installed && strcmp(s.id, "0123456789abcdef") == 0 && strcmp(s.latest, "fedcba9876543210") == 0);
    CHECK(s.update && s.board == WL_BOARD_SUPPORTED && s.state == WL_DOWNLOADING);
    CHECK(strcmp(s.message, "Downloading") == 0 && s.percent == 42);
    CHECK(wl_parse_status("installed=no\nid=\nlatest=abc\nupdate=no\nboard=untested\nstate=idle\nmessage=\npercent=\n", &s));
    CHECK(!s.installed && s.id[0] == 0 && strcmp(s.latest, "abc") == 0 && !s.update);
    CHECK(s.board == WL_BOARD_UNTESTED && s.state == WL_IDLE && s.message[0] == 0 && s.percent == -1);

    /* B */
    CHECK(wl_parse_status("installed=yes\n", &s));
    CHECK(s.installed && s.id[0] == 0 && s.latest[0] == 0 && !s.update);
    CHECK(s.board == WL_BOARD_UNKNOWN && s.state == WL_UNKNOWN && s.message[0] == 0 && s.percent == -1);
    CHECK(wl_parse_status("installed=no", &s) && !s.installed);   /* no trailing newline */

    /* C */
    CHECK(wl_parse_status("color=blue\r\ninstalled=yes\r\nstate=failed\r\nmessage=a=b c\r\nzzz\r\n", &s));
    CHECK(s.installed && s.state == WL_FAILED && strcmp(s.message, "a=b c") == 0);
    CHECK(wl_parse_status("installed=no\ninstalled=yes\n", &s) && s.installed);
    {
        char big[300], t[800];
        memset(big, 'x', sizeof big - 1); big[sizeof big - 1] = 0;
        snprintf(t, sizeof t, "installed=yes\nmessage=%s\nid=%s\n", big, big);
        CHECK(wl_parse_status(t, &s));
        CHECK(strlen(s.message) == WL_MSG_MAX - 1 && strlen(s.id) == WL_ID_MAX - 1);
    }

    /* D: refused, out left cleared */
    CHECK(!wl_parse_status("", &s) && !s.installed && s.state == WL_UNKNOWN && s.percent == -1);
    CHECK(!wl_parse_status(NULL, &s) && s.percent == -1);
    CHECK(!wl_parse_status("garbage\n\x01\x02=\n===\n", &s));
    CHECK(!wl_parse_status("installed=maybe\nstate=idle\n", &s) && s.state == WL_UNKNOWN);
    CHECK(!wl_parse_status("usage: arca-update {status|check|start}\n", &s));
    CHECK(!wl_parse_status("state=idle\nmessage=up to date\navailable=no\n", &s));   /* old updater's status */
    CHECK(!wl_parse_status("xinstalled=yes\n", &s));   /* a key that merely ends in installed */

    /* E */
    {
        const char *n[] = { "idle", "downloading", "verifying", "installing", "removing", "resetting", "done", "failed", "bogus" };
        WlState w[] = { WL_IDLE, WL_DOWNLOADING, WL_VERIFYING, WL_INSTALLING, WL_REMOVING, WL_RESETTING, WL_DONE, WL_FAILED, WL_UNKNOWN };
        for (int i = 0; i < 9; i++) {
            char t[64];
            snprintf(t, sizeof t, "installed=no\nstate=%s\n", n[i]);
            CHECK(wl_parse_status(t, &s) && s.state == w[i]);
        }
    }
    CHECK(wl_parse_status("installed=no\nboard=unsupported\n", &s) && s.board == WL_BOARD_UNSUPPORTED);
    CHECK(wl_parse_status("installed=no\nboard=supported\n", &s) && s.board == WL_BOARD_SUPPORTED);
    CHECK(wl_parse_status("installed=no\nboard=weird\n", &s) && s.board == WL_BOARD_UNKNOWN);
    CHECK(wl_parse_status("installed=no\npercent=0\n", &s) && s.percent == 0);
    CHECK(wl_parse_status("installed=no\npercent=100\n", &s) && s.percent == 100);
    CHECK(wl_parse_status("installed=no\npercent=150\n", &s) && s.percent == 100);
    CHECK(wl_parse_status("installed=no\npercent=-5\n", &s) && s.percent == -1);
    CHECK(wl_parse_status("installed=no\npercent=12x\n", &s) && s.percent == -1);
    CHECK(wl_parse_status("installed=no\npercent=abc\n", &s) && s.percent == -1);

    /* F */
    CHECK(!wl_state_active(WL_UNKNOWN) && !wl_state_active(WL_IDLE) && !wl_state_active(WL_DONE) && !wl_state_active(WL_FAILED));
    CHECK(wl_state_active(WL_DOWNLOADING) && wl_state_active(WL_VERIFYING) && wl_state_active(WL_INSTALLING));
    CHECK(wl_state_active(WL_REMOVING) && wl_state_active(WL_RESETTING));
    CHECK(strcmp(wl_state_label(WL_DOWNLOADING), "DOWNLOADING") == 0 && strcmp(wl_state_label(WL_RESETTING), "RESETTING") == 0);
    CHECK(wl_state_label(WL_IDLE)[0] == 0 && wl_state_label(WL_UNKNOWN)[0] == 0);
    {
        char o[16];
        wl_short_id("0123456789abcdef", o, sizeof o); CHECK(strcmp(o, "01234567") == 0);
        wl_short_id("abc", o, sizeof o); CHECK(strcmp(o, "abc") == 0);
        wl_short_id("", o, sizeof o); CHECK(o[0] == 0);
        wl_short_id("0123456789", o, 5); CHECK(strcmp(o, "0123") == 0);   /* small buffer: cut, terminated */
    }

    /* G bottles: list lines, skipped lines, bad names, the max */
    {
        WlBottle b[4];
        int n = wl_parse_bottles("bottle=Default active=yes kb=614400\r\nwine noise\nbottle=My Game_2 active=no kb=1025\n"
                                 "bottle=Default\nbottle=.bad active=no kb=1\nbottle=x active=no\nbottle=z active=no kb=q\n"
                                 "bottle=over active=no kb=1\n", b, 4);
        CHECK(n == 4);
        CHECK(strcmp(b[0].name, "Default") == 0 && b[0].active && b[0].kb == 614400);
        CHECK(strcmp(b[1].name, "My Game_2") == 0 && !b[1].active && b[1].kb == 1025);
        CHECK(strcmp(b[2].name, "x") == 0 && b[2].kb == 0);
        CHECK(strcmp(b[3].name, "z") == 0 && b[3].kb == 0);
        CHECK(wl_parse_bottles("bottle=a active=no kb=1\nbottle=b active=no kb=1\n", b, 1) == 1);
        CHECK(wl_parse_bottles(NULL, b, 4) == 0 && wl_parse_bottles("", b, 4) == 0);
    }
    /* H names */
    CHECK(wl_name_valid("a") && wl_name_valid("My Game-2_x") && wl_name_valid("0abc"));
    CHECK(!wl_name_valid("") && !wl_name_valid(".a") && !wl_name_valid("-a") && !wl_name_valid(" a") && !wl_name_valid("a "));
    CHECK(!wl_name_valid("a/b") && !wl_name_valid("a.b") && !wl_name_valid("a=b") && !wl_name_valid(NULL));
    CHECK(wl_name_valid("12345678901234567890123456789012") && !wl_name_valid("123456789012345678901234567890123"));
    {
        char o[40];
        wl_name_clean("  ..-My.Game! 1  ", o, sizeof o); CHECK(strcmp(o, "MyGame 1") == 0);
        wl_name_clean("...", o, sizeof o); CHECK(o[0] == 0);
        wl_name_clean("12345678901234567890123456789012345 ", o, sizeof o); CHECK(strlen(o) == 32 && wl_name_valid(o));
        wl_name_clean("1234567890123456789012345678901 xyz", o, sizeof o); CHECK(strlen(o) == 31 && wl_name_valid(o));
        wl_name_clean("abc", o, 3); CHECK(strcmp(o, "ab") == 0);
    }
    /* I last message, size */
    {
        char o[64];
        CHECK(wl_last_message("wine: junk\narca-winlab: making\r\nmore junk\narca-winlab: no bottle 'q'\nfixme: x\n", o, sizeof o)
              && strcmp(o, "no bottle 'q'") == 0);
        CHECK(!wl_last_message("nothing here\n", o, sizeof o) && o[0] == 0);
        CHECK(wl_last_message("arca-winlab: a long message here", o, 8) && strcmp(o, "a long ") == 0);
        wl_format_mb(0, o, sizeof o); CHECK(strcmp(o, "0 MB") == 0);
        wl_format_mb(1, o, sizeof o); CHECK(strcmp(o, "1 MB") == 0);
        wl_format_mb(1024, o, sizeof o); CHECK(strcmp(o, "1 MB") == 0);
        wl_format_mb(1025, o, sizeof o); CHECK(strcmp(o, "2 MB") == 0);
    }

    /* J download bytes and the modal mapping */
    CHECK(wl_parse_status("installed=no\nstate=downloading\ngot=1048576\ntotal=4194304\n", &s) && s.got == 1048576 && s.total == 4194304);
    CHECK(wl_download_percent(&s) == 25);
    CHECK(wl_parse_status("installed=no\nstate=downloading\ngot=5000000000\ntotal=5000000000\n", &s) && s.got == 5000000000LL && wl_download_percent(&s) == 100);
    CHECK(wl_parse_status("installed=no\nstate=downloading\ngot=10\ntotal=-1\n", &s) && s.got == 10 && s.total == -1 && wl_download_percent(&s) == -1);
    CHECK(wl_parse_status("installed=no\nstate=downloading\ngot=x\ntotal=\n", &s) && s.got == -1 && s.total == -1 && wl_download_percent(&s) == -1);
    CHECK(wl_parse_status("installed=no\nstate=idle\n", &s) && s.got == -1 && s.total == -1);
    CHECK(wl_parse_status("installed=no\ngot=9\ntotal=3\n", &s) && wl_download_percent(&s) == 100);
    CHECK(wl_download_percent(NULL) == -1);
    CHECK(wl_dialog_for(WL_DOWNLOADING, false) == WL_DLG_DOWNLOAD && wl_dialog_for(WL_DOWNLOADING, true) == WL_DLG_CANCELLING);
    CHECK(wl_dialog_for(WL_VERIFYING, false) == WL_DLG_INSTALL && wl_dialog_for(WL_INSTALLING, true) == WL_DLG_INSTALL);
    CHECK(wl_dialog_for(WL_REMOVING, false) == WL_DLG_INSTALL && wl_dialog_for(WL_RESETTING, false) == WL_DLG_INSTALL);
    CHECK(wl_dialog_for(WL_IDLE, true) == WL_DLG_NONE && wl_dialog_for(WL_DONE, false) == WL_DLG_NONE);
    CHECK(wl_dialog_for(WL_FAILED, false) == WL_DLG_NONE && wl_dialog_for(WL_UNKNOWN, false) == WL_DLG_NONE);
    for (int i = WL_UNKNOWN; i <= WL_FAILED; i++)    /* the page is locked exactly while the run is active */
        CHECK((wl_dialog_for((WlState)i, false) != WL_DLG_NONE) == wl_state_active((WlState)i));

    CHECK(wl_is_stick_asset("ludbox-update-winlab-rpi4.tar.gz"));
    CHECK(!wl_is_stick_asset("ludbox-update-winlab-rpi4.tar.gz.sig") && !wl_is_stick_asset("-winlab-rpi4.tar.gz"));
    CHECK(!wl_is_stick_asset("ludbox-update-winlab-rpi4.id") && !wl_is_stick_asset("ludbox-update-rpi4.tar.gz") && !wl_is_stick_asset(NULL));

    printf("%d checks, %d failed\n", total, fails);
    return fails ? 1 : 0;
}
