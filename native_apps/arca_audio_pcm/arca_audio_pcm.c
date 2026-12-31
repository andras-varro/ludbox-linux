/* arca-audio-pcm -- print the ALSA PCM name the audio resolver picks right now.
 *
 * Applies the stored Control Panel choice (fixed device or the fallback chain) and the
 * pinned Bluetooth address exactly as audio.c does, then prints what
 * audio_out_device_pcm() makes of audio_out_device_path().  One line on stdout, exit 0.
 * With AUDIO ENABLED off it prints `null` (exit 0).  When nothing resolves it prints nothing on stdout and exits 1.  Used by the Wine Cellar
 * so a Windows program plays through the same output as the native apps.
 * `arca-audio-pcm --check <pcm>` instead opens that PCM for playback and exits 0 (it opened) or 1 (it did not).
 */
#include <stdio.h>
#include <string.h>

#include "common/audio_out.h"
#include "common/config.h"

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--check")) {
        /* Can this PCM be opened for playback right now?  Exit 0 if so, 1 if not. */
        static AudioOut out;
        memset(&out, 0, sizeof out);
        if (audio_out_open_alsa(&out, argv[2], 44100, 2) != 0)
            return 1;
        audio_out_close(&out);
        return 0;
    }
    audio_out_set_device_pref(config_audio_device_stored());
    audio_out_set_bt_addr(config_audio_bt_addr_stored());
    if (!audio_out_enabled()) {
        fprintf(stderr, "arca-audio-pcm: audio is disabled in the settings (AUDIO ENABLED off)\n");
        puts("null");   /* win.sh turns "null" into a type-null pcm: the Windows program starts silent */
        return 0;
    }
    const char *path = audio_out_device_path();
    const char *pcm = path ? audio_out_device_pcm(path) : NULL;
    if (!pcm || !*pcm) {
        fprintf(stderr, "arca-audio-pcm: no audio device resolved\n");
        return 1;
    }
    puts(pcm);
    return 0;
}
