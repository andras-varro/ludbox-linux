/* Host-side regression for the home-grid focus model (icon_grid_focus_*) —
 * the ring, the selection and what Enter activates on a paged tile grid,
 * shared by app_launcher and the Control Panel home — and for the
 * ModalDialog button focus both of them use in their dialogs.
 *
 * Runs on the DEV MACHINE with native gcc.  Build and run:
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I common \
 *       -o build/icon_grid_focus_test tests/icon_grid_focus_test.c \
 *       common/icon_grid.c common/ppm.c common/common.c common/framebuffer.c common/font.c \
 *       common/touch_input.c common/hardware.c common/config.c \
 *       common/highscore.c common/keyboard.c common/audio.c common/audio_gen.c \
 *       common/audio_out.c common/audio_wav.c -lm && ./build/icon_grid_focus_test
 *
 * Group 1 is the ring: hidden by a real press, the selection kept, the first
 * key revealing without moving.  Group 2 is the page invariant: whatever
 * flipped the page, the selection is re-anchored onto it, so Enter can never
 * act on a tile that is not shown.  Group 3 is Enter, group 4 the return to
 * home, group 5 the one-direction-per-frame pick, group 6 the bar's message
 * as a stop beside the power button, group 7 the dialog focus.
 *
 * ⚠️ What it cannot see: whether each app feeds these functions the REAL
 * press (not the synthetic tap) and the page its touch handler just flipped,
 * nor anything drawn.  Movement itself is icon_grid_nav_test.c's.
 */
#include "icon_grid.h"
#include "common.h"
#include <stdio.h>
#include <string.h>

static int fails;

static void expect(const char *what, int got, int want) {
    if (got != want) {
        printf("  FAIL %-56s got %d want %d\n", what, got, want);
        fails++;
    }
}

static IconGrid grid_3x2(void) {
    IconGrid g = { 0 };
    g.cols = 3; g.rows = 2; g.per_page = 6;
    return g;
}

#define NONE (-1)

int main(void) {
    IconGrid g = grid_3x2();
    IconGridFocus f;
    int page, act;

    printf("group 1  the ring: hidden by touch, revealed by the first key\n");
    icon_grid_focus_init(&f);
    expect("init: nothing selected", f.sel, -1);
    expect("init: ring hidden", f.shown, 0);
    page = 0;
    act = icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, false, 0, false, true);
    expect("a quiet frame activates nothing", act, -1);
    expect("  and shows nothing", f.shown, 0);
    act = icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_RIGHT, false, false, 0, false, true);
    expect("first key reveals the ring", f.shown, 1);
    expect("  on the shown page's first tile, not moved", f.sel, 0);
    icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_RIGHT, false, false, 0, false, true);
    expect("second key moves: 0 -> 1", f.sel, 1);
    icon_grid_focus_frame(&g, 9, &page, &f, true, NONE, false, false, 0, false, true);
    expect("a real press hides the ring", f.shown, 0);
    expect("  and keeps the selection", f.sel, 1);
    icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_DOWN, false, false, 0, false, true);
    expect("next key reveals again", f.shown, 1);
    expect("  without moving", f.sel, 1);
    icon_grid_focus_init(&f);
    page = 1;
    icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_LEFT, false, false, 0, false, true);
    expect("first key on page 2 lands on its first tile", f.sel, 6);

    printf("group 2  the selection follows the shown page\n");
    icon_grid_focus_init(&f);
    page = 0;
    icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_RIGHT, false, false, 0, false, true);
    icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_RIGHT, false, false, 0, false, true);
    expect("set-up: tile 1 selected", f.sel, 1);
    page = 1;                                  /* the touch handler flipped it */
    icon_grid_focus_frame(&g, 9, &page, &f, true, NONE, false, false, 0, false, true);
    expect("flip re-anchors onto page 2, same slot", f.sel, 7);
    expect("  the page stays where touch put it", page, 1);
    icon_grid_focus_init(&f);
    page = 0;
    icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_RIGHT, false, false, 0, false, true);
    for (int i = 0; i < 5; i++)
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_RIGHT, false, false, 0, false, true);
    expect("set-up: tile 5 selected", f.sel, 5);
    page = 1;
    act = icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, true, false, 0, false, true);
    expect("flip clamps slot 5 to page 2's last tile", f.sel, 8);
    expect("  and Enter acts on THAT, the shown tile", act, 8);
    icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_RIGHT, false, false, 0, false, true);
    expect("Right off the last tile wraps to 0", f.sel, 0);
    expect("  and the page follows the selection", page, 0);
    icon_grid_focus_frame(&g, 7, &page, &f, false, UI_DIR_LEFT, false, false, 0, false, true);
    expect("Left from 0 wraps to the last of 7", f.sel, 6);
    expect("  page follows", page, 1);
    icon_grid_focus_frame(&g, 4, &page, &f, false, NONE, false, false, 0, false, true);
    expect("list shrank under the page: page clamps to the last", page, 0);
    expect("  and the selection to the last item", f.sel, 3);

    printf("group 3  Enter\n");
    icon_grid_focus_init(&f);
    page = 0;
    act = icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, true, false, 0, false, true);
    expect("Enter with the ring hidden activates nothing", act, -1);
    expect("  but reveals it", f.shown, 1);
    expect("  on the first tile", f.sel, 0);
    act = icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, true, false, 0, false, true);
    expect("Enter with the ring shown activates its tile", act, 0);
    icon_grid_focus_frame(&g, 9, &page, &f, true, NONE, false, false, 0, false, true);
    act = icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, true, false, 0, false, true);
    expect("Enter after a touch hid the ring activates nothing", act, -1);
    icon_grid_focus_init(&f);
    act = icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_UP, true, false, 0, false, true);
    expect("key + Enter in the revealing frame activates nothing", act, -1);
    icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, false, 1, false, true);
    expect("RB (pane key) from the top row reaches the X (was: Up)", f.sel, ICON_GRID_NAV_POWER);
    act = icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, true, false, 0, false, true);
    expect("Enter on the X reports the X", act, ICON_GRID_NAV_POWER);
    icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_DOWN, false, false, 0, false, true);
    expect("Down from the X returns to the tile", f.sel, 0);
    icon_grid_focus_init(&f);
    page = 0;
    icon_grid_focus_frame(&g, 0, &page, &f, false, UI_DIR_DOWN, false, false, 0, false, true);
    expect("no items: the first key lands on the X", f.sel, ICON_GRID_NAV_POWER);
    icon_grid_focus_frame(&g, 0, &page, &f, false, UI_DIR_DOWN, false, false, 0, false, true);
    expect("  and Down cannot leave it for a tile that is not there",
           f.sel, ICON_GRID_NAV_POWER);

    printf("group 4  returning home lands on the tile that was used\n");
    icon_grid_focus_init(&f);
    page = 0;
    icon_grid_focus_land(&g, &f, &page, 7);    /* tapped tile 7 */
    expect("land: selection is the used tile", f.sel, 7);
    expect("  its page is shown", page, 1);
    expect("  a tap leaves the ring hidden", f.shown, 0);
    icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_RIGHT, false, false, 0, false, true);
    expect("first key reveals ON the used tile", f.sel, 7);
    icon_grid_focus_land(&g, &f, &page, 2);    /* opened by Enter */
    expect("land after Enter: ring still shown", f.shown, 1);
    expect("  on the used tile", f.sel, 2);
    expect("  its page is shown", page, 0);

    printf("group 5  one direction per frame, Up > Down > Left > Right\n");
    expect("all four -> Up",   icon_grid_focus_dir(true, true, true, true), UI_DIR_UP);
    expect("D L R -> Down",    icon_grid_focus_dir(false, true, true, true), UI_DIR_DOWN);
    expect("L R -> Left",      icon_grid_focus_dir(false, false, true, true), UI_DIR_LEFT);
    expect("R -> Right",       icon_grid_focus_dir(false, false, false, true), UI_DIR_RIGHT);
    expect("none -> -1",       icon_grid_focus_dir(false, false, false, false), -1);

    printf("group 6  the bar is a pane: LB/RB/Tab switch, Left/Right inside it\n");
    {
        /* NONE dir, no enter; pane +1 = RB/Tab, -1 = LB/Shift+Tab, back = B/Esc */
        icon_grid_focus_init(&f);
        page = 0;
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_RIGHT, false, true, 0, false, true);  /* reveal */
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_UP, false, true, 0, false, true);
        expect("Up from the top row stays on the grid (was: reached the X)", f.sel, 0);
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_RIGHT, false, true, 0, false, true);
        icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, true, 1, false, true);
        expect("RB from the grid goes to the bar's X", f.sel, ICON_GRID_NAV_POWER);
        act = icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, true, true, 0, false, true);
        expect("Enter on the X reports the X", act, ICON_GRID_NAV_POWER);
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_LEFT, false, true, 0, false, true);
        expect("Left from the X reaches the message", f.sel, ICON_GRID_NAV_MSG);
        act = icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, true, true, 0, false, true);
        expect("Enter on the message reports it", act, ICON_GRID_NAV_MSG);
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_UP, false, true, 0, false, true);
        expect("Up on the message stays", f.sel, ICON_GRID_NAV_MSG);
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_RIGHT, false, true, 0, false, true);
        expect("Right on the message returns to the X", f.sel, ICON_GRID_NAV_POWER);
        icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, true, -1, false, true);
        expect("LB from the bar returns to the tile it left", f.sel, 1);
        icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, true, -1, false, true);
        expect("LB again toggles back to the bar", f.sel, ICON_GRID_NAV_POWER);
        icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, true, 0, true, true);
        expect("Back on the bar returns to the grid", f.sel, 1);
        icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, true, 0, true, true);
        expect("Back on the grid is the caller's: selection unchanged", f.sel, 1);
        icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, true, 1, false, true);
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_DOWN, false, true, 0, false, true);
        expect("Down from the bar returns to the grid", f.sel, 1);

        icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, true, 1, false, true);
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_LEFT, false, true, 0, false, true);
        expect("(on the message)", f.sel, ICON_GRID_NAV_MSG);
        act = icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, false, 0, false, true);
        expect("message gone while selected: falls back to the X", f.sel, ICON_GRID_NAV_POWER);
        expect("  ring state kept", f.shown, 1);
        expect("  and nothing activated", act, -1);

        icon_grid_focus_init(&f);
        page = 0;
        icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, false, 1, false, true);
        expect("pane key with the ring hidden: bar X, ring shown", f.sel, ICON_GRID_NAV_POWER);
        expect("  ring shown", f.shown, 1);
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_LEFT, false, false, 0, false, true);
        expect("no message: Left on the X stays", f.sel, ICON_GRID_NAV_POWER);
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_UP, false, false, 0, false, true);
        expect("no message: Up on the X stays", f.sel, ICON_GRID_NAV_POWER);
        icon_grid_focus_frame(&g, 0, &page, &f, false, NONE, false, false, 1, false, true);
        expect("no items: the pane key cannot leave the bar", f.sel, ICON_GRID_NAV_POWER);
    }

    printf("group 6b the network mark in the bar pane\n");
    {
        const unsigned all = ICON_GRID_BAR_NET | ICON_GRID_BAR_MSG;
        icon_grid_focus_init(&f);
        page = 0;
        icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, all, 1, false, true);
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_LEFT, false, all, 0, false, true);
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_LEFT, false, all, 0, false, true);
        expect("X, Left, Left reaches the mark", f.sel, ICON_GRID_NAV_NET);
        act = icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, true, all, 0, false, true);
        expect("Enter on the mark reports it", act, ICON_GRID_NAV_NET);
        act = icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, ICON_GRID_BAR_MSG, 0, false, true);
        expect("mark gone while selected: falls to the nearest stop, the message", f.sel, ICON_GRID_NAV_MSG);
        expect("  and nothing activated", act, -1);
    }

    printf("group 6c the Bluetooth mark in the bar pane\n");
    {
        const unsigned all = ICON_GRID_BAR_NET | ICON_GRID_BAR_BT | ICON_GRID_BAR_MSG;
        icon_grid_focus_init(&f);
        page = 0;
        icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, all, 1, false, true);
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_LEFT, false, all, 0, false, true);
        icon_grid_focus_frame(&g, 9, &page, &f, false, UI_DIR_LEFT, false, all, 0, false, true);
        expect("X, Left, Left reaches the Bluetooth mark", f.sel, ICON_GRID_NAV_BT);
        act = icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, true, all, 0, false, true);
        expect("Enter on the Bluetooth mark reports it", act, ICON_GRID_NAV_BT);
        act = icon_grid_focus_frame(&g, 9, &page, &f, false, NONE, false, ICON_GRID_BAR_NET | ICON_GRID_BAR_MSG, 0, false, true);
        expect("mark gone while selected: falls to the nearest stop, the network mark", f.sel, ICON_GRID_NAV_NET);
        expect("  and nothing activated", act, -1);
    }

    printf("group 7  ModalDialog button focus\n");
    {
        ModalDialog d;
        modal_dialog_init(&d, "T", NULL, 3);
        expect("init: no focus (games' dialogs unchanged)", d.focus, -1);
        modal_dialog_focus_step(&d, UI_DIR_DOWN);
        expect("a step with no focus does nothing", d.focus, -1);
        modal_dialog_set_focus(&d, 2);
        expect("set_focus", d.focus, 2);
        modal_dialog_focus_step(&d, UI_DIR_DOWN);
        expect("Down from the last wraps to 0", d.focus, 0);
        modal_dialog_focus_step(&d, UI_DIR_UP);
        expect("Up from 0 wraps to the last", d.focus, 2);
        modal_dialog_focus_step(&d, UI_DIR_LEFT);
        expect("Left = previous", d.focus, 1);
        modal_dialog_focus_step(&d, UI_DIR_RIGHT);
        expect("Right = next", d.focus, 2);
        modal_dialog_set_focus(&d, 7);
        expect("set_focus out of range is refused", d.focus, 2);
        modal_dialog_init_confirm(&d, "T", "M", "OK", 0, "CANCEL", 0);
        modal_dialog_set_focus(&d, 1);
        modal_dialog_focus_step(&d, UI_DIR_RIGHT);
        expect("2 buttons: Right from 1 wraps to 0", d.focus, 0);
        modal_dialog_focus_step(&d, UI_DIR_UP);
        expect("2 buttons: Up moves too", d.focus, 1);
    }

    printf("group 8  ModalDialog progress bar, buttonless, keep_open\n");
    {
        ModalDialog d;
        modal_dialog_init(&d, "T", "A\nB", 1);
        expect("init: keep_open off", d.keep_open, 0);
        expect("init: no_buttons off", d.no_buttons, 0);
        expect("init: no progress bar", d.show_progress, 0);
        ModalDialogLayout l0, l1;
        modal_dialog_layout(&d, 800, 480, &l0);
        expect("no bar: layout has none", l0.bar.w + l0.bar.h, 0);
        modal_dialog_set_progress(&d, 40);
        modal_dialog_layout(&d, 800, 480, &l1);
        expect("bar has width", l1.bar.w > 0, 1);
        expect("bar inside the dialog", l1.bar.x >= l1.dialog.x && l1.bar.x + l1.bar.w <= l1.dialog.x + l1.dialog.w
               && l1.bar.y >= l1.dialog.y && l1.bar.y + l1.bar.h <= l1.dialog.y + l1.dialog.h, 1);
        expect("bar below the message", l1.bar.y >= l1.message.y + l1.message.h, 1);
        expect("bar above the button", l1.bar.y + l1.bar.h <= l1.button[0].y, 1);
        expect("button inside the dialog", l1.button[0].y + l1.button[0].h <= l1.dialog.y + l1.dialog.h, 1);
        modal_dialog_set_progress(&d, 250);
        expect("pct above 100 clamps", d.progress_pct, 100);
        modal_dialog_set_progress(&d, -7);
        expect("negative pct means unknown (-1)", d.progress_pct, -1);

        modal_dialog_init(&d, "T", NULL, 1);
        modal_dialog_set_buttonless(&d);
        modal_dialog_set_progress(&d, 10);
        modal_dialog_layout(&d, 800, 480, &l1);
        expect("buttonless: no button rect", l1.button[0].w, 0);
        expect("buttonless, no message: bar inside", l1.bar.y + l1.bar.h <= l1.dialog.y + l1.dialog.h, 1);
        modal_dialog_show(&d);
        expect("buttonless: a touch presses nothing",
               modal_dialog_update(&d, 400, 240, true, 100), MODAL_ACTION_NONE);
        InputState in; memset(&in, 0, sizeof in);
        in.buttons[BTN_ID_ACTION].pressed = true;
        expect("buttonless: Enter presses nothing", modal_dialog_input(&d, &in, 0), MODAL_ACTION_NONE);
        expect("buttonless: stays up", modal_dialog_is_active(&d), 1);

        modal_dialog_init(&d, "T", "M", 1);
        modal_dialog_set_button(&d, 0, "CANCEL", 0, 0);
        modal_dialog_set_focus(&d, 0);
        d.keep_open = true;
        modal_dialog_show(&d);
        expect("keep_open: Enter returns the button", modal_dialog_input(&d, &in, 0), MODAL_ACTION_BTN0);
        expect("keep_open: dialog stays up after Enter", modal_dialog_is_active(&d), 1);
        d.keep_open = false;
        expect("default: Enter returns the button", modal_dialog_input(&d, &in, 0), MODAL_ACTION_BTN0);
        expect("default: dialog hides after Enter", modal_dialog_is_active(&d), 0);
    }

    printf("\n%s (%d failure%s)\n", fails ? "REGRESSION" : "ALL PASS",
           fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
