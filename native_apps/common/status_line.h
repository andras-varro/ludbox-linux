/* status_line.h — what the top bar says: which message to show, the text on
 * its right, and the CPU share behind it.
 *
 * Pure: strings and numbers in, strings and numbers out.  top_bar.c reads
 * /proc and the clock and draws; a host test drives everything here with
 * fixtures.  The CPU arithmetic is control_panel/cpu_load.c's (wall-time
 * denominator, not /proc/stat's grand total), linked in rather than copied.
 */
#ifndef STATUS_LINE_H
#define STATUS_LINE_H

#include <stdbool.h>
#include <stddef.h>
#include "control_panel/cpu_load.h"

/* What the message conditions look at.  Add a field per new condition. */
typedef struct {
    bool calibrated;     /* /etc/touch_calibration.conf exists */
    bool no_touch;       /* no touchscreen on this unit: nothing to calibrate */
    bool trial;          /* an installed update is on trial and can be kept (the launcher alone sets it) */
} StatusCtx;

/* One message: shown while active() is true; a tap or Enter on it launches
 * `exec` with `page` as its first argument (control_panel opens that page). */
typedef struct {
    bool       (*active)(const StatusCtx *ctx);
    const char  *text;
    const char  *exec;
    const char  *page;
} StatusMsg;

/* The first message in the table whose condition holds, or NULL. */
const StatusMsg *status_msg_pick(const StatusCtx *ctx);

/* A reading from the text of /proc/stat and /proc/uptime; self ticks are not
 * used here.  valid = both parsed. */
CpuSnap status_cpu_snap(const char *stat_text, const char *uptime_text);

/* Busy share over prev..cur as a whole percent 0..100 (rounded), or -1 when
 * there is no honest sample. */
int status_cpu_percent(const CpuSnap *prev, const CpuSnap *cur, unsigned clk_tck);

/* The bar's clock text: "14:05", or with h24 false "1:05 PM" (hour 0 is 12 AM, hour 12 is 12 PM).  The one 12/24 h
 * text of the status line; out-of-range values print "--:--" either way. */
int status_clock_text(char *buf, size_t n, int hour, int min, bool h24);


/* The CPU chip in the top bar: the number is the live percent, the colour a
 * smoothed one.  All integer, one step per second (the bar's sample rate). */
#define CPU_MARK_CAP        99    /* the number never has a third digit: the chip is fixed width */
#define CPU_MARK_TAU_S      4     /* smoothing time constant, seconds */
#define CPU_MARK_YELLOW_AT  60    /* smoothed percent at which green turns yellow */
#define CPU_MARK_RED_ABOVE  85    /* smoothed percent above which yellow turns red */
typedef enum { CPU_BAND_GREEN = 0, CPU_BAND_YELLOW, CPU_BAND_RED } CpuBand;

/* One EMA step, in percent x 256.  !seeded: start at pct.  pct < 0 (no sample) holds prev. */
int cpu_mark_smooth(int prev_x256, int pct, bool seeded);
/* The colour band of a smoothed value (rounded to a whole percent). */
CpuBand cpu_mark_band(int smooth_x256);
/* The number inside the chip: "--" for no sample, else 0..99 (capped), no "%". Returns the length. */
int cpu_mark_text(char *buf, size_t n, int pct);

#endif
