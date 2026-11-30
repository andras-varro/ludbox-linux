/* cp_caps.h — which Control Panel pages and controls this unit shows.
 *
 * The one decision, pure so a host test can drive it (tests/cp_caps_test.c):
 * a thing is shown when every capability it names is present.  Nothing here
 * reads a board name — an absent option is removed, not greyed, and what is
 * absent is the capability (a touch device, a backlight node, an LED node, VRFB
 * rotation), so a board with the part gets the control without a code change.
 * cp_caps() (control_panel.c) reads the live answers once per layout; the answers come from
 * common/ (touch_present, hw_backlight_present, hw_leds_present, rotate_type).
 */
#ifndef CP_CAPS_H
#define CP_CAPS_H

#include <stdbool.h>

enum {
    CP_NEED_TOUCH     = 1,   /* measures or calibrates the touchscreen */
    CP_NEED_BACKLIGHT = 2,   /* a backlight node */
    CP_NEED_LEDS      = 4,   /* LED class nodes */
    CP_NEED_VRFB      = 8    /* omapfb VRFB rotation */
};

typedef struct {
    bool touch, backlight, leds, vrfb;
} CpCaps;

/* True when every capability in `needs` is present. */
static inline bool cp_caps_have(const CpCaps *c, unsigned needs) {
    return (!(needs & CP_NEED_TOUCH)     || c->touch) &&
           (!(needs & CP_NEED_BACKLIGHT) || c->backlight) &&
           (!(needs & CP_NEED_LEDS)      || c->leds) &&
           (!(needs & CP_NEED_VRFB)      || c->vrfb);
}

#endif
