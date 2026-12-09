/* Pure logic of the framebuffer mirror: visible-page offset, bitfield pixel
 * conversion to a 32-bit buffer, and tile diffing.  No I/O, no libvncserver. */
#ifndef MIRROR_FB_H
#define MIRROR_FB_H

#include <stddef.h>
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

/* Converts w x h pixels from src (row stride in bytes) to a packed w-pixel-wide
 * 32-bit buffer. */
void mirror_convert(const MirrorConv *c, const uint8_t *src, uint32_t stride,
                    uint32_t w, uint32_t h, uint32_t *dst);

typedef void (*MirrorRectFn)(void *ud, uint32_t x, uint32_t y, uint32_t w, uint32_t h);

/* Compares cur against shown in tile x tile blocks; each differing tile is
 * copied into shown and reported once.  Returns the number of tiles reported. */
uint32_t mirror_diff_tiles(uint32_t *shown, const uint32_t *cur, uint32_t w, uint32_t h,
                           uint32_t tile, MirrorRectFn fn, void *ud);

#endif
