/* retro video backends: "sw" (NN scale to RGB565 in RAM, one copy into fb0's
 * back page, pan) and "overlay" (native-size RGB565 into fb1, DSS vid1
 * scales) and "fbdev"
 * (any framebuffer without the OMAP plane ioctls: nearest scale into the shared
 * Framebuffer back buffer, fb_swap presents).
 * fb0 runs 16bpp with yres_virtual 960 (32bpp gets no second page, measured).
 * A pan is latched by the DSS at the next vsync (shadow registers + GO bit:
 * inferred from the omapfb driver, not measured), so present() pans at once and
 * the NEXT write into that page first waits until a vsync has passed. */
#define _GNU_SOURCE
#include "retro.h"
#include "framebuffer.h"
#include "hardware.h"
#include "fb_drm.h"
#include "kms_probe.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#include "omap_plane.h"
#define PW 800
#define PH 480

double vstat_conv, vstat_present, vstat_wait;
unsigned vstat_vsync_waits;

static int fd0 = -1, have_orig;
static struct fb_var_screeninfo orig0, var0;
static uint16_t *fb0m; static size_t fb0len; static unsigned line0;   /* in pixels */
static double vs_last, vs_period = 1.0 / 60.5;   /* last seen vsync, period */

void vsync_wait(void)
{
    if (fd0 >= 0) ioctl(fd0, OMAPFB_WAITFORVSYNC, 0);
    double t = now_s();
    if (vs_last > 0 && t - vs_last > 0.012 && t - vs_last < 0.021)
        vs_period = vs_period * 0.95 + (t - vs_last) * 0.05;
    vs_last = t; vstat_vsync_waits++;
}

/* A vsync after pan_time has happened if the predicted next vsync after
 * pan_time is in the past; otherwise wait for it. */
void vsync_guard(double pan_time)
{
    if (vs_last <= 0) { vsync_wait(); return; }
    double k = (pan_time - vs_last) / vs_period;
    double next = vs_last + ((double)(long)k + 1.0) * vs_period;
    if (now_s() < next + 0.001) vsync_wait();
}

int fb0_open(void)
{
    if (fd0 >= 0) return 0;
    fd0 = open("/dev/fb0", O_RDWR);
    if (fd0 < 0 || ioctl(fd0, FBIOGET_VSCREENINFO, &orig0) < 0) { perror("fb0"); return -1; }
    have_orig = 1;
    struct fb_var_screeninfo v = orig0;
    v.xres = v.xres_virtual = PW; v.yres = PH; v.yres_virtual = 2 * PH;
    v.rotate = (unsigned)fb_landscape_var_rotate("/dev/fb0");   /* shared policy: 0 or 180, VRFB only */
    v.xoffset = v.yoffset = 0; v.bits_per_pixel = 16; v.activate = FB_ACTIVATE_NOW;
    memset(&v.red, 0, 3 * sizeof v.red); memset(&v.transp, 0, sizeof v.transp);
    v.red.offset = 11; v.red.length = 5; v.green.offset = 5; v.green.length = 6; v.blue.length = 5;
    struct fb_fix_screeninfo fix;
    if (ioctl(fd0, FBIOPUT_VSCREENINFO, &v) < 0 || ioctl(fd0, FBIOGET_VSCREENINFO, &var0) < 0 ||
        ioctl(fd0, FBIOGET_FSCREENINFO, &fix) < 0) { perror("fb0 mode"); return -1; }
    if (var0.bits_per_pixel != 16 || var0.yres_virtual < 2 * PH) {
        fprintf(stderr, "retro: fb0 gave %ubpp virt %u, need 16bpp x2 pages\n",
                var0.bits_per_pixel, var0.yres_virtual); return -1;
    }
    line0 = fix.line_length / 2; fb0len = fix.smem_len;
    fb0m = mmap(NULL, fb0len, PROT_READ | PROT_WRITE, MAP_SHARED, fd0, 0);
    if (fb0m == MAP_FAILED) { fb0m = NULL; perror("fb0 mmap"); return -1; }
    memset(fb0m, 0, (size_t)line0 * 2 * PH * 2);
    return 0;
}

void fb0_restore(void)
{
    if (fd0 >= 0 && have_orig) {
        if (fb0m) memset(fb0m, 0, (size_t)line0 * 2 * PH * 2);
        ioctl(fd0, FBIOPUT_VSCREENINFO, &orig0); ioctl(fd0, FBIOPAN_DISPLAY, &orig0);
    }
}

static int pan0(unsigned page)
{
    var0.yoffset = page * PH; var0.xoffset = 0;
    return ioctl(fd0, FBIOPAN_DISPLAY, &var0);
}

/* Destination rectangle on the 800x480 panel (square pixels assumed). integer:
 * snap the height to an integer multiple of h when that fills >= 90%. */
void video_dst_rect(unsigned w, unsigned h, float aspect, int integer,
                    unsigned *x, unsigned *y, unsigned *dw, unsigned *dh)
{
    video_fit_rect(PW, PH, w, h, aspect, integer, x, y, dw, dh);
}

static inline void row_to_565(uint16_t *d, const void *s, unsigned w, int fmt)
{
    if (fmt == PF_RGB565) { memcpy(d, s, w * 2); return; }
    if (fmt == PF_XRGB8888) {
        const uint32_t *p = s;
        unsigned i = 0;
#ifdef __ARM_NEON
        /* 8 px at a time, bit-identical to the loop below: the scalar loop took ~45 ns/px, 12 ms of a 14.3 ms frame at 640x400 */
        for (; i + 8 <= w; i += 8) {
            uint8x8x4_t v = vld4_u8((const uint8_t *)(p + i));   /* little-endian XRGB: B, G, R, X */
            uint16x8_t o = vshll_n_u8(v.val[2], 8);
            o = vsriq_n_u16(o, vshll_n_u8(v.val[1], 8), 5);
            o = vsriq_n_u16(o, vshll_n_u8(v.val[0], 8), 11);
            vst1q_u16(d + i, o);
        }
#endif
        for (; i < w; i++) { uint32_t c = p[i];
            d[i] = (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x1F)); }
        return;
    }
    const uint16_t *p = s;
    for (unsigned i = 0; i < w; i++) { uint16_t c = p[i];
        d[i] = (uint16_t)(((c & 0x7FE0) << 1) | ((c >> 4) & 0x20) | (c & 0x1F)); }
}

/* ---- sw backend ---- */
static uint16_t *sw_ram, *sw_line;
static unsigned sw_w, sw_h, sw_x, sw_y, sw_dw, sw_dh, sw_page = 1, sw_clear = 2;
static float sw_aspect;
static unsigned *sw_xmap, *sw_ymap;
static int sw_ready;
static double sw_pan_t;

static int sw_init(void)
{
    if (fb0_open()) return -1;
    sw_ram = malloc(PW * PH * 2); sw_line = malloc(4096 * 2);
    sw_xmap = malloc(PW * sizeof *sw_xmap); sw_ymap = malloc(PH * sizeof *sw_ymap);
    pan0(0); sw_page = 1;
    return sw_ram && sw_line && sw_xmap && sw_ymap ? 0 : -1;
}

static void sw_frame(const void *data, unsigned w, unsigned h, size_t pitch, int fmt, float aspect)
{
    double t0 = now_s();
    if (w != sw_w || h != sw_h || aspect != sw_aspect) {
        if (w > 4096 || h > 4096) return;
        sw_w = w; sw_h = h; sw_aspect = aspect;
        video_dst_rect(w, h, aspect, 1, &sw_x, &sw_y, &sw_dw, &sw_dh);
        for (unsigned i = 0; i < sw_dw; i++) sw_xmap[i] = (unsigned)(((uint64_t)i * w * 2 + w) / (2 * sw_dw));
        for (unsigned j = 0; j < sw_dh; j++) sw_ymap[j] = (unsigned)(((uint64_t)j * h * 2 + h) / (2 * sw_dh));
        sw_clear = 2;   /* both pages need their borders blanked */
        fprintf(stderr, "retro: video %ux%u -> %ux%u at %u,%u (sw)\n", w, h, sw_dw, sw_dh, sw_x, sw_y);
    }
    unsigned prev = ~0u;
    for (unsigned j = 0; j < sw_dh; j++) {
        uint16_t *d = sw_ram + (size_t)j * sw_dw;
        unsigned sy = sw_ymap[j];
        if (sy == prev) { memcpy(d, d - sw_dw, sw_dw * 2); continue; }
        prev = sy;
        const unsigned char *s = (const unsigned char *)data + (size_t)sy * pitch;
        if (sw_dw == w) { row_to_565(d, s, w, fmt); continue; }
        row_to_565(sw_line, s, w, fmt);
        if (sw_dw == 2 * w) {
            uint32_t *d32 = (uint32_t *)d;
            for (unsigned i = 0; i < w; i++) { uint32_t p = sw_line[i]; d32[i] = p | (p << 16); }
        } else
            for (unsigned i = 0; i < sw_dw; i++) d[i] = sw_line[sw_xmap[i]];
    }
    sw_ready = 1;
    vstat_conv += now_s() - t0;
}

static void sw_present(void)
{
    if (!sw_ready) return;
    double t0 = now_s();
    vsync_guard(sw_pan_t);              /* the back page may still be on screen */
    double tg = now_s(); vstat_wait += tg - t0; t0 = tg;
    uint16_t *pg = fb0m + (size_t)sw_page * PH * line0;
    if (sw_clear) { memset(pg, 0, (size_t)line0 * PH * 2); sw_clear--; }
    if (sw_dw == PW && line0 == PW)
        memcpy(pg + (size_t)sw_y * PW, sw_ram, (size_t)PW * sw_dh * 2);
    else
        for (unsigned j = 0; j < sw_dh; j++)
            memcpy(pg + (size_t)(sw_y + j) * line0 + sw_x, sw_ram + (size_t)j * sw_dw, sw_dw * 2);
    pan0(sw_page);
    sw_pan_t = now_s();
    sw_page ^= 1; sw_ready = 0;
    vstat_present += sw_pan_t - t0;
}

static void fb0_fill(uint16_t c)
{
    if (!fb0m) return;
    size_t n = (size_t)line0 * 2 * PH;
    for (size_t i = 0; i < n; i++) fb0m[i] = c;
}

static void sw_close(void) { fb0_restore(); }

const VideoBackend video_sw = { "sw", sw_init, sw_frame, sw_present, fb0_fill, sw_close };

/* ---- overlay backend (fb1 / vid1, DSS scaler with its stock coefficients) ---- */
static int fd1 = -1, ov_saved, ov_pages;
static struct fb_var_screeninfo ov_orig, ov_var;
static struct ofb_plane ov_porig;
static struct ofb_plane ov_live;               /* the plane as configured and enabled: the idle lock puts it back */
static struct ofb_mem ov_morig;
/* fb0 as a library Framebuffer, only so the idle lock has a surface (fb_init is what registers it).  Opened
 * after fb0_open: fb_init's rotation step finds fb0 already at the landscape policy and PUTs nothing, and it
 * takes the 16bpp the overlay keeps on fb0.  The lock draws on page 0, the page fb0_open leaves shown. */
static Framebuffer ov_fb;
static int ov_fb_open;
static unsigned char *ov_map; static size_t ov_maplen; static unsigned ov_line;
static unsigned ov_w, ov_h, ov_page; static float ov_aspect;
static int ov_ready; static double ov_pan_t;
static uint16_t ov_row[4096];

/* The patched kernel's omapdss has scale_mode (0 stock, 1 sharp, 2 soft-sharp),
 * read at the next overlay setup.  Sharp is clearly best for emulators (stock
 * and soft ring on edges); set it for our run and put the old value back on
 * exit, since other apps may rely on it.  The stock kernel lacks the file: skip. */
#define SCALE_MODE "/sys/module/omapdss/parameters/scale_mode"
static char scale_prev[16];
static void scale_mode_set(int on)
{
    if (on) {
        FILE *f = fopen(SCALE_MODE, "r");
        if (!f) return;
        if (!fgets(scale_prev, sizeof scale_prev, f)) scale_prev[0] = 0;
        fclose(f);
        scale_prev[strcspn(scale_prev, "\r\n")] = 0;
    }
    const char *v = on ? "1" : scale_prev;
    if (!v[0]) return;
    FILE *f = fopen(SCALE_MODE, "w");
    if (f) { fputs(v, f); fclose(f); }
    if (!on) scale_prev[0] = 0;
}

static int ov_init(void)
{
    if (fb0_open()) return -1;
    pan0(0);
    if (fb_init(&ov_fb, "/dev/fb0") < 0) fprintf(stderr, "retro: idle lock unavailable (fb_init on fb0 failed)\n");
    else ov_fb_open = 1;
    fd1 = open("/dev/fb1", O_RDWR);
    if (fd1 < 0 || ioctl(fd1, FBIOGET_VSCREENINFO, &ov_orig) < 0 ||
        ioctl(fd1, OMAPFB_QUERY_PLANE, &ov_porig) < 0 || ioctl(fd1, OMAPFB_QUERY_MEM, &ov_morig) < 0) {
        perror("retro: overlay fb1"); return -1;
    }
    ov_saved = 1;
    scale_mode_set(1);
    return 0;
}

/* With omap2fb.vrfb=y the driver (omapfb check_fb_size -> omap_vrfb_min_phys_size)
 * demands the frame PLUS (2048 - width rounded up to 32 bytes) * 32 rows * bytespp
 * of "wrap" space, or the mode PUT fails and the overlay never configures.
 * Without VRFB (rotate_type 1) the pad is not needed. */
static size_t ov_vrfb_extra(unsigned w)
{
    char t[16] = "";
    FILE *f = fopen("/sys/class/graphics/fb1/rotate_type", "r");
    if (f) { if (!fgets(t, sizeof t, f)) t[0] = 0; fclose(f); }
    if (atoi(t) != 2) return 0;
    unsigned ru = (w + 15) & ~15u;                  /* 16bpp: 32-byte pages */
    return ru >= 2048 ? 0 : (size_t)(2048 - ru) * 32 * 2;
}

static int ov_config(unsigned w, unsigned h, float aspect)
{
    struct ofb_plane pl = ov_porig; pl.enabled = 0;
    ioctl(fd1, OMAPFB_SETUP_PLANE, &pl);
    if (ov_map) { munmap(ov_map, ov_maplen); ov_map = NULL; }
    for (ov_pages = 2; ov_pages >= 1; ov_pages--) {
        struct ofb_mem mi = ov_morig;
        mi.size = (uint32_t)(((size_t)w * h * 2 * ov_pages + ov_vrfb_extra(w) + 4095) & ~(size_t)4095);
        if (ioctl(fd1, OMAPFB_SETUP_MEM, &mi) < 0) continue;
        struct fb_var_screeninfo v = ov_orig;
        v.xres = v.xres_virtual = w; v.yres = h; v.yres_virtual = h * ov_pages;
        v.xoffset = v.yoffset = 0; v.bits_per_pixel = 16; v.rotate = var0.rotate; v.nonstd = 0;   /* follow fb0 as set by fb0_open (not orig0: the launcher's tall rotate); VRFB 180 must turn the overlay too */
        memset(&v.red, 0, 3 * sizeof v.red); memset(&v.transp, 0, sizeof v.transp);
        v.red.offset = 11; v.red.length = 5; v.green.offset = 5; v.green.length = 6; v.blue.length = 5;
        v.activate = FB_ACTIVATE_NOW;
        if (ioctl(fd1, FBIOPUT_VSCREENINFO, &v) < 0) continue;
        ioctl(fd1, FBIOGET_VSCREENINFO, &ov_var);
        if (ov_var.yres_virtual < h * ov_pages) continue;
        break;
    }
    if (ov_pages < 1) { perror("retro: overlay mode"); return -1; }
    struct fb_fix_screeninfo f;
    ioctl(fd1, FBIOGET_FSCREENINFO, &f);
    ov_line = f.line_length; ov_maplen = f.smem_len;
    ov_map = mmap(NULL, ov_maplen, PROT_READ | PROT_WRITE, MAP_SHARED, fd1, 0);
    if (ov_map == MAP_FAILED) { ov_map = NULL; perror("retro: overlay mmap"); return -1; }
    memset(ov_map, 0, ov_maplen);
    unsigned x, y, dw, dh;
    video_dst_rect(w, h, aspect, 0, &x, &y, &dw, &dh);
    pl = ov_porig; pl.pos_x = x; pl.pos_y = y; pl.out_width = dw; pl.out_height = dh; pl.enabled = 1;
    ov_live = pl;
    if (ioctl(fd1, OMAPFB_SETUP_PLANE, &pl) < 0) { perror("retro: overlay plane"); return -1; }
    ov_w = w; ov_h = h; ov_aspect = aspect; ov_page = ov_pages > 1 ? 1 : 0;
    fprintf(stderr, "retro: video %ux%u -> %ux%u at %u,%u (overlay, %d page%s)\n",
            w, h, dw, dh, x, y, ov_pages, ov_pages > 1 ? "s" : "");
    return 0;
}

static void ov_frame(const void *data, unsigned w, unsigned h, size_t pitch, int fmt, float aspect)
{
    double t0 = now_s();
    if (w > 4096 || h > 4096) return;
    if ((w != ov_w || h != ov_h || aspect != ov_aspect) && ov_config(w, h, aspect)) { ov_w = 0; return; }
    if (!ov_map) return;
    if (ov_pages > 1) { vsync_guard(ov_pan_t); double tg = now_s(); vstat_wait += tg - t0; }   /* counted in conv too: it runs inside run() */
    unsigned char *pg = ov_map + (size_t)ov_page * h * ov_line;
    for (unsigned j = 0; j < h; j++)
    {
        /* convert into RAM, then copy the row: 16-bit stores straight into the
         * uncached overlay memory cost far more than a burst memcpy */
        if (fmt == PF_RGB565) memcpy(pg + (size_t)j * ov_line, (const unsigned char *)data + j * pitch, w * 2);
        else { row_to_565(ov_row, (const unsigned char *)data + j * pitch, w, fmt);
               memcpy(pg + (size_t)j * ov_line, ov_row, w * 2); }
    }
    ov_ready = 1;
    vstat_conv += now_s() - t0;
}

static void ov_present(void)
{
    hw_blank_poll();   /* fb_swap does this on the sw path; the overlay never reaches it, so it never blanked */
    if (fb_lock_due()) {
        /* An input woke the panel and the idle lock will take the screen: the overlay plane sits above fb0,
         * so it is switched off while the lock draws there and back on after.  A wake that locks nothing
         * leaves the plane alone. */
        omap_plane_hide(fd1, &ov_live);
        fb_lock_check();
        omap_plane_put(fd1, &ov_live);
    }
    if (!ov_ready) return;
    double t0 = now_s();
    if (ov_pages > 1) {
        ov_var.yoffset = ov_page * ov_h; ov_var.xoffset = 0;
        ioctl(fd1, FBIOPAN_DISPLAY, &ov_var);
        ov_page ^= 1;
    }
    ov_pan_t = now_s(); ov_ready = 0;
    vstat_present += ov_pan_t - t0;
}

static void ov_close(void)
{
    if (fd1 >= 0 && ov_saved) {
        struct ofb_plane off = ov_porig; off.enabled = 0;
        ioctl(fd1, OMAPFB_SETUP_PLANE, &off);
        if (ov_map) munmap(ov_map, ov_maplen);
        ioctl(fd1, OMAPFB_SETUP_MEM, &ov_morig);
        ioctl(fd1, FBIOPUT_VSCREENINFO, &ov_orig);
        ioctl(fd1, OMAPFB_SETUP_PLANE, &ov_porig);
        ov_saved = 0;
        scale_mode_set(0);
    }
    if (ov_fb_open) { fb_close(&ov_fb); ov_fb_open = 0; }
    fb0_restore();
}

const VideoBackend video_overlay = { "overlay", ov_init, ov_frame, ov_present, fb0_fill, ov_close };

/* ---- fbdev backend: any framebuffer, no OMAP plane ioctls ---- */
static Framebuffer gfb;
static int gfb_open;
static unsigned *g_xmap, *g_ymap;
static unsigned g_w, g_h, g_x, g_y, g_dw, g_dh;
static float g_aspect;

static int gfb_init(void)
{
    fb_set_bpp("/dev/fb0", 32);
    if (fb_init(&gfb, "/dev/fb0") < 0) { fprintf(stderr, "retro: cannot open /dev/fb0\n"); return -1; }
    gfb_open = 1;
    g_xmap = malloc(gfb.width * sizeof *g_xmap); g_ymap = malloc(gfb.height * sizeof *g_ymap);
    fb_clear(&gfb, 0); fb_swap(&gfb);
    return g_xmap && g_ymap ? 0 : -1;
}

static int g_fresh;   /* the surface holds a frame drawn since the last present (the pause menu, a read-back) */

static void gfb_frame(const void *data, unsigned w, unsigned h, size_t pitch, int fmt, float aspect)
{
    double t0 = now_s();
    if (!gfb_open || w == 0 || h == 0 || w > 4096 || h > 4096) return;
    if (w != g_w || h != g_h || aspect != g_aspect) {
        g_w = w; g_h = h; g_aspect = aspect;
        video_fit_rect(gfb.width, gfb.height, w, h, aspect, 1, &g_x, &g_y, &g_dw, &g_dh);
        video_build_map(g_xmap, g_dw, w); video_build_map(g_ymap, g_dh, h);
        fb_clear(&gfb, 0);
        fprintf(stderr, "retro: video %ux%u -> %ux%u at %u,%u (fbdev)\n", w, h, g_dw, g_dh, g_x, g_y);
    }
    unsigned char *dst = (unsigned char *)gfb.back_buffer +
        ((size_t)g_y * gfb.width + g_x) * gfb.bytes_per_pixel;
    video_blit_nearest(dst, (size_t)gfb.width * gfb.bytes_per_pixel, gfb.bytes_per_pixel,
                       g_dw, g_dh, g_xmap, g_ymap, data, pitch, fmt);
    g_fresh = 1;
    vstat_conv += now_s() - t0;
}

/* Zero-copy frames (retro_hw.c): a GPU frame in a scanout buffer goes on the KMS plane in place of the
 * surface, at the rect gfb_frame would draw it on the surface carried through the plane's map. The commit
 * never waits for the display: a frame that finds the last commit still pending is held, and the frame
 * loop's idle wait commits it once that flip is in (video_kms_retry), unless a newer frame replaces it. */
static const FbDrmScanout *zc_next, *zc_held;
static unsigned zc_w, zc_h; static float zc_aspect;
static int zc_shown, zc_broken, zc_drop, zc_ever;  /* zc_drop: this GPU frame had no free scanout buffer */

int video_kms_ok(void) { return gfb_open && gfb.kms && !gfb.sw_rotate && !zc_broken; }

void video_kms_queue(const void *s, unsigned w, unsigned h, float aspect)
{
    zc_next = (const FbDrmScanout *)s; zc_held = NULL; zc_drop = !s; zc_w = w; zc_h = h; zc_aspect = aspect;
}

void video_kms_own(void)
{
    zc_next = zc_held = NULL; zc_drop = 0;
    if (zc_shown) { fb_drm_own(); zc_shown = 0; g_w = 0; }
}

/* The pause menu closed: a GPU core's later fallback to the CPU surface must not show the menu. */
void video_kms_menu_closed(void)
{
    if (!gfb_open || !zc_ever) return;
    for (int i = 0; i < 2; i++) { fb_clear(&gfb, 0); fb_swap(&gfb); }
    video_kms_own();
}

/* s on the plane: 0 committed (counted in vstat_present), 1 held for video_kms_retry, -1 read-back for good */
static int zc_commit(const FbDrmScanout *s)
{
    int mw, mh, mx, my, pw, ph, x, y, cw, ch;
    fb_drm_mode_size(&mw, &mh);
    kms_fit_rect((int)gfb.width, (int)gfb.height, mw, mh, fb_drm_fill(), &mx, &my, &pw, &ph);
    video_kms_rect(gfb.width, gfb.height, zc_w, zc_h, zc_aspect, mx, my, pw, ph, &x, &y, &cw, &ch);
    double t0 = now_s();
    int rc = fb_drm_scanout_show(s, (int)zc_w, (int)zc_h, x, y, cw, ch);
    if (rc < 0) {
        fprintf(stderr, "retro: hw render: plane commit failed (%s), read-back from now on\n", strerror(errno));
        zc_broken = 1; zc_shown = 1; video_kms_own(); return -1;
    }
    if (rc > 0) { zc_held = s; return 1; }   /* the last frame still waits for its vblank, or the display is dark */
    zc_held = NULL;
    vstat_present += now_s() - t0;
    if (!zc_shown) fprintf(stderr, "retro: video %ux%u -> %dx%d at %d,%d (KMS plane, mode %dx%d)\n", zc_w, zc_h, cw, ch, x, y, mw, mh);
    zc_shown = zc_ever = 1;
    return 0;
}

static void zc_present(void)
{
    const FbDrmScanout *s = zc_next; zc_next = NULL;
    hw_blank_poll();
    if (fb_lock_due()) { video_kms_own(); fb_lock_check(); }
    zc_commit(s);
}

int video_kms_retry(void)
{
    return zc_held && gfb_open && !zc_broken && zc_commit(zc_held) == 0;
}

static void gfb_present(void)
{
    if (!gfb_open) return;
    if (zc_drop) { zc_drop = 0; return; }   /* the plane keeps the frame it shows */
    if (zc_next) { zc_present(); return; }
    if (zc_shown && !g_fresh) {
        /* A dupe pass (the core gave no new frame): the GPU buffer stays on the plane.  Re-owning it here put
         * the CPU surface (an older picture, or the pause menu) back and the plane alternated at the core's rate.
         * A frame drawn on the surface since (the pause menu) is not a dupe and goes out below. */
        hw_blank_poll();
        if (!fb_lock_due()) return;
        video_kms_own(); fb_lock_check();
    }
    double t0 = now_s();
    fb_swap(&gfb);
    g_fresh = 0;
    video_kms_own();   /* after the copy: the surface comes back with this frame on it */
    vstat_present += now_s() - t0;
}

static void gfb_fill(uint16_t c)
{
    if (!gfb_open) return;
    unsigned r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    fb_clear(&gfb, RGB((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)));
    fb_swap(&gfb);
    video_kms_own();
    g_w = 0;
}

static void gfb_close(void)
{
    if (gfb_open) { fb_clear(&gfb, 0); fb_swap(&gfb); video_kms_own(); fb_close(&gfb); gfb_open = 0; }
    free(g_xmap); free(g_ymap); g_xmap = g_ymap = NULL;
}

const VideoBackend video_fbdev = { "fbdev", gfb_init, gfb_frame, gfb_present, gfb_fill, gfb_close };

void video_row565(uint16_t *d, const void *s, unsigned w, int fmt) { row_to_565(d, s, w, fmt); }
