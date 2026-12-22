/* mon_stats.h: the ArcaMon ring boiled down to a few lines for the Ctrl+Alt+Del screen.  Pure (the load helper reads
 * two files but decides nothing): averages, peaks and the newest reading over the samples present. */
#ifndef MON_STATS_H
#define MON_STATS_H
#include "mon_ring.h"

typedef struct {
    int n;                         /* samples held (seconds, at 1 Hz) */
    int cpu_n, cpu_avg_pm, cpu_peak_pm;
    int have_mem, mem_kb;          /* newest memory in use: MemTotal - MemAvailable */
    int have_temp, temp_mc, temp_peak_mc;
} MonStats;

/* Fill *st from the ring, skipping MON_ABSENT fields.  0, or -1 for an empty ring. */
int mon_stats_compute(const MonRing *r, MonStats *st);
/* Read and parse the ring file at path; fresh means written within max_age_cs of now_cs (/proc/uptime, centiseconds).
 * 0, or -1 when the file is missing, malformed, stale or empty: "ArcaMon is not running". */
int mon_stats_from_text(const char *text, unsigned long long now_cs, unsigned long long max_age_cs, MonStats *st);
int mon_stats_load(const char *path, MonStats *st);
/* Text lines into out[i] (each of len bytes); returns the count (at most max). */
int mon_stats_format(const MonStats *st, char *out, int max, int len);
#endif
