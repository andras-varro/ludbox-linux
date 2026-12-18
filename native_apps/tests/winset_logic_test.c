/* Host test for control_panel/winset_logic.c.  Build line:
 *   cd native_apps && gcc -Wall -Wextra -I. -o /tmp/winset_logic_test tests/winset_logic_test.c control_panel/winset_logic.c && /tmp/winset_logic_test
 *
 *   A  stem rule   B  screen list and text   C  .screen parse   D  pad_mouse read
 *   E  pad_mouse rewrite   F  files in a directory
 */
#include "control_panel/winset_logic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails, total;
#define CHECK(c) do { total++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static char *slurp(const char *p, char *buf, size_t n) {
    FILE *f = fopen(p, "r");
    if (!f) return NULL;
    size_t r = fread(buf, 1, n - 1, f);
    buf[r] = 0;
    fclose(f);
    return buf;
}

int main(void) {
    char o[200], p[300];

    /* A */
    CHECK(ws_stem_valid("a") && ws_stem_valid("my-game2") && ws_stem_valid("0"));
    CHECK(!ws_stem_valid("") && !ws_stem_valid("My") && !ws_stem_valid("a b") && !ws_stem_valid("a/b"));
    CHECK(!ws_stem_valid("..") && !ws_stem_valid("a.b") && !ws_stem_valid("a_b") && !ws_stem_valid(NULL));

    /* B */
    CHECK(!strcmp(ws_screen_label(0), "AUTO") && !strcmp(ws_screen_label(1), "640x480"));
    CHECK(!strcmp(ws_screen_label(4), "1280x768") && !ws_screen_label(5) && !ws_screen_label(-1));
    CHECK(!ws_screen_text(0, o, sizeof o) && !ws_screen_text(5, o, sizeof o));
    CHECK(ws_screen_text(2, o, sizeof o) && !strcmp(o, "800x600\n"));
    CHECK(!ws_screen_text(2, o, 8));                       /* "800x600\n" + NUL needs 9 */

    /* C */
    CHECK(ws_screen_parse("640x480\n") == 1 && ws_screen_parse("1024x768") == 3 && ws_screen_parse("1280x768\n") == 4);
    CHECK(ws_screen_parse(NULL) == 0 && ws_screen_parse("") == 0 && ws_screen_parse("1x1\n") == 0 && ws_screen_parse("garbage") == 0);

    /* D */
    CHECK(ws_pad_mouse(NULL) && ws_pad_mouse("") && ws_pad_mouse("a=enter\n"));
    CHECK(!ws_pad_mouse("pad_mouse=0\n") && ws_pad_mouse("pad_mouse=1\n"));
    CHECK(!ws_pad_mouse("a=enter\nPAD_MOUSE = 0\nb=esc\n"));                /* key case and spaces as winwatch */
    CHECK(ws_pad_mouse("# pad_mouse=0\n") && ws_pad_mouse("pad_mouse=2\n"));  /* comment, bad value: default */
    CHECK(ws_pad_mouse("pad_mouse=0\npad_mouse=1\n") && !ws_pad_mouse("pad_mouse=1\npad_mouse=0"));  /* last wins */

    /* E */
    CHECK(ws_pad_set("", false, o, sizeof o) && !strcmp(o, "pad_mouse=0\n"));
    CHECK(ws_pad_set(NULL, false, o, sizeof o) && !strcmp(o, "pad_mouse=0\n"));
    CHECK(ws_pad_set("", true, o, sizeof o) && !strcmp(o, ""));
    CHECK(ws_pad_set("pad_mouse=0\n", true, o, sizeof o) && !strcmp(o, ""));
    CHECK(ws_pad_set("a=enter\npointer_speed=150\n", false, o, sizeof o) && !strcmp(o, "a=enter\npointer_speed=150\npad_mouse=0\n"));
    CHECK(ws_pad_set("a=enter\npad_mouse=0\n# note\nb=esc", true, o, sizeof o) && !strcmp(o, "a=enter\n# note\nb=esc\npad_mouse=1\n"));
    CHECK(ws_pad_set("pad_mouse=1\nPad_Mouse=0\nx=y\n", false, o, sizeof o) && !strcmp(o, "x=y\npad_mouse=0\n"));
    CHECK(ws_pad_set("# pad_mouse=0\n", false, o, sizeof o) && !strcmp(o, "# pad_mouse=0\npad_mouse=0\n"));   /* a comment is no setting */
    CHECK(!ws_pad_set("a=enter\n", false, o, 10));
    ws_pad_set("a=b\n", false, o, sizeof o); CHECK(!ws_pad_mouse(o));

    /* F */
    char dir[] = "/tmp/winset_testXXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    CHECK(ws_path(dir, "g1", "size", p, sizeof p) && strstr(p, "/g1.size"));
    CHECK(!ws_path(dir, "../x", "size", p, sizeof p) && !ws_path(dir, "g1", "size", p, 5));
    CHECK(ws_read_screen(dir, "g1") == 0 && ws_read_pad(dir, "g1"));        /* nothing there: Auto, pad on */
    CHECK(ws_write_screen(dir, "g1", 2) && ws_read_screen(dir, "g1") == 2);
    ws_path(dir, "g1", "size", p, sizeof p);
    CHECK(slurp(p, o, sizeof o) && !strcmp(o, "800x600\n"));
    CHECK(ws_write_screen(dir, "g1", 0) && access(p, F_OK) != 0 && ws_read_screen(dir, "g1") == 0);
    CHECK(ws_write_screen(dir, "g1", 0));                                    /* Auto with no file is fine */
    CHECK(!ws_write_screen(dir, "g1", 9) && !ws_write_screen(dir, "BAD", 1));
    /* the session records .screen (largest desktop seen); the page neither reads nor touches it */
    ws_path(dir, "g1", "screen", p, sizeof p);
    { FILE *sf = fopen(p, "w"); fputs("1000x600\n", sf); fclose(sf); }
    CHECK(ws_read_screen(dir, "g1") == 0);                                   /* .screen alone: still Auto */
    CHECK(ws_write_screen(dir, "g1", 2) && ws_read_screen(dir, "g1") == 2 && slurp(p, o, sizeof o) && !strcmp(o, "1000x600\n"));
    CHECK(ws_write_screen(dir, "g1", 0) && slurp(p, o, sizeof o) && !strcmp(o, "1000x600\n"));   /* Auto leaves it */
    ws_path(dir, "g1", "size", p, sizeof p);
    { FILE *sf = fopen(p, "w"); fputs("1000x600\n", sf); fclose(sf); }
    CHECK(ws_read_screen(dir, "g1") == -1);                                  /* valid, not in the list: no row */
    { FILE *sf = fopen(p, "w"); fputs("garbage\n", sf); fclose(sf); }
    CHECK(ws_read_screen(dir, "g1") == 0);
    CHECK(ws_write_screen(dir, "g1", 0) && access(p, F_OK) != 0);
    CHECK(ws_write_pad(dir, "g1", false) && !ws_read_pad(dir, "g1"));
    ws_path(dir, "g1", "pad", p, sizeof p);
    CHECK(slurp(p, o, sizeof o) && !strcmp(o, "pad_mouse=0\n"));
    CHECK(ws_write_pad(dir, "g1", true) && ws_read_pad(dir, "g1") && access(p, F_OK) != 0);   /* nothing left: deleted */
    FILE *f = fopen(p, "w"); fputs("a=enter\nx=y\n", f); fclose(f);
    CHECK(ws_write_pad(dir, "g1", false) && !ws_read_pad(dir, "g1"));
    CHECK(ws_write_pad(dir, "g1", true) && ws_read_pad(dir, "g1") && slurp(p, o, sizeof o) && !strcmp(o, "a=enter\nx=y\npad_mouse=1\n"));
    CHECK(!ws_write_pad(dir, "a b", true));
    snprintf(o, sizeof o, "rm -rf %s", dir);
    if (system(o)) puts("cleanup failed");

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", total, fails);
    return fails ? 1 : 0;
}
