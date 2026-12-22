/* fb_attach.h: draw on /dev/fb0 exactly as some other process left it.  Unlike fb_init() it never changes the mode
 * (no FBIOPUT_VSCREENINFO, no KDSETMODE, no rpi4 resize, no bezel-shrunk surface, no idle-lock hook), so it is safe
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
/* Copy the back buffer (what the primitives drew) row by row onto the visible page. */
void fb_attach_present(FbAttach *a);
void fb_attach_close(FbAttach *a);
#endif
