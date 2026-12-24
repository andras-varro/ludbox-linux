#include "mirror_fb.h"

#include <drm/drm_fourcc.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int mirror_conv_init(MirrorConv *c, const MirrorFmt *f,
                     uint32_t dst_r_shift, uint32_t dst_g_shift, uint32_t dst_b_shift)
{
    const uint32_t off[3] = { f->r_off, f->g_off, f->b_off };
    const uint32_t len[3] = { f->r_len, f->g_len, f->b_len };
    const uint32_t dst[3] = { dst_r_shift, dst_g_shift, dst_b_shift };

    if (f->bpp != 16 && f->bpp != 32) {
        return -1;
    }
    memset(c, 0, sizeof(*c));
    c->bpp = f->bpp;
    for (int i = 0; i < 3; i++) {
        uint32_t l = len[i];
        uint32_t o = off[i];

        if (l == 0 || l > 16 || o + l > f->bpp) {
            return -1;
        }
        if (l > 8) {
            o += l - 8;
            l = 8;
        }
        c->src_shift[i] = o;
        c->src_mask[i] = (1u << l) - 1;
        for (uint32_t v = 0; v <= c->src_mask[i]; v++) {
            uint32_t v8 = (v * 255 + c->src_mask[i] / 2) / c->src_mask[i];
            c->lut[i][v] = v8 << dst[i];
        }
    }
    return 0;
}

size_t mirror_visible_offset(uint32_t yoffset, uint32_t line_length,
                             uint32_t xoffset, uint32_t bpp)
{
    return (size_t)yoffset * line_length + (size_t)xoffset * (bpp / 8);
}

int mirror_page_fits(size_t offset, uint32_t line_length, uint32_t yres,
                     uint32_t xres, uint32_t bpp, size_t smem_len)
{
    size_t last_row;

    if (yres == 0 || xres == 0) {
        return 0;
    }
    last_row = offset + (size_t)(yres - 1) * line_length;
    return last_row + (size_t)xres * (bpp / 8) <= smem_len;
}

int mirror_drm_fmt(uint32_t fourcc, int has_modifier, uint64_t modifier, MirrorFmt *fmt)
{
    if (has_modifier && modifier != DRM_FORMAT_MOD_LINEAR) {
        return -1;
    }
    switch (fourcc) {
    case DRM_FORMAT_XRGB8888:
    case DRM_FORMAT_ARGB8888:
        *fmt = (MirrorFmt){ 32, 16, 8, 8, 8, 0, 8 };
        return 0;
    case DRM_FORMAT_RGB565:
        *fmt = (MirrorFmt){ 16, 11, 5, 5, 6, 0, 5 };
        return 0;
    default:
        return -1;
    }
}

size_t mirror_drm_span(uint32_t offset, uint32_t pitch, uint32_t w, uint32_t h, uint32_t bpp)
{
    uint64_t row = (uint64_t)w * (bpp / 8);
    uint64_t span;

    if (w == 0 || h == 0 || pitch < row) {
        return 0;
    }
    span = offset + (uint64_t)(h - 1) * pitch + row;
    return span > MIRROR_DRM_SPAN_MAX ? 0 : (size_t)span;
}

void mirror_convert(const MirrorConv *c, const uint8_t *src, uint32_t stride,
                    uint32_t w, uint32_t h, uint32_t *dst)
{
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *row = src + (size_t)y * stride;
        uint32_t *out = dst + (size_t)y * w;

        if (c->bpp == 16) {
            for (uint32_t x = 0; x < w; x++) {
                uint16_t p;

                memcpy(&p, row + (size_t)x * 2, 2);
                out[x] = c->lut[0][(p >> c->src_shift[0]) & c->src_mask[0]]
                       | c->lut[1][(p >> c->src_shift[1]) & c->src_mask[1]]
                       | c->lut[2][(p >> c->src_shift[2]) & c->src_mask[2]];
            }
        } else {
            for (uint32_t x = 0; x < w; x++) {
                uint32_t p;

                memcpy(&p, row + (size_t)x * 4, 4);
                out[x] = c->lut[0][(p >> c->src_shift[0]) & c->src_mask[0]]
                       | c->lut[1][(p >> c->src_shift[1]) & c->src_mask[1]]
                       | c->lut[2][(p >> c->src_shift[2]) & c->src_mask[2]];
            }
        }
    }
}

uint32_t mirror_diff_tiles(uint32_t *shown, const uint32_t *cur, uint32_t w, uint32_t h,
                           uint32_t tile, MirrorRectFn fn, void *ud)
{
    uint32_t n = 0;

    if (tile == 0) {
        return 0;
    }
    for (uint32_t ty = 0; ty < h; ty += tile) {
        uint32_t th = (h - ty < tile) ? h - ty : tile;

        for (uint32_t tx = 0; tx < w; tx += tile) {
            uint32_t tw = (w - tx < tile) ? w - tx : tile;
            int changed = 0;

            for (uint32_t r = 0; r < th; r++) {
                size_t o = (size_t)(ty + r) * w + tx;

                if (memcmp(shown + o, cur + o, (size_t)tw * 4) != 0) {
                    changed = 1;
                    break;
                }
            }
            if (!changed) {
                continue;
            }
            for (uint32_t r = 0; r < th; r++) {
                size_t o = (size_t)(ty + r) * w + tx;

                memcpy(shown + o, cur + o, (size_t)tw * 4);
            }
            n++;
            if (fn != NULL) {
                fn(ud, tx, ty, tw, th);
            }
        }
    }
    return n;
}

int mirror_ppm_write(FILE *out, const MirrorFmt *fmt, const uint8_t *src, uint32_t stride,
                     uint32_t w, uint32_t h)
{
    MirrorConv c;
    uint32_t *row;
    uint8_t *rgb;

    if (w == 0 || h == 0 || w > 16384 || h > 16384
        || mirror_conv_init(&c, fmt, 0, 8, 16) < 0) {
        return -1;
    }
    row = malloc((size_t)w * 4);
    rgb = malloc((size_t)w * 3);
    if (row == NULL || rgb == NULL) {
        free(row);
        free(rgb);
        return -1;
    }
    if (fprintf(out, "P6\n%u %u\n255\n", w, h) < 0) {
        free(row);
        free(rgb);
        return -1;
    }
    for (uint32_t y = 0; y < h; y++) {
        mirror_convert(&c, src + (size_t)y * stride, stride, w, 1, row);
        for (uint32_t x = 0; x < w; x++) {
            rgb[x * 3] = (uint8_t)row[x];
            rgb[x * 3 + 1] = (uint8_t)(row[x] >> 8);
            rgb[x * 3 + 2] = (uint8_t)(row[x] >> 16);
        }
        if (fwrite(rgb, 3, w, out) != w) {
            free(row);
            free(rgb);
            return -1;
        }
    }
    free(row);
    free(rgb);
    return 0;
}
