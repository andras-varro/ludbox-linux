/* Host regression: the user's AUDIO ENABLED setting is applied once, in the shared resolver, so every
 * client (native apps, ScummVM, the retro frontend, arca-audio-pcm for Wine) gets "no device" with it off.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I common -o build/audio_enabled_gate_test tests/audio_enabled_gate_test.c common/audio_out.c common/kms_probe.c common/board.c common/config.c common/audio_eq.c common/audio_enh.c common/audio_gen.c -lm && ./build/audio_enabled_gate_test
 *
 * The user file comes from $HOME (an ordinary user; run as root the test skips, root's home is the passwd one).
 * Negative control: with the key on (or absent) the resolver must answer a device, so a resolver that always
 * answered none would fail the first two checks. */
#include "audio_out.h"
#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define D "/tmp/arca_audio_gate_test"
static int failures;
static void check(const char *name, int ok) { printf("  %s %s\n", ok ? "ok  " : "FAIL", name); if (!ok) failures++; }
static void put(const char *s) {
    if (system("rm -rf " D " && mkdir -p " D "/hm/.config/arca") != 0) exit(2);
    if (s) { FILE *f = fopen(D "/hm/.config/arca/arca_config.conf", "w"); if (!f) exit(2); fputs(s, f); fclose(f); }
}

int main(void) {
    if (geteuid() == 0) { printf("skipped: needs a non-root user\n"); return 0; }
    setenv("HOME", D "/hm", 1);
    config_set_paths(D "/none-system.conf", D "/none-legacy.conf");
    AudioOut out; memset(&out, 0, sizeof out);

    put(NULL);
    check("A no file: a device resolves", audio_out_device_path() != NULL);
    put("audio_enabled=1\n");
    check("B audio_enabled=1: a device resolves", audio_out_device_path() != NULL);
    put("audio_enabled=0\n");
    check("C audio_enabled=0: the resolver answers no device", audio_out_device_path() == NULL);
    check("D audio_enabled=0: open_resolved fails", audio_out_open_resolved(&out, 44100, 2, NULL) != 0);
    check("E audio_enabled=0: not onboard (no crash)", !audio_out_device_is_onboard());
    put("audio_enabled=1\n");
    check("F back on: a device resolves again", audio_out_device_path() != NULL);
    system("rm -rf " D);
    printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
