/* Pure logic of the framebuffer mirror: visible-page offset, bitfield pixel
 * conversion to a 32-bit buffer, tile diffing, and the rules for reading a DRM
 * framebuffer.  No I/O, no libvncserver. */
#ifndef MIRROR_FB_H
#define MIRROR_FB_H

#include <stddef.h>
#include <stdio.h>
#include <stdint.h>

/* Bitfields as reported by FBIOGET_VSCREENINFO. */
typedef struct {
    uint32_t bpp;
    uint32_t r_off, r_len;
    uint32_t g_off, g_len;
    uint32_t b_off, b_len;
} MirrorFmt;

/* Destination pixel shifts (the server's pixel format), plus per-channel
 * lookup tables that scale each source field to 8 bits. */
typedef struct {
    uint32_t bpp;
    uint32_t src_shift[3];
    uint32_t src_mask[3];
    uint32_t lut[3][256];
} MirrorConv;

/* Returns 0, or -1 when the format is not 16 or 32 bpp or a field does not
 * fit the pixel. */
int mirror_conv_init(MirrorConv *c, const MirrorFmt *f,
                     uint32_t dst_r_shift, uint32_t dst_g_shift, uint32_t dst_b_shift);

/* Byte offset of the visible page inside the mapping. */
size_t mirror_visible_offset(uint32_t yoffset, uint32_t line_length,
                             uint32_t xoffset, uint32_t bpp);

/* True when the visible page lies inside a mapping of smem_len bytes. */
int mirror_page_fits(size_t offset, uint32_t line_length, uint32_t yres,
                     uint32_t xres, uint32_t bpp, size_t smem_len);

/* The pixel layout of a DRM framebuffer the mirror reads: XRGB8888, ARGB8888 (alpha is
 * ignored) or RGB565, linear.  Returns 0 and fills fmt, or -1 for any other format or any
 * modifier but linear.  has_modifier is DRM_MODE_FB_MODIFIERS in the framebuffer's flags;
 * without it the layout is linear. */
int mirror_drm_fmt(uint32_t fourcc, int has_modifier, uint64_t modifier, MirrorFmt *fmt);

/* The largest span a DRM framebuffer may have: a 32-bit process maps less than that, and the
 * converted copy (4 bytes a pixel) of anything within it fits a 32-bit size. */
#define MIRROR_DRM_SPAN_MAX (1u << 26)

/* Bytes from the start of the buffer that a w x h frame of bpp bits per pixel, at byte
 * offset with the given pitch, occupies up to the end of its last row.  0 when the frame is
 * empty, the pitch is shorter than a row, or the span exceeds MIRROR_DRM_SPAN_MAX. */
size_t mirror_drm_span(uint32_t offset, uint32_t pitch, uint32_t w, uint32_t h, uint32_t bpp);

/* Converts w x h pixels from src (row stride in bytes) to a packed w-pixel-wide
 * 32-bit buffer. */
void mirror_convert(const MirrorConv *c, const uint8_t *src, uint32_t stride,
                    uint32_t w, uint32_t h, uint32_t *dst);

/* Writes a w x h frame (layout fmt, rows stride bytes apart) as a binary PPM (P6) to out, so
 * a reader needs no stride or depth.  Returns 0, or -1 on an unsupported format, a size of 0
 * or over 16384, or a write error. */
int mirror_ppm_write(FILE *out, const MirrorFmt *fmt, const uint8_t *src, uint32_t stride,
                     uint32_t w, uint32_t h);

typedef void (*MirrorRectFn)(void *ud, uint32_t x, uint32_t y, uint32_t w, uint32_t h);

/* Compares cur against shown in tile x tile blocks; each differing tile is
 * copied into shown and reported once.  Returns the number of tiles reported. */
uint32_t mirror_diff_tiles(uint32_t *shown, const uint32_t *cur, uint32_t w, uint32_t h,
                           uint32_t tile, MirrorRectFn fn, void *ud);

#endif
