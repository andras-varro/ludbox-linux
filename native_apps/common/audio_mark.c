/* audio_mark.c — see audio_mark.h. */
#include "audio_mark.h"
#include "audio.h"
#include "audio_out.h"
#include "config.h"
#include <string.h>

TbAudio audio_mark_kind(bool has_hw, int volume) {
    if (!has_hw) return TB_AUDIO_NOHW;
    if (volume <= 0) return TB_AUDIO_MUTE;
    if (volume <= 4) return TB_AUDIO_W1;
    if (volume <= 9) return TB_AUDIO_W2;
    return TB_AUDIO_W3;
}

int audio_mark_level(bool enabled, int volume) { return enabled ? volume : 0; }

bool audio_mark_has_hw(const AudioOutEntry *e, int n) {
    if (!e) return false;
    for (int i = 0; i < n; i++)
        if (e[i].choice != AUDIO_OUT_CHOICE_AUTO) return true;
    return false;
}

int audio_mark_waves(TbAudio kind) {
    switch (kind) {
    case TB_AUDIO_W1: return 1;
    case TB_AUDIO_W2: return 2;
    case TB_AUDIO_W3: return 3;
    default: return 0;
    }
}

bool audio_mark_path_is_bt(const char *path) {
    return path && strncmp(path, "bluealsa", 8) == 0;
}

void audio_mark_init(AudioMark *m) {
    memset(m, 0, sizeof(*m));
    m->kind = TB_AUDIO_NONE;
}

bool audio_mark_tick(AudioMark *m, uint32_t now_ms) {
    if (m->seeded && (int32_t)(now_ms - m->next_ms) < 0) return false;
    m->seeded = true;
    m->next_ms = now_ms + AUDIO_MARK_PERIOD_MS;
    Config cfg;
    config_init(&cfg);
    config_load(&cfg);
    int v = config_get_int(&cfg, AUDIO_VOLUME_KEY, AUDIO_VOLUME_DEFAULT);
    if (v > AUDIO_VOLUME_MAX) v = AUDIO_VOLUME_MAX;
    AudioOutEntry ents[AUDIO_OUT_ENTRIES_MAX];
    bool hw = audio_mark_has_hw(ents, audio_out_entries_now(ents));
    bool bt = hw && audio_out_bt_present() &&
              audio_mark_path_is_bt(audio_out_device_for(config_audio_device(&cfg),
                                                         audio_out_usb_present(), true));
    TbAudio k = audio_mark_kind(hw, audio_mark_level(config_audio_enabled(&cfg), v));
    if (k == m->kind && bt == m->bt) return false;
    m->kind = k;
    m->bt = bt;
    return true;
}

#define AM_ON    COLOR_WHITE
#define AM_DIM   RGB(80, 80, 105)
#define AM_BLUE  RGB(90, 150, 255)
#define AM_CROSS RGB(230, 60, 60)

/* A 24x16-unit glyph (u = fb_ui_pc(1)): body, cone, then arcs of radius 6/10/14 about (+2,0), each a
 * polyline through -45, -15, +15, +45 degrees (integer cos/sin x1000). */
void audio_mark_draw(Framebuffer *fb, const TopBar *t, TbSpan s, int top, int h) {
    if (s.w <= 0 || t->audio == TB_AUDIO_NONE) return;
    int u = fb_ui_pc(1) > 0 ? fb_ui_pc(1) : 1;
    int ox = s.x + s.w / 2 - 4 * u, cy = top + h / 2;
    uint32_t ink = t->audio == TB_AUDIO_NOHW ? AM_DIM : AM_ON;
    fb_fill_rect(fb, ox - 8 * u, cy - 3 * u, 4 * u, 6 * u + 1, ink);
    int cw = 6 * u;
    for (int i = 0; i < cw; i++) {
        int hh = 3 * u + (5 * u * i) / cw;
        fb_fill_rect(fb, ox - 4 * u + i, cy - hh, 1, 2 * hh + 1, ink);
    }
    static const int cs[4] = { 707, 966, 966, 707 }, sn[4] = { -707, -259, 259, 707 };
    int waves = audio_mark_waves(t->audio);
    uint32_t wc = t->audio_bt ? AM_BLUE : AM_ON;
    for (int w = 0; w < waves; w++) {
        int r = (6 + 4 * w) * u;
        for (int k = 0; k < 3; k++)
            fb_draw_thick_line(fb, ox + 2 * u + r * cs[k] / 1000, cy + r * sn[k] / 1000,
                               ox + 2 * u + r * cs[k + 1] / 1000, cy + r * sn[k + 1] / 1000, u + 1, wc);
    }
    if (t->audio == TB_AUDIO_MUTE) {
        int cx = ox + 8 * u, e = 4 * u, th = 2 * u;
        fb_draw_thick_line(fb, cx - e, cy - e, cx + e, cy + e, th, AM_CROSS);
        fb_draw_thick_line(fb, cx - e, cy + e, cx + e, cy - e, th, AM_CROSS);
    }
}
