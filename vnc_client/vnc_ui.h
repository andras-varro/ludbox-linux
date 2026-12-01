#ifndef VNC_UI_H
#define VNC_UI_H

/* The one button painter and the one rectangle hit-test shared by the
 * reconnect screen (vnc_client.c) and the settings screen (vnc_settings.c).
 * Pixel sizes go through VNC_U(), text scales through fb_ui_text(). */

#include <stdbool.h>
#include <stdint.h>

#include "config.h"
#include "vnc_renderer.h"
#include "../native_apps/common/framebuffer.h"

/* Hit test, deliberately separate from vnc_draw_button: the reconnect screen
 * only repaints when the countdown changes, and a hit test performed as a side
 * effect of drawing would then only run once a second. */
static inline bool vnc_hit_rect(int x, int y, int rx, int ry, int rw, int rh) {
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

/* Button rectangle with a 1-pixel (physical) border and a centred label.
 * `scale` is a design-space text scale (1, 2, 3). */
static inline void vnc_draw_button(Framebuffer *fb, int bx, int by, int bw, int bh,
                                   const char *label, uint16_t bg, uint16_t fg,
                                   int scale) {
    const int ts = fb_ui_text(scale);
    const int bd = VNC_U(1);
    vnc_renderer_fill_rect(fb, bx, by, bw, bh, bg);
    vnc_renderer_fill_rect(fb, bx, by, bw, bd, fg);
    vnc_renderer_fill_rect(fb, bx, by + bh - bd, bw, bd, fg);
    vnc_renderer_fill_rect(fb, bx, by, bd, bh, fg);
    vnc_renderer_fill_rect(fb, bx + bw - bd, by, bd, bh, fg);
    int tw = vnc_renderer_text_width(label, ts);
    vnc_renderer_draw_text(fb, bx + (bw - tw) / 2, by + (bh - 7 * ts) / 2,
                           label, fg, ts);
}

#endif
