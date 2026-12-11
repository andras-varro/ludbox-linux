/* status_line.c — see status_line.h. */
#include "common/status_line.h"
#include "common/hour12.h"
#include <stdio.h>

static bool not_calibrated(const StatusCtx *ctx) { return !ctx->calibrated && !ctx->no_touch; }
static bool update_trial_msg(const StatusCtx *ctx) { return ctx->trial; }

/* The message table: first active entry wins, so order is priority.  Without
 * a calibration file the raw touch mapping is uncorrected, and the touch wizard
 * lives on control_panel's Input page. */
static const StatusMsg messages[] = {
    { not_calibrated, "NOT CALIBRATED", "/opt/games/control_panel", "input" },
    /* An empty exec is a sentinel: the launcher opens its power dialog (Keep) instead of running anything. */
    { update_trial_msg, "UPDATE ON TRIAL: KEEP IT FROM THE POWER MENU", "", NULL },
};

const StatusMsg *status_msg_pick(const StatusCtx *ctx) {
    for (size_t i = 0; i < sizeof(messages) / sizeof(messages[0]); i++)
        if (messages[i].active(ctx)) return &messages[i];
    return NULL;
}

CpuSnap status_cpu_snap(const char *stat_text, const char *uptime_text) {
    CpuSnap s = { 0, 0, 0, 0, 0 };
    if (stat_text && uptime_text &&
        cpu_parse_stat(stat_text, &s.busy) == 0 &&
        cpu_parse_uptime(uptime_text, &s.wall_cs) == 0)
        s.valid = 1;
    s.ncpu = stat_text ? cpu_count_cores(stat_text) : 0;
    return s;
}

int status_cpu_percent(const CpuSnap *prev, const CpuSnap *cur, unsigned clk_tck) {
    int others = 0, self = 0;
    if (cpu_share(prev, cur, clk_tck, &others, &self) != 0) return -1;
    return (others + self + 5) / 10;      /* permille -> rounded percent */
}

int status_clock_text(char *buf, size_t n, int hour, int min, bool h24) {
    if (n == 0) return 0;
    int w;
    if (hour < 0 || hour > 23 || min < 0 || min > 59) w = snprintf(buf, n, "--:--");
    else if (h24) w = snprintf(buf, n, "%02d:%02d", hour, min);
    else w = snprintf(buf, n, "%d:%02d %s", hour12_of(hour), min, hour12_ampm(hour));
    if (w < 0) { buf[0] = '\0'; return 0; }
    return (size_t)w >= n ? (int)n - 1 : w;
}

int cpu_mark_smooth(int prev_x256, int pct, bool seeded) {
    if (pct < 0) return prev_x256;                 /* no honest sample: hold */
    if (pct > 100) pct = 100;
    int target = pct * 256;
    if (!seeded) return target;
    return prev_x256 + (target - prev_x256) / CPU_MARK_TAU_S;   /* one step per second */
}

CpuBand cpu_mark_band(int smooth_x256) {
    int p = (smooth_x256 + 128) / 256;
    return p < CPU_MARK_YELLOW_AT ? CPU_BAND_GREEN : p <= CPU_MARK_RED_ABOVE ? CPU_BAND_YELLOW : CPU_BAND_RED;
}

int cpu_mark_text(char *buf, size_t n, int pct) {
    if (n == 0) return 0;
    int w;
    if (pct < 0) w = snprintf(buf, n, "--");
    else w = snprintf(buf, n, "%d", pct > CPU_MARK_CAP ? CPU_MARK_CAP : pct);
    if (w < 0) { buf[0] = '\0'; return 0; }
    return (size_t)w >= n ? (int)n - 1 : w;
}
