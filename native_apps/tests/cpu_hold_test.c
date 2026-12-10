/* Host regression for common/cpu_hold.c, against a fake cpufreq tree.
 *
 *   cd native_apps && gcc -Wall -Wextra -I common -o build/cpu_hold_test \
 *       tests/cpu_hold_test.c common/cpu_hold.c && ./build/cpu_hold_test
 *
 *   A  hold writes "performance" on every policy and release puts each policy's own
 *      original governor back (the two policies start different)
 *   B  a second hold while held does not save "performance" as the original
 *   C  release with nothing held writes nothing
 *   D  a missing directory is a no-op for all four calls
 *   E  reset moves a stranded "performance" to ondemand, leaves other governors,
 *      and leaves a policy whose available list lacks ondemand (also "ondemandx" is no match) */
#define _GNU_SOURCE
#include "cpu_hold.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static char base[200];

static void put(const char *pol, const char *node, const char *v)
{
    char p[300]; snprintf(p, sizeof p, "%s/%s/%s", base, pol, node);
    FILE *f = fopen(p, "w"); if (!f) { perror(p); exit(2); }
    fputs(v, f); fclose(f);
}
static void mk(const char *pol, const char *gov, const char *avail)
{
    char d[300]; snprintf(d, sizeof d, "%s/%s", base, pol); mkdir(d, 0755);
    put(pol, "scaling_governor", gov); put(pol, "scaling_available_governors", avail);
}
static const char *gov(const char *pol)
{
    static char b[64]; char p[300]; snprintf(p, sizeof p, "%s/%s/scaling_governor", base, pol);
    FILE *f = fopen(p, "r"); b[0] = 0;
    if (f) { if (fgets(b, sizeof b, f)) b[strcspn(b, "\n")] = 0; fclose(f); }
    return b;
}

int main(void)
{
    snprintf(base, sizeof base, "%s/cpu_hold_test_XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(base)) { perror("mkdtemp"); return 2; }
    cpu_hold_set_root(base);
    mk("policy0", "ondemand\n", "conservative ondemand performance\n");
    mk("policy4", "powersave\n", "powersave performance\n");

    cpu_hold_max();
    CHECK(cpu_hold_active(), "A: not active after hold");
    CHECK(!strcmp(gov("policy0"), "performance"), "A: policy0 is '%s'", gov("policy0"));
    CHECK(!strcmp(gov("policy4"), "performance"), "A: policy4 is '%s'", gov("policy4"));
    cpu_hold_max();                                   /* B */
    cpu_hold_release();
    CHECK(!cpu_hold_active(), "A: still active after release");
    CHECK(!strcmp(gov("policy0"), "ondemand"), "A/B: policy0 restored to '%s'", gov("policy0"));
    CHECK(!strcmp(gov("policy4"), "powersave"), "A/B: policy4 restored to '%s'", gov("policy4"));

    put("policy0", "scaling_governor", "schedutil\n");   /* C: release unheld must not touch */
    cpu_hold_release();
    CHECK(!strcmp(gov("policy0"), "schedutil"), "C: release without hold wrote '%s'", gov("policy0"));

    mk("policy1", "performance\n", "ondemandx performance\n");   /* E */
    put("policy0", "scaling_governor", "performance\n");
    put("policy4", "scaling_governor", "conservative\n");
    cpu_hold_reset();
    CHECK(!strcmp(gov("policy0"), "ondemand"), "E: stranded performance became '%s'", gov("policy0"));
    CHECK(!strcmp(gov("policy4"), "conservative"), "E: other governor changed to '%s'", gov("policy4"));
    CHECK(!strcmp(gov("policy1"), "performance"), "E: no-ondemand policy changed to '%s'", gov("policy1"));

    char nope[260]; snprintf(nope, sizeof nope, "%s/absent", base);   /* D */
    cpu_hold_set_root(nope);
    cpu_hold_max(); CHECK(!cpu_hold_active(), "D: active with no cpufreq");
    cpu_hold_release(); cpu_hold_reset();

    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", base); if (system(cmd)) {}
    printf(fails ? "cpu_hold_test: %d FAILED\n" : "cpu_hold_test: all passed\n", fails);
    return fails ? 1 : 0;
}
