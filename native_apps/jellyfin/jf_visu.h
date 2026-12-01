/* jf_visu.h - music-visualiser engine for Ludfin: a warp-feedback picture in
 * an 8-bit indexed image, no framebuffer and no device I/O (see jf_visu.c).
 * The struct is public so a caller can embed it; init allocates, free releases. */
#ifndef JF_VISU_H
#define JF_VISU_H

#include <stdbool.h>
#include <stdint.h>

/* A scene is one (field, wave, palette) triple; indices below. */
enum { JF_VISU_F_ZOOM, JF_VISU_F_TUNNEL, JF_VISU_F_SPIRAL, JF_VISU_F_RIPPLE, JF_VISU_F_KALEIDO, JF_VISU_NFIELDS };
enum { JF_VISU_W_SCOPE, JF_VISU_W_RING, JF_VISU_W_MIRROR, JF_VISU_W_BARS, JF_VISU_W_RADIAL, JF_VISU_NWAVES };
enum { JF_VISU_P_FIRE, JF_VISU_P_OCEAN, JF_VISU_P_NEON, JF_VISU_P_SUNSET, JF_VISU_P_RAINBOW, JF_VISU_NPALS };

typedef struct { int field, wave, pal; } JfVisuScene;

#define JF_VISU_TAB 1360       /* radial table length: rmaxi + 1 on the largest image (JF_VISU_MAX_DIM square: r <= 1358); 384 here once overran at > 640 px */

typedef struct {
    int w, h;                  /* image size, 16..JF_VISU_MAX_DIM each */
    uint8_t *img[2];           /* double buffer; img[cur] is the finished frame */
    int cur;
    uint32_t *off[2];          /* two warp maps: source index of the top-left pixel */
    uint32_t *wgt[2];          /* four packed 8-bit bilinear weights per pixel */
    uint16_t *rad, *ang;       /* per pixel, once at init: radius in 1/16 px, angle in 1/3072 turn */
    int act;                   /* map in use; 1-act is the one being built */
    bool building;             /* a field is under construction in 1-act */
    int row;                   /* next row to build */
    int rows_last;             /* rows built by the last step (test hook) */
    int fields;                /* fields swapped in after init (test hook) */
    bool have_time;
    uint32_t next_ms;          /* when the next scene build may start */
    bool flash_on;             /* the beat flash setting: a beat lifts the palette and thickens the wave (default off) */
    uint32_t rng;
    JfVisuScene scene;         /* the scene on screen (its wave and palette) */
    JfVisuScene nsc;           /* the scene whose field map is being built (== scene between builds) */
    int rmaxi, inv_rmax;       /* largest radius in px, 2^24 / rmaxi */
    int bxo, byo, wedge, spin; /* the field being built: pan (16.16), kaleidoscope wedge angle and spin */
    int32_t tab_a[JF_VISU_TAB], tab_b[JF_VISU_TAB];   /* per-radius: C,S (rotate+scale) or scale,dtheta (kaleidoscope) */
    int16_t sin_tab[3072];     /* full period, amplitude 32767 */
    int16_t atan_tab[513];     /* atan(i/512) in 1/3072 turn */
    uint8_t sqrt_tab[256];     /* 255*sqrt(i/255) */
    uint32_t recip[513];       /* 65536 / n */
    int16_t tw_re[128], tw_im[128], win[256];   /* 256-point FFT twiddles and Hann window, Q15 */
    uint8_t bitrev[256];
    uint16_t spec[128];        /* last spectrum magnitudes (FFT of the latest 256 samples) */
    int bass_avg, beat_cd, flash, beats;
    uint32_t pal[256];         /* shown: 0x00RRGGBB */
    uint32_t pal_cur[256];     /* base palette (fade applied, flash not) */
    uint32_t pal_tgt[256];     /* the scene's family at the current hue */
    uint32_t pal_from[256];    /* palette when the crossfade began */
    bool pal_ok, fading;
    int hk, hfam;              /* hue step and family pal_tgt was built for */
    uint32_t fade_t0;
} JfVisu;

/* The engine's largest side: the per-frame map work grows with the area, so the loop picks an integer factor that keeps the
 * image near 400-640 px wide (jf_visu_factor) and the surface shows it scaled up. */
#define JF_VISU_MAX_DIM 1920   /* init bound: n 1 on the largest framebuffer (1920x1200) */
#define JF_VISU_AUTO_DIM 640   /* the widest image jf_visu_factor picks, and AUTO's floor of detail */
/* The integer upscale factor for a surface of fbw pixels: 2 up to 1280 wide (800 -> 400 px, the RW20's size; 1280 -> 640),
 * then the smallest factor that brings the image to 640 or fewer (1920 -> 3). */
int jf_visu_factor(int fbw);
/* The image side for a surface side and factor: rounded UP, so the image covers the surface and the present clips the
 * overhang (under n px), instead of leaving a black border. */
int jf_visu_side(int fbside, int n);

/* VISU DETAIL setting values (login.visu_detail): AUTO adapts on a wide screen, the others fix the divisor n of the screen size. */
enum { JF_VISU_DET_AUTO = 0, JF_VISU_DET_HIGH, JF_VISU_DET_MEDIUM, JF_VISU_DET_LOW, JF_VISU_DET_COUNT };
#define JF_VISU_BUDGET_MS 22     /* AUTO steps down when the mean (step + present) over a window exceeds this */
#define JF_VISU_WINDOW 30        /* frames per decision */
#define JF_VISU_AUTO_NARROW 800  /* a screen this wide or less is not adapted: AUTO = n 2 (the RW20) */
/* The divisor a session STARTS at: HIGH 1, MEDIUM 2, LOW 3 (raised until the image fits JF_VISU_MAX_DIM); AUTO 2 on a screen
 * of JF_VISU_AUTO_NARROW or less, else 1. */
int jf_visu_n_for(int setting, int fbw);
typedef struct { int n, cap, adaptive, sum, cnt; } JfVisuPace;
void jf_visu_pace_init(JfVisuPace *p, int setting, int fbw);
/* Pure (no clock): feed each frame's step+present ms, get the n to use.  Only AUTO on a wide screen ever changes it: at the end of
 * a window whose mean exceeds JF_VISU_BUDGET_MS, n goes up one (less detail), never past jf_visu_factor(fbw), never back down. */
int jf_visu_pace(JfVisuPace *p, int frame_ms);
/* Setting label text: "AUTO" / "HIGH" / "MEDIUM" / "LOW" (out of range = AUTO). */
static inline const char *jf_visu_detail_name(int setting) {
    return setting == JF_VISU_DET_HIGH ? "HIGH" : setting == JF_VISU_DET_MEDIUM ? "MEDIUM" : setting == JF_VISU_DET_LOW ? "LOW" : "AUTO";
}
bool jf_visu_init(JfVisu *v, int w, int h);
void jf_visu_free(JfVisu *v);
/* ONE frame; mono may be NULL when n == 0. */
void jf_visu_step(JfVisu *v, const int16_t *mono, int n, uint32_t now_ms);
const uint8_t *jf_visu_image(const JfVisu *v);
const uint32_t *jf_visu_palette(const JfVisu *v);
int jf_visu_w(const JfVisu *v);
int jf_visu_h(const JfVisu *v);

/* pure pieces (host-tested) */
/* 256-point FFT magnitudes (bins 0..127) of the last <= 256 of n samples (zero padded, DC removed, Hann). */
void jf_visu_spectrum(const JfVisu *v, const int16_t *in, int n, uint16_t *mag128);
/* palette family fam at hue 0..3071 (a hue rotation of the stops); entry 0 is black. */
void jf_visu_pal_family(const JfVisu *v, int fam, int hue, uint32_t *out256);
/* per-channel (a*(256-t) + b*t) >> 8, t 0..256: t == 0 gives a, t == 256 gives b. */
void jf_visu_pal_mix(const uint32_t *a, const uint32_t *b, int t, uint32_t *out256);

/* test hooks */
int jf_visu_rows_built_last_step(const JfVisu *v);
int jf_visu_fields(const JfVisu *v);
int jf_visu_beats(const JfVisu *v);
void jf_visu_scene(const JfVisu *v, int *field, int *wave, int *pal);
/* which: 0 = active map, 1 = the one under construction */
void jf_visu_map_peek(const JfVisu *v, int which, const uint32_t **off, const uint32_t **wgt);
/* reseed the scene chooser and pick a random starting scene (init uses a fixed seed, so every
 * launch would otherwise start on the same scene and walk the same sequence) */
void jf_visu_seed(JfVisu *v, uint32_t seed);
/* force a scene now: field map rebuilt whole into the active map, palette instant */
void jf_visu_set_scene(JfVisu *v, int field, int wave, int pal);
/* the beat flash (palette lift + thicker wave on a beat): off by default, beats are still detected and counted */
void jf_visu_set_flash(JfVisu *v, bool on);
/* start the next scene now (the one-tap "next"): the build runs over the next steps, then the dwell timer restarts; no-op while one is building */
void jf_visu_next_scene(JfVisu *v, uint32_t now_ms);
/* build rows [y0,y1) of the given field into the spare map (times one chunk) */
void jf_visu_test_build_rows(JfVisu *v, int field, int y0, int y1);

#endif
