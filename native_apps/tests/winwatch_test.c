/*
 * winwatch_test.c - host regression for winwatch/winwatch_core.c: the <id>.pad file and its defaults, the 2 s exit
 * holds, the Start/Select short press (no key when the exit chord was made), the stick maths, the touch corner.
 *
 * Build: gcc -I winwatch tests/winwatch_test.c winwatch/winwatch_core.c -o winwatch_test
 */
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "winwatch_core.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(void)
{
    WwCfg c;

    /* ---- the file: defaults, overrides, junk ---- */
    ww_cfg_defaults(&c);
    CHECK(c.pad_mouse && c.pointer_speed == 100);
    CHECK(c.map[WW_A] == KEY_ENTER && c.map[WW_B] == KEY_ESC && c.map[WW_X] == KEY_SPACE && c.map[WW_Y] == KEY_TAB);
    CHECK(c.map[WW_LB] == KEY_PAGEUP && c.map[WW_RB] == KEY_PAGEDOWN);
    CHECK(c.map[WW_START] == KEY_ENTER && c.map[WW_SELECT] == KEY_ESC);
    CHECK(c.map[WW_UP] == KEY_UP && c.map[WW_RIGHT] == KEY_RIGHT);
    CHECK(c.map[WW_RT] == BTN_LEFT && c.map[WW_R3] == BTN_LEFT && c.map[WW_LT] == BTN_RIGHT && c.map[WW_L3] == 0);
    ww_cfg_parse(&c, "# comment\r\npad_mouse = 0\n a=KEY_F1\nx = none\nb=bogus\nnonsense\n=\nrt=btn_right\npointer_speed=250\n"
                     "y=space\nunknown=1\n");
    CHECK(!c.pad_mouse);
    CHECK(c.map[WW_A] == KEY_F1);
    CHECK(c.map[WW_X] == 0);
    CHECK(c.map[WW_B] == KEY_ESC);          /* bad value: default stays */
    CHECK(c.map[WW_RT] == BTN_RIGHT);
    CHECK(c.map[WW_Y] == KEY_SPACE);
    CHECK(c.pointer_speed == 250);
    ww_cfg_parse(&c, "pointer_speed=9\npad_mouse=7\n");
    CHECK(c.pointer_speed == 250 && !c.pad_mouse);   /* out of range / not 0|1: ignored */
    ww_cfg_parse(&c, NULL);
    CHECK(ww_key_code("enter") == KEY_ENTER && ww_key_code("KEY_ENTER") == KEY_ENTER && ww_key_code("zzz") == -1);
    CHECK(ww_key_code("none") == 0 && ww_is_button(BTN_LEFT) && !ww_is_button(KEY_A));

    /* ---- hold: fires once at 2000 ms, not before, and resets on release ---- */
    WwHold h = {0};
    CHECK(!ww_hold_update(&h, true, 1000));
    CHECK(ww_hold_timeout(&h, 1000) == 2000 && ww_hold_timeout(&h, 2500) == 500);
    CHECK(!ww_hold_update(&h, true, 2999));
    CHECK(ww_hold_update(&h, true, 3000));
    CHECK(!ww_hold_update(&h, true, 5000) && ww_hold_timeout(&h, 5000) == -1);
    CHECK(!ww_hold_update(&h, false, 5100) && ww_hold_timeout(&h, 5100) == -1);
    CHECK(!ww_hold_update(&h, true, 5200) && !ww_hold_update(&h, true, 7199) && ww_hold_update(&h, true, 7200));
    ww_hold_update(&h, false, 7300);
    CHECK(!ww_hold_update(&h, true, 7400) && !ww_hold_update(&h, false, 8000) && !ww_hold_update(&h, true, 9500));
    ww_hold_update(&h, false, 0);
    ww_hold_update(&h, true, 0xFFFFFF00u);
    CHECK(!ww_hold_update(&h, true, 0xFFFFFF00u + 1999) && ww_hold_update(&h, true, 0xFFFFFF00u + 2000));

    /* ---- Start/Select: a lone short press emits on release; the chord emits nothing ---- */
    WwSS s;
    memset(&s, 0, sizeof s);
    CHECK(!ww_ss_event(&s, 1, true));            /* press: never */
    CHECK(ww_ss_event(&s, 1, false));            /* release alone: emit */
    CHECK(!ww_ss_event(&s, 0, true) && ww_ss_event(&s, 0, false));
    CHECK(!ww_ss_event(&s, 0, true));            /* chord: select, then start */
    CHECK(!ww_ss_event(&s, 1, true));
    CHECK(!ww_ss_event(&s, 1, false) && !ww_ss_event(&s, 0, false));
    CHECK(!ww_ss_event(&s, 1, true) && ww_ss_event(&s, 1, false));   /* a clean press after it works again */
    CHECK(!ww_ss_event(&s, 1, true));            /* chord, start first */
    CHECK(!ww_ss_event(&s, 0, true));
    CHECK(!ww_ss_event(&s, 0, false) && !ww_ss_event(&s, 1, false));
    CHECK(!ww_ss_event(&s, 1, false));           /* a stray release */

    /* ---- sticks ---- */
    CHECK(ww_axis_permille(0, -32768, 32767) == 0 || ww_axis_permille(0, -32768, 32767) == 0);
    CHECK(ww_axis_permille(32767, -32768, 32767) >= 999 && ww_axis_permille(-32768, -32768, 32767) <= -999);
    CHECK(ww_axis_permille(128, 0, 255) >= -10 && ww_axis_permille(128, 0, 255) <= 10);
    CHECK(ww_axis_permille(99999, 0, 255) == 1000 && ww_axis_permille(5, 7, 7) == 0);
    CHECK(ww_trigger_permille(0, 0, 255) == 0 && ww_trigger_permille(255, 0, 255) == 1000);
    CHECK(ww_stick_dir(600, 0) == 1 && ww_stick_dir(-600, 0) == -1 && ww_stick_dir(400, 0) == 0);
    CHECK(ww_stick_dir(400, 1) == 1 && ww_stick_dir(250, 1) == 0 && ww_stick_dir(-400, -1) == -1);
    CHECK(ww_ptr_speed(0, 100) == 0 && ww_ptr_speed(WW_DEADZONE, 100) == 0 && ww_ptr_speed(-WW_DEADZONE, 100) == 0);
    CHECK(ww_ptr_speed(1000, 100) >= 1190 && ww_ptr_speed(1000, 100) <= 1210);
    CHECK(ww_ptr_speed(-1000, 100) == -ww_ptr_speed(1000, 100));
    CHECK(ww_ptr_speed(500, 100) > 0 && ww_ptr_speed(500, 100) < ww_ptr_speed(1000, 100) / 2);   /* accelerates */
    CHECK(ww_ptr_speed(1000, 200) == 2 * ww_ptr_speed(1000, 100));
    WwPtr p = {0, 0};
    int dx, dy, tot = 0;
    for (int i = 0; i < 100; i++) {          /* 1 s of full deflection at a 10 ms tick: about 1200 px */
        ww_ptr_step(&p, 1000, 0, 10, 100, &dx, &dy);
        tot += dx;
        CHECK(dy == 0);
    }
    CHECK(tot >= 1190 && tot <= 1210);
    tot = 0;
    for (int i = 0; i < 100; i++) {          /* a slow stick must still move: remainders carry */
        ww_ptr_step(&p, 0, -250, 10, 100, &dx, &dy);
        tot += dy;
    }
    CHECK(tot < -20 && tot > -60);
    ww_ptr_step(&p, 100, 100, 10, 100, &dx, &dy);    /* inside the dead zone */
    CHECK(dx == 0 && dy == 0);

    /* ---- the touch corner: 48 px of an 800x480 panel ---- */
    CHECK(ww_corner(10, 10, 0, 4095, 0, 4095, 800, 480));
    CHECK(ww_corner(48 * 4096 / 800 - 1, 10, 0, 4095, 0, 4095, 800, 480));
    CHECK(!ww_corner(48 * 4096 / 800 + 10, 10, 0, 4095, 0, 4095, 800, 480));
    CHECK(!ww_corner(10, 48 * 4096 / 480 + 10, 0, 4095, 0, 4095, 800, 480));
    CHECK(!ww_corner(4000, 4000, 0, 4095, 0, 4095, 800, 480));
    CHECK(!ww_corner(10, 10, 5, 5, 0, 4095, 800, 480));

    if (fails) {
        printf("%d failure(s)\n", fails);
        return 1;
    }
    printf("winwatch_test: all passed\n");
    return 0;
}
