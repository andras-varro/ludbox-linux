/* fb_drm.h - the KMS display back end of framebuffer.c: raw DRM ioctls, no libdrm.
 *
 * With vc4 KMS the HDMI output belongs to a DRM card.  The app's surface is a
 * dumb buffer at its own size and depth on the CRTC's primary plane, and the
 * HVS scales it to the display mode (display_fit: "fit" keeps the aspect,
 * "fill" covers the mode).  One display per process: the fd, the chosen
 * connector/CRTC/plane and the buffer on screen are process-global, so the
 * buffer outlives fb_close() (the last frame stays visible while a child runs)
 * and the next fb_init() in the same process takes the display back.
 *
 * Plain C types only: framebuffer.h is included from ScummVM's C++. */
#ifndef FB_DRM_H
#define FB_DRM_H

#include <stddef.h>
#include <stdint.h>

/* 1 when sysfs shows a KMS card with an HDMI connector (kms_probe()); read
 * once per process. */
int fb_drm_available(void);

/* Open the card, or take it back after fb_drm_release(), become DRM master and
 * choose connector, CRTC, primary plane and mode from the display settings.
 * Returns 0 and the mode size, or -1 (logged). */
int fb_drm_open(int *mode_w, int *mode_h);

/* A w x h dumb buffer at bpp 16 or 32 on the plane: created, mapped,
 * committed, and then the previous buffer freed.  On failure the previous
 * buffer stays on screen and mapped.  Returns 0 with the mapping, its pitch
 * and its length, or -1 (logged). */
int fb_drm_show(int w, int h, int bpp, void **map, uint32_t *pitch, size_t *len);

/* fb_close(): unmap and drop master; the buffer stays on the plane. */
void fb_drm_release(void);

/* Size of the chosen mode; 0 x 0 before fb_drm_open(). */
void fb_drm_mode_size(int *w, int *h);

/* "HDMI-A-1 1920x1080@60 fit", for the log. */
const char *fb_drm_desc(void);

/* CRTC ACTIVE off (dark) or on; the plane keeps its buffer.  0 on success. */
int fb_drm_blank(int dark);

/* At most one re-probe per 3 s: 1 when the display should be set up again
 * (the connector's modes or preferred mode changed, or the stored
 * display_output, display_mode or display_fit names something else), else 0. */
int fb_drm_poll(void);

/* Re-read the display settings and put the current buffer on the connector,
 * mode and rect they name.  0 on success, -1 (logged). */
int fb_drm_apply(void);

/* Scanout buffers another device renders into (the GPU through the dma-buf
 * fd): a 32bpp dumb buffer with a framebuffer of the given fourcc.  The
 * library's own buffer stays the one fb_drm_release() and fb_drm_show()
 * manage; these are never removed by them, so take the plane back with
 * fb_drm_own() before fb_drm_scanout_free() (removing a buffer on screen
 * turns the plane off). */
typedef struct {
    uint32_t fb_id, handle, pitch, fourcc;
    int fd, w, h;
} FbDrmScanout;

/* 1 when the primary plane lists fourcc. */
int fb_drm_plane_has(uint32_t fourcc);

/* 0 with s filled (fd: the dma-buf), or -1 (logged) with s->fd = -1. */
int fb_drm_scanout_new(int w, int h, uint32_t fourcc, FbDrmScanout *s);
void fb_drm_scanout_free(FbDrmScanout *s);

/* The sw x sh top-left part of s on the plane at x,y w x h of the mode: a
 * non-blocking plane-only commit with a flip event, so it returns at once
 * and s stays busy until the flip event (read by the scanout calls here) is
 * in.  0: committed.  1: nothing committed, and the frame is to be dropped:
 * the last commit still waits for its vblank, the kernel answered EBUSY, or
 * the display is blanked.  -1 with errno: the commit was refused. */
int fb_drm_scanout_show(const FbDrmScanout *s, int sw, int sh, int x, int y, int w, int h);

/* 1 while s is on the plane or in a commit not yet flipped: not to be drawn
 * into.  Reads the flip events that have arrived; never blocks. */
int fb_drm_scanout_busy(const FbDrmScanout *s);

/* The library's own buffer back on the plane, at its own rect, after a
 * pending scanout flip is in (waits up to 250 ms).  0 or -1. */
int fb_drm_own(void);

/* 1 when the display setting is "fill", 0 for "fit". */
int fb_drm_fill(void);

/* The connector the display settings select: display_output, then kms_probe()
 * on the live sysfs.  0 and conn = "/sys/class/drm/cardN-HDMI-A-M", or -1
 * when there is no KMS display. */
int kms_display_conn(char *conn, int n);

#endif
