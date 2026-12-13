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
 *   Touch up    → sound fades out and stops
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

static Logger logger;

/* ── layout ──────────────────────────────────────────────────────────────── */

/* Play-area rectangle (all values adapt to portrait / landscape via runtime globals) */
#define PAD_X      (SCREEN_SAFE_LEFT + 5)
/* under the shared bar (back arrow + title) and the LOW / HIGH labels */
#define PAD_Y      (SCREEN_SAFE_TOP + 70 > TOP_BAR_BOTTOM + 26 ? SCREEN_SAFE_TOP + 70 : TOP_BAR_BOTTOM + 26)
#define PAD_W      (SCREEN_SAFE_WIDTH - 10)
#define PAD_H      (SCREEN_SAFE_BOTTOM - PAD_Y - 100)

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

    TouchInput touch;
    if (touch_init(&touch, touch_dev) < 0) {
        LOG_ERROR(&logger, "Tap-a-Theremin needs a touchscreen (cannot open %s)", touch_dev);
        fb_close(&fb); return 1;
    }
    touch_set_screen_size(&touch, screen_base_width, screen_base_height);

    GamepadManager gp;
    gamepad_init(&gp);

    Audio audio;
    if (audio_init(&audio) != 0) {
        LOG_ERROR(&logger, "Cannot open audio");
        gamepad_close(&gp); touch_close(&touch); fb_close(&fb); return 1;
    }
    /* Audio.logger is gone: it was never read.  Streaming diagnostics go to
     * stderr from audio.c. */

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

        /* ── back arrow (a press and release on it leave) ── */
        if (top_bar_touch(&bar, &s) == TB_BACK)
            running = false;
        if ((int)bar.press != drawn_press) dirty = true;

        /* ── theremin logic ── */
        if (s.held && in_pad(s.x, s.y)) {
            int freq = freq_from_x(s.x);

            if (!was_playing) {
                /* Touch just started */
                audio_stream_start(&audio, freq);
                was_playing = true;

                LOG_INFO(&logger, "PLAY freq=%dHz", freq);
                last_log_freq = freq;
            } else {
                /* Finger moved or held — update frequency */
                audio_stream_set_freq(&audio, freq);

                /* Throttled debug: only log when frequency changes >50 Hz */
                if (abs(freq - last_log_freq) > 50) {
                    LOG_DEBUG(&logger, "SLIDE freq=%dHz", freq);
                    last_log_freq = freq;
                }
            }

            /* Feed audio chunk every frame */
            audio_stream_chunk(&audio);

            /* Update visual state */
            tap.x      = s.x;
            tap.y      = s.y;
            tap.freq   = freq;
            tap.active = true;
        } else {
            if (was_playing) {
                /* Touch released or moved outside pad */
                LOG_DEBUG(&logger, "stopping stream...");
                audio_stream_stop(&audio);
                was_playing = false;

                LOG_INFO(&logger, "STOP");
            }
            tap.active = false;
        }

        /* ── render: only when something visible changed ── */
        if (tap.active != drawn.active ||
            (tap.active && (tap.x != drawn.x || tap.y != drawn.y || tap.freq != drawn.freq)))
            dirty = true;

        bool tick = top_bar_tick(&bar, now);    /* 1 Hz: clock / CPU text changed */
        if (dirty) {
            fb_clear(&fb, RGB(8, 8, 18));
            draw_stars(&fb);
            draw_header(&fb);
            draw_pad(&fb, &tap);
            draw_freq_bar(&fb, &tap);
            draw_info(&fb, &tap);
            top_bar_draw(&fb, &bar);
            fb_swap(&fb);
            drawn = tap;
            drawn_press = (int)bar.press;
            dirty = false;
        } else if (tick && !top_bar_info_present(&fb, &bar, NULL)) {
            dirty = true;                       /* a full frame is needed: next pass */
        }

        /* ⚠️ Service the continuous stream every frame, including after the finger
         * lifts.  audio_stream_stop() appends its 20 ms fade and leaves the stream
         * OPEN, so audio->cont stays true and this loop still owes it a service; with
         * none the ring drains and the device underruns, which is what a lift crack
         * sounds like.  All seven games call audio_pump() unconditionally for exactly
         * this reason.  Gated on !was_playing only to avoid servicing twice: while the
         * finger is down audio_stream_chunk() above has already done it. */
        if (!was_playing)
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

    /* Clean shutdown */
    if (was_playing)
        audio_stream_stop(&audio);

    fb_fade_out(&fb);
    audio_close(&audio);
    gamepad_close(&gp);
    touch_close(&touch);
    fb_close(&fb);
    logger_close(&logger);
    return 0;
}
