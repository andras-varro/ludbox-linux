/* arca-audio-pcm -- print the ALSA PCM name the audio resolver picks right now.
 *
 * Applies the stored Control Panel choice (fixed device or the fallback chain) and the
 * pinned Bluetooth address exactly as audio.c does, then prints what
 * audio_out_device_pcm() makes of audio_out_device_path().  One line on stdout, exit 0.
 * When nothing resolves it prints nothing on stdout and exits 1.  Used by the Wine Cellar
 * so a Windows program plays through the same output as the native apps.
 */
#include <stdio.h>

#include "common/audio_out.h"
#include "common/config.h"

int main(void) {
    audio_out_set_device_pref(config_audio_device_stored());
    audio_out_set_bt_addr(config_audio_bt_addr_stored());
    const char *path = audio_out_device_path();
    const char *pcm = path ? audio_out_device_pcm(path) : NULL;
    if (!pcm || !*pcm) {
        fprintf(stderr, "arca-audio-pcm: no audio device resolved\n");
        return 1;
    }
    puts(pcm);
    return 0;
}
