/* audio_page.c — control_panel's Audio page: enable, music/effects, output
 * device, the TEST chime, and the MIX BUS TEST launch.
 *
 * Opened from the home grid's Audio tile, and the one home for the four audio
 * keys control_panel writes.  MIX BUS TEST is audio_mix_test, run as a child
 * process from here and nowhere else — it has no launcher tile.  Exposed only
 * as cp_audio_page (cp_page.h); its state and its audio bus live in this file.
 *
 * ⚠️ There is no SAVE button, on purpose — the LED page's rule.  Every toggle
 * and every OUTPUT pick writes its key the moment it changes, so TEST (which plays
 * the device the OUTPUT field SHOWS) and a game (which plays the SAVED one) can
 * never be talking about two different outputs.
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "../common/common.h"
#include "../common/audio.h"
#include "../common/topbar_cfg.h"
#include "../common/eq_panel.h"
#include "../common/gamepad.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* Deployed by build-and-deploy.sh with no manifest: MIX BUS TEST below is the
 * only route to it. */
#define MIX_TEST_PATH "/opt/games/audio_mix_test"

/* ── State and persistence ─────────────────────────────────────────────── */

/* The OUT values, their labels and their cycle order are common/audio_out.c's
 * choice table, and which of them are listed depends on what is attached — so a
 * new output is a row there, not an edit here. */

typedef struct {
    bool enabled;       /* config key audio_enabled */
    bool music;         /* music_enabled — subordinate to enabled, see layout */
    bool effects;       /* effects_enabled — likewise */
    int  dev_idx;       /* audio_device as SAVED, an AudioOutChoice */
    char bt_addr[18];   /* audio_bt_addr: the preferred headset (BLUETOOTH, AUTO), or "" */
    int  volume;        /* volume_step, 0..AUDIO_VOLUME_MAX; written by vol_apply(), not audio_persist() */
} AudioPageState;

static AudioPageState audio_state;      /* the values, as saved */
static bool mark_on = true;             /* topbar_audio: the ICON switch */
static bool ka_on, ka_avail;            /* bt_keepalive as saved; whether a Bluetooth adapter is present */

/* The page's own bus: open while the page is up, so TEST is a queue and a pump
 * rather than an open, a blocking hold and a close per press. */
static Audio page_audio;
static bool  page_audio_open;
static int   page_audio_idx;            /* the dev_idx it was opened on */

/* What the last paint showed for "is a USB DAC there" — input() compares the
 * live probe against it, so a DAC plugged in or pulled repaints the OUTPUT field
 * without waiting for an unrelated touch. */

/* Whether a Bluetooth adapter is there (/sys/class/bluetooth/hci*): the keep-alive switch is offered only then. */
static bool bt_adapter_present(void) {
    DIR *d = opendir("/sys/class/bluetooth");
    if (!d) return false;
    bool found = false;
    struct dirent *e;
    while ((e = readdir(d)) != NULL)
        if (!strncmp(e->d_name, "hci", 3)) { found = true; break; }
    closedir(d);
    return found;
}

/* Every value read through config.c's helpers, which are what common/audio.c
 * reads, so the switch on screen cannot disagree with what a game will do —
 * and on a cleared Config they return exactly that default. */
static void audio_page_load(const Config *cfg) {
    audio_state.enabled = config_audio_enabled(cfg);
    audio_state.music   = config_music_enabled(cfg);
    audio_state.effects = config_effects_enabled(cfg);
    /* Unrecognised maps to onboard, as audio_out_device_for() resolves it. */
    audio_state.dev_idx = audio_out_choice_of(config_audio_device(cfg));
    const char *a = config_audio_bt_addr(cfg);
    snprintf(audio_state.bt_addr, sizeof(audio_state.bt_addr), "%s",
             audio_out_bt_addr_valid(a) ? a : "");
    int v = config_get_int(cfg, AUDIO_VOLUME_KEY, AUDIO_VOLUME_DEFAULT);
    audio_state.volume = v < 0 ? 0 : v > AUDIO_VOLUME_MAX ? AUDIO_VOLUME_MAX : v;
    mark_on = topbar_audio_enabled(cfg);
    ka_on = !strcmp(config_get(cfg, "bt_keepalive", "off"), "on");
    ka_avail = bt_adapter_present();
}

/* Writes the four keys into the FILE by re-reading it, not by saving the
 * caller's Config, and updates the in-memory copy too — led_page.c's
 * led_persist() and its reasons: a later whole-file save elsewhere then writes
 * these values rather than the old ones, and this one cannot persist anything
 * another page holds unsaved. */
static void audio_persist(const AudioPageState *s, Config *mem) {
    Config *both[2];
    Config disk;
    config_init(&disk);
    config_load(&disk);                 /* a missing file just starts empty */
    both[0] = mem;
    both[1] = &disk;
    for (int i = 0; i < 2; i++) {
        config_set_bool(both[i], "audio_enabled",   s->enabled);
        config_set_bool(both[i], "music_enabled",   s->music);
        config_set_bool(both[i], "effects_enabled", s->effects);
        config_set(both[i], "audio_device", audio_out_choice_name(s->dev_idx));
        config_set(both[i], "audio_bt_addr", s->bt_addr);
    }
    if (config_save(&disk) != 0) {
        fprintf(stderr, "control_panel: audio settings save failed\n");
        cp_status("AUDIO SAVE FAILED", false);
    }
}

/* cp_page.h: OUT for another page's shortcut, through the same state and the
 * same persist as the OUTPUT pick, so there is one writer of audio_device.  An
 * open bus follows it on the Audio page's next input(). */
int cp_audio_output(void) { return audio_state.dev_idx; }
const char *cp_audio_bt_addr(void) { return audio_state.bt_addr; }

void cp_audio_set_output(Config *cfg, int choice, const char *bt_addr) {
    if (choice < 0 || choice >= AUDIO_OUT_CHOICE_COUNT) return;
    audio_state.dev_idx = choice;
    snprintf(audio_state.bt_addr, sizeof(audio_state.bt_addr), "%s",
             audio_out_bt_addr_valid(bt_addr) ? bt_addr : "");
    audio_persist(&audio_state, cfg);
}

static void page_audio_close(void) {
    if (!page_audio_open) return;
    audio_close(&page_audio);
    page_audio_open = false;
}

/* The system volume: audio_system_volume_set() applies it to the open bus and
 * writes the file; the in-memory Config gets the key too, for the same reason
 * audio_persist() updates both — a later whole-file save from another page must
 * write this step, not the one the Config was loaded with.  Passes NULL while
 * the bus is closed (persist only). */
static void vol_apply(Config *mem, int step) {
    audio_state.volume = audio_system_volume_set(page_audio_open ? &page_audio : NULL, step);
    config_set_int(mem, AUDIO_VOLUME_KEY, audio_state.volume);
}

/* Unchecked because the ENABLE gate is applied at the widget instead: TEST is
 * disabled while audio is off, so this never opens against a switched-off
 * setting, and the bus stays ready for the moment it is switched back on.  The
 * _pref form opens the SAVED choice, which is what a game resolves — a saved
 * "usb" with no DAC plays onboard, exactly what the AUTO it shows means.
 *
 * Held for the whole page, not per press: open → two blocking holds → close froze
 * the UI ~0.9 s per TEST and paid a stream start and stop each time.  Also why
 * this is not the library's serviced hold: input() pumps instead, every main-loop
 * iteration (and naming that call here would exempt this file from
 * check-audio-pacing.sh). */
static void page_audio_reopen(void) {
    page_audio_close();
    page_audio_idx  = audio_state.dev_idx;
    page_audio_open = (audio_init_unchecked_pref(&page_audio,
                           audio_out_choice_name(audio_state.dev_idx)) == 0);
}

static bool out_refresh(void);
static void out_pick_leave(void);
static void out_pick_enter(void);
static void audio_page_enter(void) { page_audio_reopen(); out_pick_enter(); }
static void audio_page_leave(void) { page_audio_close(); out_pick_leave(); }

/* The main loop's pacing question (cp_page.h): true exactly while the stream
 * is open, which is audio_pump_active()'s own answer — FRAME_DELAY_IDLE_US
 * would starve it. */
static bool audio_page_busy(void) {
    return page_audio_open && audio_pump_active(&page_audio);
}

/* For the control panel's RESET DEFAULTS, called AFTER config_clear(cfg):
 * reads the state back from the cleared cfg, so the switches show config.c's
 * defaults — the file gets them when cp_reset_all_defaults() saves the cleared
 * Config right after.  An open bus follows the OUT default. */
static void audio_page_reset_defaults(Config *cfg) {
    audio_page_load(cfg);
    if (page_audio_open && page_audio_idx != audio_state.dev_idx)
        page_audio_reopen();
    /* The cleared Config has no volume key, so the default is what is shown; an
     * open bus is moved onto it too.  The file's copy of the key goes with the
     * whole-file save that follows. */
    if (page_audio_open)
        audio_system_volume_set(&page_audio, audio_state.volume);
}

/* ── Layout ─────────────────────────────────────────────────────────────── */

static ToggleSwitch audio_toggle;
static ToggleSwitch music_toggle, effects_toggle;
static ToggleSwitch mark_toggle;          /* ICON: the speaker mark in the top bar (topbar_audio); not part of the audio settings */
static ToggleSwitch ka_toggle;            /* KEEP BT SPEAKER AWAKE (bt_keepalive, a system key read by device-files/bluetooth); only with a Bluetooth adapter */
static Button       test_audio_btn;
static Button       mix_test_btn;
static EqHSlider    vol_slider;               /* VOL row: label, slider, readout right of it (drawn text) */
static int          vol_val_cx, vol_val_w;    /* the readout box centre x and width, set by layout */
static int          vol_focus_idx = -1;       /* the slider's index in this frame's focusables(), for focus_nudge */
static Button       eq_btn;          /* EQUALISER: the shared panel (common/eq_panel.h), full screen */
static bool         eq_fullscreen;     /* the pending CP_PAGE_FULLSCREEN is the panel, not MIX BUS TEST */
static Config      *eq_cfg;            /* the page's own Config, kept from input() for the panel's save */

/* Row 2 carries MUSIC / EFFECTS / OUT under the master switch; row 3 the
 * MIX BUS TEST launch, alone, so a finger aimed at it lands on nothing else.
 * Row 4 is the VOL row: label, minus, readout, plus. */
#define AUD_SEC_Y      (CONTENT_Y + CONTENT_TOP_GAP)
#define AUD_ROW2_Y     (AUD_SEC_Y + 54)
#define AUD_ROW3_Y     (AUD_ROW2_Y + 54)
#define AUD_ROW4_Y     (AUD_ROW3_Y + 54)
#define AUD_ROW5_Y     (AUD_ROW4_Y + 44)
#define AUD_ROW6_Y     (AUD_ROW5_Y + 44)
#define AUD_VOL_BTN_W  50
#define AUD_VOL_BTN_H  30
#define AUD_TRACK_W    60
#define AUD_TRACK_H    28

/* The OUTPUT field has its own row (5) and uses text scale 2 like the VOL row: HEADPHONES at scale 2 plus the label ends near 255 px, inside the portrait content width.
 * The field is a Button for the input and the look (touch, focus, disabled, press feedback), with the drop-down
 * arrow drawn over its right end; its box is measured from the WIDEST label the table can list (HEADPHONES, BLUETOOTH
 * and whatever is listed now), so the geometry does not change when a DAC is plugged in.  A tap, or ACTION on the
 * focused field, opens common/top_pick.h's popup anchored on it (tp_field_open); the panel then routes every input to
 * the popup (CpPage.field) and the pick is saved the moment it is made. */
#define AUD_OUT_MAX AUDIO_OUT_ENTRIES_MAX
static AudioOutEntry out_ent[AUD_OUT_MAX];
static int           out_n;
static int           out_sig = -1;      /* what the field was built from; -1 = rebuild */
static Button        out_field;
static TopPick       out_pick;
static bool          out_pick_ready;

static int out_pick_count(void *ctx) { (void)ctx; return out_n; }
static const char *out_pick_name(void *ctx, int i) { (void)ctx; return i >= 0 && i < out_n ? out_ent[i].label : ""; }

static TopPick *audio_page_field(void) {
    if (!out_pick_ready) {
        TpSource src = { out_pick_count, out_pick_name, NULL };
        tp_init(&out_pick, src);
        out_pick_ready = true;
    }
    return &out_pick;
}

static void out_pick_leave(void) { if (out_pick_ready) tp_close(&out_pick); }
static void out_pick_enter(void) { out_sig = -1; out_refresh(); }

static TpExt out_ext(void) {
    TpExt e = { SCREEN_SAFE_LEFT, SCREEN_SAFE_TOP, SCREEN_SAFE_RIGHT, SCREEN_SAFE_BOTTOM };
    return e;
}

/* Re-reads the list (cards, DAC, Bluetooth) and the entry the saved value plays as; rebuilds the field ONLY when
 * either changed, so the button keeps its press latch between frames.  Returns true when it changed.  Also puts the
 * pick's choice on the active entry, which is where the popup opens. */
static bool out_refresh(void) {
    audio_page_field();
    out_n = audio_out_entries_now(out_ent);
    int active = audio_out_entry_active_now(audio_out_choice_name(audio_state.dev_idx));
    int sel = 0;
    int sig = active;
    for (int i = 0; i < out_n; i++) {
        sig = sig * 8 + out_ent[i].choice;
        if (out_ent[i].choice == active) sel = i;
    }
    out_pick.sel = sel;
    if (sig == out_sig) return false;
    bool had = out_sig != -1;
    out_sig = sig;
    int lw = text_measure_width("HEADPHONES", 2);
    int bw = text_measure_width("BLUETOOTH", 2);
    if (bw > lw) lw = bw;
    for (int i = 0; i < out_n; i++) {
        int w = text_measure_width(out_ent[i].label, 2);
        if (w > lw) lw = w;
    }
    int x = CONTENT_LEFT + 5 + text_measure_width("OUTPUT", 2) + 12;
    button_init_full(&out_field, x, AUD_ROW5_Y, lw + 16 + TP_EXTRA, AUD_VOL_BTN_H,
                     out_n ? out_ent[sel].label : "", BTN_COLOR_SECONDARY,
                     COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    out_field.disabled = !audio_state.enabled;
    return had;
}

/* A toggle's hit box right edge, as toggle_check_press() computes it. */
static int toggle_right(const ToggleSwitch *t) {
    return t->x - 5 + t->track_w + text_measure_width(t->label, 1) + 20;
}

/* Re-run whenever the logical screen changes (rebuild_ui()). */
static void audio_page_layout(void) {
    const AudioPageState *s = &audio_state;

    toggle_init(&audio_toggle, CONTENT_LEFT + 5, AUD_SEC_Y + 20,
                AUD_TRACK_W, AUD_TRACK_H, "AUDIO ENABLED", s->enabled);

    /* ── MUSIC / EFFECTS ────────────────────────────────────────────────────
     * The two keys every game reads through common/audio.c's audio_init().  They
     * are SUBORDINATE to AUDIO ENABLED: the master off means the process opens
     * no device at all, so these two decide nothing (common/config.h documents
     * the same hierarchy, and audio_sync_disabled() disables them when it is off).
     *
     * A per-game copy would need a live setter for `Audio.music_on`, a mid-run
     * bed stop, and seven writers of one config key.  This is one writer and no
     * new audio API; the price is that changing them means leaving the game.
     *
     * ⚠️ Widths are MEASURED, not guessed: toggle_draw() puts the label at
     * scale 1 eight pixels right of the track, and that whole box is what
     * toggle_check_press() hit-tests.  Both tracks are FLUSH with the master's
     * at CONTENT_LEFT + 5 — an indent read as a stray row rather than as a
     * child, so the subordination is carried by the disabled state instead. */
    int music_w   = AUD_TRACK_W + 8 + text_measure_width("MUSIC", 1);
    toggle_init(&music_toggle, CONTENT_LEFT + 5, AUD_ROW2_Y,
                AUD_TRACK_W, AUD_TRACK_H, "MUSIC", s->music);
    toggle_init(&effects_toggle, CONTENT_LEFT + 5 + music_w + 40, AUD_ROW2_Y,
                AUD_TRACK_W, AUD_TRACK_H, "EFFECTS", s->effects);

    toggle_init(&mark_toggle, effects_toggle.x + AUD_TRACK_W + 8 + text_measure_width("EFFECTS", 1) + 40, AUD_ROW2_Y,
                AUD_TRACK_W, AUD_TRACK_H, "ICON", mark_on);
    toggle_init(&ka_toggle, CONTENT_LEFT + 5, AUD_ROW6_Y,
                AUD_TRACK_W, AUD_TRACK_H, "KEEP BT SPEAKER AWAKE", ka_on);

    out_sig = -1;                       /* geometry changed: rebuild the OUTPUT field */
    out_refresh();

    button_init_full(&test_audio_btn, CONTENT_RIGHT - 100, AUD_SEC_Y + 18,
                     90, 30, "TEST", BTN_COLOR_INFO, COLOR_WHITE,
                     BTN_COLOR_HIGHLIGHT, 2);

    /* Flush with the toggles, and sized from its own label at scale 2 plus
     * 8 px a side — button_draw() neither pads nor clips (the OUTPUT note above). */
    button_init_full(&mix_test_btn, CONTENT_LEFT + 5, AUD_ROW3_Y,
                     text_measure_width("MIX BUS TEST", 2) + 16, 30,
                     "MIX BUS TEST", BTN_COLOR_INFO, COLOR_WHITE,
                     BTN_COLOR_HIGHLIGHT, 2);

    /* EQUALISER shares row 3, to the right of MIX BUS TEST. */
    button_init_full(&eq_btn, mix_test_btn.x + mix_test_btn.width + 10, AUD_ROW3_Y,
                     text_measure_width("EQUALISER", 2) + 16, 30,
                     "EQUALISER", BTN_COLOR_INFO, COLOR_WHITE,
                     BTN_COLOR_HIGHLIGHT, 2);

    /* VOL: label at scale 2, then the horizontal slider (common/eq_panel.h) and the readout to its right.  The readout box
     * is sized from the widest text it can show ("14/14" or "MUTE") so the slider does not move as the value changes.
     * The slider's track is where the knob CENTRE travels, so half a knob plus the focus ring is left free either side. */
    {
        int lx = CONTENT_LEFT + 5;
        int lw = text_measure_width("VOL", 2);
        int w1 = text_measure_width("14/14", 2), w2 = text_measure_width("MUTE", 2);
        vol_val_w = (w1 > w2 ? w1 : w2) + 16;
        int margin = EQ_HSLIDER_KNOB_W / 2 + 4;
        int sx = lx + lw + 12 + margin;
        int track_w = CONTENT_RIGHT - 10 - vol_val_w - 8 - margin - sx;
        if (track_w > 240) track_w = 240;
        if (track_w < 40) track_w = 40;
        eq_hslider_init(&vol_slider, sx, AUD_ROW4_Y, track_w, AUD_VOL_BTN_H, AUDIO_VOLUME_MAX, audio_state.volume);
        vol_val_cx = sx + track_w + margin + 8 + vol_val_w / 2;
    }


    /* ⚠️ THE RECEIPT.  Everything here hangs off CONTENT_Y, which comes from a
     * per-unit touch inset, so a row pushed past the touchable rect looks
     * perfect in a screenshot and is dead to a finger.  Row 5 (OUTPUT) is the lowest
     * row, so its field sets the bottom.  Row 2 is the one exposed
     * sideways — it stacks three text-derived widths left to right, and the
     * portrait content rect is only about 150 px wider than the first two, so
     * its last toggle is the widget whose right edge can leave it.  All read off
     * the widgets as placed. */
    {
        int bottom = (out_field.y + out_field.height) - CONTENT_Y;
        if (ka_avail && ka_toggle.y + ka_toggle.track_h - CONTENT_Y > bottom) bottom = ka_toggle.y + ka_toggle.track_h - CONTENT_Y;
        int right  = out_field.x + out_field.width;
        const ToggleSwitch *tg[5] = { &audio_toggle, &music_toggle, &effects_toggle, &mark_toggle, &ka_toggle };
        for (int i = 0; i < 4 + (ka_avail ? 1 : 0); i++)
            if (toggle_right(tg[i]) > right) right = toggle_right(tg[i]);
        if (test_audio_btn.x + test_audio_btn.width > right)
            right = test_audio_btn.x + test_audio_btn.width;
        if (eq_btn.x + eq_btn.width > right)
            right = eq_btn.x + eq_btn.width;
        if (mix_test_btn.x + mix_test_btn.width > right)
            right = mix_test_btn.x + mix_test_btn.width;
        int vright = vol_val_cx + vol_val_w / 2;
        if (vright > right) right = vright;
        const char *verdict = bottom > CONTENT_H     ? "⚠ PAST CONTENT BOTTOM"
                            : right  > CONTENT_RIGHT ? "⚠ PAST CONTENT RIGHT"
                            : "fits";
        printf("control_panel: audio stack %s — bottom +%d of CONTENT_H %d, "
               "right %d of CONTENT_RIGHT %d (safe %dx%d, %s)\n",
               verdict, bottom, CONTENT_H, right, CONTENT_RIGHT,
               SCREEN_SAFE_WIDTH, SCREEN_SAFE_HEIGHT,
               CONTENT_WIDTH < 600 ? "portrait" : "landscape");
    }
}

/* ── Draw and input ─────────────────────────────────────────────────────── */

/* Derived from the state every time, never cached: with AUDIO ENABLED off,
 * everything on the page except that switch is disabled — MUSIC, EFFECTS, OUT, KEEP BT SPEAKER AWAKE,
 * TEST and MIX BUS TEST.  Widget.disabled makes them grey and deaf to every
 * input, so the master is enforced at the control, not only in the paint. */
static void audio_sync_disabled(void) {
    bool off = !audio_state.enabled;
    music_toggle.disabled   = off;
    effects_toggle.disabled = off;
    out_field.disabled      = off;
    test_audio_btn.disabled = off;
    mix_test_btn.disabled   = off;
    eq_btn.disabled         = off;
    ka_toggle.disabled      = off;
}

static void audio_page_draw(Framebuffer *fb) {
    const AudioPageState *s = &audio_state;

    audio_sync_disabled();
    draw_section_header(fb, AUD_SEC_Y, "AUDIO");
    audio_toggle.state   = s->enabled;  /* derived every frame, never cached */
    music_toggle.state   = s->music;
    effects_toggle.state = s->effects;
    toggle_draw(fb, &audio_toggle);
    button_draw(fb, &test_audio_btn);
    button_draw(fb, &mix_test_btn);
    button_draw(fb, &eq_btn);
    toggle_draw(fb, &music_toggle);
    toggle_draw(fb, &effects_toggle);
    mark_toggle.state    = mark_on;
    toggle_draw(fb, &mark_toggle);
    if (ka_avail) {
        ka_toggle.state = ka_on;
        toggle_draw(fb, &ka_toggle);
    }


    /* VOL readout: derived from the state each frame, between the two buttons. */
    char vol_txt[24];
    if (s->volume <= 0) snprintf(vol_txt, sizeof(vol_txt), "MUTE");
    else                snprintf(vol_txt, sizeof(vol_txt), "%d/%d", s->volume, AUDIO_VOLUME_MAX);
    int vy = AUD_ROW4_Y + AUD_VOL_BTN_H / 2;
    uint32_t vc = s->enabled ? COLOR_WHITE : COLOR_GRAY;
    text_draw_centered(fb, CONTENT_LEFT + 5 + text_measure_width("VOL", 2) / 2, vy, "VOL", vc, 2);
    vol_slider.value = s->volume;       /* derived every frame, never cached */
    eq_hslider_draw(fb, &vol_slider, s->enabled, false);   /* the panel draws the focus ring round the focusables() rect */
    text_draw_centered(fb, vol_val_cx, vy, vol_txt, vc, 2);

    /* OUTPUT: a labelled drop-down field showing the entry the saved value plays as; the
     * popup itself is drawn by the panel, over the page (CpPage.field).  Row 5, under VOL. */
    out_refresh();
    text_draw_centered(fb, CONTENT_LEFT + 5 + text_measure_width("OUTPUT", 2) / 2,
                       AUD_ROW5_Y + AUD_VOL_BTN_H / 2, "OUTPUT", vc, 2);
    button_draw(fb, &out_field);
    UiRect fr = { out_field.x, out_field.y, out_field.width, out_field.height };
    tp_draw_field_arrow(fb, fr);
}

static CpPageResult audio_page_input(Config *cfg, int tx, int ty,
                                     bool touching, uint32_t now) {
    AudioPageState *s = &audio_state;
    CpPageResult act = CP_PAGE_IDLE;
    bool changed = false;

    /* Flip from the truth, not a stale widget — and that includes which widgets
     * are disabled, re-derived the moment the master changes. */
    audio_sync_disabled();
    audio_toggle.state   = s->enabled;
    music_toggle.state   = s->music;
    effects_toggle.state = s->effects;
    if (toggle_check_press(&audio_toggle, tx, ty, touching, now)) {
        s->enabled = audio_toggle.state;   changed = true;
        audio_sync_disabled();
    }
    if (toggle_check_press(&music_toggle, tx, ty, touching, now)) {
        s->music = music_toggle.state;     changed = true;
    }
    mark_toggle.state    = mark_on;
    if (toggle_check_press(&mark_toggle, tx, ty, touching, now)) {
        Config disk;                       /* as the Bluetooth page does: the switch is saved at once, in the file */
        mark_on = mark_toggle.state;
        config_set_bool(cfg, TOPBAR_KEY_AUDIO, mark_on);
        config_init(&disk);
        config_load(&disk);
        config_set_bool(&disk, TOPBAR_KEY_AUDIO, mark_on);
        if (config_save(&disk) != 0) cp_status("SAVE FAILED (NEEDS ROOT)", false);
        cp_topbar_sync(cfg);
        act = CP_PAGE_REDRAW;
    }
    ka_toggle.state = ka_on;
    if (ka_avail && toggle_check_press(&ka_toggle, tx, ty, touching, now)) {
        /* A system key (device-files/bluetooth reads it): saved through the file, by cp_config_save, which says why on the
         * status line when it cannot; a refused save puts the switch back to what the file says. */
        Config disk;
        config_init(&disk);
        config_load(&disk);
        config_set(&disk, "bt_keepalive", ka_toggle.state ? "on" : "off");
        if (cp_config_save(&disk)) {
            ka_on = ka_toggle.state;
            config_set(cfg, "bt_keepalive", ka_on ? "on" : "off");
        } else {
            ka_toggle.state = ka_on;
        }
        act = CP_PAGE_REDRAW;
    }
    if (toggle_check_press(&effects_toggle, tx, ty, touching, now)) {
        s->effects = effects_toggle.state; changed = true;
    }
    /* The drop-down field: a tap (or ACTION on the focused field) opens the popup over the
     * saved choice, from a list re-read now.  The pick arrives here when the panel calls
     * input() after the popup closes, and is saved at once.  The pin is KEPT: it is a
     * preference inside the Bluetooth tier, in force under BLUETOOTH and AUTO.  Only the
     * Bluetooth page changes it. */
    out_refresh();
    int picked = tp_take(&out_pick);
    if (picked >= 0 && picked < out_n && s->dev_idx != out_ent[picked].choice) {
        s->dev_idx = out_ent[picked].choice;
        changed = true;
    }
    if (picked >= 0) out_sig = -1;       /* relabel the field */
    if (!out_pick.up && button_update(&out_field, tx, ty, touching, now)) {
        TpExt oe = out_ext();
        UiRect fr = { out_field.x, out_field.y, out_field.width, out_field.height };
        tp_field_open(&out_pick, fr, &oe);
        act = CP_PAGE_REDRAW;
    }
    if (changed) {
        audio_persist(s, cfg);
        act = CP_PAGE_REDRAW;
    }

    /* OUT changed: move the open bus onto it, so the next TEST is heard where
     * the button points.  Also the lazy open for a bus whose page-entry open
     * failed. */
    if (button_update(&test_audio_btn, tx, ty, touching, now)) {
        if (!page_audio_open || page_audio_idx != s->dev_idx)
            page_audio_reopen();
        /* Queued, not played: the audio_pump() below delivers it, so the press
         * returns at once. */
        if (page_audio_open)
            audio_test_chime(&page_audio);
    }
    if (page_audio_open && page_audio_idx != s->dev_idx)
        page_audio_reopen();

    /* A tap or a drag on the slider; after the reopen above, so the step lands on the bus the page now holds.  The
     * volume is applied live on every change (a drag is heard as it moves; audio_system_volume_set() writes the key). */
    if (!s->enabled) vol_slider.drag = false;
    /* ACTION on the focused slider reaches here as a synthetic tap at the centre of its focus rect; it must not set
     * the middle value.  That one pixel, outside a drag, is ignored: only Left / Right and a real touch move the knob. */
    bool synth = touching && !vol_slider.drag && tx == vol_slider.track.x + vol_slider.track.w / 2 &&
                 ty == vol_slider.track.y + vol_slider.track.h / 2;
    if (synth) touching = false;
    if (s->enabled && eq_hslider_touch(&vol_slider, tx, ty, touching) && vol_slider.value != s->volume) {
        vol_apply(cfg, vol_slider.value);
        act = CP_PAGE_REDRAW;
    }
    /* ⚠️ Every main-loop iteration: the panel calls input() once per iteration
     * whether or not anything was touched, which makes this the page's frame
     * tick.  audio_page_busy() keeps that tick at FRAME_DELAY_ACTIVE_US while
     * the bus is open; a closed bus is a no-op here. */
    audio_pump(&page_audio);

    if (out_refresh())
        act = CP_PAGE_REDRAW;           /* a DAC, a BT sink or a card came or went: relist OUT */

    /* Last, so neither REDRAW above can overwrite the queued run. */
    if (button_update(&mix_test_btn, tx, ty, touching, now))
        act = CP_PAGE_FULLSCREEN;
    eq_cfg = cfg;
    if (button_update(&eq_btn, tx, ty, touching, now)) {
        eq_fullscreen = true;
        act = CP_PAGE_FULLSCREEN;
    }
    return act;
}

/* After input() returned CP_PAGE_FULLSCREEN: MIX BUS TEST.
 *
 * Launched rather than linked, by the mechanism control_panel.c's
 * run_touch_diagnostic() uses for touch_raw, with the argv app_launcher gives
 * a manifest's fb,touch: argv[0] the exec path, then the framebuffer and touch
 * devices.  The child owns the panel while it runs; this process is blocked in
 * waitpid() and draws nothing.
 *
 * ⚠️ The page's bus is closed FIRST.  audio_mix_test opens its own stream on
 * the same device, and a second concurrent open is refused EBUSY (measured —
 * common/audio_out.h) — the tool would run silent, which is the one failure a
 * mix-bus test cannot report.  enter()'s reopen restores the bus on return, so
 * TEST works again without leaving the page. */
/* After input() returned CP_PAGE_FULLSCREEN from EQUALISER: the shared panel, run here in a blocking loop (the bus stays
 * open, so an edit is heard on the next sound the page plays).  Every edit is applied to the page's bus at once; DONE
 * saves through the page's own Config so its in-memory copy does not clobber the key on a later write; CANCEL saves
 * nothing and puts the opening gains back. */
static void audio_page_run_eq(Framebuffer *fb, TouchInput *touch) {
    int g[EQ_BANDS];
    if (page_audio_open) audio_get_eq(&page_audio, g);
    else eq_config_read(CONFIG_FILE_PATH, g);

    EqPanel p;
    AudioEnh en;
    memset(&en, 0, sizeof en);
    if (page_audio_open) audio_get_enh(&page_audio, &en);
    else enh_config_read(CONFIG_FILE_PATH, &en);
    eq_panel_open_enh(&p, g, &en, SCREEN_SAFE_LEFT, SCREEN_SAFE_TOP, SCREEN_SAFE_RIGHT, SCREEN_SAFE_BOTTOM, get_time_ms());
    InputState in;
    memset(&in, 0, sizeof in);
    for (;;) {
        uint32_t now = get_time_ms();
        touch_poll(touch);
        TouchState ts = touch_get_state(touch);
        gamepad_poll(cp_gamepad(), &in, 0, 0, false);
        gamepad_tick(cp_gamepad(), now);
        if (page_audio_open) audio_pump(&page_audio);

        /* This loop owns the input while the panel is up, so main()'s pointer_update() does not run: without it a mouse click
         * never becomes a TouchState and the arrow is never drawn (the Pi has no touch screen).  The panel reads only ts. */
        bool nav = false;
        for (int i = 0; i < BTN_ID_COUNT; i++)
            if (in.buttons[i].pressed) nav = true;
        pointer_update(cp_pointer(), &in, ts.pressed, nav, &ts);

        EqPanelEvent ev = eq_panel_input(&p, &ts, &in, now);
        if (ev != EQP_NONE && page_audio_open) {
            audio_set_eq(&page_audio, eq_panel_gains(&p));
            audio_set_enh(&page_audio, eq_panel_enh(&p));
        }
        if (ev == EQP_DONE) {
            if (eq_cfg) eq_panel_store_both(eq_cfg, eq_panel_gains(&p), eq_panel_enh(&p));
            else eq_panel_store_file_both(CONFIG_FILE_PATH, eq_panel_gains(&p), eq_panel_enh(&p));
        }
        if (ev == EQP_DONE || ev == EQP_CANCEL) break;
        if (eq_panel_take_dirty(&p)) {
            eq_panel_draw(&p, fb);
            fb_swap(fb);
            pointer_invalidate(cp_pointer());   /* the full frame lacks the arrow */
        }
        pointer_paint(cp_pointer(), fb);
        usleep(16000);
    }
    fb_set_bpp(FB_DEVICE, 32);
    touch_drain_events(touch);
    pointer_drain(cp_pointer());   /* the click that pressed DONE must not replay on the page */
    pointer_invalidate(cp_pointer());
}

static void audio_page_run_fullscreen(Framebuffer *fb, TouchInput *touch) {
    if (eq_fullscreen) {
        eq_fullscreen = false;
        audio_page_run_eq(fb, touch);
        return;
    }
    if (access(MIX_TEST_PATH, X_OK) != 0) {
        cp_status("AUDIO_MIX_TEST NOT INSTALLED", false);
        return;
    }

    page_audio_close();

    fb_clear(fb, COLOR_BLACK);
    text_draw_centered(fb, (int)fb->width / 2, (int)fb->height / 2,
                       "STARTING MIX BUS TEST", COLOR_WHITE, 3);
    fb_swap(fb);

    pid_t pid = fork();
    if (pid < 0) {
        cp_status("FORK FAILED", false);
        page_audio_reopen();
        return;
    }
    if (pid == 0) {
        execl(MIX_TEST_PATH, MIX_TEST_PATH, FB_DEVICE, TOUCH_DEVICE, (char *)NULL);
        perror("execl audio_mix_test");
        _exit(127);
    }

    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;   /* a signal must not orphan the child */

    /* The child pinned its own depth and left the panel black; the geometry
     * files it reads it does not write, so the depth and a drain are all this
     * process has to put back (touch_raw's return also reloads calibration,
     * because its APPLY rewrites it). */
    fb_set_bpp(FB_DEVICE, 32);
    touch_drain_events(touch);
    page_audio_reopen();

    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        cp_status("MIX BUS TEST EXITED WITH AN ERROR", false);
}

/* Keyboard focus: what input() hit-tests, minus whatever the master switch
 * has disabled. */
static int audio_page_focusables(UiRect *out, int max) {
    int n = focus_add_toggle(out, 0, max, &audio_toggle);
    n = focus_add_toggle(out, n, max, &music_toggle);
    n = focus_add_toggle(out, n, max, &effects_toggle);
    n = focus_add_toggle(out, n, max, &mark_toggle);
    if (ka_avail) n = focus_add_toggle(out, n, max, &ka_toggle);
    n = focus_add_button(out, n, max, &out_field);
    n = focus_add_button(out, n, max, &test_audio_btn);
    n = focus_add_button(out, n, max, &mix_test_btn);
    n = focus_add_button(out, n, max, &eq_btn);
    /* The slider: one focus stop, its rect the whole hit area (the ring is drawn round it); Left / Right step it
     * through focus_nudge below.  ACTION on it makes the panel send a synthetic tap at the centre; input() ignores it. */
    vol_focus_idx = -1;
    if (n < max && audio_state.enabled) {     /* disabled: no stop, like the other widgets */
        const UiRect *t = &vol_slider.track;
        out[n].x = t->x - EQ_HSLIDER_KNOB_W / 2; out[n].y = t->y;
        out[n].w = t->w + EQ_HSLIDER_KNOB_W;     out[n].h = t->h;
        vol_focus_idx = n++;
    }
    return n;
}

/* Left / Right on the focused slider (cp_page.h focus_nudge): one step, applied live.  false for any other widget. */
static bool audio_page_nudge(Config *cfg, int idx, int dir) {
    if (idx != vol_focus_idx || vol_focus_idx < 0 || !audio_state.enabled) return false;
    int v = eq_hslider_step(audio_state.volume, AUDIO_VOLUME_MAX, dir);
    if (v != audio_state.volume) vol_apply(cfg, v);
    return true;     /* even at an end: the ring stays on the slider */
}

const CpPage cp_audio_page = {
    .name           = "Audio",
    .icon           = "cp_audio",
    .load           = audio_page_load,
    .layout         = audio_page_layout,
    .enter          = audio_page_enter,
    .leave          = audio_page_leave,
    .draw           = audio_page_draw,
    .input          = audio_page_input,
    .focusables     = audio_page_focusables,
    .focus_nudge    = audio_page_nudge,
    .reset_defaults = audio_page_reset_defaults,
    .run_fullscreen = audio_page_run_fullscreen,
    .busy           = audio_page_busy,
    .field          = audio_page_field,
};
