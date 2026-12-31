/* audio_mark — what the top bar's speaker mark shows: no audio hardware (grey), mute (red cross),
 * one to three waves for the level, and blue waves when the output is a connected Bluetooth sink.
 * One sample every AUDIO_MARK_PERIOD_MS, never per frame: the level is read from the config file
 * (audio_system_volume_get), the output from audio_out_device_for() over the presence readers. */
#ifndef AUDIO_MARK_H
#define AUDIO_MARK_H

#include "top_bar.h"
#include "audio.h"
#include "audio_out.h"
#include <stdbool.h>
#include <stdint.h>

#define AUDIO_MARK_PERIOD_MS 1500

typedef struct {
    TbAudio  kind;
    bool     bt;                    /* the output is a Bluetooth sink */
    uint32_t next_ms;
    bool     seeded;
} AudioMark;

/* Pure.  has_hw: the unit lists an output of its own (or a Bluetooth/USB one is attached);
 * volume: the step 0..AUDIO_VOLUME_MAX (clamped).  Without hardware the mark is NOHW whatever the
 * level; step 0 is MUTE; 1-4 one wave, 5-9 two, 10-14 three. */
TbAudio audio_mark_kind(bool has_hw, int volume);
/* Pure.  The step the mark shows: 0 (MUTE) while AUDIO ENABLED is off, else the volume step. */
int     audio_mark_level(bool enabled, int volume);
/* Pure.  True when the entry list (audio_out_entries) holds a real output: any row other than AUTO,
 * which is always listed.  The RW20 amp (SPEAKER), a Pi card, USB and Bluetooth each count. */
bool    audio_mark_has_hw(const AudioOutEntry *e, int n);
/* Pure.  The waves (0..3) a kind draws. */
int     audio_mark_waves(TbAudio kind);
/* Pure.  True when the resolved output path (audio_out_device_for) is the Bluetooth sink. */
bool    audio_mark_path_is_bt(const char *path);

void audio_mark_init(AudioMark *m);
/* Once per frame; reads only when AUDIO_MARK_PERIOD_MS has passed.  True when kind or bt changed:
 * copy both into the TopBar. */
bool audio_mark_tick(AudioMark *m, uint32_t now_ms);
/* The TbMark drawer: speaker body, then the red cross (MUTE), grey body (NOHW) or 1-3 waves (white, blue when t->audio_bt). */
void audio_mark_draw(Framebuffer *fb, const TopBar *t, TbSpan s, int top, int h);

#endif
