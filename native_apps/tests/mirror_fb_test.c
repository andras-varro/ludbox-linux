/* Host regression for the pure half of arca_mirror (screen_mirror/mirror_fb.c).
 *
 *   cd native_apps && gcc -Wall -Wextra -I ../screen_mirror -o build/mirror_fb_test \
 *       tests/mirror_fb_test.c ../screen_mirror/mirror_fb.c && ./build/mirror_fb_test
 *
 * What it asserts:
 *   A  visible-page offset: yoffset*stride + xoffset*bytes, with the RW20's
 *      8192-byte stride and its second page; a page past smem_len is refused;
 *   B  conversion: XRGB8888, BGRX8888 and RGB565 map to the destination shifts
 *      (565 channels scale to full 0..255), a 10-bit field reduces to its top
 *      8 bits, depths other than 16 and 32 and fields that do not fit are
 *      refused, row stride padding is skipped;
 *   C  tile diff: identical frames report nothing, one changed pixel reports
 *      its tile once, edge tiles are clipped, reported tiles are copied into
 *      the shown buffer so the next diff is empty;
 *   D  DRM framebuffers: linear XRGB8888, ARGB8888 and RGB565 are accepted
 *      with the matching bitfields (a modifier flag with linear passes), any
 *      other format or modifier is refused; the mapped span covers the offset,
 *      the padded rows and the last row's pixels, and a short pitch, an empty
 *      frame or an oversized span gives 0;
 *   E  PPM snapshot: P6 header, RGB byte order, padded rows skipped, RGB565 scaled,
 *      an empty size or an unsupported depth refused. */
#include "mirror_fb.h"

#include <drm/drm_fourcc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

typedef struct { uint32_t n, x[64], y[64], w[64], h[64]; } Rects;

static void rect_cb(void *ud, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    Rects *r = ud;

    if (r->n < 64) {
        r->x[r->n] = x; r->y[r->n] = y; r->w[r->n] = w; r->h[r->n] = h;
    }
    r->n++;
}

int main(void)
{
    MirrorConv c;
    MirrorFmt xrgb = { 32, 16, 8, 8, 8, 0, 8 };
    MirrorFmt bgrx = { 32, 0, 8, 8, 8, 16, 8 };
    MirrorFmt r565 = { 16, 11, 5, 5, 6, 0, 5 };
    uint32_t out[8];

    /* A */
    CHECK(mirror_visible_offset(0, 8192, 0, 32) == 0);
    CHECK(mirror_visible_offset(480, 8192, 0, 32) == 480u * 8192u);
    CHECK(mirror_visible_offset(3, 1600, 5, 16) == 3u * 1600u + 10u);
    CHECK(mirror_page_fits(0, 3200, 480, 800, 32, 3200u * 480u));
    CHECK(!mirror_page_fits(3200u * 480u, 3200, 480, 800, 32, 3200u * 480u));
    CHECK(mirror_page_fits(480u * 8192u, 8192, 480, 800, 32, 2u * 480u * 8192u));
    CHECK(!mirror_page_fits(0, 3200, 0, 800, 32, 100000));

    /* B */
    {
        uint32_t px32[2] = { 0x00FF8040, 0x00000001 };
        uint16_t px16[3] = { 0xF800, 0x07E0, 0x001F };
        uint8_t padded[16];

        CHECK(mirror_conv_init(&c, &xrgb, 0, 8, 16) == 0);
        mirror_convert(&c, (const uint8_t *)px32, 8, 2, 1, out);
        CHECK(out[0] == (0xFFu | (0x80u << 8) | (0x40u << 16)));
        CHECK(out[1] == (0x01u << 16));

        CHECK(mirror_conv_init(&c, &bgrx, 0, 8, 16) == 0);
        mirror_convert(&c, (const uint8_t *)px32, 8, 1, 1, out);
        CHECK(out[0] == (0x40u | (0x80u << 8) | (0xFFu << 16)));

        CHECK(mirror_conv_init(&c, &r565, 0, 8, 16) == 0);
        mirror_convert(&c, (const uint8_t *)px16, 6, 3, 1, out);
        CHECK(out[0] == 0x0000FFu);
        CHECK(out[1] == 0x00FF00u);
        CHECK(out[2] == 0xFF0000u);

        memset(padded, 0xAA, sizeof padded);
        memcpy(padded, px16, 4);
        memcpy(padded + 8, px16 + 1, 4);
        mirror_convert(&c, padded, 8, 2, 2, out);
        CHECK(out[0] == 0x0000FFu && out[1] == 0x00FF00u);
        CHECK(out[2] == 0x00FF00u && out[3] == 0xFF0000u);
    }
    {
        MirrorFmt deep = { 32, 20, 10, 10, 10, 0, 10 };
        uint32_t px = (0x3FFu << 20) | (0x200u << 10);

        CHECK(mirror_conv_init(&c, &deep, 0, 8, 16) == 0);
        mirror_convert(&c, (const uint8_t *)&px, 4, 1, 1, out);
        CHECK(out[0] == (0xFFu | (0x80u << 8)));
    }
    {
        MirrorFmt f24 = { 24, 16, 8, 8, 8, 0, 8 };
        MirrorFmt f8 = { 8, 5, 3, 2, 3, 0, 2 };
        MirrorFmt bad = { 16, 11, 8, 5, 6, 0, 5 };
        MirrorFmt none = { 32, 16, 0, 8, 8, 0, 8 };

        CHECK(mirror_conv_init(&c, &f24, 0, 8, 16) == -1);
        CHECK(mirror_conv_init(&c, &f8, 0, 8, 16) == -1);
        CHECK(mirror_conv_init(&c, &bad, 0, 8, 16) == -1);
        CHECK(mirror_conv_init(&c, &none, 0, 8, 16) == -1);
    }

    /* C */
    {
        enum { W = 70, H = 40 };
        static uint32_t shown[W * H], cur[W * H];
        Rects r;

        memset(&r, 0, sizeof r);
        CHECK(mirror_diff_tiles(shown, cur, W, H, 32, rect_cb, &r) == 0 && r.n == 0);

        cur[5 * W + 3] = 1;
        CHECK(mirror_diff_tiles(shown, cur, W, H, 32, rect_cb, &r) == 1);
        CHECK(r.n == 1 && r.x[0] == 0 && r.y[0] == 0 && r.w[0] == 32 && r.h[0] == 32);
        CHECK(shown[5 * W + 3] == 1);
        CHECK(mirror_diff_tiles(shown, cur, W, H, 32, rect_cb, &r) == 0);

        memset(&r, 0, sizeof r);
        cur[(H - 1) * W + (W - 1)] = 7;
        CHECK(mirror_diff_tiles(shown, cur, W, H, 32, rect_cb, &r) == 1);
        CHECK(r.x[0] == 64 && r.y[0] == 32 && r.w[0] == 6 && r.h[0] == 8);

        memset(&r, 0, sizeof r);
        memset(cur, 0xFF, sizeof cur);
        CHECK(mirror_diff_tiles(shown, cur, W, H, 32, rect_cb, &r) == 6 && r.n == 6);
        CHECK(memcmp(shown, cur, sizeof cur) == 0);
        CHECK(mirror_diff_tiles(shown, cur, W, H, 0, rect_cb, &r) == 0);
    }

    /* D */
    {
        MirrorFmt f;

        memset(&f, 0, sizeof f);
        CHECK(mirror_drm_fmt(DRM_FORMAT_XRGB8888, 0, 0, &f) == 0 && memcmp(&f, &xrgb, sizeof f) == 0);
        memset(&f, 0, sizeof f);
        CHECK(mirror_drm_fmt(DRM_FORMAT_ARGB8888, 1, DRM_FORMAT_MOD_LINEAR, &f) == 0
              && memcmp(&f, &xrgb, sizeof f) == 0);
        memset(&f, 0, sizeof f);
        CHECK(mirror_drm_fmt(DRM_FORMAT_RGB565, 0, 0, &f) == 0 && memcmp(&f, &r565, sizeof f) == 0);
        CHECK(mirror_conv_init(&c, &f, 0, 8, 16) == 0);

        CHECK(mirror_drm_fmt(DRM_FORMAT_XRGB8888, 1, DRM_FORMAT_MOD_BROADCOM_VC4_T_TILED, &f) == -1);
        CHECK(mirror_drm_fmt(DRM_FORMAT_RGB565, 1, DRM_FORMAT_MOD_INVALID, &f) == -1);
        CHECK(mirror_drm_fmt(DRM_FORMAT_XBGR8888, 0, 0, &f) == -1);
        CHECK(mirror_drm_fmt(DRM_FORMAT_XRGB2101010, 0, 0, &f) == -1);
        CHECK(mirror_drm_fmt(DRM_FORMAT_RGB888, 0, 0, &f) == -1);
        CHECK(mirror_drm_fmt(DRM_FORMAT_NV12, 0, 0, &f) == -1);

        CHECK(mirror_drm_span(0, 3200, 800, 480, 32) == 3200u * 479u + 3200u);
        CHECK(mirror_drm_span(0, 4096, 800, 480, 32) == 4096u * 479u + 3200u);
        CHECK(mirror_drm_span(4096, 4096, 800, 480, 32) == 4096u + 4096u * 479u + 3200u);
        CHECK(mirror_drm_span(0, 1600, 800, 480, 16) == 1600u * 480u);
        CHECK(mirror_drm_span(0, 3199, 800, 480, 32) == 0);
        CHECK(mirror_drm_span(0, 3200, 0, 480, 32) == 0);
        CHECK(mirror_drm_span(0, 3200, 800, 0, 32) == 0);
        CHECK(mirror_drm_span(0, 3840u * 4u, 3840, 2160, 32) == 3840u * 4u * 2160u);
        CHECK(mirror_drm_span(0, 65536, 16384, 4096, 32) == 0);
        CHECK(mirror_drm_span(0xFFFFFFF0u, 4, 1, 1, 32) == 0);
    }


    /* E  PPM snapshot: header, RGB order, row padding skipped, 565 scaled, bad input refused */
    {
        uint32_t px[2 * 4] = { 0x00FF8040, 0x00010203, 0xAAAAAAAA, 0xBBBBBBBB,
                               0x00000000, 0x00FFFFFF, 0xCCCCCCCC, 0xDDDDDDDD };
        uint16_t p16[2 * 2] = { 0xF800, 0x001F, 0xEEEE, 0xEEEE };
        char *buf = NULL;
        size_t len = 0;
        FILE *o;

        o = open_memstream(&buf, &len);
        CHECK(mirror_ppm_write(o, &xrgb, (const uint8_t *)px, 16, 2, 2) == 0);
        fclose(o);
        CHECK(len == 11 + 12);
        CHECK(memcmp(buf, "P6\n2 2\n255\n", 11) == 0);
        CHECK(memcmp(buf + 11, "\xFF\x80\x40\x01\x02\x03\x00\x00\x00\xFF\xFF\xFF", 12) == 0);
        free(buf);
        buf = NULL;
        o = open_memstream(&buf, &len);
        CHECK(mirror_ppm_write(o, &r565, (const uint8_t *)p16, 4, 2, 1) == 0);
        fclose(o);
        CHECK(len == 11 + 6);
        CHECK(memcmp(buf, "P6\n2 1\n255\n", 11) == 0);
        CHECK(memcmp(buf + 11, "\xFF\x00\x00\x00\x00\xFF", 6) == 0);
        free(buf);
        o = open_memstream(&buf, &len);
        CHECK(mirror_ppm_write(o, &xrgb, (const uint8_t *)px, 16, 0, 2) == -1);
        CHECK(mirror_ppm_write(o, &(MirrorFmt){ 24, 16, 8, 8, 8, 0, 8 }, (const uint8_t *)px, 16, 2, 2) == -1);
        fclose(o);
        free(buf);
    }

    printf("%d passed, %d failed\n", checks - fails, fails);
    return fails ? 1 : 0;
}
