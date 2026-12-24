/* retro: the pure geometry and pixel half of the generic fbdev backend, and the
 * destination rectangle shared with the OMAP backends.  No device access. */
#include "retro.h"
#include <string.h>

/* Destination rectangle on a pw x ph panel (square pixels assumed), aspect-correct
 * and centred.  integer: snap the height to an integer multiple of h when that
 * fills >= 90% of the panel height. */
void video_fit_rect(unsigned pw, unsigned ph, unsigned w, unsigned h, float aspect, int integer,
                    unsigned *x, unsigned *y, unsigned *dw, unsigned *dh)
{
    if (aspect <= 0.01f) aspect = (float)w / (float)h;
    unsigned H = ph, k = ph / h;
    if (integer && k >= 1 && k * h * 10 >= ph * 9) H = k * h;
    unsigned W = (unsigned)(H * aspect + 0.5f);
    if (W > pw) { W = pw; H = (unsigned)(pw / aspect + 0.5f); if (H > ph) H = ph; }
    W &= ~1u;
    *dw = W; *dh = H; *x = ((pw - W) / 2) & ~1u; *y = (ph - H) / 2;
}

const char *video_resolve(const char *name, int omap_present)
{
    if (!omap_present) return "fbdev";
    if (name && !strcmp(name, "overlay")) return "overlay";
    if (name && !strcmp(name, "fbdev")) return "fbdev";
    return "sw";
}

/* map[i] = the source index nearest to the centre of destination pixel i. */
void video_build_map(unsigned *map, unsigned dn, unsigned sn)
{
    for (unsigned i = 0; i < dn; i++) map[i] = (unsigned)(((uint64_t)i * sn * 2 + sn) / (2 * (uint64_t)dn));
}

static inline uint32_t src_rgb(const void *row, unsigned i, int fmt)
{
    if (fmt == PF_XRGB8888) return ((const uint32_t *)row)[i] & 0x00FFFFFFu;
    uint16_t c = ((const uint16_t *)row)[i];
    unsigned r, g, b;
    if (fmt == PF_RGB565) { r = (c >> 11) & 31; g = (c >> 5) & 63; b = c & 31; r = (r << 3) | (r >> 2); g = (g << 2) | (g >> 4); b = (b << 3) | (b >> 2); }
    else { r = (c >> 10) & 31; g = (c >> 5) & 31; b = c & 31; r = (r << 3) | (r >> 2); g = (g << 3) | (g >> 2); b = (b << 3) | (b >> 2); }
    return (r << 16) | (g << 8) | b;
}

/* Nearest-neighbour scale of a w x h source into the dw x dh rectangle whose top
 * left is at dst.  dbpp is 2 (RGB565) or 4 (XRGB8888); xmap/ymap come from
 * video_build_map().  Returns -1 for any other dbpp, writing nothing. */
int video_blit_nearest(void *dst, size_t dst_pitch, unsigned dbpp, unsigned dw, unsigned dh,
                       const unsigned *xmap, const unsigned *ymap,
                       const void *src, size_t pitch, int fmt)
{
    if (dbpp != 2 && dbpp != 4) return -1;
    unsigned prev = ~0u;
    for (unsigned j = 0; j < dh; j++) {
        unsigned char *d = (unsigned char *)dst + (size_t)j * dst_pitch;
        if (ymap[j] == prev) { memcpy(d, d - dst_pitch, (size_t)dw * dbpp); continue; }
        prev = ymap[j];
        const unsigned char *s = (const unsigned char *)src + (size_t)prev * pitch;
        if (dbpp == 4) {
            uint32_t *o = (uint32_t *)d;
            for (unsigned i = 0; i < dw; i++) o[i] = src_rgb(s, xmap[i], fmt);
        } else {
            uint16_t *o = (uint16_t *)d;
            for (unsigned i = 0; i < dw; i++) {
                uint32_t c = src_rgb(s, xmap[i], fmt);
                o[i] = (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x1F));
            }
        }
    }
    return 0;
}

static int map_edge(unsigned v, unsigned s, int m0, int m)
{
    return m0 + (int)(((uint64_t)v * (unsigned)m + s / 2) / s);
}

void video_kms_rect(unsigned sw, unsigned sh, unsigned w, unsigned h, float aspect,
                    int mx, int my, int mw, int mh, int *x, int *y, int *cw, int *ch)
{
    unsigned fx, fy, fw, fh;
    video_fit_rect(sw, sh, w, h, aspect, 1, &fx, &fy, &fw, &fh);
    *x = map_edge(fx, sw, mx, mw); *cw = map_edge(fx + fw, sw, mx, mw) - *x;
    *y = map_edge(fy, sh, my, mh); *ch = map_edge(fy + fh, sh, my, mh) - *y;
}

int video_zc_pick(int n, const int *busy, int turn)
{
    int i = turn >= 0 && turn < n ? turn : 0;
    for (int k = 0; k < n; k++) {
        if (!busy[i]) return i;
        i = i + 1 < n ? i + 1 : 0;
    }
    return -1;
}
