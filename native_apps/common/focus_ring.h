/*
 * focus_ring — the one keyboard / gamepad focus indicator.
 *

 * caller's radius.  Every app draws focus with ui_focus_ring() and nothing
 * else; a mark that shows STATE (selected / playing / on / marked) stays a
 * state look and is not drawn here.
 *
 * outset = true : the ring floats FOCUS_RING_GAP px clear of (x, y, w, h), for
 *                 items with room around them.
 * outset = false: the ring is drawn FOCUS_RING_GAP px INSIDE the rect, for
 *                 items that abut their neighbours (list rows, keyboard keys)
 *                 and for targets at the screen edge.
 * Header-only (static inline) so it links into every app and host test that
 * already has fb_draw_rounded_rect.
 */
#ifndef FOCUS_RING_H
#define FOCUS_RING_H

#include <stdbool.h>
#include "framebuffer.h"

#define FOCUS_RING_COLOR RGB(240, 244, 255)
#define FOCUS_RING_W     2
#define FOCUS_RING_GAP   2

static inline void ui_focus_ring(Framebuffer *fb, int x, int y, int w, int h,
                                 int radius, bool outset)
{
    int d = outset ? FOCUS_RING_GAP + FOCUS_RING_W : -FOCUS_RING_GAP;
    int rx = x - d, ry = y - d, rw = w + 2 * d, rh = h + 2 * d;
    if (rw < 2 * FOCUS_RING_W || rh < 2 * FOCUS_RING_W) return;
    radius += outset ? d : -(FOCUS_RING_GAP);
    if (radius < 0) radius = 0;
    if (radius > (rh >> 1)) radius = rh >> 1;
    for (int b = 0; b < FOCUS_RING_W; b++) {
        int r = radius - b;
        fb_draw_rounded_rect(fb, rx + b, ry + b, rw - 2 * b, rh - 2 * b,
                             r < 0 ? 0 : r, FOCUS_RING_COLOR);
    }
}

#endif
