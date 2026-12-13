/* Host regression: "back" inside a Control Panel page (control_panel/cp_back.h, used by control_panel.c).
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I. -I common -I control_panel \
 *       -o build/cp_subview_back_test tests/cp_subview_back_test.c <the sources run-all.sh lists> -lm \
 *       && ./build/cp_subview_back_test
 *
 * Pins the three decisions every way out of a sub-view goes through: which pad-layer buttons are back
 * (Esc/Start = BTN_ID_PAUSE, Select/Backspace = BTN_ID_BACK, pad B = BTN_ID_CANCEL; Enter, A, Space and
 * the arrows are not), when a top bar press is the back arrow (press AND release on it; a tap on another target (message, power) or elsewhere
 * on the bar, a press never released, or a release elsewhere is not), and that a page's CpPage.back hook
 * which closes a sub-view keeps the page open while a page at its top (or with no hook) goes home.
 * The three pages with a sub-view are modelled: Backup (list/import levels), Bluetooth (pairing overlay),
 * Winlab (bottle picker); each is one hook of this shape.
 *
 * Cannot see: the hooks' own bodies (backup_back, bt_page_back, winlab_back need their pages' state and
 * a framebuffer), and the page bar's own arrow, which is a Button widget (button_update) feeding the
 * same page_back().  The arrow here is the shared test bar's (top_bar_press_step).
 */
#include "cp_back.h"
#include <stdio.h>
#include <string.h>

static int fails, passes;
#define CHECK(cond, ...) do { if (cond) passes++; else { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

static bool one_key(int id) {
    ButtonState b[BTN_ID_COUNT];
    memset(b, 0, sizeof b);
    if (id >= 0) b[id].pressed = true;
    return cp_back_pressed(b);
}

static int open_levels;                       /* a sub-view stack: back pops one level */
static bool hook_pop(void) { if (open_levels > 0) { open_levels--; return true; } return false; }

int main(void) {
    /* A  keys and pad buttons */
    CHECK(one_key(BTN_ID_PAUSE),  "Esc / Start is back");
    CHECK(one_key(BTN_ID_CANCEL), "pad B is back");
    CHECK(one_key(BTN_ID_BACK),   "Select / Backspace is back");
    CHECK(!one_key(-1),           "no key is not back");
    const int not_back[] = { BTN_ID_ACTION, BTN_ID_JUMP, BTN_ID_UP, BTN_ID_DOWN, BTN_ID_LEFT, BTN_ID_RIGHT };
    for (unsigned i = 0; i < sizeof not_back / sizeof *not_back; i++)
        CHECK(!one_key(not_back[i]), "button id %d (Enter/A/arrow) is not back", not_back[i]);
    {   /* held without a fresh edge is not a press */
        ButtonState b[BTN_ID_COUNT];
        memset(b, 0, sizeof b);
        b[BTN_ID_CANCEL].held = true;
        CHECK(!cp_back_pressed(b), "a held B with no edge is not back");
    }

    /* B  the arrow */
    TopBar t;
    top_bar_init(&t, true, false);
    t.title = "TEST"; t.title_scale = 3;
    TbExtents e;
    e.vis_left = 0; e.vis_right = 800; e.safe_left = 3; e.safe_right = 797;
    e.top = 0; e.bottom = top_bar_bottom(0, 17);
    TopBarLayout L;
    top_bar_compute(&L, &t, &e);
    CHECK(L.back.w > 0, "the bar has a back arrow");
    int ax = L.back.x + L.back.w / 2, ay = (L.top + L.bottom) / 2;
    int ox = 790, oy = ay;                    /* right of the title, off the arrow */
    CHECK(top_bar_hit(&L, ox, oy) != TB_BACK, "the probe point is off the arrow");
    TbHit press = TB_NONE;
    CHECK(!cp_back_arrow(&press, &L, true, false, ax, ay),  "arrow press alone is not back yet");
    CHECK(cp_back_arrow(&press, &L, false, true, ax, ay),   "arrow release after its press is back");
    press = TB_NONE;
    CHECK(!cp_back_arrow(&press, &L, true, false, ox, oy) && !cp_back_arrow(&press, &L, false, true, ox, oy),
          "a tap outside the arrow is not back");
    press = TB_NONE;
    cp_back_arrow(&press, &L, true, false, ax, ay);
    CHECK(!cp_back_arrow(&press, &L, false, true, ox, oy),  "pressed on the arrow, released elsewhere: not back");
    press = TB_NONE;
    CHECK(!cp_back_arrow(&press, &L, false, true, ax, ay),  "a release with no press is not back");
    press = TB_NONE;
    CHECK(!cp_back_arrow(&press, &L, false, false, ax, ay), "no touch is not back");

    /* B2  another top-bar target is not back: the message and the power button are targets too */
    TopBar t2;
    top_bar_init(&t2, true, true);
    t2.title = "TEST"; t2.title_scale = 3; t2.message = "MSG";
    TopBarLayout L2;
    top_bar_compute(&L2, &t2, &e);
    CHECK(L2.back.w > 0 && L2.power.w > 0 && L2.msg.w > 0, "B2: fixture lacks a section");
    int mx = L2.msg.x + 2, px = L2.power.x + 5, a2x = L2.back.x + L2.back.w / 2, y2 = (L2.top + L2.bottom) / 2;
    CHECK(top_bar_hit(&L2, mx, y2) == TB_MSG && top_bar_hit(&L2, px, y2) == TB_POWER, "B2: probes land on message and power");
    const int other_x[2] = { mx, px };
    for (int i = 0; i < 2; i++) {
        press = TB_NONE;
        CHECK(!cp_back_arrow(&press, &L2, true, true, other_x[i], y2), "B2: a quick tap on target %d is not back", i);
        press = TB_NONE;
        CHECK(!cp_back_arrow(&press, &L2, true, false, other_x[i], y2) &&
              !cp_back_arrow(&press, &L2, false, true, other_x[i], y2), "B2: press and release on target %d is not back", i);
        press = TB_NONE;
        cp_back_arrow(&press, &L2, true, false, other_x[i], y2);
        CHECK(!cp_back_arrow(&press, &L2, false, true, a2x, y2), "B2: pressed on target %d, released on the arrow: not back", i);
        press = TB_NONE;
        cp_back_arrow(&press, &L2, true, false, a2x, y2);
        CHECK(!cp_back_arrow(&press, &L2, false, true, other_x[i], y2), "B2: pressed on the arrow, released on target %d: not back", i);
    }
    press = TB_NONE;
    CHECK(cp_back_arrow(&press, &L2, true, true, a2x, y2), "B2: a quick tap on the arrow is back");

    /* C  sub-view hook: close it and stay, then leave */
    open_levels = 2;
    CHECK(cp_subview_closed(hook_pop) && open_levels == 1, "back closes the inner sub-view, page stays");
    CHECK(cp_subview_closed(hook_pop) && open_levels == 0, "back closes the next one, page stays");
    CHECK(!cp_subview_closed(hook_pop),                    "back at the page's top goes home");
    CHECK(!cp_subview_closed(NULL),                        "a page with no hook goes home");

    printf("cp_subview_back_test: %d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
