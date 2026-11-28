/* Host regression for the per-board LED and backlight nodes in common/hardware.c.
 *
 *   cd native_apps && gcc -Wall -Wextra -I common -o build/hardware_board_test \
 *       tests/hardware_board_test.c common/hardware.c common/board.c common/config.c && \
 *       ./build/hardware_board_test
 *
 *   A  rw20: the leds-class nodes are written in 0-100, as before
 *   B  rpi4: the backlight is the backlight class, scaled to max_brightness
 *   C  rpi4: no LED nodes, so LED calls are a silent no-op that succeeds
 *   D  rpi4 without a backlight (HDMI): the backlight call fails, blanking never sets dark
 *   E  a missing node is logged once, not per call
 */
#include "hardware.h"
#include "board.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static int get(const char *path)
{
    FILE *f = fopen(path, "r");
    int v = -999;
    if (f) {
        if (fscanf(f, "%d", &v) != 1) {
            v = -998;
        }
        fclose(f);
    }
    return v;
}

static const char *root = "build/hwroot";

static void mk(const char *rel)
{
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "mkdir -p %s/%s", root, rel);
    if (system(cmd) != 0) {
        printf("mkdir failed\n");
    }
}

static void path(char *out, size_t n, const char *rel)
{
    snprintf(out, n, "%s/%s", root, rel);
}

static void reset_tree(void)
{
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", root);
    if (system(cmd) != 0) {
        printf("rm failed\n");
    }
}

static char compat_path[256];

static void set_board(const char *compat)
{
    mk("dt");
    path(compat_path, sizeof(compat_path), "dt/compatible");
    FILE *f = fopen(compat_path, "wb");
    if (f) {
        fwrite(compat, 1, strlen(compat) + 1, f);
        fclose(f);
    }
    board_set_compat_path(compat_path);
}

int main(void)
{
    char p[256];
    hw_set_sysfs_prefix(root);

    /* A: rw20 */
    reset_tree();
    set_board("ti,omap3-rw20");
    mk("sys/class/leds/red_led");
    mk("sys/class/leds/green_led");
    mk("sys/class/leds/backlight");
    path(p, sizeof(p), "sys/class/leds/red_led/brightness");
    put(p, "0");
    path(p, sizeof(p), "sys/class/leds/green_led/brightness");
    put(p, "0");
    path(p, sizeof(p), "sys/class/leds/backlight/brightness");
    put(p, "0");
    hw_set_sysfs_prefix(root);
    check(hw_backlight_present(), "A1 rw20 has a backlight");
    check(hw_set_backlight_raw(40) == 0, "A2 backlight write succeeds");
    check(get(p) == 40, "A3 rw20 backlight value is written unscaled");
    path(p, sizeof(p), "sys/class/leds/red_led/brightness");
    check(hw_set_red_led(100) == 0 && get(p) == 100, "A4 red LED node written");

    /* B: rpi4 with the DSI backlight, 0-255 */
    reset_tree();
    set_board("raspberrypi,4-model-b");
    mk("sys/class/backlight/rpi_backlight");
    path(p, sizeof(p), "sys/class/backlight/rpi_backlight/brightness");
    put(p, "0");
    char m[256];
    path(m, sizeof(m), "sys/class/backlight/rpi_backlight/max_brightness");
    put(m, "255");
    hw_set_sysfs_prefix(root);
    check(hw_backlight_present(), "B1 rpi4 finds the backlight class node");
    check(hw_set_backlight_raw(100) == 0 && get(p) == 255, "B2 100 percent maps to max_brightness");
    check(hw_set_backlight_raw(50) == 0 && get(p) == 127, "B3 50 percent maps to half of max");
    check(hw_set_backlight_raw(50) == 0 && hw_get_backlight() >= 49 &&
              hw_get_backlight() <= 51, "B4 read-back is in 0-100 again");

    /* C: rpi4 LEDs absent by design */
    check(hw_set_red_led(100) == 0, "C1 LED write on rpi4 succeeds as a no-op");
    check(hw_leds_off() == 0, "C2 hw_leds_off succeeds");
    check(hw_get_led(LED_RED) == 0, "C3 LED read reports 0");

    /* D: rpi4, HDMI only, no backlight */
    reset_tree();
    set_board("raspberrypi,4-model-b");
    hw_set_sysfs_prefix(root);
    check(!hw_backlight_present(), "D1 no backlight node");
    check(hw_set_backlight_raw(0) < 0, "D2 backlight write reports failure");
    hw_blank_set_enabled(true);
    hw_blank_poll();
    check(hw_blank_note_activity() == false, "D3 activity never reports a swallowed wake");

    /* E: logged once */
    reset_tree();
    set_board("raspberrypi,4-model-b");
    hw_set_sysfs_prefix(root);
    fflush(stderr);
    FILE *keep = freopen("build/hwroot_err.txt", "w", stderr);
    for (int i = 0; i < 5; i++) {
        hw_set_backlight_raw(10);
        hw_get_backlight();
    }
    fflush(stderr);
    if (keep) {
        fclose(stderr);
    }
    FILE *f = fopen("build/hwroot_err.txt", "r");
    int lines = 0;
    char buf[300];
    while (f && fgets(buf, sizeof(buf), f)) {
        lines++;
    }
    if (f) {
        fclose(f);
    }
    check(lines == 1, "E1 a missing node is reported once, not per call");

    reset_tree();
    printf("hardware_board_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
