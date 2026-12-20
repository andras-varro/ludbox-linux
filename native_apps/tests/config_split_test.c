/* Host regression: the default config store is two files split by who acts on a key.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I common -o build/config_split_test tests/config_split_test.c common/config.c -lm && ./build/config_split_test
 *
 * Rule under test: root never trusts a file the user can write, so a system-class key
 * (wifi, screen_mirror, remote_tap, ...) found in the USER file is ignored, a non-root
 * save never writes the system file, and an unclassified key is system.  A unit from
 * before the split has one legacy file that supplies whichever half has no file yet.
 * The user path comes from $HOME for an ordinary user; run as root the test skips,
 * because root's path comes from passwd and would be the real one. */
#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define D "/tmp/arca_cs_fix"
static int failures;
static void check(const char *name, int ok) {
    printf("  %s %s\n", ok ? "ok  " : "FAIL", name);
    if (!ok) failures++;
}
static void put(const char *path, const char *s) {
    char cmd[256]; snprintf(cmd, sizeof(cmd), "mkdir -p \"$(dirname %s)\"", path);
    if (system(cmd) != 0) exit(2);
    FILE *f = fopen(path, "w"); fputs(s, f); fclose(f);
}
static int has(const char *path, const char *needle) {
    char buf[2048] = ""; FILE *f = fopen(path, "r"); if (!f) return 0;
    size_t n = fread(buf, 1, sizeof(buf) - 1, f); buf[n] = 0; fclose(f);
    return strstr(buf, needle) != NULL;
}
static void fresh(void) {
    if (system("rm -rf " D) != 0) exit(2);
    setenv("HOME", D "/home", 1);
    config_set_paths(D "/etc/system.conf", D "/legacy.conf");
}
#define USERF D "/home/.config/arca/arca_config.conf"
#define SYSF  D "/etc/system.conf"

static int hook_calls; static char hook_key[64];
static int hook_ok(const char *k, const char *v) { (void)v; hook_calls++; snprintf(hook_key, sizeof(hook_key), "%s", k); return 0; }

int main(void) {
    if (geteuid() == 0) { printf("skipped: config_split_test needs a non-root user\n"); return 0; }
    Config c;

    printf("A  classification\n");
    check("A wifi is system", config_key_is_system("wifi"));
    check("A screen_mirror_control is system", config_key_is_system("screen_mirror_control"));
    check("A remote_tap is system", config_key_is_system("remote_tap"));
    check("A audio_enabled is user", !config_key_is_system("audio_enabled"));
    check("A slot_p2 (family) is user", !config_key_is_system("slot_p2"));
    check("A an unclassified key is system", config_key_is_system("some_new_key"));
    check("A usb_pcm (audio) stays user although usb_ is a system prefix elsewhere", !config_key_is_system("usb_pcm"));

    printf("B  a system key in the user file is ignored\n");
    fresh();
    put(USERF, "wifi=on\naudio_enabled=0\n");
    put(SYSF, "wifi=off\n");
    config_init(&c); check("B load ok", config_load(&c) == 0);
    check("B system file wins", strcmp(config_get(&c, "wifi", "?"), "off") == 0);
    check("B user key read", strcmp(config_get(&c, "audio_enabled", "?"), "0") == 0);
    put(SYSF, "# nothing\n");
    config_init(&c); config_load(&c);
    check("B planted wifi=on is not honoured when the system file lacks it", strcmp(config_get(&c, "wifi", "?"), "?") == 0);

    printf("C  legacy file supplies the half that has no file\n");
    fresh();
    put(D "/legacy.conf", "wifi=on\naudio_enabled=0\n");
    config_init(&c); check("C load ok", config_load(&c) == 0);
    check("C both from legacy", strcmp(config_get(&c, "wifi", "?"), "on") == 0 && strcmp(config_get(&c, "audio_enabled", "?"), "0") == 0);
    put(SYSF, "wifi=off\n");
    config_init(&c); config_load(&c);
    check("C system file present: legacy no longer supplies system keys", strcmp(config_get(&c, "wifi", "?"), "off") == 0);
    check("C user half still from legacy", strcmp(config_get(&c, "audio_enabled", "?"), "0") == 0);
    fresh();
    config_init(&c); check("C nothing anywhere is -1", config_load(&c) == -1);

    printf("D  save as an ordinary user\n");
    fresh();
    put(D "/legacy.conf", "wifi=on\n");
    config_init(&c); config_load(&c);
    config_set(&c, "audio_enabled", "1");
    check("D unchanged system key: save ok, helper not asked", config_save(&c) == 0 && hook_calls == 0);
    check("D user file has the user key", has(USERF, "audio_enabled=1"));
    check("D user file has no system key", !has(USERF, "wifi"));
    check("D system file not created by a non-root save", access(SYSF, F_OK) != 0);
    config_set(&c, "wifi", "off");
    check("D changed system key with no helper: -1", config_save(&c) == -1);
    check("D system file still absent", access(SYSF, F_OK) != 0);
    config_set_system_writer(hook_ok);
    check("D with a helper: 0 and asked once for that key", config_save(&c) == 0 && hook_calls == 1 && strcmp(hook_key, "wifi") == 0);
    config_set_system_writer(NULL);

    printf("E  single-file stores are not split\n");
    fresh();
    config_init_path(&c, D "/other.conf");
    config_set(&c, "wifi", "on"); config_set(&c, "audio_enabled", "1");
    check("E save ok", config_save(&c) == 0);
    check("E both keys in the one file", has(D "/other.conf", "wifi=on") && has(D "/other.conf", "audio_enabled=1"));


    printf("F  a root-run app can skip the user's file\n");
    fresh();
    put(USERF, "audio_enabled=1\nlauncher_title=FROMUSER\n");
    put(SYSF, "wifi=on\n");
    config_init(&c); config_load(&c);
    check("F default: the user file is read", strcmp(config_get(&c, "launcher_title", "-"), "FROMUSER") == 0);
    config_set_skip_user(1);
    config_init(&c);
    check("F skipped: load still succeeds from the system file", config_load(&c) == 0);
    check("F skipped: no user key reaches the config", strcmp(config_get(&c, "launcher_title", "-"), "-") == 0);
    check("F skipped: the system file is still read", strcmp(config_get(&c, "wifi", "-"), "on") == 0);
    config_set_skip_user(0);
    (void)system("rm -rf " D);
    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
