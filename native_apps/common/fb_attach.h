/* fb_attach.h: draw on /dev/fb0 exactly as some other process left it.  Unlike fb_init() it never changes the mode
 * (no mode change: under KMS fb_attach_take_scanout toggles the console KD_TEXT and back to KD_GRAPHICS; otherwise no KDSETMODE, no rpi4 resize, no bezel-shrunk surface, no idle-lock hook), so it is safe
 * over a hung app.  It fills the library's Framebuffer around a private back buffer, so every fb_* primitive works
 * (32 and 16 bpp); fb_attach_present() copies that buffer onto the visible page.  Never call fb_swap() on it. */
#ifndef FB_ATTACH_H
#define FB_ATTACH_H
#include <linux/fb.h>
#include <stddef.h>
#include <stdint.h>
#include "framebuffer.h"

typedef struct {
    Framebuffer fb;
    uint8_t *map;  size_t map_len;
    size_t page_off;                 /* the visible page inside the mapping (yoffset, xoffset) */
    uint8_t *snap; size_t snap_len;  /* line_length * yres_virtual bytes */
    struct fb_var_screeninfo var;
} FbAttach;

/* 0, or -1 (message on stderr) when the device cannot be opened/mapped or is not 16/32 bpp. */
int  fb_attach_open(FbAttach *a, const char *dev);
/* Copy the screen into the snapshot / put it back.  Restore returns 0, or -1 with no snapshot. */
int  fb_attach_snapshot(FbAttach *a);
int  fb_attach_restore(FbAttach *a);
/* FBIOBLANK FB_BLANK_UNBLANK. */
void fb_attach_unblank(FbAttach *a);
/* Under KMS (/dev/fb0 is the DRM fbdev emulation) a frozen app's own buffer stays on the plane, so /dev/fb0 is
 * not on screen: put the emulation's buffer back onto it (a console KD_TEXT switch) and widen the surface to the
 * mode the plane then shows.  1 when it did, 0 when
 * /dev/fb0 is a plain fbdev driver (nothing to do), -1 on failure.  The app re-puts its buffer on SIGCONT. */
int  fb_attach_take_scanout(FbAttach *a);
/* "plane <id> fb <id>, ..." for every plane showing a buffer, for the log; -1 when there is no DRM card. */
int  fb_attach_scanout(char *out, size_t n);
/* Copy the back buffer (what the primitives drew) row by row onto the visible page. */
void fb_attach_present(FbAttach *a);
void fb_attach_close(FbAttach *a);
#endif
