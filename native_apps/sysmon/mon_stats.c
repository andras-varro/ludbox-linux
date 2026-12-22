/* mon_stats.c: see mon_stats.h. */
#include "mon_stats.h"
#include <stdio.h>
#include <string.h>

int mon_stats_compute(const MonRing *r, MonStats *st)
{
    memset(st, 0, sizeof *st);
    if (r->count <= 0) return -1;
    long long sum = 0;
    for (int i = 0; i < r->count; i++) {
        const MonSample *s = mon_ring_get(r, i);
        if (!s) continue;
        st->n++;
        if (s->cpu_pm != MON_ABSENT) {
            sum += s->cpu_pm; st->cpu_n++;
            if (s->cpu_pm > st->cpu_peak_pm) st->cpu_peak_pm = s->cpu_pm;
        }
        if (s->mem_kb != MON_ABSENT) { st->have_mem = 1; st->mem_kb = s->mem_kb; }
        if (s->temp_mc != MON_ABSENT) {
            if (!st->have_temp || s->temp_mc > st->temp_peak_mc) st->temp_peak_mc = s->temp_mc;
            st->have_temp = 1; st->temp_mc = s->temp_mc;
        }
    }
    if (st->cpu_n) st->cpu_avg_pm = (int)(sum / st->cpu_n);
    return 0;
}

int mon_stats_from_text(const char *text, unsigned long long now_cs, unsigned long long max_age_cs, MonStats *st)
{
    static MonRing ring;
    unsigned long long wall = 0; unsigned flags = 0;
    memset(st, 0, sizeof *st);
    if (!text || mon_ring_parse(text, &ring, &wall, &flags) != 0) return -1;
    if (!mon_ring_fresh(wall, now_cs, max_age_cs)) return -1;
    return mon_stats_compute(&ring, st);
}

int mon_stats_load(const char *path, MonStats *st)
{
    static char text[MON_RING_TEXT_MAX + 1];
    memset(st, 0, sizeof *st);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    size_t n = fread(text, 1, MON_RING_TEXT_MAX, f);
    fclose(f);
    text[n] = '\0';
    double up = 0;
    f = fopen("/proc/uptime", "r");
    if (!f) return -1;
    int ok = fscanf(f, "%lf", &up) == 1;
    fclose(f);
    if (!ok) return -1;
    return mon_stats_from_text(text, (unsigned long long)(up * 100.0), 500, st);
}

int mon_stats_format(const MonStats *st, char *out, int max, int len)
{
    int k = 0;
    if (k < max) { snprintf(out + (size_t)k * len, len, "Last %d seconds", st->n); k++; }
    if (k < max) {
        if (st->cpu_n) snprintf(out + (size_t)k * len, len, "CPU        average %d.%d%%   peak %d.%d%%",
                                st->cpu_avg_pm / 10, st->cpu_avg_pm % 10, st->cpu_peak_pm / 10, st->cpu_peak_pm % 10);
        else snprintf(out + (size_t)k * len, len, "CPU        no reading");
        k++;
    }
    if (k < max) {
        if (st->have_mem) snprintf(out + (size_t)k * len, len, "Memory     %d MB in use", st->mem_kb / 1024);
        else snprintf(out + (size_t)k * len, len, "Memory     no reading");
        k++;
    }
    if (k < max) {
        if (st->have_temp) snprintf(out + (size_t)k * len, len, "Temp       now %d.%d C   peak %d.%d C",
                                    st->temp_mc / 1000, (st->temp_mc % 1000) / 100,
                                    st->temp_peak_mc / 1000, (st->temp_peak_mc % 1000) / 100);
        else snprintf(out + (size_t)k * len, len, "Temp       no reading");
        k++;
    }
    return k;
}
