/* mon_stats_test: ring -> stats lines. */
#include <stdio.h>
#include <string.h>
#include "sysmon/mon_stats.h"
static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)
int main(void)
{
    static MonRing r; MonStats st;
    mon_ring_clear(&r);
    CHECK(mon_stats_compute(&r, &st) == -1, "empty ring refused");
    MonSample a[] = { { MON_ABSENT, 1000000, MON_ABSENT }, { 100, 2048000, 40000 }, { 300, MON_ABSENT, 55500 }, { MON_ABSENT, 3072000, 50000 } };
    for (int i = 0; i < 4; i++) mon_ring_push(&r, &a[i]);
    CHECK(mon_stats_compute(&r, &st) == 0 && st.n == 4, "four samples");
    CHECK(st.cpu_n == 2 && st.cpu_avg_pm == 200 && st.cpu_peak_pm == 300, "cpu average and peak skip absent");
    CHECK(st.have_mem && st.mem_kb == 3072000, "memory is the newest present reading");
    CHECK(st.have_temp && st.temp_mc == 50000 && st.temp_peak_mc == 55500, "temperature now and peak");
    char out[8][96];
    CHECK(mon_stats_format(&st, &out[0][0], 8, 96) == 4 && strstr(out[1], "average 20.0%") && strstr(out[1], "peak 30.0%"), "cpu line");
    CHECK(strstr(out[2], "3000 MB") && strstr(out[3], "peak 55.5 C"), "memory and temp lines");
    char text[MON_RING_TEXT_MAX];
    CHECK(mon_ring_format(&r, 1000, 0, text, sizeof text) > 0, "format ring");
    CHECK(mon_stats_from_text(text, 1100, 500, &st) == 0 && st.n == 4, "fresh ring accepted");
    CHECK(mon_stats_from_text(text, 5000, 500, &st) == -1, "stale ring refused");
    CHECK(mon_stats_from_text("garbage", 1000, 500, &st) == -1 && mon_stats_from_text(NULL, 1000, 500, &st) == -1, "malformed ring refused");
    mon_ring_clear(&r);
    for (int i = 0; i < 200; i++) { MonSample s = { 10, 1024, 30000 }; mon_ring_push(&r, &s); }
    CHECK(mon_stats_compute(&r, &st) == 0 && st.n == MON_RING_N, "ring caps at 120 samples");
    printf(fails ? "mon_stats_test: %d FAILED\n" : "mon_stats_test: all passed\n", fails);
    return fails != 0;
}
