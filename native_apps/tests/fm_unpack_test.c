/* Host regression for the archive unpack module (file_manager/fm_unpack.c).
 *
 *   cd native_apps && gcc -Wall -Wextra -I. -o build/fm_unpack_test tests/fm_unpack_test.c \
 *       file_manager/fm_core.c file_manager/fm_unpack.c && ./build/fm_unpack_test
 *
 * Real child processes (tar, gzip, gunzip, bsdtar when present) in a mkdtemp folder:
 *   1 tar unpacks, content equal      2 tgz unpacks      3 unsafe member refused, dest absent
 *   4 garbage .tar fails, dest absent 5 cancel removes dest, no child left   6 .gz gives one file
 *   7 .7z, .tar.xz and .tar.bz2 unpack through bsdtar, an existing file is kept   8 unsafe member in a bsdtar archive refused
 *   9 bsdtar missing: the error names it, dest absent */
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


    /* 7: what only bsdtar reads.  Needs bsdtar, and 7za (or 7z) to make the .7z fixture. */
    if (!have("bsdtar") || !have("xz") || !have("bzip2")) printf("SKIP cases 7-8: bsdtar, xz or bzip2 missing\n");
    else {
        const char *sz = have("7za") ? "7za" : have("7z") ? "7z" : NULL;
        snprintf(c, sizeof c, "cd %s && mkdir -p s7/sub && echo seven >s7/a.txt && echo deep >s7/sub/b.txt && "
                 "tar -cf t7.tar -C s7 . && xz -c t7.tar >t7.tar.xz && bzip2 -c t7.tar >t7.tar.bz2 && "
                 "tar -cf dup.tar -C s7 a.txt && echo later >s7/a.txt && tar -rf dup.tar -C s7 a.txt && xz -c dup.tar >dup.tar.xz", root);
        CHECK(system(c) == 0, "fixture");
        if (sz) {
            snprintf(c, sizeof c, "cd %s && %s a -bd t7.7z s7 >/dev/null", root, sz);
            CHECK(system(c) == 0, "7z fixture");
            CHECK(run(&u, "t7.7z", "t7z") == FMU_DONE, "7z done: %s", u.err);
            CHECK(fmu_kind(&u) == FM_ARC_BSD, "kind bsd");
            snprintf(p, sizeof p, "%s/t7z/s7/sub/b.txt", root);
            CHECK(exists(p), "7z member");
        } else printf("SKIP the .7z case: no 7za or 7z to make a fixture\n");
        CHECK(run(&u, "t7.tar.xz", "t7x") == FMU_DONE, "tar.xz done: %s", u.err);
        snprintf(p, sizeof p, "%s/t7x/sub/b.txt", root);
        CHECK(exists(p), "tar.xz member");
        CHECK(run(&u, "t7.tar.bz2", "t7b") == FMU_DONE, "tar.bz2 done: %s", u.err);
        snprintf(p, sizeof p, "%s/t7b/a.txt", root);
        CHECK(exists(p), "tar.bz2 member");
        /* a name twice in one archive: the first stays (the no-overwrite rule, as unzip -n) */
        CHECK(run(&u, "dup.tar.xz", "dup") == FMU_DONE, "dup done: %s", u.err);
        snprintf(p, sizeof p, "%s/dup/a.txt", root);
        f = fopen(p, "r"); b[0] = 0;
        if (f) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
        CHECK(strcmp(b, "seven\n") == 0, "first member kept, got '%s'", b);
        /* 8: a .. member */
        snprintf(c, sizeof c, "cd %s && echo x >evil.txt && tar -cf e8.tar -P --transform='s,^evil.txt,../evil.txt,' evil.txt 2>/dev/null && xz -c e8.tar >e8.tar.xz", root);
        if (system(c) != 0) printf("SKIP case 8: tar cannot make a .. member\n");
        else {
            CHECK(run(&u, "e8.tar.xz", "e8") == FMU_FAIL, "unsafe bsdtar member must fail");
            CHECK(strstr(u.err, "UNSAFE ARCHIVE") != NULL, "err '%s'", u.err);
            snprintf(p, sizeof p, "%s/e8", root);
            CHECK(!exists(p), "dest absent");
        }
    }

    /* 9: no bsdtar on the unit: the sentence says so, and nothing is left behind */
    snprintf(c, sizeof c, "cd %s && echo notreal >m9.7z", root);
    CHECK(system(c) == 0, "fixture");
    {
        char *old = getenv("PATH") ? strdup(getenv("PATH")) : NULL;
        setenv("PATH", "/nonexistent", 1);
        FmuState s9 = run(&u, "m9.7z", "m9");
        if (old) { setenv("PATH", old, 1); free(old); }
        CHECK(s9 == FMU_FAIL, "missing bsdtar fails");
        CHECK(strstr(u.err, "BSDTAR IS MISSING") != NULL, "err '%s'", u.err);
        snprintf(p, sizeof p, "%s/m9", root);
        CHECK(!exists(p), "dest absent");
    }
    snprintf(c, sizeof c, "rm -rf %s", root); if (system(c)) {}
    {   /* 10 the progress line: one wording for Files and the Retro picker */
        FmUnpack t;
        char line[64];
        memset(&t, 0, sizeof t);
        t.phase = 2; t.kind = FM_ARC_ZIP; t.pct = 42; t.count = 120;
        fmu_progress_text(&t, line, sizeof line);
        CHECK(strcmp(line, "42%  120 FILES SO FAR") == 0, "progress line with a percentage: '%s'", line);
        t.phase = 1;
        fmu_progress_text(&t, line, sizeof line);
        CHECK(strcmp(line, "120 FILES SO FAR") == 0, "progress line while listing: '%s'", line);
    }
    printf("fm_unpack_test: %d checks, %d failed\n", runs, fails);
    return fails ? 1 : 0;
}
