#ifndef JV_PLAYER_BACK_H
#define JV_PLAYER_BACK_H

/* What Esc / Start / pad B do on the PLAYER screen, header-only so a host test reaches it without a
 * framebuffer: with the overlay up they hide it, with it down they ask the core to go back
 * (JV_EV_BACK: save the resume position, stop playback, pop to the list). */

#include <stdbool.h>
#include "gamepad.h"

typedef enum { JV_PBACK_NONE, JV_PBACK_HIDE_OVERLAY, JV_PBACK_LEAVE } JvPlayerBack;

static inline JvPlayerBack jv_player_back_action(const InputState *in, bool overlay_shown)
{
    if (!in) return JV_PBACK_NONE;
    if (!(in->buttons[BTN_ID_PAUSE].pressed || in->buttons[BTN_ID_CANCEL].pressed || in->buttons[BTN_ID_BACK].pressed))
        return JV_PBACK_NONE;
    return overlay_shown ? JV_PBACK_HIDE_OVERLAY : JV_PBACK_LEAVE;
}

#endif
