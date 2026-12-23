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

/* The connector the display settings select: display_output, then kms_probe()
 * on the live sysfs.  0 and conn = "/sys/class/drm/cardN-HDMI-A-M", or -1
 * when there is no KMS display. */
int kms_display_conn(char *conn, int n);

#endif
