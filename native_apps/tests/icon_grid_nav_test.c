/* Host-side regression for icon_grid_nav() / icon_grid_nav_bar() — the
 * keyboard/pad movement shared by app_launcher and the Control Panel home.
 *
 * Runs on the DEV MACHINE with native gcc.  Build and run:
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I common \
 *       -o build/icon_grid_nav_test tests/icon_grid_nav_test.c \
 *       common/icon_grid.c common/ppm.c common/common.c common/framebuffer.c common/font.c \
 *       common/touch_input.c common/hardware.c common/config.c \
 *       common/highscore.c common/keyboard.c common/audio.c common/audio_gen.c \
 *       common/audio_out.c common/audio_wav.c -lm && ./build/icon_grid_nav_test
 *
 * Group 1 pins the launcher's semantics: launcher_ref() below is the former
 * inline navigation with Left/Right made to wrap (last tile -> first, first ->
 * last), each branch otherwise guarded as it was, and the shared
 * function must agree with it for every count, cur, direction and column
 * count.  Group 2 spells the important cases out so a failure names them —
 * notably the Left/Right wrap at both ends.  Group 3 is the
 * Control Panel home's power button.
 *
 * ⚠️ What it cannot see: the page following the selection, the ring and
 * the one-direction-per-frame pick — those are icon_grid_focus_frame()'s,
 * tested by icon_grid_focus_test.c — nor anything drawn.
 */
#include "icon_grid.h"
#include <stdio.h>
#include <string.h>

static int fails;

static void expect(const char *what, int got, int want) {
    if (got != want) {
        printf("  FAIL %-56s got %d want %d\n", what, got, want);
        fails++;
    }
}

/* The launcher's navigation as it moved into icon_grid.c, plus the wrap. */
static int launcher_ref(int cols, int count, int sel, UiDir d) {
    if (d == UI_DIR_RIGHT) { sel = (sel + 1 < count) ? sel + 1 : 0; }
    if (d == UI_DIR_LEFT)  { sel = (sel > 0) ? sel - 1 : count - 1; }
    if (d == UI_DIR_DOWN)  { int t = sel + cols; if (t < count) sel = t; }
    if (d == UI_DIR_UP)    { int t = sel - cols; if (t >= 0) sel = t; }
    return sel;
}

static IconGrid grid_of(int cols, int rows) {
    IconGrid g = { 0 };
    g.cols = cols; g.rows = rows; g.per_page = cols * rows;
    return g;
}

/* NEW names the shared gesture; with -DOLD_RULE the wrappers are the rule the
 * homes had before it (no dead zone: act on release over the tile pressed) so
 * the same assertions can be seen to fail against it. */
#ifdef OLD_RULE
static int old_tile;
static void gesture_press(IconGridGesture *s, int t, int x, int y) { (void)s; (void)x; (void)y; old_tile = t; }
static void gesture_move(IconGridGesture *s, int x, int y) { (void)s; (void)x; (void)y; }
static int gesture_release(IconGridGesture *s, const IconGrid *g, int now, int x, int y,
                           int page, int pages, int *flip) {
    (void)s; (void)g; (void)x; (void)y; (void)page; (void)pages; *flip = 0;
    return (old_tile >= 0 && now == old_tile) ? old_tile : ICON_GRID_G_NONE;
}
#else
#define gesture_press   icon_grid_gesture_press
#define gesture_move    icon_grid_gesture_move
#define gesture_release icon_grid_gesture_release
#endif

int main(void) {
    printf("group 1  agrees with the launcher's former inline navigation\n");
    {
        int bad = 0;
        static const int shapes[][2] = { { 3, 2 }, { 2, 3 }, { 1, 1 }, { 4, 2 } };
        for (unsigned s = 0; s < sizeof(shapes) / sizeof(shapes[0]); s++) {
            IconGrid g = grid_of(shapes[s][0], shapes[s][1]);
            for (int count = 1; count <= 20; count++)
                for (int cur = 0; cur < count; cur++)
                    for (int d = UI_DIR_UP; d <= UI_DIR_RIGHT; d++) {
                        int got = icon_grid_nav(&g, count, cur, (UiDir)d, true);
                        int want = launcher_ref(g.cols, count, cur, (UiDir)d);
                        if (got != want) {
                            if (bad < 5)
                                printf("  FAIL cols=%d count=%d cur=%d dir=%d got %d want %d\n",
                                       g.cols, count, cur, d, got, want);
                            bad++;
                        }
                    }
        }
        if (bad) { printf("  (%d disagreements)\n", bad); fails += bad; }
    }

    printf("group 2  the cases by name (3x2 per page, 9 tiles: the Control Panel home)\n");
    {
        IconGrid g = grid_of(3, 2);
        expect("Right along the top row: 0 -> 1",          icon_grid_nav(&g, 9, 0, UI_DIR_RIGHT, true), 1);
        expect("Right off the top row: 2 -> 3 (bottom)",   icon_grid_nav(&g, 9, 2, UI_DIR_RIGHT, true), 3);
        expect("Right off page 1: 5 -> 6 (page 2)",        icon_grid_nav(&g, 9, 5, UI_DIR_RIGHT, true), 6);
        expect("Right on the last tile wraps: 8 -> 0",     icon_grid_nav(&g, 9, 8, UI_DIR_RIGHT, true), 0);
        expect("Left on the first tile wraps: 0 -> 8",     icon_grid_nav(&g, 9, 0, UI_DIR_LEFT, true), 8);
        expect("Left back onto page 1: 6 -> 5",            icon_grid_nav(&g, 9, 6, UI_DIR_LEFT, true), 5);
        expect("Down: 1 -> 4",                             icon_grid_nav(&g, 9, 1, UI_DIR_DOWN, true), 4);
        expect("Down off page 1's bottom row: 4 -> 7",     icon_grid_nav(&g, 9, 4, UI_DIR_DOWN, true), 7);
        expect("Down with no tile below stays: 7",         icon_grid_nav(&g, 9, 7, UI_DIR_DOWN, true), 7);
        expect("Down past count stays: 5 (8 is last)",     icon_grid_nav(&g, 9, 5, UI_DIR_DOWN, true), 8);
        expect("Up on the first row stays: 2",             icon_grid_nav(&g, 9, 2, UI_DIR_UP, true), 2);
        expect("Up onto page 1: 6 -> 3",                   icon_grid_nav(&g, 9, 6, UI_DIR_UP, true), 3);
        expect("cur -1 is returned unchanged",             icon_grid_nav(&g, 9, -1, UI_DIR_RIGHT, true), -1);
    }

    printf("group 3  the power button is a pane of its own: arrows on a tile never reach it\n");
    {
        IconGrid g = grid_of(3, 2);
        int from = 1;
        expect("Up from page 1 top row stays (was: -> X)",
               icon_grid_nav_bar(&g, 9, 0, 1, &from, UI_DIR_UP, false, true), 1);
        expect("  and records nothing (was: remembered the tile)", from, 1);
        expect("Down from the X -> the remembered tile",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_DOWN, false, true), 1);
        expect("Left on the X stays",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_LEFT, false, true), ICON_GRID_NAV_POWER);
        expect("Right on the X stays",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_RIGHT, false, true), ICON_GRID_NAV_POWER);
        expect("Up on the X stays",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_UP, false, true), ICON_GRID_NAV_POWER);
        expect("Up from page 2 top row (6) stays (was: -> X)",
               icon_grid_nav_bar(&g, 9, 1, 6, &from, UI_DIR_UP, false, true), 6);
        from = 6;
        expect("Down from the X, page shown is 2 -> 6",
               icon_grid_nav_bar(&g, 9, 1, ICON_GRID_NAV_POWER, &from, UI_DIR_DOWN, false, true), 6);
        expect("Down from the X, remembered tile on another page -> page start",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_DOWN, false, true), 0);
        from = -1;
        expect("Down from the X with nothing remembered -> page start",
               icon_grid_nav_bar(&g, 9, 1, ICON_GRID_NAV_POWER, &from, UI_DIR_DOWN, false, true), 6);
        expect("Up from the bottom row is ordinary: 4 -> 1",
               icon_grid_nav_bar(&g, 9, 0, 4, &from, UI_DIR_UP, false, true), 1);
        expect("Right is the launcher's: 5 -> 6",
               icon_grid_nav_bar(&g, 9, 0, 5, &from, UI_DIR_RIGHT, false, true), 6);
    }

    printf("group 4  the bar's message beside the X, inside the bar pane\n");
    {
        IconGrid g = grid_of(3, 2);
        int from = 0;
        expect("Left from the X -> message",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_LEFT, true, true), ICON_GRID_NAV_MSG);
        expect("Up from the X stays (was: -> message)",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_UP, true, true), ICON_GRID_NAV_POWER);
        expect("Right on the X stays (message present)",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_RIGHT, true, true), ICON_GRID_NAV_POWER);
        expect("Down from the X goes to the tile",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_DOWN, true, true), 0);
        expect("Right on the message -> X",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_MSG, &from, UI_DIR_RIGHT, true, true), ICON_GRID_NAV_POWER);
        expect("Down on the message -> the grid (was: -> X)",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_MSG, &from, UI_DIR_DOWN, true, true), 0);
        expect("Left on the message stays",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_MSG, &from, UI_DIR_LEFT, true, true), ICON_GRID_NAV_MSG);
        expect("Up on the message stays",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_MSG, &from, UI_DIR_UP, true, true), ICON_GRID_NAV_MSG);
        expect("Left on the X with no message stays",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_LEFT, false, true), ICON_GRID_NAV_POWER);
        expect("Up on the X with no message stays",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_UP, false, true), ICON_GRID_NAV_POWER);
        expect("a stale message selection with none showing acts as the X: Down -> tile",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_MSG, &from, UI_DIR_DOWN, false, true), 0);
    }

    printf("group 4b the network mark, left of the message\n");
    {
        IconGrid g = grid_of(3, 2);
        int from = 0;
        const unsigned all = ICON_GRID_BAR_NET | ICON_GRID_BAR_MSG, net = ICON_GRID_BAR_NET;
        expect("Left on the message -> mark",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_MSG, &from, UI_DIR_LEFT, all, true), ICON_GRID_NAV_NET);
        expect("Left on the mark stays",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_NET, &from, UI_DIR_LEFT, all, true), ICON_GRID_NAV_NET);
        expect("Right on the mark -> message",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_NET, &from, UI_DIR_RIGHT, all, true), ICON_GRID_NAV_MSG);
        expect("no message: Left from the X -> mark",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_LEFT, net, true), ICON_GRID_NAV_NET);
        expect("no message: Right on the mark -> X",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_NET, &from, UI_DIR_RIGHT, net, true), ICON_GRID_NAV_POWER);
        expect("Down on the mark -> the grid",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_NET, &from, UI_DIR_DOWN, all, true), 0);
        expect("a held Down on the mark stays",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_NET, &from, UI_DIR_DOWN, all, false), ICON_GRID_NAV_NET);
        expect("a mark that went acts as the X: Left -> message",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_NET, &from, UI_DIR_LEFT, ICON_GRID_BAR_MSG, true), ICON_GRID_NAV_MSG);
        expect("a mark that went, no message: Up stays on the X",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_NET, &from, UI_DIR_UP, 0u, true), ICON_GRID_NAV_POWER);
    }

    printf("group 4c the Bluetooth mark, between the network mark and the message\n");
    {
        IconGrid g = grid_of(3, 2);
        int from = 0;
        const unsigned all = ICON_GRID_BAR_NET | ICON_GRID_BAR_BT | ICON_GRID_BAR_MSG;
        const unsigned nobt = ICON_GRID_BAR_NET | ICON_GRID_BAR_MSG, btonly = ICON_GRID_BAR_BT;
        expect("Right on the network mark -> Bluetooth mark",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_NET, &from, UI_DIR_RIGHT, all, true), ICON_GRID_NAV_BT);
        expect("Right on the Bluetooth mark -> message",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_BT, &from, UI_DIR_RIGHT, all, true), ICON_GRID_NAV_MSG);
        expect("Left on the message -> Bluetooth mark",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_MSG, &from, UI_DIR_LEFT, all, true), ICON_GRID_NAV_BT);
        expect("Left on the Bluetooth mark -> network mark",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_BT, &from, UI_DIR_LEFT, all, true), ICON_GRID_NAV_NET);
        expect("Left from the X with no message -> Bluetooth mark",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_LEFT, ICON_GRID_BAR_NET | ICON_GRID_BAR_BT, true), ICON_GRID_NAV_BT);
        expect("Down on the Bluetooth mark -> the grid",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_BT, &from, UI_DIR_DOWN, all, true), 0);
        expect("no Bluetooth mark: Right on the network mark -> message",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_NET, &from, UI_DIR_RIGHT, nobt, true), ICON_GRID_NAV_MSG);
        expect("a Bluetooth mark that went, alone: Right -> the X",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_BT, &from, UI_DIR_RIGHT, 0u, true), ICON_GRID_NAV_POWER);
        expect("Bluetooth mark alone: Right -> the X",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_BT, &from, UI_DIR_RIGHT, btonly, true), ICON_GRID_NAV_POWER);
    }

    printf("group 5  touch gesture: a swipe never activates, a tap keeps the old rule\n");
    {
        IconGrid g = grid_of(3, 2);
        g.tile_w = 200;
        IconGridGesture s;
        int flip, r;

        /* tap on the pressed tile */
        gesture_press(&s, 4, 100, 100);
        r = gesture_release(&s, &g, 4, 103, 102, 0, 3, &flip);
        expect("tap on the tile activates it", r, 4);
        /* the old rule's failing case: moved well inside one tile, released on it */
        gesture_press(&s, 4, 100, 100);
        gesture_move(&s, 130, 100);
        r = gesture_release(&s, &g, 4, 130, 100, 0, 3, &flip);
        expect("a swipe inside one tile does not activate", r == 4, 0);
        /* released on another tile, no swipe: abort */
        gesture_press(&s, 4, 100, 100);
        r = gesture_release(&s, &g, 5, 105, 100, 0, 3, &flip);
        expect("release over another tile aborts", r, ICON_GRID_G_NONE);
        /* a swipe that returns to its start is still a swipe */
        gesture_press(&s, 4, 100, 100);
        gesture_move(&s, 160, 100);
        gesture_move(&s, 100, 100);
        r = gesture_release(&s, &g, 4, 100, 100, 0, 3, &flip);
        expect("out and back is still a swipe, no activation", r == 4, 0);
        /* left swipe: next page */
        gesture_press(&s, 4, 400, 200);
        r = gesture_release(&s, &g, 4, 300, 205, 0, 3, &flip);
        expect("left swipe flips", r, ICON_GRID_G_FLIP);
        expect("left swipe is next page", flip, 1);
        gesture_press(&s, 4, 400, 200);
        r = gesture_release(&s, &g, 4, 500, 195, 1, 3, &flip);
        expect("right swipe flips", r, ICON_GRID_G_FLIP);
        expect("right swipe is previous page", flip, -1);
        /* ends clamp like the edge bands */
        gesture_press(&s, 4, 400, 200);
        r = gesture_release(&s, &g, 4, 300, 200, 2, 3, &flip);
        expect("left swipe on the last page does nothing", r, ICON_GRID_G_NONE);
        gesture_press(&s, 4, 400, 200);
        r = gesture_release(&s, &g, 4, 500, 200, 0, 3, &flip);
        expect("right swipe on the first page does nothing", r, ICON_GRID_G_NONE);
        /* too short, or vertical: cancel */
        gesture_press(&s, 4, 400, 200);
        r = gesture_release(&s, &g, 4, 400 - 60, 200, 0, 3, &flip);
        expect("a short sideways swipe (< tile_w/3) cancels", r, ICON_GRID_G_NONE);
        gesture_press(&s, 4, 400, 200);
        r = gesture_release(&s, &g, 4, 330, 400, 0, 3, &flip);
        expect("a mostly vertical swipe cancels", r, ICON_GRID_G_NONE);
        /* a swipe that began in a gap (tile -1) still flips */
        gesture_press(&s, -1, 400, 200);
        r = gesture_release(&s, &g, -1, 300, 200, 0, 3, &flip);
        expect("swipe from a gap flips", r, ICON_GRID_G_FLIP);
        expect("the dead zone is at least LV_DRAG_DEADZONE", icon_grid_gesture_deadzone() >= 10, 1);
    }

    printf("group 6  a held key (fresh=false) stops at the edge and at the bar/grid boundary\n");
    {
        IconGrid g = grid_of(3, 2);
        int from = 0;
        expect("held Right on the last tile stays: 8",    icon_grid_nav(&g, 9, 8, UI_DIR_RIGHT, false), 8);
        expect("held Left on the first tile stays: 0",    icon_grid_nav(&g, 9, 0, UI_DIR_LEFT, false), 0);
        expect("held Right mid-row still moves: 1 -> 2",  icon_grid_nav(&g, 9, 1, UI_DIR_RIGHT, false), 2);
        expect("held Down from the X stays on the X",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_DOWN, false, false), ICON_GRID_NAV_POWER);
        expect("held Down from the message stays on it",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_MSG, &from, UI_DIR_DOWN, true, false), ICON_GRID_NAV_MSG);
    }


    printf("group 5b the back arrow is the bar's leftmost stop (CP-style bar), absent on a launcher-style bar\n");
    {
        IconGrid g = grid_of(3, 2);
        int from = 0;
        const unsigned cp = ICON_GRID_BAR_BACK | ICON_GRID_BAR_NOPOWER | ICON_GRID_BAR_NET | ICON_GRID_BAR_MSG;
        expect("CP-style: Left from the network mark reaches BACK",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_NET, &from, UI_DIR_LEFT, cp, true), ICON_GRID_NAV_BACK);
        expect("CP-style: Left on BACK stays (leftmost)",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_BACK, &from, UI_DIR_LEFT, cp, true), ICON_GRID_NAV_BACK);
        expect("CP-style: Right from BACK is the network mark",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_BACK, &from, UI_DIR_RIGHT, cp, true), ICON_GRID_NAV_NET);
        expect("CP-style: Right from the message stays (no power button)",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_MSG, &from, UI_DIR_RIGHT, cp, true), ICON_GRID_NAV_MSG);
        expect("CP-style: a stale power selection falls to the nearest stop, the message",
               icon_grid_bar_resolve(ICON_GRID_NAV_POWER, cp), ICON_GRID_NAV_MSG);
        expect("CP-style: BACK alone, Right stays",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_BACK, &from, UI_DIR_RIGHT, ICON_GRID_BAR_BACK | ICON_GRID_BAR_NOPOWER, true), ICON_GRID_NAV_BACK);
        expect("launcher-style: Left from the power button never reaches BACK",
               icon_grid_nav_bar(&g, 9, 0, ICON_GRID_NAV_POWER, &from, UI_DIR_LEFT, ICON_GRID_BAR_NET, true), ICON_GRID_NAV_NET);
        expect("launcher-style: BACK is not a stop (resolves to the nearest)",
               icon_grid_bar_resolve(ICON_GRID_NAV_BACK, ICON_GRID_BAR_NET), ICON_GRID_NAV_NET);
        expect("BACK is not a mark stop", ICON_GRID_IS_NAV_MARK(ICON_GRID_NAV_BACK), 0);
    }

    printf("group 6  icon_grid_touch: the whole home-grid touch rule\n");
    {
        IconGrid g = grid_of(3, 2);
        g.tile_w = 100; g.tile_h = 100; g.left = 200; g.top = 100;
        IconGridTouch s;
        int page = 0, r, cx, cy, cx2, cy2;
        icon_grid_tile_xy(&g, 4, &cx, &cy);  cx += 50; cy += 50;      /* tile 4 */
        icon_grid_tile_xy(&g, 5, &cx2, &cy2); cx2 += 50; cy2 += 50;   /* tile 5 */
        int gapx = 5, gapy = 5;                                       /* the screen corner: no tile */
        TouchState dn = { cx, cy, true, false, true }, up = { cx, cy, false, true, false };

        memset(&s, 0, sizeof s);
        r = icon_grid_touch(&s, &g, 9, &page, &dn, -1);
        expect("press alone opens nothing", r, -1);
        r = icon_grid_touch(&s, &g, 9, &page, &up, -1);
        expect("release over the pressed tile opens it (absolute index)", r, 4);

        TouchState tap = { cx, cy, true, true, false };
        expect("a quick tap (press+release in one poll) opens the tile", icon_grid_touch(&s, &g, 9, &page, &tap, -1), 4);

        icon_grid_touch(&s, &g, 9, &page, &dn, -1);
        TouchState up2 = { cx2, cy2, false, true, false };
        expect("release over another tile opens nothing", icon_grid_touch(&s, &g, 9, &page, &up2, -1), -1);

        page = 1;
        icon_grid_tile_xy(&g, 1, &cx, &cy); cx += 50; cy += 50;
        TouchState tap2 = { cx, cy, true, true, false };
        expect("on page 2 the index is absolute (6 + 1)", icon_grid_touch(&s, &g, 9, &page, &tap2, -1), 7);
        TouchState tap3 = { cx2, cy2, true, true, false };    /* tile slot 5 -> 11 >= count 9: no tile */
        expect("a slot past the last item opens nothing", icon_grid_touch(&s, &g, 9, &page, &tap3, -1), -1);
        page = 0;

        TouchState miss = { gapx, gapy, true, true, false };
        expect("a miss is -1", icon_grid_touch(&s, &g, 9, &page, &miss, -1), -1);
        expect("a miss on page 1 of 2 left it unchanged", page, 0);

        /* the bar: press and release over the same target act; the tile under it never does */
        TouchState bdn = { cx, cy, true, false, true }, bup = { cx, cy, false, true, false };
        icon_grid_touch(&s, &g, 9, &page, &bdn, ICON_GRID_NAV_POWER);
        expect("release over the X returns EXIT", icon_grid_touch(&s, &g, 9, &page, &bup, ICON_GRID_NAV_POWER), ICON_GRID_NAV_POWER);
        icon_grid_touch(&s, &g, 9, &page, &bdn, ICON_GRID_NAV_MSG);
        expect("release over the message returns MSG", icon_grid_touch(&s, &g, 9, &page, &bup, ICON_GRID_NAV_MSG), ICON_GRID_NAV_MSG);
        icon_grid_touch(&s, &g, 9, &page, &bdn, ICON_GRID_NAV_POWER);
        expect("pressed on the X, released elsewhere: nothing", icon_grid_touch(&s, &g, 9, &page, &bup, -1), -1);
        icon_grid_touch(&s, &g, 9, &page, &bdn, ICON_GRID_NAV_POWER);
        expect("pressed on the X, released over the message: nothing", icon_grid_touch(&s, &g, 9, &page, &bup, ICON_GRID_NAV_MSG), -1);
        icon_grid_touch(&s, &g, 9, &page, &bdn, -1);
        { TouchState xu = { gapx, gapy, false, true, false };
          expect("pressed on a tile, released over the X: nothing", icon_grid_touch(&s, &g, 9, &page, &xu, ICON_GRID_NAV_POWER), -1); }

        /* paging: an edge band acts on the press and opens nothing; no page past the ends */
        TouchState rb = { SCREEN_SAFE_RIGHT - 5, 400, true, false, true }, rbu = { SCREEN_SAFE_RIGHT - 5, 400, false, true, false };
        page = 0;
        expect("press in the right band: no tile", icon_grid_touch(&s, &g, 9, &page, &rb, -1), -1);
        expect("  ... and it flipped to page 2", page, 1);
        expect("  ... the release opens nothing", icon_grid_touch(&s, &g, 9, &page, &rbu, -1), -1);
        expect("  ... and the page stays", page, 1);
        icon_grid_touch(&s, &g, 9, &page, &rb, -1);
        expect("no page past the last", page, 1);
        TouchState lb = { SCREEN_SAFE_LEFT + 5, 400, true, false, true }, lbu = { SCREEN_SAFE_LEFT + 5, 400, false, true, false };
        icon_grid_touch(&s, &g, 9, &page, &lb, -1);
        icon_grid_touch(&s, &g, 9, &page, &lbu, -1);
        expect("press in the left band flips back to page 1", page, 0);
        icon_grid_touch(&s, &g, 9, &page, &lb, -1);
        expect("no page before the first", page, 0);

        /* a horizontal swipe from a tile flips the page and opens nothing */
        icon_grid_tile_xy(&g, 4, &cx, &cy); cx += 50; cy += 50;
        TouchState sd = { cx + 80, cy, true, false, true }, sm = { cx, cy, false, false, true }, su = { cx - 80, cy, false, true, false };
        page = 0;
        icon_grid_touch(&s, &g, 9, &page, &sd, -1);
        icon_grid_touch(&s, &g, 9, &page, &sm, -1);
        r = icon_grid_touch(&s, &g, 9, &page, &su, -1);
        expect("a swipe opens nothing", r, -1);
    }

    printf("group 7  icon_grid_touch_hold: a long press on a tile\n");
    {
        IconGrid g = grid_of(3, 2);
        g.tile_w = 100; g.tile_h = 100; g.left = 200; g.top = 100;
        IconGridTouch s;
        int page = 0, cx, cy;
        icon_grid_tile_xy(&g, 4, &cx, &cy);  cx += 50; cy += 50;      /* tile 4 */
        TouchState dn = { cx, cy, true, false, true }, hd = { cx, cy, false, false, true },
                   up = { cx, cy, false, true, false };
        const uint32_t H = 600;

        memset(&s, 0, sizeof s);
        icon_grid_touch(&s, &g, 9, &page, &dn, -1);
        expect("the press frame is no hold", icon_grid_touch_hold(&s, &dn, 1000, H), -1);
        icon_grid_touch(&s, &g, 9, &page, &hd, -1);
        expect("held short of the time: no hold", icon_grid_touch_hold(&s, &hd, 1599, H), -1);
        icon_grid_touch(&s, &g, 9, &page, &hd, -1);
        expect("held for the time: the tile (absolute index)", icon_grid_touch_hold(&s, &hd, 1600, H), 4);
        icon_grid_touch(&s, &g, 9, &page, &hd, -1);
        expect("  ... once", icon_grid_touch_hold(&s, &hd, 1700, H), -1);
        expect("  ... and its release opens nothing", icon_grid_touch(&s, &g, 9, &page, &up, -1), -1);

        icon_grid_touch(&s, &g, 9, &page, &dn, -1);
        icon_grid_touch_hold(&s, &dn, 2000, H);
        expect("a release before the time still opens the tile", icon_grid_touch(&s, &g, 9, &page, &up, -1), 4);
        expect("  ... and is no hold", icon_grid_touch_hold(&s, &up, 2700, H), -1);

        TouchState tap = { cx, cy, true, true, false };
        expect("a quick tap opens the tile", icon_grid_touch(&s, &g, 9, &page, &tap, -1), 4);
        expect("  ... and is no hold", icon_grid_touch_hold(&s, &tap, 3000, H), -1);

        TouchState mv = { cx + 80, cy, false, false, true };
        icon_grid_touch(&s, &g, 9, &page, &dn, -1);
        icon_grid_touch_hold(&s, &dn, 4000, H);
        icon_grid_touch(&s, &g, 9, &page, &mv, -1);
        expect("a finger that left the dead zone is no hold", icon_grid_touch_hold(&s, &mv, 4700, H), -1);
        icon_grid_touch(&s, &g, 9, &page, &up, -1);

        TouchState gdn = { 5, 5, true, false, true }, ghd = { 5, 5, false, false, true }, gup = { 5, 5, false, true, false };
        icon_grid_touch(&s, &g, 9, &page, &gdn, -1);
        icon_grid_touch_hold(&s, &gdn, 5000, H);
        icon_grid_touch(&s, &g, 9, &page, &ghd, -1);
        expect("held on no tile: no hold", icon_grid_touch_hold(&s, &ghd, 5700, H), -1);
        icon_grid_touch(&s, &g, 9, &page, &gup, -1);

        icon_grid_touch(&s, &g, 9, &page, &dn, ICON_GRID_NAV_POWER);
        icon_grid_touch_hold(&s, &dn, 6000, H);
        icon_grid_touch(&s, &g, 9, &page, &hd, ICON_GRID_NAV_POWER);
        expect("held on a bar target: no hold", icon_grid_touch_hold(&s, &hd, 6700, H), -1);
    }

    printf("\n%s (%d failure%s)\n", fails ? "REGRESSION" : "ALL PASS",
           fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
