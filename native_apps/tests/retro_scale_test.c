/* Host regression for retro/retro_scale.c, the geometry and pixel half of the
 * generic fbdev video backend.
 *
 *   cd native_apps && gcc -Wall -Wextra -I retro -o build/retro_scale_test \
 *       tests/retro_scale_test.c retro/retro_scale.c && ./build/retro_scale_test
 *
 *   A  video_fit_rect: aspect-correct, centred, integer snap, any panel size
 *   B  the 800x480 results the OMAP backends rely on are unchanged
 *   C  video_build_map: nearest source index, identity and 2x
 *   D  video_blit_nearest: 32bpp and 16bpp output from each source format
 *   E  an unsupported destination depth is rejected and writes nothing
 *   F  video_resolve: the backend choice, with and without the OMAP display subsystem
 *   G  video_kms_rect: the plane rect of a frame that bypasses the surface
 *   H  video_zc_pick: which scanout buffer the next GPU frame may be drawn into
 */
#include "retro.h"

#include <stdio.h>
#include <string.h>

static int fails;
static int checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        fails++;
        printf("FAIL %s\n", what);
    }
}

int main(void)
{
    unsigned x, y, dw, dh;

    /* A: a 1920x1080 TV with a 4:3 640x480 core: height fills, width centred */
    video_fit_rect(1920, 1080, 640, 480, 4.0f / 3.0f, 0, &x, &y, &dw, &dh);
    check(dh == 1080 && dw == 1440 && x == 240 && y == 0, "A1 4:3 on 16:9 is pillarboxed and centred");
    video_fit_rect(1920, 1000, 640, 480, 4.0f / 3.0f, 1, &x, &y, &dw, &dh);
    check(dh == 960 && dw == 1280 && y == 20 && x == 320, "A2 integer scale snaps to 2x when it fills 90 percent");
    video_fit_rect(800, 480, 1024, 100, 0.0f, 0, &x, &y, &dw, &dh);
    check(dw <= 800 && dh <= 480 && dw == 800, "A3 a wide source is limited by the panel width");
    video_fit_rect(800, 480, 320, 240, 0.0f, 1, &x, &y, &dw, &dh);
    check(dh == 480 && dw == 640 && x == 80 && y == 0, "A4 aspect 0 falls back to w/h");

    /* B: the shipped panel */
    video_fit_rect(800, 480, 320, 240, 4.0f / 3.0f, 1, &x, &y, &dw, &dh);
    check(dw == 640 && dh == 480 && x == 80 && y == 0, "B1 320x240 on 800x480");
    video_fit_rect(800, 480, 640, 400, 1.6f, 1, &x, &y, &dw, &dh);
    check(dw == 768 && dh == 480 && x == 16 && y == 0, "B2 640x400 on 800x480");

    /* C */
    unsigned m[8];
    video_build_map(m, 4, 4);
    check(m[0] == 0 && m[1] == 1 && m[2] == 2 && m[3] == 3, "C1 identity map");
    video_build_map(m, 8, 4);
    check(m[0] == 0 && m[1] == 0 && m[2] == 1 && m[3] == 1 && m[7] == 3, "C2 2x map");

    /* D: 2x2 source scaled to 4x4 */
    uint32_t s32[4] = { 0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0x00FFFFFFu };
    unsigned xm[4], ym[4];
    video_build_map(xm, 4, 2);
    video_build_map(ym, 4, 2);
    uint32_t out32[16];
    check(video_blit_nearest(out32, 4 * 4, 4, 4, 4, xm, ym, s32, 2 * 4, PF_XRGB8888) == 0, "D1 blit 32 returns 0");
    check(out32[0] == 0x00FF0000u && out32[3] == 0x0000FF00u && out32[12] == 0x000000FFu &&
          out32[15] == 0x00FFFFFFu && out32[5] == 0x00FF0000u, "D2 32bpp quadrants and 2x2 blocks");
    uint16_t s565[4] = { 0xF800, 0x07E0, 0x001F, 0xFFFF };
    check(video_blit_nearest(out32, 4 * 4, 4, 4, 4, xm, ym, s565, 2 * 2, PF_RGB565) == 0 &&
          out32[0] == 0x00FF0000u && out32[3] == 0x0000FF00u && out32[12] == 0x000000FFu &&
          out32[15] == 0x00FFFFFFu, "D3 565 source expands to full range 888");
    uint16_t s1555[4] = { 0x7C00, 0x03E0, 0x001F, 0x7FFF };
    check(video_blit_nearest(out32, 4 * 4, 4, 4, 4, xm, ym, s1555, 2 * 2, PF_0RGB1555) == 0 &&
          out32[0] == 0x00FF0000u && out32[15] == 0x00FFFFFFu, "D4 1555 source");
    uint16_t out16[16];
    check(video_blit_nearest(out16, 4 * 2, 2, 4, 4, xm, ym, s32, 2 * 4, PF_XRGB8888) == 0 &&
          out16[0] == 0xF800 && out16[3] == 0x07E0 && out16[12] == 0x001F && out16[15] == 0xFFFF,
          "D5 565 output");

    /* E */
    uint32_t guard[16];
    memset(guard, 0xAB, sizeof guard);
    check(video_blit_nearest(guard, 16, 3, 4, 4, xm, ym, s32, 8, PF_XRGB8888) == -1 &&
          guard[0] == 0xABABABABu, "E1 depth 3 rejected, destination untouched");

    /* F: video_resolve: rw20 (omapdss present) keeps its choices, a board without it is always fbdev */
    check(!strcmp(video_resolve("overlay", 1), "overlay"), "F1 omap: overlay stays overlay");
    check(!strcmp(video_resolve("fbdev", 1), "fbdev"), "F2 omap: fbdev stays fbdev");
    check(!strcmp(video_resolve("sw", 1), "sw") && !strcmp(video_resolve(NULL, 1), "sw") &&
          !strcmp(video_resolve("bogus", 1), "sw"), "F3 omap: sw, none and unknown are sw");
    check(!strcmp(video_resolve("overlay", 0), "fbdev") && !strcmp(video_resolve("sw", 0), "fbdev") &&
          !strcmp(video_resolve(NULL, 0), "fbdev") && !strcmp(video_resolve("fbdev", 0), "fbdev"),
          "F4 no omap: every request is fbdev");

    /* G: video_kms_rect: the fallback's rect on the surface, carried through the surface->mode map of the plane */
    {
        int x, y, w, h;
        video_kms_rect(800, 480, 640, 480, 4.0f / 3, 0, 0, 800, 480, &x, &y, &w, &h);
        check(x == 80 && y == 0 && w == 640 && h == 480, "G1 surface = mode: the video_fit_rect result");
        video_kms_rect(800, 480, 640, 480, 4.0f / 3, 60, 0, 1800, 1080, &x, &y, &w, &h);
        check(x == 240 && y == 0 && w == 1440 && h == 1080, "G2 800x480 fit on 1920x1080: 4:3 centred, full height");
        video_kms_rect(800, 480, 640, 480, 4.0f / 3, 0, 0, 1920, 1080, &x, &y, &w, &h);
        check(x == 192 && y == 0 && w == 1536 && h == 1080, "G3 fill: stretched with the surface");
        video_kms_rect(800, 480, 400, 200, 2.0f, 0, 0, 1600, 960, &x, &y, &w, &h);
        check(x == 0 && y == 80 && w == 1600 && h == 800, "G4 letterboxed in y, 2x mode");
        video_kms_rect(1280, 720, 640, 480, 4.0f / 3, 0, 0, 1366, 768, &x, &y, &w, &h);
        check(x >= 0 && w > 0 && x + w <= 1366 && y >= 0 && y + h <= 768 && h == 768, "G5 odd ratio: inside the mode, full height");
    }

    /* H: video_zc_pick: the scanout buffer a GPU frame may be drawn into, never the one on the plane nor the queued one */
    {
        int b0[3] = { 0, 0, 0 }, b1[3] = { 1, 0, 0 }, b2[3] = { 1, 1, 0 }, b3[3] = { 0, 1, 1 }, b4[3] = { 1, 1, 1 };
        check(video_zc_pick(3, b0, 0) == 0, "H1 all free: the next in turn");
        check(video_zc_pick(3, b0, 2) == 2, "H2 all free, turn 2: buffer 2");
        check(video_zc_pick(3, b1, 0) == 1, "H3 the turn's buffer is on the plane: the next free one");
        check(video_zc_pick(3, b2, 0) == 2, "H4 shown and queued: the third");
        check(video_zc_pick(3, b3, 1) == 0, "H5 the search wraps past the end");
        check(video_zc_pick(3, b4, 0) == -1, "H6 none free: -1 (the frame is dropped)");
        check(video_zc_pick(3, b0, 5) == 2 || video_zc_pick(3, b0, 5) == 0, "H7 a turn past n stays inside");
        check(video_zc_pick(0, b0, 0) == -1, "H8 no buffers: -1");
    }

    printf("retro_scale_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
