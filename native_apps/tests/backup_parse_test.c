/* Host regression for control_panel/backup_parse.c, the reader of the lines
 * device-files/arca-backup prints (the BACKUP page's pure half).
 *
 *   cd native_apps && gcc -Wall -Wextra -I. -o build/backup_parse_test \
 *       tests/backup_parse_test.c control_panel/backup_parse.c && ./build/backup_parse_test
 *
 * A  item lines: flags, names with spaces, and every malformed shape refused;
 * B  archive / info / unknown / imported / done lines;
 * C  an id or file name that could be an option or a path is refused;
 * D  the last "error" line of a failed run;
 * E  which items start marked (secret never, unit-bound only on the same unit,
 *    default=no ones never in the export view but marked when restored).
 * F  the "note <id> <text>" line (bounded, truncated, malformed refused);
 * G  the "system" / "systemtar" / "system skipped" lines of the system part;
 * It cannot see the page: drawing, focus and the engine itself.
 */
#include "control_panel/backup_parse.h"

#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void) {
    BkItem it;
    /* A */
    CHECK(bk_parse_item("item scores unit=no secret=no reboot=no Game scores and settings\n", &it));
    CHECK(!strcmp(it.id, "scores") && !it.unit && !it.secret && !it.reboot);
    CHECK(!strcmp(it.name, "Game scores and settings"));
    CHECK(bk_parse_item("item ssh-keys unit=yes secret=yes reboot=yes SSH keys", &it));
    CHECK(it.unit && it.secret && it.reboot && !strcmp(it.name, "SSH keys"));
    CHECK(bk_parse_item("item a unit=no secret=no reboot=no", &it) && !strcmp(it.name, "a"));
    CHECK(bk_parse_item("item pics unit=no secret=no reboot=no default=no Pictures library", &it));
    CHECK(it.off_by_default && !strcmp(it.name, "Pictures library"));
    CHECK(bk_parse_item("item pics unit=no secret=no reboot=no default=yes Pictures library", &it));
    CHECK(!it.off_by_default && !strcmp(it.name, "Pictures library"));
    CHECK(bk_parse_item("item s unit=no secret=no reboot=no Game scores", &it) && !it.off_by_default);
    CHECK(!bk_parse_item("item a unit=no secret=no reboot=no default=maybe x", &it));
    CHECK(!bk_parse_item("item a unit=maybe secret=no reboot=no x", &it));
    CHECK(!bk_parse_item("item a secret=no unit=no reboot=no x", &it));
    CHECK(!bk_parse_item("item a unit=no secret=no x", &it));
    CHECK(!bk_parse_item("items a unit=no secret=no reboot=no x", &it));
    CHECK(!bk_parse_item("item ../x unit=no secret=no reboot=no x", &it));
    CHECK(!bk_parse_item("", &it) && !bk_parse_item(NULL, &it));
    /* B */
    char a[64], h[32], v[32], d[32];
    CHECK(bk_parse_archive("archive ludbox-backup-arca-1a2b-2026-10-18.tar.gz\n", a, sizeof a));
    CHECK(!strcmp(a, "ludbox-backup-arca-1a2b-2026-10-18.tar.gz"));
    CHECK(!bk_parse_archive("archive a/b.tgz", a, sizeof a));
    CHECK(!bk_parse_archive("archive averyverylongname.tar.gz", a, 8));
    CHECK(bk_parse_info("info host=arca-1a2b version=1.2 date=2026-10-18", h, sizeof h, v, sizeof v, d, sizeof d));
    CHECK(!strcmp(h, "arca-1a2b") && !strcmp(v, "1.2") && !strcmp(d, "2026-10-18"));
    CHECK(!bk_parse_info("info host=x date=y version=z", h, sizeof h, v, sizeof v, d, sizeof d));
    CHECK(!bk_parse_info("info host=x version=1", h, sizeof h, v, sizeof v, d, sizeof d));
    CHECK(bk_parse_unknown("unknown wifi", a, sizeof a) && !strcmp(a, "wifi"));
    CHECK(bk_parse_imported("imported scores\n", a, sizeof a) && !strcmp(a, "scores"));
    CHECK(!bk_parse_imported("imported", a, sizeof a));
    bool rb = false;
    CHECK(bk_parse_done("done reboot=yes", &rb) && rb);
    CHECK(bk_parse_done("done reboot=no\n", &rb) && !rb);
    CHECK(!bk_parse_done("done reboot=2", &rb));
    CHECK(!bk_parse_done("done", &rb));
    /* C */
    CHECK(bk_name_ok("scores") && bk_name_ok("a.b_c-d"));
    CHECK(!bk_name_ok("") && !bk_name_ok("-rf") && !bk_name_ok(".") && !bk_name_ok("..") &&
          !bk_name_ok("a b") && !bk_name_ok("a/b") && !bk_name_ok(NULL));
    /* D */
    char e[40];
    CHECK(bk_last_error("exported x\nerror first\nerror stick is full\n", e, sizeof e) && !strcmp(e, "stick is full"));
    CHECK(!bk_last_error("exported x\n", e, sizeof e));
    CHECK(bk_last_error("error a very long reason that does not fit in the buffer at all", e, 10) && strlen(e) == 9);
    int fc = -1, fs = -1;
    CHECK(bk_parse_files("files copied=3 unchanged=500 skipped=2", &fc, &fs) && fc == 3 && fs == 2);
    CHECK(!bk_parse_files("exported /x.tar.gz", &fc, &fs) && !bk_parse_files("files copied=3", &fc, &fs));
    /* E */
    BkItem plain = { "p", "P", false, false, false, false }, sec = { "s", "S", false, true, false, false },
           unit = { "u", "U", true, false, false, false }, lib = { "l", "L", false, false, false, true };
    CHECK(bk_start_marked(&plain, false, true) && bk_start_marked(&plain, true, true));
    CHECK(!bk_start_marked(&sec, false, true) && !bk_start_marked(&sec, true, false));
    CHECK(bk_start_marked(&unit, false, true) && !bk_start_marked(&unit, true, true));
    CHECK(!bk_start_marked(&lib, false, true) && !bk_start_marked(&lib, true, true));
    CHECK(bk_start_marked(&lib, false, false));   /* restoring: it was exported on purpose */
    CHECK(bk_start_marked(&lib, true, false));

    /* F  note lines */
    char nid[BK_ID_MAX], nt[BK_NOTE_MAX];
    CHECK(bk_parse_note("note games Only games in this folder are backed up.\n", nid, sizeof nid, nt, sizeof nt));
    CHECK(!strcmp(nid, "games") && !strcmp(nt, "Only games in this folder are backed up."));
    CHECK(!bk_parse_note("note games", nid, sizeof nid, nt, sizeof nt));
    CHECK(!bk_parse_note("note games   \n", nid, sizeof nid, nt, sizeof nt));
    CHECK(!bk_parse_note("note -x text", nid, sizeof nid, nt, sizeof nt));
    CHECK(!bk_parse_note("item games unit=no secret=no reboot=no x", nid, sizeof nid, nt, sizeof nt));
    CHECK(bk_parse_note("note g 0123456789abcdef", nid, sizeof nid, nt, 10) && !strcmp(nt, "012345678"));   /* truncated, terminated */
    CHECK(bk_parse_item("item g unit=no secret=no reboot=no G", &it) && it.note[0] == 0);

    /* G  system part lines */
    char sid[BK_ID_MAX], sfile[BK_FILE_MAX + 64];
    char sids[BK_SYS_IDS][BK_ID_MAX];
    CHECK(bk_parse_system("system wifi\n", sid, sizeof sid) && !strcmp(sid, "wifi"));
    CHECK(!bk_parse_system("system skipped wifi", sid, sizeof sid));
    CHECK(!bk_parse_system("system -x", sid, sizeof sid));
    CHECK(!bk_parse_system("system", sid, sizeof sid));
    CHECK(!bk_parse_system("imported wifi", sid, sizeof sid));
    CHECK(bk_parse_system_files("system winecellar-bottles files\n") && bk_parse_system("system winecellar-bottles files\n", sid, sizeof sid) && !strcmp(sid, "winecellar-bottles"));
    CHECK(!bk_parse_system_files("system wifi\n") && !bk_parse_system_files("system skipped files") && !bk_parse_system_files("imported x files"));
    CHECK(bk_parse_systemtar("systemtar /home/u/tmp/x/sys-1.tar wifi ssh-keys\n", sfile, sizeof sfile, sids) == 2);
    CHECK(!strcmp(sfile, "/home/u/tmp/x/sys-1.tar") && !strcmp(sids[0], "wifi") && !strcmp(sids[1], "ssh-keys"));
    CHECK(bk_parse_systemtar("systemtar /t/sys-2.tar a b c d e f g h i", sfile, sizeof sfile, sids) == 9);
    CHECK(bk_parse_systemtar("systemtar /t/sys-2.tar a b c d e f g h i j", sfile, sizeof sfile, sids) == 0);   /* over the verb's limit */
    CHECK(bk_parse_systemtar("systemtar /t/sys-1.tar", sfile, sizeof sfile, sids) == 0);   /* no ids */
    CHECK(bk_parse_systemtar("systemtar /t/sys-1.tar wifi -x", sfile, sizeof sfile, sids) == 0);   /* a bad id refuses the line */
    CHECK(bk_parse_systemtar("systemtar sys-1.tar wifi", sfile, sizeof sfile, sids) == 0);   /* not absolute */
    CHECK(bk_parse_systemtar("systemtar /t/../etc/x.tar wifi", sfile, sizeof sfile, sids) == 0);
    CHECK(bk_parse_systemtar("system wifi", sfile, sizeof sfile, sids) == 0);
    CHECK(bk_parse_system_skipped("system skipped wifi ssh-keys\n") == 2);
    CHECK(bk_parse_system_skipped("system skipped") == 0);
    CHECK(bk_parse_system_skipped("system skipped -x") == 0);
    CHECK(bk_parse_system_skipped("system wifi") == 0);

    /* H  ticking a secret item asks for the root password */
    {
        BkItem sec = { .secret = true }, plain = { .secret = false };
        CHECK(bk_tick_auth(&sec, true, false, true) == BK_TICK_ASK);        /* secret, not yet authorised: ask */
        CHECK(bk_tick_auth(&sec, true, true, true) == BK_TICK_FREE);        /* once per visit */
        CHECK(bk_tick_auth(&sec, false, false, true) == BK_TICK_FREE);      /* unticking never asks */
        CHECK(bk_tick_auth(&sec, false, true, false) == BK_TICK_FREE);
        CHECK(bk_tick_auth(&sec, true, false, false) == BK_TICK_NO_ROOT);   /* no root password: refused */
        CHECK(bk_tick_auth(&sec, true, true, false) == BK_TICK_FREE);       /* already proved it */
        CHECK(bk_tick_auth(&plain, true, false, true) == BK_TICK_FREE);     /* not secret: never */
        CHECK(bk_tick_auth(&plain, true, false, false) == BK_TICK_FREE);
    }

    printf("backup_parse_test: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
