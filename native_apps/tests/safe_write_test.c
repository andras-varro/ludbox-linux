/* Host regression: a write that may run with more privilege than the owner of the
 * directory must not follow anything planted there.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I common -o build/safe_write_test tests/safe_write_test.c common/config.c -lm && ./build/safe_write_test
 *
 * The planted thing is a symlink to a canary file at the name the old writer used
 * for its temporary file ("<path>.tmp"): fopen(.., "w") follows it and truncates the
 * canary.  Groups A and B run against any config.c (they are the pre-fix control: the
 * pre-change source fails both); C and D exercise common/safe_write.h and are compiled
 * out when the header is absent.  Fixtures live under /tmp (DrvFs reports every mode as 777) and are removed first. */
#include "config.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__has_include)
#  if __has_include("safe_write.h")
#    include "safe_write.h"
#    define HAVE_SAFE_WRITE 1
#  endif
#endif

static int failures;
static void check(const char *name, int ok) {
    printf("  %s %s\n", ok ? "ok  " : "FAIL", name);
    if (!ok) failures++;
}
static void put(const char *path, const char *s) { FILE *f = fopen(path, "w"); fputs(s, f); fclose(f); }
static int same(const char *path, const char *want) {
    char b[256] = ""; FILE *f = fopen(path, "r"); if (!f) return 0;
    if (!fgets(b, sizeof(b), f)) b[0] = 0;
    fclose(f);
    return strcmp(b, want) == 0;
}
static void fresh(void) {
    if (system("rm -rf /tmp/arca_sw_fix && mkdir -p /tmp/arca_sw_fix") != 0) exit(2);
    put("/tmp/arca_sw_fix/canary", "CANARY");
}

int main(void) {
    printf("A  file_write_atomic_* with a link planted at <path>.tmp\n");
    fresh();
    symlink("canary", "/tmp/arca_sw_fix/f.conf.tmp");
    char tmp[160];
    FILE *f = file_write_atomic_open("/tmp/arca_sw_fix/f.conf", tmp, sizeof(tmp));
    if (f) { fputs("new=1\n", f); file_write_atomic_commit(f, tmp, "/tmp/arca_sw_fix/f.conf"); }
    check("A canary unchanged", same("/tmp/arca_sw_fix/canary", "CANARY"));
    check("A the write itself still succeeds", same("/tmp/arca_sw_fix/f.conf", "new=1\n"));

    printf("B  config_save (single file) with a link planted at <path>.tmp\n");
    fresh();
    symlink("canary", "/tmp/arca_sw_fix/c.conf.tmp");
    Config cfg; config_init_path(&cfg, "/tmp/arca_sw_fix/c.conf");
    config_set(&cfg, "k", "v");
    check("B save succeeds", config_save(&cfg) == 0);
    check("B canary unchanged", same("/tmp/arca_sw_fix/canary", "CANARY"));

#ifdef HAVE_SAFE_WRITE
    printf("C  safe_write_file: link at the target name is replaced, not followed\n");
    fresh();
    symlink("canary", "/tmp/arca_sw_fix/t.conf");
    check("C write ok", safe_write_file("/tmp/arca_sw_fix/t.conf", "x=1\n", 4, 0644, SAFE_WRITE_NOFOLLOW_DIR) == 0);
    check("C canary unchanged", same("/tmp/arca_sw_fix/canary", "CANARY"));
    struct stat st;
    check("C target is now a regular file", lstat("/tmp/arca_sw_fix/t.conf", &st) == 0 && S_ISREG(st.st_mode));
    check("C content and mode", same("/tmp/arca_sw_fix/t.conf", "x=1\n") && (st.st_mode & 07777) == 0644);
    check("C no temp file left", system("test -z \"$(ls -A /tmp/arca_sw_fix | grep -v -e canary -e t.conf)\"") == 0);

    printf("D  safe_write_file: a link in place of the directory is refused with NOFOLLOW_DIR\n");
    fresh();
    mkdir("/tmp/arca_sw_fix/real", 0755);
    symlink("real", "/tmp/arca_sw_fix/dirlink");
    check("D refused", safe_write_file("/tmp/arca_sw_fix/dirlink/t.conf", "x\n", 2, 0644, SAFE_WRITE_NOFOLLOW_DIR) == -1 && (errno == ELOOP || errno == ENOTDIR));
    check("D nothing written", access("/tmp/arca_sw_fix/real/t.conf", F_OK) != 0);
    check("D without the flag it is followed (control)", safe_write_file("/tmp/arca_sw_fix/dirlink/t.conf", "x\n", 2, 0644, 0) == 0);
    printf("E  safe_write_file: a directory at the target name fails and leaves no temp file\n");
    fresh();
    mkdir("/tmp/arca_sw_fix/dirtarget", 0755);
    check("E refused", safe_write_file("/tmp/arca_sw_fix/dirtarget", "x", 1, 0644, 0) == -1);
    check("E no temp file left", system("test -z \"$(ls -A /tmp/arca_sw_fix | grep -v -e canary -e dirtarget)\"") == 0);
#endif
    (void)system("rm -rf /tmp/arca_sw_fix");
    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
