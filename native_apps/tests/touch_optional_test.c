/* Host regression for running without a touchscreen, and for the per-board bezel default.
 *
 *   cd native_apps && gcc -Wall -Wextra -I. -I common -o build/touch_optional_test \
 *       tests/touch_optional_test.c common/touch_input.c common/board.c common/framebuffer.c \
 *       common/font.c common/hardware.c common/config.c common/status_line.c \
 *       control_panel/cpu_load.c && ./build/touch_optional_test
 *
 *   A  touch_init() on a missing device reports it (-1) but leaves a usable, inert TouchInput:
 *      touch_present() is false, polling reports no press, the map is the linear default
 *   B  the same struct, pre-filled with garbage, ends fully initialised (callers pass malloc'd memory)
 *   C  a device that opens leaves touch_present() true and returns 0
 *   D  with no touchscreen the status strip shows no NOT CALIBRATED
 *   E  the bezel default is 15/15/0/0 on rw20 and 0 on rpi4 (skipped when the host has a calibration file)
 */
#include "touch_input.h"
#include "framebuffer.h"
#include "board.h"
#include "status_line.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int fails;
static int checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        fails++;
        printf("FAIL %s\n", what);
    }
}

static void write_bytes(const char *path, const char *buf, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (f) {
        fwrite(buf, 1, n, f);
        fclose(f);
    }
}

int main(void)
{
    /* A, B */
    TouchInput t;
    memset(&t, 0xAA, sizeof(t));
    int rc = touch_init(&t, "/nonexistent/touchscreen0");
    check(rc == -1, "A1 missing device reports -1");
    check(t.fd == -1 && !touch_present(&t), "A2 inert: fd -1, not present");
    check(!t.state.pressed && !t.state.held && !t.state.released, "A3 no touch state");
    check(t.mt_clock == NULL && !t.mt_hide && !t.touching, "B1 multi-touch fields initialised");
    check(t.raw_max_x == 4095 && t.raw_max_y == 4095 && t.raw_min_x == 0, "B2 default raw range");
    check(!t.calibrated && !t.calib.enabled, "B3 not calibrated, not loaded from the host file");
    touch_poll(&t);
    check(!t.state.pressed && !t.state.held, "A4 poll on an inert device reports nothing");
    int rx = -1, ry = -1;
    check(touch_wait_for_press_raw(&t, &rx, &ry) == -1, "A5 blocking wait refuses instead of spinning");
    touch_drain_events(&t);
    touch_close(&t);
    check(1, "A6 drain and close are safe");

    /* C */
    TouchInput t2;
    memset(&t2, 0xAA, sizeof(t2));
    rc = touch_init(&t2, "/dev/null");
    check(rc == 0 && touch_present(&t2), "C1 an openable device is present");
    touch_close(&t2);

    /* D */
    StatusCtx ctx = { .calibrated = false, .no_touch = true };
    check(status_msg_pick(&ctx) == NULL, "D1 no touchscreen, no message");
    ctx.no_touch = false;
    check(status_msg_pick(&ctx) != NULL, "D2 touchscreen, uncalibrated, message");

    /* E */
    if (access("/etc/touch_calibration.conf", F_OK) == 0) {
        printf("skip E: host has /etc/touch_calibration.conf\n");
    } else {
        const char *p = "touch_optional_compat.bin";
        write_bytes(p, "ti,omap3-rw20\0", 14);
        board_set_compat_path(p);
        fb_load_bezel();
        check(screen_bezel_top == 15 && screen_bezel_bottom == 15 &&
              screen_bezel_left == 0 && screen_bezel_right == 0, "E1 rw20 keeps 15/15/0/0");
        write_bytes(p, "raspberrypi,4-model-b\0", 22);
        board_set_compat_path(p);
        fb_load_bezel();
        check(screen_bezel_top == 0 && screen_bezel_bottom == 0 &&
              screen_bezel_left == 0 && screen_bezel_right == 0, "E2 rpi4 has no bezel");
        remove(p);
    }

    /* E3/E4: a calibration file WITH a margin line (an rw20 backup restored
     * anywhere).  rw20 honours it; a Pi has no bezel, file or not. */
    {
        const char *p = "touch_optional_compat.bin", *cf = "touch_optional_calib.conf";
        const char calib[] = "1 2 3 4\n14 11 0 0\n";
        write_bytes(cf, calib, sizeof(calib) - 1);
        fb_set_bezel_path(cf);
        write_bytes(p, "ti,omap3-rw20\0", 14);
        board_set_compat_path(p);
        fb_load_bezel();
        check(screen_bezel_top == 14 && screen_bezel_bottom == 11 &&
              screen_bezel_left == 0 && screen_bezel_right == 0, "E3 rw20 honours the file's margins");
        write_bytes(p, "raspberrypi,4-model-b\0", 22);
        board_set_compat_path(p);
        fb_load_bezel();
        check(screen_bezel_top == 0 && screen_bezel_bottom == 0 &&
              screen_bezel_left == 0 && screen_bezel_right == 0, "E4 rpi4 ignores an rw20 file's margins");
        fb_set_bezel_path(NULL);
        remove(p); remove(cf);
    }

    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
