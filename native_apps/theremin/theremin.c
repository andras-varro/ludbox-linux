/*
 * theremin — Tap-a-Theremin, a continuous-pitch touch instrument.
 *
 * An app with its own launcher tile, not a test tool.  It also happens to be
 * the one caller of the streaming-audio path (audio_stream_start()).
 *
 * Screen layout:
 *   The play area is a colour-coded pad — touch and slide to play.
 *   X axis (left→right): 200 Hz → 2000 Hz (continuous glissando)
 *
 *   Touch down  → sound begins with fade-in
 *   Touch held  → pitch follows finger X position smoothly
 *   Touch up    → the note releases over the SUSTAIN time (20 ms to 3 s, exponential)
 *
 *   Two sliders below: SUSTAIN (release time) and REVERB (wet mix 0-60 %, off at 0).
 *   Drag to set; Tab / pad LB RB pick one, Left/Right change it.  Saved in
 *   arca_config.conf (theremin_sustain, theremin_reverb).  A left mouse button
 *   plays like a finger.
 *
 *   The app installs its own fill on the continuous stream (voice_fill) and runs
 *   the release and reverb in theremin_dsp.h; common/audio.c is not involved.
 *
 *   A frequency bar below the pad shows the current pitch.
 *   Static stars in the margins.  Back arrow top-left (Select / Start / B also leave).
 *
 * Run on device:
 *   /opt/games/theremin /dev/fb0 /dev/input/touchscreen0
 *
 * Build (from native_apps/) — build-and-deploy.sh does; by hand it is that script's
 * soft-float compiler and ALSA flags:
 *   arm-linux-gnueabi-gcc -march=armv7-a -mtune=cortex-a8 -mfpu=neon -mfloat-abi=softfp \
 *     -O2 -I. -DAUDIO_OUT_HAVE_ALSA -Iarm-deps-softfp/usr/include \
 *     theremin/theremin.c \
 *     common/audio.c common/audio_gen.c common/audio_out.c common/audio_wav.c \
 *     common/config.c common/touch_input.c common/framebuffer.c \
 *     common/hardware.c common/board.c common/common.c \
 *     -o build/theremin -lm -Larm-deps-softfp/usr/lib -lasound
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <math.h>
#include <stdbool.h>

#include "../common/audio.h"
#include "../common/touch_input.h"
#include "../common/framebuffer.h"
#include "../common/hardware.h"
#include "../common/common.h"
#include "../common/logger.h"
#include "../common/top_bar.h"
#include "../common/gamepad.h"
#include "../common/pointer.h"
#include "../common/config.h"
#include "../common/focus_ring.h"
#include "theremin_dsp.h"

static Logger logger;

/* ── layout ──────────────────────────────────────────────────────────────── */

/* Play-area rectangle (all values adapt to portrait / landscape via runtime globals) */
#define PAD_X      (SCREEN_SAFE_LEFT + 5)
/* under the shared bar (back arrow + title) and the LOW / HIGH labels */
#define PAD_Y      (SCREEN_SAFE_TOP + 70 > TOP_BAR_BOTTOM + 26 ? SCREEN_SAFE_TOP + 70 : TOP_BAR_BOTTOM + 26)
#define PAD_W      (SCREEN_SAFE_WIDTH - 10)
/* 130 below the pad: frequency bar, readout, then the SUSTAIN / REVERB sliders (never in the pad) */
#define PAD_H      (SCREEN_SAFE_BOTTOM - PAD_Y - 130)

/* Frequency mapping */
#define FREQ_MIN   200
#define FREQ_MAX   2000

/* Number of visual column colour bands */
#define NUM_COLS   16

/* ── state ───────────────────────────────────────────────────────────────── */
static volatile bool running = true;
static void sig_handler(int s) { (void)s; running = false; }

typedef struct {
    int      x, y;       /* screen coords of current touch */
    int      freq;       /* current frequency */
    bool     active;     /* currently touching/playing */
} TapState;

/* ── colour helpers ──────────────────────────────────────────────────────── */

/* Map column index → rainbow hue (indigo at 0, red at NUM_COLS-1) */
static uint32_t col_color(int col)
{
    float t   = (float)col / (NUM_COLS - 1);
    float hue = 260.0f - t * 260.0f;   /* 260 (indigo) → 0 (red) */
    float s = 0.85f, v = 0.55f;
    float c = v * s;
    float xc = c * (1.0f - fabsf(fmodf(hue / 60.0f, 2.0f) - 1.0f));
    float m  = v - c;
    float r = 0, g = 0, b = 0;
    if      (hue < 60)  { r=c;  g=xc; b=0;  }
    else if (hue < 120) { r=xc; g=c;  b=0;  }
    else if (hue < 180) { r=0;  g=c;  b=xc; }
    else if (hue < 240) { r=0;  g=xc; b=c;  }
    else if (hue < 300) { r=xc; g=0;  b=c;  }
    else                { r=c;  g=0;  b=xc; }
    return RGB((int)((r+m)*255), (int)((g+m)*255), (int)((b+m)*255));
}

/* Linear blend between two colours (t 0=a, 255=b) */
static uint32_t blend(uint32_t a, uint32_t b, int t)
{
    int ra=(a>>16)&0xff, ga=(a>>8)&0xff, ba=a&0xff;
    int rb=(b>>16)&0xff, gb=(b>>8)&0xff, bb=b&0xff;
    return RGB(ra+(rb-ra)*t/255, ga+(gb-ga)*t/255, ba+(bb-ba)*t/255);
}

/* ── mapping ─────────────────────────────────────────────────────────────── */

static int freq_from_x(int x)
{
    int rel = x - PAD_X;
    if (rel < 0) rel = 0;
    if (rel > PAD_W) rel = PAD_W;
    return FREQ_MIN + (rel * (FREQ_MAX - FREQ_MIN)) / PAD_W;
}

static bool in_pad(int x, int y)
{
    return x >= PAD_X && x < PAD_X + PAD_W &&
           y >= PAD_Y && y < PAD_Y + PAD_H;
}

/* ── draw routines ───────────────────────────────────────────────────────── */

static void draw_stars(Framebuffer *fb)
{
    /* Static dots in the side margins (no twinkle: the screen is redrawn only
     * on change) — positions scale with screen size; none under the bar rows. */
    int w = (int)fb->width, h = (int)fb->height;
    int sx[] = { 15,    w-50, 25,    w-30, 10,    w-20, 18,    w-40, 12,    w-25 };
    int sy[] = { h*50/480,  h*50/480,  h*150/480, h*120/480, h*260/480,
                 h*200/480, h*380/480, h*350/480, h*440/480, h*430/480 };
    for (int i = 0; i < 10; i++) {
        if (sy[i] <= TOP_BAR_BOTTOM) continue;
        int bright = 50 + (i * 37) % 80;
        uint32_t c = RGB(bright, bright, bright);
        fb_draw_pixel(fb, sx[i],     sy[i],     c);
        fb_draw_pixel(fb, sx[i]+1,   sy[i],     c);
        fb_draw_pixel(fb, sx[i],     sy[i]+1,   c);
    }
}

static void draw_header(Framebuffer *fb)
{
    fb_draw_text(fb, PAD_X,                  PAD_Y - 18,
                 "< LOW",  RGB(100, 100, 255), 1);
    const char *rlab = "HIGH >";
    fb_draw_text(fb, PAD_X + PAD_W - text_measure_width(rlab, 1),
                 PAD_Y - 18, rlab, RGB(255, 80, 80), 1);
    const char *flab = "FREQUENCY";
    fb_draw_text(fb, PAD_X + PAD_W/2 - text_measure_width(flab, 1)/2,
                 PAD_Y - 18, flab, RGB(160, 160, 160), 1);
}

static void draw_pad(Framebuffer *fb, const TapState *tap)
{
    /* Colour bands with smooth vertical gradient */
    for (int c = 0; c < NUM_COLS; c++) {
        int bx  = PAD_X + (c * PAD_W) / NUM_COLS;
        int bx2 = PAD_X + ((c+1) * PAD_W) / NUM_COLS;
        uint32_t base = col_color(c);
        int col_w = bx2 - bx - 1;
        for (int row_y = 0; row_y < PAD_H; row_y++) {
            int blend_factor = (row_y * 56) / PAD_H;
            uint32_t colour = blend(base, COLOR_BLACK, blend_factor);
            fb_fill_rect(fb, bx, PAD_Y + row_y, col_w, 1, colour);
        }
    }

    /* Pad border */
    fb_draw_rect(fb, PAD_X-2, PAD_Y-2, PAD_W+4, PAD_H+4, COLOR_WHITE);

    /* While playing: vertical indicator line + dot at touch position */
    if (tap->active) {
        /* Vertical indicator line spanning full pad height */
        uint32_t line_col = RGB(255, 255, 255);
        for (int ly = PAD_Y; ly < PAD_Y + PAD_H; ly++) {
            /* Semi-transparent: blend with a dimmer shade away from touch Y */
            int dist = abs(ly - tap->y);
            int alpha = 255 - (dist * 200 / PAD_H);
            if (alpha < 40) alpha = 40;
            uint32_t c = blend(line_col, COLOR_BLACK, 255 - alpha);
            fb_draw_pixel(fb, tap->x, ly, c);
            fb_draw_pixel(fb, tap->x - 1, ly, blend(c, COLOR_BLACK, 80));
            fb_draw_pixel(fb, tap->x + 1, ly, blend(c, COLOR_BLACK, 80));
        }

        /* Dot at current touch position */
        fb_fill_circle(fb, tap->x, tap->y, 12, COLOR_WHITE);
        fb_draw_circle(fb, tap->x, tap->y, 14, RGB(200, 200, 255));
        fb_draw_circle(fb, tap->x, tap->y, 15, RGB(150, 150, 200));
    }
}

static void draw_freq_bar(Framebuffer *fb, const TapState *tap)
{
    int bar_y = PAD_Y + PAD_H + 14;
    int bar_h = 22;

    /* Track */
    fb_fill_rect(fb, PAD_X,   bar_y,   PAD_W,   bar_h,   RGB(20, 20, 20));
    fb_draw_rect(fb, PAD_X-1, bar_y-1, PAD_W+2, bar_h+2, RGB(60, 60, 60));

    if (!tap->active) return;

    int fill    = (tap->freq - FREQ_MIN) * PAD_W / (FREQ_MAX - FREQ_MIN);
    int col_idx = (tap->freq - FREQ_MIN) * (NUM_COLS-1) / (FREQ_MAX - FREQ_MIN);
    if (col_idx < 0) col_idx = 0;
    if (col_idx >= NUM_COLS) col_idx = NUM_COLS - 1;
    fb_fill_rect(fb, PAD_X, bar_y, fill, bar_h, col_color(col_idx));

    /* Sine squiggle on top of the bar */
    for (int px = 0; px < fill - 1; px++) {
        float phase = (float)px / fill * 6.0f * 3.14159f;
        int bump_y  = bar_y + bar_h/2 - (int)(sinf(phase) * (bar_h/3));
        fb_draw_pixel(fb, PAD_X + px, bump_y,     COLOR_WHITE);
        fb_draw_pixel(fb, PAD_X + px, bump_y + 1, RGB(200, 200, 200));
    }
}

static void draw_info(Framebuffer *fb, const TapState *tap)
{
    if (tap->active) {
        char info[64];
        snprintf(info, sizeof(info), "FREQ: %4d HZ", tap->freq);
        int iw = text_measure_width(info, 2);
        fb_draw_text(fb, screen_base_width/2 - iw/2, PAD_Y + PAD_H + 42,
                     info, COLOR_YELLOW, 2);
    } else {
        const char *hint = "TOUCH AND SLIDE TO PLAY";
        int hw = text_measure_width(hint, 2);
        fb_draw_text(fb, screen_base_width/2 - hw/2, PAD_Y + PAD_H + 42,
                     hint, RGB(120, 120, 120), 2);
    }
}


/* ── sliders: SUSTAIN (release time) and REVERB (wet mix) ────────────────── */

#define SL_N       2
#define FOCUS_BACK SL_N            /* keyboard/pad focus stop after the sliders: the bar's back arrow */
#define FOCUS_STOPS (SL_N + 1)     /* SUSTAIN -> REVERB -> BACK -> SUSTAIN */
#define SL_GAP     30
#define SL_TRACK_H 30
#define SL_PAD     8     /* the touch hit box reaches this far above and below the track */

typedef struct { const char *label; int val, max, step; } Slider;

static void sl_rect(int i, int *x, int *y, int *w, int *h)
{
    int sw = (PAD_W - SL_GAP) / SL_N;
    *x = PAD_X + i * (sw + SL_GAP);
    *y = PAD_Y + PAD_H + 84;
    *w = sw;
    *h = SL_TRACK_H;
}

static int sl_hit(int px, int py)
{
    for (int i = 0; i < SL_N; i++) {
        int x, y, w, h;
        sl_rect(i, &x, &y, &w, &h);
        if (px >= x && px < x + w && py >= y - SL_PAD && py < y + h + SL_PAD) return i;
    }
    return -1;
}

static int sl_from_x(const Slider *s, int i, int px)
{
    int x, y, w, h;
    sl_rect(i, &x, &y, &w, &h);
    int rel = px - x;
    if (rel < 0) rel = 0;
    if (rel > w) rel = w;
    return (rel * s->max + w / 2) / w;
}

static void draw_sliders(Framebuffer *fb, const Slider *sl, int focus, bool ring)
{
    for (int i = 0; i < SL_N; i++) {
        int x, y, w, h;
        sl_rect(i, &x, &y, &w, &h);
        const Slider *s = &sl[i];
        char val[24];
        if (i == 0) {
            int cs = (int)(th_sustain_seconds(s->val) * 100.0f + 0.5f);
            snprintf(val, sizeof(val), "%d.%02d S", cs / 100, cs % 100);
        } else {
            snprintf(val, sizeof(val), "%d %%", s->val);
        }
        fb_draw_text(fb, x, y - 16, s->label, RGB(160, 160, 160), 1);
        fb_draw_text(fb, x + w - text_measure_width(val, 1), y - 16, val, COLOR_YELLOW, 1);

        fb_fill_rect(fb, x, y, w, h, RGB(20, 20, 20));
        fb_draw_rect(fb, x - 1, y - 1, w + 2, h + 2, RGB(60, 60, 60));
        int fill = s->val * w / s->max;
        fb_fill_rect(fb, x, y, fill, h, col_color(i == 0 ? 3 : 11));
        int tx = x + fill - 4;
        if (tx < x) tx = x;
        if (tx > x + w - 8) tx = x + w - 8;
        fb_fill_rect(fb, tx, y - 3, 8, h + 6, COLOR_WHITE);
        if (ring && i == focus) ui_focus_ring(fb, x - 1, y - 1, w + 2, h + 2, 3, true);
    }
}

/* ── the voice: our own fill on the continuous stream ────────────────────── */

typedef struct {
    ThDsp    dsp;
    AudioOsc osc;
    Audio   *audio;
} Voice;

static Voice voice;
static const char FILL_OWNER[] = "theremin";

#define FILL_BLOCK 1024

static long voice_fill(void *ctx, int16_t *buf, long frames, int channels)
{
    Voice *v = (Voice *)ctx;
    if (!th_active(&v->dsp)) return 0;          /* the stream zeroed buf: silence costs nothing */
    int16_t mono[FILL_BLOCK];
    for (long done = 0; done < frames; ) {
        long n = frames - done < FILL_BLOCK ? frames - done : FILL_BLOCK;
        if (th_voice(&v->dsp)) audio_osc_render(&v->osc, AUDIO_OSC_GLIDE, mono, n);
        else                   memset(mono, 0, (size_t)n * sizeof(int16_t));
        th_process(&v->dsp, mono, n);
        audio_interleave(mono, n, channels, buf + done * channels);
        done += n;
    }
    return frames;
}

static void voice_install(void)
{
    if (audio_out_fill_owner(&voice.audio->out) != FILL_OWNER)
        audio_out_set_fill(&voice.audio->out, voice_fill, &voice, FILL_OWNER);
}

static void save_settings(const Slider *sl)
{
    Config cfg;
    config_init(&cfg);
    config_load(&cfg);
    config_set_int(&cfg, "theremin_sustain", sl[0].val);
    config_set_int(&cfg, "theremin_reverb", sl[1].val);
    config_save(&cfg);
}
/* ── main ────────────────────────────────────────────────────────────────── */

int main(int argc, char *argv[])
{
    const char *fb_dev    = (argc > 1) ? argv[1] : "/dev/fb0";
    const char *touch_dev = (argc > 2) ? argv[2] : "/dev/input/touchscreen0";

    logger_init(&logger, "theremin", LOG_LEVEL_DEBUG, true);

    signal(SIGINT,  sig_handler);
    signal(SIGTERM, sig_handler);

    Framebuffer fb;
    /* Pin 32bpp — /dev/fb0 keeps whatever ran last (see fb_set_bpp). */
    fb_set_bpp(fb_dev, 32);

    if (fb_init(&fb, fb_dev) < 0) {
        LOG_ERROR(&logger, "Cannot open framebuffer: %s", fb_dev); return 1;
    }

    /* Touch is optional: a unit without a screen touch plays with a mouse (touch_init
     * returns -1 with an inert struct, touch_present() is false). */
    TouchInput touch;
    touch_init(&touch, touch_dev);
    touch_set_screen_size(&touch, screen_base_width, screen_base_height);

    GamepadManager gp;
    gamepad_init(&gp);

    Pointer ptr;
    pointer_init(&ptr);                     /* after touch_init: SCREEN_SAFE_* */

    Audio audio;
    if (audio_init(&audio) != 0) {
        LOG_ERROR(&logger, "Cannot open audio");
        gamepad_close(&gp); touch_close(&touch); fb_close(&fb); return 1;
    }
    /* Audio.logger is gone: it was never read.  Streaming diagnostics go to
     * stderr from audio.c. */

    /* The voice: our own fill on the continuous stream, so the release and the
     * reverb live here and common/audio.c stays as every other app uses it. */
    Config cfg;
    config_init(&cfg);
    config_load(&cfg);
    Slider sl[SL_N] = {
        { "SUSTAIN", config_get_int(&cfg, "theremin_sustain", 0), 100, 5 },
        { "REVERB",  config_get_int(&cfg, "theremin_reverb",  0),  60, 3 },
    };
    for (int i = 0; i < SL_N; i++) {
        if (sl[i].val < 0) sl[i].val = 0;
        if (sl[i].val > sl[i].max) sl[i].val = sl[i].max;
    }
    voice.audio = &audio;
    th_init(&voice.dsp, audio.sample_rate);
    th_set_sustain(&voice.dsp, sl[0].val);
    th_set_reverb(&voice.dsp, sl[1].val);
    voice_install();

    /* The shared bar: a back arrow (leaves) and the title.  The app has no sub-state. */
    TopBar bar;
    top_bar_init(&bar, true, false);
    bar.title = "THEREMIN";

    TapState tap      = { 0 };
    TapState drawn    = { 0 };      /* what the panel shows */
    bool dirty         = true;      /* something visible changed: redraw + swap */
    int  drawn_press   = TB_NONE;
    bool was_playing   = false;
    int  last_log_freq = 0;         /* for throttled debug output */
    int  drag          = -1;        /* slider under the finger */
    int  focus         = 0;         /* focused slider (keyboard / pad) */
    bool ring          = false;     /* the focus ring shows only after a key */
    bool drawn_ring    = false;
    int  drawn_focus   = 0, drawn_val[SL_N] = { -1, -1 };
    bool hint          = false, drawn_hint = false;
    uint32_t save_at   = 0;         /* a change is saved once it has been still this long */
    bool save_due      = false;

    LOG_INFO(&logger, "THEREMIN  fb=%s  touch=%s", fb_dev, touch_dev);

    while (running) {
        touch_poll(&touch);
        TouchState s   = touch_get_state(&touch);
        uint32_t   now = get_time_ms();

        /* ── pad / keyboard: Select/Backspace, Start/Esc, pad B leave like the arrow ── */
        InputState in;
        gamepad_poll(&gp, &in, 0, 0, false);
        gamepad_tick(&gp, now);
        if (in.buttons[BTN_ID_BACK].pressed || in.buttons[BTN_ID_PAUSE].pressed ||
            in.buttons[BTN_ID_CANCEL].pressed)
            running = false;

        /* The mouse: motion moves the arrow, the held left button becomes this
         * frame's touch at it, so it plays exactly like a finger. */
        {
            const ButtonState *kb = in.buttons;
            bool nav = kb[BTN_ID_UP].pressed   || kb[BTN_ID_DOWN].pressed  ||
                       kb[BTN_ID_LEFT].pressed || kb[BTN_ID_RIGHT].pressed ||
                       kb[BTN_ID_NEXT].pressed || kb[BTN_ID_PREV].pressed;
            pointer_update(&ptr, &in, s.pressed, nav, &s);
        }
        /* ── back arrow (a press and release on it leave) ── */
        if (top_bar_touch(&bar, &s) == TB_BACK)
            running = false;
        if ((int)bar.press != drawn_press) dirty = true;

        /* ── sliders: touch drags, Tab / LB / RB pick, Left / Right change ── */
        if (s.pressed) {
            if (ring) { ring = false; dirty = true; }       /* a touch hides the ring */
            int h = sl_hit(s.x, s.y);
            if (h >= 0) { drag = h; focus = h; }
        }
        if (drag >= 0 && !s.held) drag = -1;
        {
            int before[SL_N] = { sl[0].val, sl[1].val };
            if (drag >= 0) sl[drag].val = sl_from_x(&sl[drag], drag, s.x);
            bool key = false;
            if (in.buttons[BTN_ID_NEXT].pressed || in.buttons[BTN_ID_PREV].pressed) {
                int step = in.buttons[BTN_ID_NEXT].pressed ? 1 : FOCUS_STOPS - 1;
                if (ring) focus = (focus + step) % FOCUS_STOPS;
                key = true;
            }
            /* ACTION / JUMP: on the back stop they leave (as the arrow does); anywhere else they only show the ring */
            bool act = in.buttons[BTN_ID_ACTION].pressed || in.buttons[BTN_ID_JUMP].pressed;
            if (act) {
                if (ring && focus == FOCUS_BACK) running = false;
                key = true;
            }
            int dir = (btn_step(&in.buttons[BTN_ID_RIGHT]) ? 1 : 0) -
                      (btn_step(&in.buttons[BTN_ID_LEFT])  ? 1 : 0);
            if (dir) {
                if (ring && focus < SL_N) {
                    int v = sl[focus].val + dir * sl[focus].step;
                    sl[focus].val = v < 0 ? 0 : v > sl[focus].max ? sl[focus].max : v;
                }
                key = true;
            }
            if (key && !ring) { ring = true; dirty = true; }
            if (sl[0].val != before[0]) th_set_sustain(&voice.dsp, sl[0].val);
            if (sl[1].val != before[1]) th_set_reverb(&voice.dsp, sl[1].val);
            if (sl[0].val != before[0] || sl[1].val != before[1]) {
                save_due = true; save_at = now + 600;
            }
        }
        if (save_due && drag < 0 && (int32_t)(now - save_at) >= 0) {
            save_settings(sl);
            save_due = false;
        }

        /* ── theremin logic ── */
        if (s.held && drag < 0 && in_pad(s.x, s.y)) {
            int freq = freq_from_x(s.x);

            if (!was_playing) {
                /* Touch just started: a fresh oscillator from silence, or the one
                 * still releasing (its phase carries on and the pitch glides). */
                if (!th_voice(&voice.dsp)) {
                    audio_osc_init(&voice.osc, audio.sample_rate, (double)freq,
                                   audio_voice_peak(audio.vol));
                    voice.osc.amp = 1.0;        /* the envelope owns the level */
                }
                voice.osc.target_freq = (double)freq;
                th_gate(&voice.dsp, true);
                was_playing = true;

                LOG_INFO(&logger, "PLAY freq=%dHz", freq);
                last_log_freq = freq;
            } else {
                /* Finger moved or held — update frequency */
                voice.osc.target_freq = (double)freq;

                /* Throttled debug: only log when frequency changes >50 Hz */
                if (abs(freq - last_log_freq) > 50) {
                    LOG_DEBUG(&logger, "SLIDE freq=%dHz", freq);
                    last_log_freq = freq;
                }
            }

            /* Update visual state */
            tap.x      = s.x;
            tap.y      = s.y;
            tap.freq   = freq;
            tap.active = true;
        } else {
            if (was_playing) {
                /* Touch released or moved outside pad: the release runs in the fill */
                th_gate(&voice.dsp, false);
                was_playing = false;

                LOG_INFO(&logger, "STOP");
            }
            tap.active = false;
        }

        /* A unit with no touch and no mouse cannot play: say so (re-evaluated every
         * pass; gamepad_tick() rescans /dev/input about once a second). */
        hint = !touch_present(&touch) && !in.mouse_connected;

        /* ── render: only when something visible changed ── */
        if (tap.active != drawn.active ||
            (tap.active && (tap.x != drawn.x || tap.y != drawn.y || tap.freq != drawn.freq)))
            dirty = true;
        if (hint != drawn_hint || ring != drawn_ring || focus != drawn_focus ||
            sl[0].val != drawn_val[0] || sl[1].val != drawn_val[1])
            dirty = true;

        bool tick = top_bar_tick(&bar, now);    /* 1 Hz: clock / CPU text changed */
        bool presented = false;
        if (dirty) {
            fb_clear(&fb, RGB(8, 8, 18));
            draw_stars(&fb);
            draw_header(&fb);
            draw_pad(&fb, &tap);
            draw_freq_bar(&fb, &tap);
            draw_info(&fb, &tap);
            draw_sliders(&fb, sl, focus, ring);
            if (hint) {
                const char *m = "CONNECT A MOUSE TO PLAY";
                int mw = text_measure_width(m, 2);
                fb_fill_rect(&fb, PAD_X + PAD_W/2 - mw/2 - 12, PAD_Y + PAD_H/2 - 18, mw + 24, 36, RGB(8, 8, 18));
                fb_draw_text(&fb, PAD_X + PAD_W/2 - mw/2, PAD_Y + PAD_H/2 - 7, m, COLOR_YELLOW, 2);
            }
            top_bar_draw(&fb, &bar);
            if (ring && focus == FOCUS_BACK) top_bar_draw_focus(&fb, &bar.L, TB_BACK);
            fb_swap(&fb);
            pointer_invalidate(&ptr);               /* the frame lacks the arrow */
            drawn = tap;
            drawn_press = (int)bar.press;
            drawn_hint = hint; drawn_ring = ring; drawn_focus = focus;
            drawn_val[0] = sl[0].val; drawn_val[1] = sl[1].val;
            dirty = false;
            presented = true;
        } else if (tick && !top_bar_info_present(&fb, &bar, NULL)) {
            dirty = true;                       /* a full frame is needed: next pass */
        } else if (tick) {
            pointer_repaint(&ptr);              /* the partial present may have covered it */
        }
        /* The arrow alone (its own rects); a still mouse paints nothing. */
        if (pointer_paint(&ptr, &fb)) presented = true;
        (void)presented;

        /* ⚠️ Service the continuous stream every pass: voice_fill() renders the
         * note, its release and the reverb tail, and returns 0 (silence) when
         * there is nothing left.  Re-install the fill if the stream was reopened
         * (a lost USB card puts the mix bus back). */
        voice_install();
        audio_pump(&audio);

        /* Frame pacing.  Every path MUST sleep, to yield CPU and to keep the hardware
         * watchdog fed.  The open stream must be serviced at least every
         * audio_cont_service_interval_us() (measured ~55 ms on the RW20, and the
         * function is the authority), so the idle wait is 10 ms, clamped to a third
         * of that ceiling if the device reports less: well inside it, and ~100
         * passes/s of a loop that now draws nothing.  While playing, 4 ms (~250
         * passes/s) keeps the pitch following the finger and the chunks fed without
         * the 1 kHz spin of a 1 ms wait. */
        long idle_us = 10000;
        long ceil_us = audio_cont_service_interval_us(&audio);
        if (ceil_us > 0 && ceil_us / 3 < idle_us) idle_us = ceil_us / 3 > 2000 ? ceil_us / 3 : 2000;
        usleep(was_playing ? 4000 : idle_us);
    }

    /* Clean shutdown: let the note fall at the fastest release and drop the reverb
     * so the stream ends on silence, then hand the stream back to the mix bus. */
    if (save_due) save_settings(sl);
    th_gate(&voice.dsp, false);
    th_set_sustain(&voice.dsp, 0);
    th_set_reverb(&voice.dsp, 0);
    for (int i = 0; i < 100 && th_active(&voice.dsp); i++) {
        audio_pump(&audio);
        usleep(5000);
    }
    audio_out_set_fill(&audio.out, audio_cont_fill_mix, &audio, "mix bus");

    fb_fade_out(&fb);
    audio_close(&audio);
    gamepad_close(&gp);
    touch_close(&touch);
    fb_close(&fb);
    logger_close(&logger);
    return 0;
}
