/*
 * tile_grid_test — the pure model of common/tile_grid.c: the swipe-never-activates
 * rule, pixel drag, fling decay, clamping, paged flips, key focus with the central
 * repeat stopping at edges, and NEED_MORE near the end.
 *
 * Runs on the DEV MACHINE with native gcc (tests/run-all.sh builds it with the
 * common objects list_view_test uses, plus common/tile_grid.c).
 */
#include "tile_grid.h"
#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int g_count = 40;
static bool g_more = false;
static int cnt(void *c) { (void)c; return g_count; }
static bool more(void *c) { (void)c; return g_more; }

/* 4 cols of 100x150 tiles, gap 10, in a 460x330 rect at (50,40): 2 whole rows show (pitch 160). */
static void mk(TileGrid *tg, TgMode m)
{
    TgSource s = { cnt, NULL, NULL, more, NULL };
    tg_init(tg, s, m, (UiRect){ 50, 40, 460, 330 }, 4, 100, 150, 120, 10);
}

static TouchState T(int x, int y, bool p, bool h, bool r) { TouchState t; memset(&t, 0, sizeof t); t.x = x; t.y = y; t.pressed = p; t.held = h; t.released = r; return t; }

/* A press at (x,y0), moves to y1 in `steps` frames of 16 ms, release there. Returns the release event. */
static TgEvent swipe(TileGrid *tg, int x, int y0, int y1, int steps, uint32_t *now)
{
    TouchState t = T(x, y0, true, true, false);
    tg_input(tg, &t, NULL, *now);
    for (int k = 1; k <= steps; k++) {
        *now += 16;
        t = T(x, y0 + (y1 - y0) * k / steps, false, true, false);
        tg_input(tg, &t, NULL, *now);
    }
    *now += 16;
    t = T(x, y1, false, false, true);
    return tg_input(tg, &t, NULL, *now);
}

static InputState key(int btn, bool pressed, bool repeat)
{
    InputState in; memset(&in, 0, sizeof in);
    in.buttons[btn].pressed = pressed; in.buttons[btn].repeat = repeat; in.buttons[btn].held = true;
    return in;
}

int main(void)
{
    fb_ui_scale_test_override(100);
    TileGrid tg;
    uint32_t now = 1000;

    /* Geometry */
    mk(&tg, TG_SCROLL);
    CHECK(tg_vis_rows(&tg) == 2, "vis rows %d", tg_vis_rows(&tg));
    CHECK(tg_max_off(&tg) == 10 * 160 - 10 - 330, "max off %d", tg_max_off(&tg));
    int x0 = tg.left + 50;                                    /* inside column 0 */
    CHECK(tg_hit(&tg, x0, 40 + 10) == 0, "hit 0");
    CHECK(tg_hit(&tg, x0 + 110, 40 + 170) == 5, "hit 5: %d", tg_hit(&tg, x0 + 110, 40 + 170));
    CHECK(tg_hit(&tg, tg.left + 105, 50) == -1, "gap is no hit");

    /* Tap selects, second tap activates; a press==release inside the dead zone is a tap */
    CHECK(swipe(&tg, x0 + 110, 60, 60, 1, &now) == TG_EV_TAP && tg.cursor == 1, "tap selects 1 (cur %d)", tg.cursor);
    CHECK(!tg.ring_hidden, "a tap shows the ring on the selected tile");
    CHECK(swipe(&tg, x0 + 110, 60, 64, 1, &now) == TG_EV_ACTIVATE, "second tap activates");

    /* A swipe never activates, and the content follows the finger by pixels */
    now += 1000;
    int dz = lv_drag_deadzone();
    TouchState t = T(x0, 300, true, true, false);
    tg_input(&tg, &t, NULL, now);
    now += 400; t = T(x0, 300 - dz - 1, false, true, false); tg_input(&tg, &t, NULL, now);   /* crosses the dead zone, slowly */
    now += 400; t = T(x0, 300 - dz - 1 - 37, false, true, false); tg_input(&tg, &t, NULL, now);
    CHECK(tg.off == 37, "drag follows by pixels: off %d (want 37)", tg.off);
    now += 400; t = T(x0, 300 - dz - 1 - 37, false, false, true);
    TgEvent e = tg_input(&tg, &t, NULL, now);
    CHECK(e != TG_EV_TAP && e != TG_EV_ACTIVATE, "slow swipe release: ev %d", e);
    CHECK(tg.fling_v == 0, "a held release does not fling (v %d)", tg.fling_v);
    /* a short fast swipe just past the dead zone over a tile: still no activate */
    e = swipe(&tg, x0, 200, 200 - dz - 2, 2, &now);
    CHECK(e != TG_EV_TAP && e != TG_EV_ACTIVATE, "swipe past dead zone does not tap: ev %d", e);

    /* Fling: a fast swipe keeps rolling, decays and stops */
    tg_reset(&tg);
    now += 1000;
    swipe(&tg, x0, 340, 140, 5, &now);
    CHECK(tg.fling_v > 0, "fast swipe flings (v %d)", tg.fling_v);
    int off_rel = tg.off, steps = 0;
    while (tg.fling_v != 0 && steps < 1000) { now += 16; tg_input(&tg, NULL, NULL, now); steps++; }
    CHECK(tg.off > off_rel, "fling moved on after release (%d -> %d)", off_rel, tg.off);
    CHECK(tg.fling_v == 0 && steps < 1000, "fling stops (%d steps)", steps);
    CHECK(tg.off >= 0 && tg.off <= tg_max_off(&tg), "fling stays in range %d", tg.off);
    CHECK(swipe(&tg, x0, 60, 60, 1, &now) != TG_EV_ACTIVATE, "first tap after a fling is not a second tap");

    /* A press that stops a fling is no tap */
    tg_reset(&tg); now += 1000;
    swipe(&tg, x0, 340, 140, 5, &now);
    now += 16; tg_input(&tg, NULL, NULL, now);
    CHECK(tg.fling_v != 0, "fling running before the stopping press");
    e = swipe(&tg, x0, 100, 100, 1, &now);
    CHECK(e != TG_EV_TAP && e != TG_EV_ACTIVATE && tg.fling_v == 0, "press stopped the fling and was no tap (ev %d)", e);

    /* Clamping at both ends */
    tg_reset(&tg); now += 1000;
    swipe(&tg, x0, 100, 360, 30, &now);                       /* drag down at the top: stays 0 */
    CHECK(tg.off == 0, "clamped at top: %d", tg.off);
    tg_set_view(&tg, 36, 36);
    CHECK(tg.off == tg_max_off(&tg), "set_view clamps to max: %d vs %d", tg.off, tg_max_off(&tg));
    now += 1000;
    swipe(&tg, x0, 360, 60, 30, &now);
    CHECK(tg.off == tg_max_off(&tg), "clamped at bottom: %d", tg.off);

    /* Keys: first key shows the ring; repeat stops at an edge; a fresh press reports the edge */
    tg_reset(&tg);
    InputState in = key(BTN_ID_RIGHT, true, false);
    CHECK(tg_input(&tg, NULL, &in, now) == TG_EV_CHANGED && !tg.ring_hidden && tg.cursor == 0, "first key reveals ring");
    CHECK(tg_input(&tg, NULL, &in, now) == TG_EV_CHANGED && tg.cursor == 1, "right moves");
    in = key(BTN_ID_UP, false, true);
    CHECK(tg_input(&tg, NULL, &in, now) != TG_EV_EDGE && tg.cursor == 1, "repeat Up stops at the top row");
    in = key(BTN_ID_UP, true, false);
    CHECK(tg_input(&tg, NULL, &in, now) == TG_EV_EDGE && tg.edge == UI_DIR_UP, "fresh Up at top is an edge");
    in = key(BTN_ID_DOWN, false, true);
    for (int k = 0; k < 20; k++) tg_input(&tg, NULL, &in, now);
    CHECK(tg.cursor == 37, "repeat Down walks to the last row and stops (cur %d)", tg.cursor);
    CHECK(tg.off == tg_max_off(&tg), "cursor scrolled into view (off %d)", tg.off);
    in = key(BTN_ID_RIGHT, false, true);
    for (int k = 0; k < 5; k++) tg_input(&tg, NULL, &in, now);
    CHECK(tg.cursor == 39, "repeat Right stops at the end (%d)", tg.cursor);
    CHECK(tg_input(&tg, NULL, &in, now) != TG_EV_EDGE, "a repeat at the end is no edge");
    in = key(BTN_ID_DOWN, true, false);
    CHECK(tg_input(&tg, NULL, &in, now) == TG_EV_EDGE && tg.edge == UI_DIR_DOWN, "fresh Down at bottom is an edge");
    in = key(BTN_ID_HOME, true, false);
    tg_input(&tg, NULL, &in, now);
    CHECK(tg.cursor == 0 && tg.off == 0, "Home");
    in = key(BTN_ID_PGDN, true, false);
    tg_input(&tg, NULL, &in, now);
    CHECK(tg.cursor == 8 && tg.off == 320, "PgDn moves a screen (cur %d off %d)", tg.cursor, tg.off);
    in = key(BTN_ID_ACTION, true, false);
    CHECK(tg_input(&tg, NULL, &in, now) == TG_EV_ACTIVATE, "ACTION activates");
    /* Pad A (BTN_ID_JUMP): ignored by default, activates when the app opts in */
    in = key(BTN_ID_JUMP, true, false);
    CHECK(tg_input(&tg, NULL, &in, now) != TG_EV_ACTIVATE, "JUMP does nothing by default");
    tg.jump_activates = true;
    CHECK(tg_input(&tg, NULL, &in, now) == TG_EV_ACTIVATE, "JUMP activates with jump_activates");
    tg.active = false;
    CHECK(tg_input(&tg, NULL, &in, now) != TG_EV_ACTIVATE, "inactive grid ignores JUMP");
    tg.active = true; tg.jump_activates = false;
    tg.active = false;
    in = key(BTN_ID_DOWN, true, false);
    CHECK(tg_input(&tg, NULL, &in, now) != TG_EV_CHANGED && tg.cursor == 8, "inactive grid ignores keys");
    tg.active = true;

    /* Wheel */
    tg_reset(&tg);
    memset(&in, 0, sizeof in); in.mouse_wheel = -1;
    tg_input(&tg, NULL, &in, now);
    CHECK(tg.off == 160, "wheel down scrolls one row (%d)", tg.off);

    /* NEED_MORE near the end only */
    g_more = true;
    tg_reset(&tg);
    CHECK(tg_input(&tg, NULL, NULL, now) != TG_EV_NEED_MORE, "no NEED_MORE at the top");
    tg_set_view(&tg, 32, 32);
    CHECK(tg_input(&tg, NULL, NULL, now) == TG_EV_NEED_MORE, "NEED_MORE in the last two rows");
    g_more = false;
    CHECK(tg_input(&tg, NULL, NULL, now) != TG_EV_NEED_MORE, "no NEED_MORE without has_more");

    /* Fling into an end that still has more data: park, ask, resume when the count grows */
    g_more = true; g_count = 40;
    tg_reset(&tg); now += 1000;
    tg_set_view(&tg, 24, 24);
    tg.fling_v = 40000; tg.fling_acc = 0; tg.fling_last = now;
    steps = 0;
    while (steps < 10) { now += 16; tg_input(&tg, NULL, NULL, now); steps++; }
    int park_v = tg.fling_v;
    CHECK(tg.off == tg_max_off(&tg) && park_v >= LV_FLING_STOP, "fling parks at the loaded end with v kept (off %d v %d)", tg.off, park_v);
    CHECK(tg_needs_frames(&tg), "parked fling keeps the loop polling");
    for (int k = 0; k < 20; k++) { now += 16; e = tg_input(&tg, NULL, NULL, now); }
    CHECK(e == TG_EV_NEED_MORE, "parked fling reports NEED_MORE (ev %d)", e);
    CHECK(tg.fling_v == park_v, "decay is paused while parked (%d -> %d)", park_v, tg.fling_v);
    int parked_off = tg.off;
    g_count = 80; tg_sync(&tg);
    for (int k = 0; k < 10; k++) { now += 16; tg_input(&tg, NULL, NULL, now); }
    CHECK(tg.off > parked_off + 160, "fling resumes after the count grows (%d -> %d)", parked_off, tg.off);
    steps = 0;
    while (tg.fling_v != 0 && steps < 1000) { now += 16; tg_input(&tg, NULL, NULL, now); steps++; }
    CHECK(tg.fling_v == 0 && steps < 1000, "resumed fling ends by decay or the next end");

    /* the bounded wait */
    g_count = 40; tg_reset(&tg); now += 1000;
    tg_set_view(&tg, 24, 24);
    tg.fling_v = 40000; tg.fling_acc = 0; tg.fling_last = now;
    steps = 0;
    while (steps < 10) { now += 16; tg_input(&tg, NULL, NULL, now); steps++; }
    CHECK(tg.fling_v != 0, "parked before the wait test");
    for (int k = 0; k < 40; k++) { now += 16; tg_input(&tg, NULL, NULL, now); }     /* 640 ms */
    CHECK(tg.fling_v != 0, "still parked at 640 ms");
    for (int k = 0; k < 100; k++) { now += 16; tg_input(&tg, NULL, NULL, now); }    /* 2240 ms in all */
    CHECK(tg.fling_v == 0 && !tg_needs_frames(&tg), "the wait is bounded: fling stopped (v %d)", tg.fling_v);

    /* has_more going false while parked stops it; no has_more never parks */
    g_more = true; tg_reset(&tg); now += 1000;
    tg_set_view(&tg, 24, 24);
    tg.fling_v = 40000; tg.fling_acc = 0; tg.fling_last = now;
    steps = 0;
    while (steps < 10) { now += 16; tg_input(&tg, NULL, NULL, now); steps++; }
    g_more = false;
    now += 16; tg_input(&tg, NULL, NULL, now);
    CHECK(tg.fling_v == 0, "no more data: a parked fling stops (v %d)", tg.fling_v);
    tg_reset(&tg); now += 1000;
    tg_set_view(&tg, 24, 24);
    tg.fling_v = 40000; tg.fling_acc = 0; tg.fling_last = now;
    steps = 0;
    while (tg.fling_v != 0 && steps < 300) { now += 16; tg_input(&tg, NULL, NULL, now); steps++; }
    CHECK(tg.fling_v == 0 && tg.off == tg_max_off(&tg), "no has_more: fling stops at the end as before (v %d off %d)", tg.fling_v, tg.off);

    /* start of the list still stops, even with has_more */
    g_more = true; tg_reset(&tg); now += 1000;
    tg_set_view(&tg, 8, 8);
    tg.fling_v = -40000; tg.fling_acc = 0; tg.fling_last = now;
    steps = 0;
    while (tg.fling_v != 0 && steps < 300) { now += 16; tg_input(&tg, NULL, NULL, now); steps++; }
    CHECK(tg.fling_v == 0 && tg.off == 0, "the start of the list stops the fling (v %d off %d)", tg.fling_v, tg.off);

    /* look-ahead: a running fling asks earlier than a still view */
    g_more = true; tg_reset(&tg); now += 1000;
    /* top of 10 rows: far from the last two rows */
    CHECK(!tg_wants_more(&tg), "still view mid-list does not want more");
    tg.fling_v = 30000; tg.fling_last = now;
    CHECK(tg_wants_more(&tg), "a fling that would reach the last rows wants more");
    tg.fling_v = 4000;
    CHECK(!tg_wants_more(&tg), "a short fling does not");
    tg.fling_v = -30000;
    CHECK(!tg_wants_more(&tg), "an upward fling does not");
    tg.fling_v = 30000; g_more = false;
    CHECK(!tg_wants_more(&tg), "no has_more, no look-ahead");
    g_more = false; tg.fling_v = 0;

    g_more = false; tg_set_view(&tg, 32, 32);
    /* Count shrink clamps */
    g_count = 3; tg_sync(&tg);
    CHECK(tg.cursor == 2 && tg.off == 0, "shrink clamps (cur %d off %d)", tg.cursor, tg.off);
    g_count = 0; tg_sync(&tg);
    CHECK(tg.cursor == -1 && tg_hit(&tg, x0, 50) == -1, "empty");
    g_count = 40;

    /* Paged: horizontal swipe flips, vertical drag does not scroll, keys follow pages */
    mk(&tg, TG_PAGED);
    CHECK(tg_max_off(&tg) == 4 * 320, "paged max off %d", tg_max_off(&tg));
    now += 1000;
    t = T(400, 200, true, true, false); tg_input(&tg, &t, NULL, now);
    now += 16; t = T(300, 205, false, true, false); tg_input(&tg, &t, NULL, now);
    now += 16; t = T(300, 205, false, false, true); e = tg_input(&tg, &t, NULL, now);
    CHECK(e == TG_EV_CHANGED && tg.off == 320, "left swipe flips to next page (off %d)", tg.off);
    now += 1000;
    t = T(300, 200, true, true, false); tg_input(&tg, &t, NULL, now);
    now += 16; t = T(400, 200, false, true, false); tg_input(&tg, &t, NULL, now);
    now += 16; t = T(400, 200, false, false, true); tg_input(&tg, &t, NULL, now);
    CHECK(tg.off == 0, "right swipe flips back (off %d)", tg.off);
    now += 1000;
    t = T(300, 200, true, true, false); tg_input(&tg, &t, NULL, now);
    now += 16; t = T(400, 200, false, true, false); tg_input(&tg, &t, NULL, now);
    now += 16; t = T(400, 200, false, false, true); tg_input(&tg, &t, NULL, now);
    CHECK(tg.off == 0, "no flip before the first page");
    swipe(&tg, x0, 300, 100, 5, &now);
    CHECK(tg.off == 0 && tg.fling_v == 0, "vertical swipe in paged mode does not scroll (off %d)", tg.off);
    tg_move_to(&tg, 9);
    CHECK(tg.off == 320, "cursor on page 2 shows page 2 (off %d)", tg.off);

    printf("tile_grid_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
