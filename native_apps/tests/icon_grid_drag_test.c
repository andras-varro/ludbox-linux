/* Host-side regression for the MOVE-mode drag in icon_grid.c (icon_grid_drag_*):
 * the pick-up threshold, the slot under the point, the edge dwell and a drop
 * outside every slot.  Pure functions, so the launcher's and Wine Cellar's drag
 * are one rule.  Build/run: tests/run-all.sh (row icon_grid_drag_test).
 *
 * What it cannot see: the drawing of the tile under the finger and the loop that
 * feeds it (app_launcher.c) -- those are checked on a device with arca_tap.
 */
#include "icon_grid.h"
#include <stdio.h>
#include <string.h>

static int fails;
static void expect(const char *what, int got, int want) {
    if (got != want) { printf("  FAIL %-58s got %d want %d\n", what, got, want); fails++; }
}

/* 3x2 grid of 200x150 tiles at (100,80), 20 px gaps -- icon_grid_hit()'s own geometry */
static IconGrid make_grid(void) {
    IconGrid g = { 0 };
    g.cols = 3; g.rows = 2; g.per_page = 6;
    g.tile_w = 200; g.tile_h = 150; g.gap_x = 20; g.gap_y = 20;
    g.content_w = 3 * 200 + 2 * 20; g.content_h = 2 * 150 + 20;
    g.left = 100; g.top = 80;
    return g;
}

int main(void) {
    IconGrid g = make_grid();
    int tx, ty, x, y;
    icon_grid_tile_xy(&g, 4, &tx, &ty);   /* tile 4: the middle of the second row */
    x = tx + 50; y = ty + 40;

    /* the slot under the point */
    expect("slot: centre of tile 4 on page 0", icon_grid_drag_slot(&g, 10, 0, tx + 100, ty + 75), 4);
    expect("slot: same point on page 1 is absolute 10", icon_grid_drag_slot(&g, 11, 1, tx + 100, ty + 75), 10);
    expect("slot: page 1 holds one tile, tile 4's place is empty", icon_grid_drag_slot(&g, 7, 1, tx + 100, ty + 75), -1);
    expect("slot: in the gap between tiles", icon_grid_drag_slot(&g, 10, 0, tx - 10, ty + 75), -1);
    expect("slot: over the top bar", icon_grid_drag_slot(&g, 10, 0, tx + 100, 5), -1);

    /* the pick-up threshold */
    IconGridDrag d; memset(&d, 0, sizeof d);
    int dz = icon_grid_gesture_deadzone();
    icon_grid_drag_press(&d, x, y, tx, ty);
    expect("armed after the press", d.armed, 1);
    expect("inside the dead zone: not picked up", icon_grid_drag_move(&d, x + dz, y), 0);
    expect("past the dead zone: picked up", icon_grid_drag_move(&d, x + dz + 1, y), 1);
    expect("stays picked up when the point returns", icon_grid_drag_move(&d, x, y), 1);
    icon_grid_drag_pos(&d, &tx, &ty);
    int ox, oy; icon_grid_tile_xy(&g, 4, &ox, &oy);
    expect("tile follows, grab offset kept: x", tx, ox);
    expect("tile follows, grab offset kept: y", ty, oy);
    icon_grid_drag_move(&d, x + 300, y - 100);
    icon_grid_drag_pos(&d, &tx, &ty);
    expect("tile at the moved point: x", tx, ox + 300);
    expect("tile at the moved point: y", ty, oy - 100);

    /* a release before pick-up is a tap */
    icon_grid_drag_press(&d, x, y, ox, oy);
    icon_grid_drag_move(&d, x + 2, y);
    expect("release without pick-up is a tap", icon_grid_drag_release(&d, &g, 10, 0, x + 2, y), ICON_GRID_DRAG_TAP);
    expect("disarmed by the release", d.armed, 0);

    /* a drop on a slot, and outside every slot */
    icon_grid_drag_press(&d, x, y, ox, oy);
    icon_grid_drag_move(&d, x + 100, y);
    icon_grid_tile_xy(&g, 5, &tx, &ty);
    expect("drop on tile 5", icon_grid_drag_release(&d, &g, 10, 0, tx + 20, ty + 20), 5);
    icon_grid_drag_press(&d, x, y, ox, oy);
    icon_grid_drag_move(&d, x + 100, y);
    expect("drop in a gap: no change", icon_grid_drag_release(&d, &g, 10, 0, ox - 10, oy + 20), ICON_GRID_DRAG_NONE);
    icon_grid_drag_press(&d, x, y, ox, oy);
    icon_grid_drag_move(&d, x + 100, y);
    expect("drop over the bar: no change", icon_grid_drag_release(&d, &g, 10, 0, 300, 10), ICON_GRID_DRAG_NONE);
    expect("a release with nothing armed", icon_grid_drag_release(&d, &g, 10, 0, tx, ty), ICON_GRID_DRAG_NONE);

    /* the edge dwell */
    int rx = SCREEN_SAFE_RIGHT - 10, lx = SCREEN_SAFE_LEFT + 10;
    icon_grid_drag_press(&d, x, y, ox, oy);
    icon_grid_drag_move(&d, rx, y);
    expect("right edge, entering: no flip", icon_grid_drag_edge(&d, 0, 3, 1000), 0);
    icon_grid_drag_move(&d, rx, y);
    expect("right edge, before the dwell", icon_grid_drag_edge(&d, 0, 3, 1000 + ICON_GRID_DRAG_DWELL_MS - 1), 0);
    expect("right edge, after the dwell: next page", icon_grid_drag_edge(&d, 0, 3, 1000 + ICON_GRID_DRAG_DWELL_MS), 1);
    expect("right edge: the timer restarts", icon_grid_drag_edge(&d, 1, 3, 1000 + ICON_GRID_DRAG_DWELL_MS + 100), 0);
    expect("right edge: the next dwell flips again", icon_grid_drag_edge(&d, 1, 3, 1000 + 2 * ICON_GRID_DRAG_DWELL_MS), 1);
    expect("right edge on the last page: nothing", icon_grid_drag_edge(&d, 2, 3, 1000 + 4 * ICON_GRID_DRAG_DWELL_MS), 0);
    icon_grid_drag_move(&d, lx, y);
    icon_grid_drag_edge(&d, 1, 3, 9000);
    expect("left edge, after the dwell: previous page", icon_grid_drag_edge(&d, 1, 3, 9000 + ICON_GRID_DRAG_DWELL_MS), -1);
    icon_grid_drag_edge(&d, 0, 3, 20000);
    expect("left edge on the first page: nothing", icon_grid_drag_edge(&d, 0, 3, 20000 + ICON_GRID_DRAG_DWELL_MS), 0);
    icon_grid_drag_move(&d, rx, y);
    icon_grid_drag_edge(&d, 0, 3, 30000);
    icon_grid_drag_move(&d, x, y);
    expect("left the band: no flip", icon_grid_drag_edge(&d, 0, 3, 30000 + ICON_GRID_DRAG_DWELL_MS), 0);
    icon_grid_drag_move(&d, rx, y);
    expect("back in the band: the timer starts anew", icon_grid_drag_edge(&d, 0, 3, 30000 + ICON_GRID_DRAG_DWELL_MS + 1), 0);

    /* icon_grid_center_used: a short block is centred on the columns and rows it uses */
    {
        IconGrid c = { 0 };
        c.cols = 4; c.rows = 3; c.per_page = 12;
        c.tile_w = 150; c.tile_h = 120; c.gap_x = 14; c.gap_y = 14;
        c.area_top = 54; c.area_h = 360;
        icon_grid_center_used(&c, 12);
        int full_left = c.left, full_top = c.top;
        expect("centre: full block, left", full_left, SCREEN_SAFE_LEFT + (SCREEN_SAFE_WIDTH - (4 * 150 + 3 * 14)) / 2);
        expect("centre: full block, top", full_top, 54 + (360 - (3 * 120 + 2 * 14)) / 2);
        icon_grid_center_used(&c, 2);
        expect("centre: two profiles, left", c.left, SCREEN_SAFE_LEFT + (SCREEN_SAFE_WIDTH - (2 * 150 + 14)) / 2);
        expect("centre: two profiles, top", c.top, 54 + (360 - 120) / 2);
        expect("centre (control): a short block moved right of the full one", c.left > full_left, 1);
        expect("centre (control): a short block moved down", c.top > full_top, 1);
        icon_grid_center_used(&c, 5);
        expect("centre: five profiles use all four columns", c.left, full_left);
        expect("centre: five profiles use two rows", c.top, 54 + (360 - (2 * 120 + 14)) / 2);
    }

    printf(fails ? "icon_grid_drag_test: %d FAILED\n" : "icon_grid_drag_test: all passed\n", fails);
    return fails ? 1 : 0;
}
