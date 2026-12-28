/* Host test for control_panel/winadd_logic.c.  Build line:
 *   cd native_apps && gcc -Wall -Wextra -I. -o /tmp/winadd_logic_test tests/winadd_logic_test.c control_panel/winadd_logic.c && /tmp/winadd_logic_test
 *
 *   A  .exe and visibility     B  sort order     C  default name
 *   D  path join and parent    E  `need .. free .. copy ..`
 *   F  progress and error lines   G  /proc/mounts lines
 */
#include "control_panel/winadd_logic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, total;
#define CHECK(c) do { total++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static int cmp_q(const void *a, const void *b) { return wa_entry_cmp(a, b); }

int main(void) {
    char o[64], lab[64];
    long long a, b; bool c;

    /* A */
    CHECK(wa_is_exe("setup.exe") && wa_is_exe("SETUP.EXE") && wa_is_exe("a.Exe"));
    CHECK(!wa_is_exe(".exe") && !wa_is_exe("exe") && !wa_is_exe("a.exe.txt") && !wa_is_exe("a.exe ") && !wa_is_exe(""));
    CHECK(wa_entry_visible("Games", true) && wa_entry_visible("x.exe", false));
    CHECK(!wa_entry_visible("readme.txt", false) && !wa_entry_visible(".hidden", true) && !wa_entry_visible(".a.exe", false));
    CHECK(wa_entry_visible("dir.exe", true));            /* a folder named like an exe is a folder */

    /* B */
    WaEntry e[] = { { "zeta.exe", false }, { "beta", true }, { "Alpha.exe", false }, { "alpha", true }, { "Beta2", true }, { "a.exe", false } };
    qsort(e, 6, sizeof e[0], cmp_q);
    CHECK(!strcmp(e[0].name, "alpha") && !strcmp(e[1].name, "beta") && !strcmp(e[2].name, "Beta2"));
    CHECK(!strcmp(e[3].name, "a.exe") && !strcmp(e[4].name, "Alpha.exe") && !strcmp(e[5].name, "zeta.exe"));
    CHECK(wa_entry_cmp(&(WaEntry){ "B", true }, &(WaEntry){ "a", true }) > 0);
    CHECK(wa_entry_cmp(&(WaEntry){ "A", true }, &(WaEntry){ "a", true }) != 0);     /* bytes break a tie */

    /* C */
    wa_default_name("Setup.exe", o, sizeof o); CHECK(!strcmp(o, "Setup"));
    wa_default_name("GAME.EXE", o, sizeof o); CHECK(!strcmp(o, "GAME"));
    wa_default_name("my.game.exe", o, sizeof o); CHECK(!strcmp(o, "my.game"));
    wa_default_name("noext", o, sizeof o); CHECK(!strcmp(o, "noext"));
    wa_default_name("Long Name.exe", o, 5); CHECK(!strcmp(o, "Long"));

    /* D */
    CHECK(wa_path_join("/media/usb1", "Game", o, sizeof o) && !strcmp(o, "/media/usb1/Game"));
    CHECK(wa_path_join("/", "x", o, sizeof o) && !strcmp(o, "/x"));
    CHECK(!wa_path_join("/a", "b/c", o, sizeof o) && !wa_path_join("/a", "", o, sizeof o));
    CHECK(!wa_path_join("/abcdef", "ghij", o, 8));
    CHECK(wa_path_parent("/media/usb1/Game", o, sizeof o) && !strcmp(o, "/media/usb1"));
    CHECK(wa_path_parent("/media", o, sizeof o) && !strcmp(o, "/"));
    CHECK(!wa_path_parent("/", o, sizeof o) && !wa_path_parent("rel/x", o, sizeof o));

    /* E */
    CHECK(wa_parse_size("need 12345 free 999 copy yes", &a, &b, &c) && a == 12345 && b == 999 && c);
    CHECK(wa_parse_size("need 0 free 5000000 copy no\n", &a, &b, &c) && a == 0 && b == 5000000 && !c);
    CHECK(!wa_parse_size("need x free 1 copy no", &a, &b, &c) && !wa_parse_size("need 1 free 2 copy maybe", &a, &b, &c));
    CHECK(!wa_parse_size("", &a, &b, &c) && !wa_parse_size("need 1 free 2", &a, &b, &c) && !wa_parse_size("need -1 free 2 copy no", &a, &b, &c));

    /* F */
    CHECK(wa_parse_progress("progress 100 400", &a, &b) && a == 100 && b == 400);
    CHECK(!wa_parse_progress("progress 100", &a, &b) && !wa_parse_progress("added x", &a, &b) && !wa_parse_progress("progress 5 0", &a, &b));
    CHECK(wa_last_progress("progress 1 10\nprogress 5 10\nnoise\n", &a, &b) && a == 5 && b == 10);
    CHECK(!wa_last_progress("noise\n", &a, &b));
    CHECK(wa_last_error("progress 1 10\nwinadd: no space left\nprogress 2 10\n", lab, sizeof lab) && !strcmp(lab, "winadd: no space left"));
    CHECK(!wa_last_error("progress 1 10\nadded Foo\n", lab, sizeof lab));
    CHECK(wa_last_error("a\r\nlast one\r\n\n", lab, sizeof lab) && !strcmp(lab, "last one"));
    CHECK(wa_has_added("progress 1 1\nadded Foo\n") && !wa_has_added("progress 1 1\n") && !wa_has_added("not added x\n"));

    /* G */
    CHECK(wa_usb_from_mounts_line("/dev/sda1 /media/usb4 vfat rw,relatime 0 0", o, sizeof o, lab, sizeof lab) &&
          !strcmp(o, "/media/usb4") && !strcmp(lab, "USB stick (usb4)"));
    CHECK(wa_usb_from_mounts_line("/dev/sdb1 /media/usb0 exfat rw 0 0\n", o, sizeof o, lab, sizeof lab) && !strcmp(o, "/media/usb0"));
    CHECK(!wa_usb_from_mounts_line("/dev/sda1 /media/usb4/sub vfat rw 0 0", o, sizeof o, lab, sizeof lab));
    CHECK(!wa_usb_from_mounts_line("/dev/mmcblk0p3 / ext4 rw 0 0", o, sizeof o, lab, sizeof lab));

    CHECK(!wa_usb_from_mounts_line("/dev/sda1 /media/usb vfat rw 0 0", o, sizeof o, lab, sizeof lab));
    CHECK(!wa_usb_from_mounts_line("/dev/sda1 /media/cdrom vfat rw 0 0", o, sizeof o, lab, sizeof lab));

    /* H: C: is the wine account's private tree; its listing comes from `winadd.sh ls`, "d name" / "f name" */
    {
        bool dd;
        CHECK(wa_parse_ls_line("d Game2\n", o, sizeof o, &dd) && !strcmp(o, "Game2") && dd);
        CHECK(wa_parse_ls_line("f setup.exe", o, sizeof o, &dd) && !strcmp(o, "setup.exe") && !dd);
        CHECK(wa_parse_ls_line("d My Games\r\n", o, sizeof o, &dd) && !strcmp(o, "My Games"));
        CHECK(!wa_parse_ls_line("x foo", o, sizeof o, &dd) && !wa_parse_ls_line("d", o, sizeof o, &dd) && !wa_parse_ls_line("d ", o, sizeof o, &dd));
        CHECK(!wa_parse_ls_line("winadd: no C: drive", o, sizeof o, &dd) && !wa_parse_ls_line("d a/b", o, sizeof o, &dd));
        CHECK(!wa_parse_ls_line("d 0123456789", o, 5, &dd));
        CHECK(wa_path_within("/home/wine/.wine/drive_c", "/home/wine/.wine/drive_c") && wa_path_within("/home/wine/.wine/drive_c", "/home/wine/.wine/drive_c/Games/x"));
        CHECK(!wa_path_within("/home/wine/.wine/drive_c", "/home/wine/.wine/drive_c2") && !wa_path_within("/home/wine/.wine/drive_c", "/media/usb0") && !wa_path_within("", "/a"));
    }

    printf("winadd_logic_test: %d checks, %d failed\n", total, fails);
    return fails ? 1 : 0;
}
