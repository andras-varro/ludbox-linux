#ifndef CP_BACK_H
#define CP_BACK_H

/* The Control Panel's "back" decisions, header-only so a host test can reach them without a framebuffer
 * (tests/cp_subview_back_test.c).  Three questions, each answered once:
 *
 *   cp_back_pressed()   which pad-layer buttons mean back: Esc and Start (BTN_ID_PAUSE), Select and
 *                       Backspace (BTN_ID_BACK), pad B (BTN_ID_CANCEL).  Enter, A and the arrows do not.
 *                       cp_key_step() and the panel's main loop both read it.
 *   cp_back_arrow()     the top bar's back arrow: a press and its release on the same target, TB_BACK.
 *                       A tap anywhere else on the bar, or a press with no release, is not back.
 *   cp_subview_closed() a page's CpPage.back hook (cp_page.h): true when it closed a sub-view and the
 *                       page stays, false (or no hook) when the page is at its top and back goes home.
 *                       page_back() in control_panel.c is the one caller; keys and arrow both reach it.
 */

#include <stdbool.h>
#include "../common/gamepad.h"
#include "../common/top_bar.h"

static inline bool cp_back_pressed(const ButtonState *b)
{
    return b[BTN_ID_BACK].pressed || b[BTN_ID_PAUSE].pressed || b[BTN_ID_CANCEL].pressed;
}

static inline bool cp_back_arrow(TbHit *press, const TopBarLayout *L, bool pressed, bool released,
                                 int x, int y)
{
    return top_bar_press_step(press, L, pressed, released, x, y) == TB_BACK;
}

static inline bool cp_subview_closed(bool (*page_back)(void))
{
    return page_back && page_back();
}

#endif
