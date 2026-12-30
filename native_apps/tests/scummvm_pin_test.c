/* Host test for common/scummvm_pin.h and the pinned-ScummVM rule of app_manifest_target_gone_ini.
 *   cd native_apps && gcc -Wall -Wextra -I common -o /tmp/scummvm_pin_test tests/scummvm_pin_test.c && /tmp/scummvm_pin_test
 *
 *   A  names: the stem is stable per target, differs between targets; unsafe target names are refused
 *   B  write: wrapper (executable, execs scummvm with the target), icon, manifest (shortcut, target=scummvm:<t>, args=none)
 *   C  icon: given pixels become a P6 file; none given copies the fallback; neither is a refusal that leaves nothing behind
 *   D  exists/remove: the pin's existence is the state; remove deletes the three files and nothing else
 *   E  target gone: a pin whose target is not a [section] of the ini is gone; present is not; a plain shortcut keeps the file rule
 *   N  negative controls: a title with a newline, a missing ini, a prefix match ("[foo]" is not "[foobar]")
 */
#define ARCA_HOME_TEST_OVERRIDE 1
#include "app_manifest.h"
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef PIN_STUB   /* the failing first run: the pin calls do nothing */
#define scummvm_pin_target_ok(t) ((void)(t), false)
#define scummvm_pin_write(d, t, n, s, r, w, h, f) ((void)(d), (void)(t), (void)(n), (void)(s), (void)(r), (void)(w), (void)(h), (void)(f), -1)
#define scummvm_pin_exists(d, t) ((void)(d), (void)(t), false)
#define scummvm_pin_remove(d, t) ((void)(d), (void)(t), -1)
#define scummvm_pin_dir(o, c) ((void)(o), (void)(c), -1)
#define APP_GONE(m, ini) false
#else
#define APP_GONE(m, ini) app_manifest_target_gone_ini((m), (ini))
#endif

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static char *slurp(const char *p) {
    static char buf[4096];
    FILE *f = fopen(p, "rb");
    size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
    if (f) fclose(f);
    buf[n] = '\0';
    return f ? buf : NULL;
}

int main(void) {
    char dir[] = "/tmp/pintestXXXXXX";
    if (!mkdtemp(dir)) { printf("mkdtemp failed\n"); return 2; }
    char p[600], ini[600], fb[600];

    /* A */
    char s1[48], s2[48], s3[48];
    scummvm_pin_stem(s1, sizeof s1, "pirate");
    scummvm_pin_stem(s2, sizeof s2, "pirate");
    scummvm_pin_stem(s3, sizeof s3, "pirate2");
    CHECK(strcmp(s1, s2) == 0 && strcmp(s1, s3) != 0 && strncmp(s1, "sc-scummvm-", 11) == 0);
    CHECK(scummvm_pin_target_ok("sky-cd.1") && !scummvm_pin_target_ok("a b") && !scummvm_pin_target_ok("a'b") && !scummvm_pin_target_ok(""));

    /* B + C: pixels */
    unsigned char px[4 * 4 * 3];
    memset(px, 200, sizeof px);
    CHECK(scummvm_pin_write(dir, "pirate", "Pirate Adventure", "/opt/games/scummvm", px, 4, 4, NULL) == 0);
    scummvm_pin__path(p, sizeof p, dir, "pirate", "sh");
    CHECK(slurp(p) && strcmp(slurp(p), "#!/bin/sh\nexport ARCA_SVM_DIRECT=1\nexec '/opt/games/scummvm' 'pirate'\n") == 0);
    struct stat st;
    CHECK(stat(p, &st) == 0 && (st.st_mode & 0100));
    scummvm_pin__path(p, sizeof p, dir, "pirate", "ppm");
    CHECK(slurp(p) && strncmp(slurp(p), "P6\n4 4\n255\n", 11) == 0);
    scummvm_pin__path(p, sizeof p, dir, "pirate", "app");
    AppManifest m;
    CHECK(app_manifest__load(p, &m, true) == 0 || app_manifest_load(p, &m) == 0);
    CHECK(strcmp(m.name, "Pirate Adventure") == 0 && m.shortcut && m.args == ARG_NONE);
    CHECK(strcmp(m.target, "scummvm:pirate") == 0 && strstr(m.exec_path, ".sh") && strstr(m.icon_path, ".ppm"));

    /* D */
    CHECK(scummvm_pin_exists(dir, "pirate") && !scummvm_pin_exists(dir, "pirate2"));
    CHECK(scummvm_pin_write(dir, "other", "Other", "/opt/games/scummvm", px, 4, 4, NULL) == 0);
    CHECK(scummvm_pin_remove(dir, "pirate") == 0 && !scummvm_pin_exists(dir, "pirate"));
    scummvm_pin__path(p, sizeof p, dir, "pirate", "sh"); CHECK(access(p, F_OK) != 0);
    scummvm_pin__path(p, sizeof p, dir, "pirate", "ppm"); CHECK(access(p, F_OK) != 0);
    CHECK(scummvm_pin_exists(dir, "other"));
    CHECK(scummvm_pin_remove(dir, "never-pinned") == 0);

    /* C: fallback copy, and refusals */
    snprintf(fb, sizeof fb, "%s/fallback.ppm", dir);
    FILE *f = fopen(fb, "wb"); fputs("P6\n1 1\n255\nabc", f); fclose(f);
    CHECK(scummvm_pin_write(dir, "noicon", "No Icon", "/opt/games/scummvm", NULL, 0, 0, fb) == 0);
    scummvm_pin__path(p, sizeof p, dir, "noicon", "ppm");
    CHECK(slurp(p) && strcmp(slurp(p), "P6\n1 1\n255\nabc") == 0);
    CHECK(scummvm_pin_write(dir, "bad", "Bad", "/opt/games/scummvm", NULL, 0, 0, NULL) != 0 && !scummvm_pin_exists(dir, "bad"));
    scummvm_pin__path(p, sizeof p, dir, "bad", "sh"); CHECK(access(p, F_OK) != 0);
    CHECK(scummvm_pin_write(dir, "nl", "two\nlines", "/opt/games/scummvm", px, 4, 4, NULL) != 0 && !scummvm_pin_exists(dir, "nl"));

    /* E */
    snprintf(ini, sizeof ini, "%s/scummvm.ini", dir);
    f = fopen(ini, "w"); fputs("[scummvm]\nx=1\n\n[foobar]\npath=/x\r\n[sky]\r\n", f); fclose(f);
    memset(&m, 0, sizeof m);
    m.shortcut = true;
    snprintf(m.target, sizeof m.target, "scummvm:foobar");
    CHECK(!APP_GONE(&m, ini));
    snprintf(m.target, sizeof m.target, "scummvm:sky");
    CHECK(!APP_GONE(&m, ini));
    snprintf(m.target, sizeof m.target, "scummvm:foo");
    CHECK(APP_GONE(&m, ini));
    snprintf(m.target, sizeof m.target, "scummvm:foobar");
    CHECK(APP_GONE(&m, "/nonexistent/scummvm.ini"));
    snprintf(m.target, sizeof m.target, "/nonexistent/rom");
    CHECK(APP_GONE(&m, ini));
    snprintf(m.target, sizeof m.target, "%.250s", ini);
    CHECK(!APP_GONE(&m, ini));
    m.shortcut = false;
    snprintf(m.target, sizeof m.target, "scummvm:foo");
    CHECK(!APP_GONE(&m, ini));

    /* F: the dir is the PROFILE's, created when missing, even while the account has a launcher dir of its own */
    {
        char home[300], pf[300], d1[600], acct[600], want[700];
        snprintf(home, sizeof home, "%s/home", dir);
        snprintf(pf, sizeof pf, "%s/profile", dir);
        snprintf(acct, sizeof acct, "%s/.config/arca/launcher/apps", home);
        arca_mkdirs(acct);
        f = fopen(pf, "w"); fputs("p2\n", f); fclose(f);
        setenv("ARCA_TEST_HOME", home, 1);
        setenv("ARCA_TEST_PROFILE_FILE", pf, 1);
        snprintf(want, sizeof want, "%s/profiles/p2/.config/arca/launcher/apps", home);
        CHECK(scummvm_pin_dir(d1, sizeof d1) == 0 && strcmp(d1, want) == 0 && access(want, F_OK) == 0);
        unlink(pf);   /* no profile: the account's dir */
        CHECK(scummvm_pin_dir(d1, sizeof d1) == 0 && strcmp(d1, acct) == 0);
    }

    char cmd[700];
    snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
    if (system(cmd) != 0) printf("cleanup failed\n");
    printf(fails ? "scummvm_pin_test: %d FAIL\n" : "scummvm_pin_test: PASS\n", fails);
    return fails ? 1 : 0;
}
