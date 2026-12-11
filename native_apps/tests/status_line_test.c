/* Host-side regression for the launcher's status strip (common/status_line.c).
 *
 *   cd native_apps && gcc -Wall -Wextra -I. -o build/status_line_test \
 *       tests/status_line_test.c common/status_line.c control_panel/cpu_load.c \
 *       && ./build/status_line_test
 *
 * What it asserts, and why:
 *   A  message selection: no calibration file picks NOT CALIBRATED, whose
 *      action opens control_panel on its Input page; a calibrated unit picks
 *      nothing (a NULL, so the strip shows no message and no tap target);
 *   B  the CPU percent comes from two /proc readings over WALL time (the
 *      cpu_load.c rule): 30 busy ticks in 1.00 s of uptime is 30 %, even when
 *      the idle column advanced less than wall time; a first or garbled
 *      reading is -1, never 0, so the strip prints "--" rather than a lie;
 *   C  the clock text: zero-padded, out-of-range guarded, tiny buffers terminate;
 *   E  the CPU chip: 99 cap, "--" for no sample, colour bands on a smoothed value.
 */
#include "common/status_line.h"

#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
    /* A — selection */
    StatusCtx no_cal = { .calibrated = false }, cal = { .calibrated = true };
    const StatusMsg *m = status_msg_pick(&no_cal);
    CHECK(m != NULL && strcmp(m->text, "NOT CALIBRATED") == 0,
          "A: uncalibrated unit must show NOT CALIBRATED");
    CHECK(m != NULL && strcmp(m->exec, "/opt/games/control_panel") == 0 &&
          strcmp(m->page, "input") == 0, "A: action must open control_panel input");
    CHECK(status_msg_pick(&cal) == NULL, "A: calibrated unit shows no message");
    StatusCtx no_touch = { .calibrated = false, .no_touch = true };
    CHECK(status_msg_pick(&no_touch) == NULL, "A: a unit with no touchscreen shows no message");

    /* B — CPU percent from two samples */
    CpuSnap p = status_cpu_snap("cpu  1000 0 500 40000 10 0 5 0 0 0\n", "581.75 487.42\n");
    CpuSnap c = status_cpu_snap("cpu  1020 0 510 40020 10 0 5 0 0 0\n", "582.75 487.60\n");
    CHECK(p.valid && c.valid, "B: both snaps parse");
    CHECK(status_cpu_percent(&p, &c, 100) == 30,
          "B: 30 busy ticks over 1.00 s wall is 30 %%, got %d", status_cpu_percent(&p, &c, 100));
    CpuSnap c2 = status_cpu_snap("cpu  1021 0 510 40020 10 0 5 0 0 0\n", "582.75 1.0\n");
    CHECK(status_cpu_percent(&p, &c2, 100) == 31,
          "B: 31 ticks over 1.00 s is 31 %%, got %d", status_cpu_percent(&p, &c2, 100));
    CpuSnap hot = status_cpu_snap("cpu  9999 0 0 0 0 0 0 0 0 0\n", "582.75 1.0\n");
    CHECK(status_cpu_percent(&p, &hot, 100) == 100, "B: saturated window clamps at 100");
    CpuSnap bad = status_cpu_snap("garbage", "582.75 1.0");
    CHECK(!bad.valid, "B: garbled /proc/stat is an invalid snap");
    CHECK(status_cpu_percent(&bad, &c, 100) == -1, "B: no first sample is -1, not 0");

    /* C — the clock text */
    char buf[32];
    status_clock_text(buf, sizeof buf, 9, 5, true);
    CHECK(strcmp(buf, "09:05") == 0, "C: shape, got '%s'", buf);
    status_clock_text(buf, sizeof buf, 24, 0, true);
    CHECK(strcmp(buf, "--:--") == 0, "C: bad hour, got '%s'", buf);
    char tiny[4];
    int w = status_clock_text(tiny, sizeof tiny, 12, 34, true);
    CHECK(strlen(tiny) == 3 && w == 3, "C: tiny buffer terminates, len %zu w %d", strlen(tiny), w);

    /* D — 12 h (the System page TIME FORMAT setting) */
    status_clock_text(buf, sizeof buf, 13, 5, false);
    CHECK(strcmp(buf, "1:05 PM") == 0, "D: 13:05, got '%s'", buf);
    status_clock_text(buf, sizeof buf, 0, 9, false);
    CHECK(strcmp(buf, "12:09 AM") == 0, "D: midnight hour, got '%s'", buf);
    status_clock_text(buf, sizeof buf, 12, 0, false);
    CHECK(strcmp(buf, "12:00 PM") == 0, "D: noon, got '%s'", buf);
    status_clock_text(buf, sizeof buf, 23, 59, false);
    CHECK(strcmp(buf, "11:59 PM") == 0, "D: 23:59, got '%s'", buf);
    status_clock_text(buf, sizeof buf, 24, 0, false);
    CHECK(strcmp(buf, "--:--") == 0, "D: bad hour in 12 h, got '%s'", buf);
    int ww = status_clock_text(buf, sizeof buf, 12, 59, false);
    CHECK(ww == (int)strlen(buf) && ww < 24, "D: widest clock fits TopBar.right_buf (24), %d", ww);

    /* E — the CPU chip: the number is capped and fixed-shape, the colour follows a smoothed value */
    cpu_mark_text(buf, sizeof buf, 7);   CHECK(strcmp(buf, "7") == 0, "E: 7, got '%s'", buf);
    cpu_mark_text(buf, sizeof buf, 99);  CHECK(strcmp(buf, "99") == 0, "E: 99, got '%s'", buf);
    cpu_mark_text(buf, sizeof buf, 100); CHECK(strcmp(buf, "99") == 0, "E: 100 caps at 99, got '%s'", buf);
    cpu_mark_text(buf, sizeof buf, 250); CHECK(strcmp(buf, "99") == 0, "E: 250 caps at 99, got '%s'", buf);
    cpu_mark_text(buf, sizeof buf, -1);  CHECK(strcmp(buf, "--") == 0, "E: no sample, got '%s'", buf);
    CHECK(cpu_mark_band(59 * 256) == CPU_BAND_GREEN, "E: 59 is green");
    CHECK(cpu_mark_band(60 * 256) == CPU_BAND_YELLOW, "E: 60 is yellow");
    CHECK(cpu_mark_band(85 * 256) == CPU_BAND_YELLOW, "E: 85 is yellow");
    CHECK(cpu_mark_band(86 * 256) == CPU_BAND_RED, "E: 86 is red");
    CHECK(cpu_mark_band(0) == CPU_BAND_GREEN && cpu_mark_band(100 * 256) == CPU_BAND_RED, "E: ends");
    int s = cpu_mark_smooth(0, 90, false);
    CHECK(s == 90 * 256, "E: first sample seeds the average, got %d", s);
    /* a one-second spike must not turn the chip red; a sustained load must, within seconds */
    s = cpu_mark_smooth(20 * 256, 100, true);
    CHECK(cpu_mark_band(s) == CPU_BAND_GREEN, "E: one spike from 20 stays green (%d)", s / 256);
    s = 20 * 256;
    int steps = 0;
    while (cpu_mark_band(s) != CPU_BAND_RED && steps < 60) { s = cpu_mark_smooth(s, 100, true); steps++; }
    CHECK(steps >= 4 && steps <= 15, "E: sustained 100 turns red after %d s (want 4..15)", steps);
    s = cpu_mark_smooth(50 * 256, -1, true);
    CHECK(s == 50 * 256, "E: no sample holds the average");
    s = 100 * 256;
    for (int i = 0; i < 60; i++) s = cpu_mark_smooth(s, 0, true);
    CHECK(s / 256 <= 1, "E: sustained 0 settles to ~0, got %d", s / 256);

    printf(fails ? "status_line_test: %d FAILED\n" : "status_line_test: all passed\n", fails);
    return fails ? 1 : 0;
}
