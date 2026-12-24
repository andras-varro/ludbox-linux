/* Host regression for the archive unpack module (file_manager/fm_unpack.c).
 *
 *   cd native_apps && gcc -Wall -Wextra -I. -o build/fm_unpack_test tests/fm_unpack_test.c \
 *       file_manager/fm_core.c file_manager/fm_unpack.c && ./build/fm_unpack_test
 *
 * Real child processes (tar, gzip, gunzip) in a mkdtemp folder:
 *   1 tar unpacks, content equal      2 tgz unpacks      3 unsafe member refused, dest absent
 *   4 garbage .tar fails, dest absent 5 cancel removes dest, no child left   6 .gz gives one file */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "file_manager/fm_core.h"
#include "file_manager/fm_unpack.h"

static int fails, runs;
#define CHECK(c, ...) do { runs++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static char root[256];
static int exists(const char *p) { struct stat st; return lstat(p, &st) == 0; }
static int have(const char *tool) { char c[128]; snprintf(c, sizeof c, "command -v %s >/dev/null 2>&1", tool); return system(c) == 0; }

static uint32_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u); }

/* runs one unpack to the end; returns the final state (FMU_RUN on timeout) */
static FmuState run(FmUnpack *u, const char *arc, const char *destname) {
    char src[512], dest[512];
    snprintf(src, sizeof src, "%s/%s", root, arc);
    snprintf(dest, sizeof dest, "%s/%s", root, destname);
    if (fmu_start(u, src, arc, dest, root, destname) < 0) return FMU_FAIL;
    uint32_t t0 = now_ms();
    FmuState s;
    while ((s = fmu_step(u, now_ms())) == FMU_RUN) {
        if (now_ms() - t0 > 20000) { fmu_cancel(u); return FMU_RUN; }
        usleep(2000);
    }
    return s;
}

int main(void) {
    snprintf(root, sizeof root, "/tmp/fmu_test.XXXXXX");
    if (!mkdtemp(root)) { perror("mkdtemp"); return 1; }
    if (!have("tar") || !have("gzip") || !have("gunzip")) { printf("SKIP: tar/gzip missing\n"); return 0; }
    char c[1024], p[600];
    FmUnpack u;

    /* 1 */
    snprintf(c, sizeof c, "cd %s && mkdir -p src/sub && echo one >src/a.txt && echo two >src/sub/b.txt && tar -cf t1.tar -C src . && tar -cf - -C src . | gzip -c >t2.tgz", root);
    CHECK(system(c) == 0, "fixture");
    memset(&u, 0xAA, sizeof u);
    CHECK(run(&u, "t1.tar", "t1") == FMU_DONE, "tar done: %s", u.err);
    snprintf(p, sizeof p, "%s/t1/sub/b.txt", root);
    FILE *f = fopen(p, "r"); char b[16] = "";
    if (f) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
    CHECK(strcmp(b, "two\n") == 0, "content '%s'", b);

    /* 2 */
    CHECK(run(&u, "t2.tgz", "t2") == FMU_DONE, "tgz done: %s", u.err);
    snprintf(p, sizeof p, "%s/t2/a.txt", root);
    CHECK(exists(p), "tgz member");
    CHECK(fmu_kind(&u) == FM_ARC_TGZ, "kind tgz");

    /* 3: a member with .. (GNU tar --transform, or -P with an absolute name) */
    snprintf(c, sizeof c, "cd %s && echo x >evil.txt && tar -cf t3.tar -P --transform='s,^evil.txt,../evil.txt,' evil.txt 2>/dev/null", root);
    if (system(c) != 0) printf("SKIP case 3: tar cannot make a .. member\n");
    else {
        CHECK(run(&u, "t3.tar", "t3") == FMU_FAIL, "unsafe must fail");
        CHECK(strstr(u.err, "UNSAFE ARCHIVE") != NULL, "err '%s'", u.err);
        snprintf(p, sizeof p, "%s/t3", root);
        CHECK(!exists(p), "dest absent");
    }

    /* 4 */
    snprintf(c, sizeof c, "cd %s && echo garbage >x.tar", root);
    CHECK(system(c) == 0, "fixture");
    CHECK(run(&u, "x.tar", "x") == FMU_FAIL, "garbage fails");
    snprintf(p, sizeof p, "%s/x", root);
    CHECK(!exists(p), "dest absent");

    /* 5: cancel mid-extraction (a 60 MB member, so the child is still writing) */
    snprintf(c, sizeof c, "cd %s && mkdir big && dd if=/dev/zero of=big/z bs=1M count=60 2>/dev/null && tar -cf t5.tar big", root);
    CHECK(system(c) == 0, "fixture");
    snprintf(c, sizeof c, "%s/t5.tar", root); snprintf(p, sizeof p, "%s/t5", root);
    CHECK(fmu_start(&u, c, "t5.tar", p, root, "t5") == 0, "start");
    for (int i = 0; i < 3000 && fmu_phase(&u) != 2; i++) { if (fmu_step(&u, now_ms()) != FMU_RUN) break; usleep(1000); }
    CHECK(fmu_phase(&u) == 2, "reached extracting");
    fmu_cancel(&u);
    CHECK(!exists(p), "cancel removed dest");
    CHECK(waitpid(-1, NULL, WNOHANG) < 0 && errno == ECHILD, "no child left");

    /* 6 */
    snprintf(c, sizeof c, "cd %s && echo hello >g.txt && gzip -c g.txt >g.txt.gz", root);
    CHECK(system(c) == 0, "fixture");
    CHECK(run(&u, "g.txt.gz", "g") == FMU_DONE, "gz done: %s", u.err);
    snprintf(p, sizeof p, "%s/g/g.txt", root);
    CHECK(exists(p), "gz file");

    snprintf(c, sizeof c, "rm -rf %s", root); if (system(c)) {}
    printf("fm_unpack_test: %d checks, %d failed\n", runs, fails);
    return fails ? 1 : 0;
}
