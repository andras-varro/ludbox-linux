/* Host-side regression for the mouse pointer's pure model (pointer_model_*,
 * pointer_route_touch) — where the pointer is, whether it is shown, and what a
 * left click hands to the app's touch path.  Shared by app_launcher and the
 * Control Panel.
 *
 * Runs on the DEV MACHINE with native gcc.  Build and run:
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I common \
 *       -o build/pointer_test tests/pointer_test.c common/pointer.c \
 *       common/framebuffer.c common/fb_native.c common/board.c common/font.c \
 *       common/hardware.c common/config.c && ./build/pointer_test
 *
 * Group 1 is the start state, group 2 motion and the clamp to the bounds
 * (right/bottom exclusive), group 3 the show/hide rule, group 4 a bounds change
 * with no motion, group 5 the click edges, group 6 the routing into a
 * TouchState, group 7 pointer_drain() after a full-screen run, group 8 the right
 * stick, group 9 what pointer_paint() presents on an in-memory surface: the old
 * arrow erased after a partial present (pointer_repaint) and after a full one
 * (pointer_invalidate), a covered still arrow drawn again, the back buffer
 * never holding it; group 10 an absolute pointer: it lands on the reported
 * point whatever the delta, clamped, and relative motion goes on from there;
 * group 11 the shared position file: format, scaling to another surface, save/load, corrupt-file fallback.
 *
 * ⚠️ What it cannot see: whether each app calls pointer_repaint() after its own
 * partial presents, whether each app passes the REAL finger press and its
 * nav keys, and whether gamepad.c's mouse_dx/dy match the cursor it moves.
 */
#include "pointer.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

static int fails;

static PointerBounds safe_b(void) {
    PointerBounds b = { SCREEN_SAFE_LEFT, SCREEN_SAFE_TOP, SCREEN_SAFE_RIGHT, SCREEN_SAFE_BOTTOM };
    return b;
}

static void expect(const char *what, int got, int want) {
    if (got != want) {
        printf("  FAIL %-56s got %d want %d\n", what, got, want);
        fails++;
    }
}

enum { SW = 64, SH = 48 };
#define BG 0x00336699u
static uint32_t front[SW * SH], back[SW * SH];

/* Panel pixels that differ from the back buffer outside the arrow at (ax, ay). */
static int stray(int ax, int ay) {
    int n = 0;
    for (int y = 0; y < SH; y++) {
        for (int x = 0; x < SW; x++) {
            const bool in = x >= ax && x < ax + POINTER_SPRITE_W &&
                            y >= ay && y < ay + POINTER_SPRITE_H;
            if (!in && front[y * SW + x] != back[y * SW + x]) {
                n++;
            }
        }
    }
    return n;
}

static int dirty_back(void) {
    int n = 0;
    for (int i = 0; i < SW * SH; i++) {
        if (back[i] != BG) {
            n++;
        }
    }
    return n;
}

static PointerInput none(void) {
    PointerInput in = { 0 };
    return in;
}

static PointerInput move(int dx, int dy) {
    PointerInput in = { 0 };
    in.dx = dx; in.dy = dy;
    return in;
}

int main(void) {
    const PointerBounds b = { 10, 20, 790, 460 };   /* a swept panel's SAFE rect */
    PointerModel m;
    PointerInput in;
    PointerTouch t;

    printf("[1] start: hidden, at the centre of the bounds\n");
    pointer_model_init(&m, b);
    expect("x at centre", m.x, 400);
    expect("y at centre", m.y, 240);
    expect("hidden", m.shown, 0);
    in = none();
    t = pointer_model_step(&m, &in, b);
    expect("a quiet frame keeps it hidden", m.shown, 0);
    expect("a quiet frame emits no press", t.pressed, 0);

    printf("[2] motion moves and shows; the clamp holds all four edges\n");
    in = move(5, -3);
    pointer_model_step(&m, &in, b);
    expect("moved x", m.x, 405);
    expect("moved y", m.y, 237);
    expect("motion shows it", m.shown, 1);
    in = move(-5000, -5000);
    pointer_model_step(&m, &in, b);
    expect("clamped to left", m.x, 10);
    expect("clamped to top", m.y, 20);
    in = move(5000, 5000);
    pointer_model_step(&m, &in, b);
    expect("clamped to right - 1", m.x, 789);
    expect("clamped to bottom - 1", m.y, 459);
    in = none();
    pointer_model_step(&m, &in, b);
    expect("a quiet frame keeps it shown", m.shown, 1);

    printf("[3] a finger or a nav key hides it, keeping the position\n");
    in = none(); in.touch_press = true;
    pointer_model_step(&m, &in, b);
    expect("finger hides", m.shown, 0);
    expect("finger keeps x", m.x, 789);
    in = move(-1, 0);
    pointer_model_step(&m, &in, b);
    expect("motion shows it again", m.shown, 1);
    in = none(); in.nav_key = true;
    pointer_model_step(&m, &in, b);
    expect("nav key hides", m.shown, 0);
    in = move(1, 1); in.nav_key = true;
    pointer_model_step(&m, &in, b);
    expect("motion and a key in one frame: hidden", m.shown, 0);

    printf("[4] the bounds shrinking re-clamps with no motion\n");
    {
        const PointerBounds small = { 50, 60, 300, 200 };
        in = none();
        pointer_model_step(&m, &in, small);
        expect("re-clamped x", m.x, 299);
        expect("re-clamped y", m.y, 199);
        const PointerBounds empty = { 100, 100, 100, 100 };
        pointer_model_step(&m, &in, empty);
        expect("empty bounds pin x to left", m.x, 100);
        expect("empty bounds pin y to top", m.y, 100);
    }

    printf("[5] left click: press, hold, release; quick click; strays\n");
    pointer_model_init(&m, b);
    in = none(); in.left_pressed = true; in.left_held = true;
    t = pointer_model_step(&m, &in, b);
    expect("press emits pressed", t.pressed, 1);
    expect("press emits held", t.held, 1);
    expect("press emits no release", t.released, 0);
    expect("a click shows the pointer", m.shown, 1);
    in = move(3, 0); in.left_held = true;
    t = pointer_model_step(&m, &in, b);
    expect("drag: held", t.held, 1);
    expect("drag: no second press", t.pressed, 0);
    in = none(); in.left_released = true;
    t = pointer_model_step(&m, &in, b);
    expect("release emits released", t.released, 1);
    expect("release: not held", t.held, 0);
    in = none(); in.left_released = true;
    t = pointer_model_step(&m, &in, b);
    expect("a second release is a stray", t.released, 0);
    in = none(); in.left_pressed = true; in.left_released = true;
    t = pointer_model_step(&m, &in, b);
    expect("quick click: pressed", t.pressed, 1);
    expect("quick click: released", t.released, 1);
    expect("quick click: not held", t.held, 0);
    in = none(); in.left_pressed = true; in.left_held = true; in.touch_press = true;
    t = pointer_model_step(&m, &in, b);
    expect("finger and click together: the finger wins", t.pressed, 0);
    in = none(); in.left_released = true;
    t = pointer_model_step(&m, &in, b);
    expect("... and that click's release is a stray", t.released, 0);
    in = none(); in.left_pressed = true; in.left_held = true;
    pointer_model_step(&m, &in, b);
    in = none(); in.left_held = true; in.touch_press = true;
    t = pointer_model_step(&m, &in, b);
    expect("a finger mid-click cancels the hold", t.held, 0);
    in = none(); in.left_released = true;
    t = pointer_model_step(&m, &in, b);
    expect("... and the release after it", t.released, 0);

    printf("[6] routing into the app's TouchState\n");
    {
        pointer_model_init(&m, b);
        m.x = 123; m.y = 45;
        TouchState ts = { 7, 8, false, false, false };
        PointerTouch click = { true, false, true };
        expect("a click is routed", pointer_route_touch(&m, click, &ts), 1);
        expect("routed x", ts.x, 123);
        expect("routed y", ts.y, 45);
        expect("routed pressed", ts.pressed, 1);
        expect("routed held", ts.held, 1);
        expect("routed released", ts.released, 0);

        TouchState finger = { 7, 8, true, false, true };
        expect("a real finger is not overridden",
               pointer_route_touch(&m, click, &finger), 0);
        expect("finger x kept", finger.x, 7);

        TouchState lift = { 7, 8, false, true, false };
        expect("a finger's release is not overridden",
               pointer_route_touch(&m, click, &lift), 0);

        TouchState quiet = { 7, 8, false, false, false };
        PointerTouch nothing = { false, false, false };
        expect("no mouse edge: nothing routed",
               pointer_route_touch(&m, nothing, &quiet), 0);
        expect("quiet x kept", quiet.x, 7);
    }

    printf("[7] a full-screen run in between: the press is not replayed\n");
    {
        /* The press starts the run; its release goes to the caller's drain,
         * never to the model.  Back from the run, the button still reads
         * down (held, or its release lost) with no edge — that must not
         * become a held touch over the button that started the run. */
        Pointer p;
        memset(&p, 0, sizeof(p));
        pointer_model_init(&p.m, b);
        in = none();
        in.left_pressed = in.left_held = true;
        t = pointer_model_step(&p.m, &in, b);
        expect("the press that starts the run is routed", t.pressed, 1);
        const int px = p.m.x, py = p.m.y;

        pointer_drain(&p);
        expect("drain keeps x", p.m.x, px);
        expect("drain keeps y", p.m.y, py);

        in = none();
        in.left_held = true;
        t = pointer_model_step(&p.m, &in, b);
        expect("a level still down after the run is no held touch", t.held, 0);
        expect("... and no press", t.pressed, 0);
        TouchState ts = { 0, 0, false, false, false };
        expect("... so nothing is routed",
               pointer_route_touch(&p.m, t, &ts), 0);

        in = none();
        in.left_released = true;
        t = pointer_model_step(&p.m, &in, b);
        expect("its late release is no release", t.released, 0);

        in = none();
        in.left_pressed = in.left_released = true;   /* the next whole click */
        t = pointer_model_step(&p.m, &in, b);
        expect("the next click still presses", t.pressed, 1);
        expect("the next click still releases", t.released, 1);
    }

    printf("[8] right stick: dead zone, curve, speed, sub-pixel accumulation\n");
    {
        float vx = 9, vy = 9;
        pointer_stick_velocity(0, 0, &vx, &vy);
        expect("centre: vx 0", (int)vx, 0);
        pointer_stick_velocity(200, 0, &vx, &vy);
        expect("on the dead-zone edge: 0", (int)vx, 0);
        pointer_stick_velocity(140, 140, &vx, &vy);     /* magnitude ~198 */
        expect("radial: a diagonal inside the zone is 0", (int)(vx * 100), 0);
        pointer_stick_velocity(1000, 0, &vx, &vy);
        expect("full right: ~800 px/s", (int)(vx + 0.5f), POINTER_STICK_MAX_SPEED);
        expect("full right: vy 0", (int)vy, 0);
        pointer_stick_velocity(0, -1000, &vx, &vy);
        expect("full up: negative vy ~800", (int)(vy - 0.5f), -POINTER_STICK_MAX_SPEED);
        pointer_stick_velocity(600, 0, &vx, &vy);       /* t = 0.5 -> quadratic 0.25 */
        expect("half-way deflection is a quarter of max (curve)", (int)(vx + 0.5f),
               POINTER_STICK_MAX_SPEED / 4);

        pointer_model_init(&m, b);
        in = none(); in.sx = 150; in.sy = 0; in.dt_ms = 33;
        pointer_model_step(&m, &in, b);
        expect("inside the dead zone: no motion", m.x, 400);
        expect("inside the dead zone: stays hidden", m.shown, 0);

        pointer_model_init(&m, b);
        for (int i = 0; i < 30; i++) {                   /* 990 ms at ~30 fps */
            in = none(); in.sx = 1000; in.dt_ms = 33;
            pointer_model_step(&m, &in, b);
        }
        expect("full deflection ~1 s: >= 780 px of travel (clamped)", m.x, 789);
        expect("full deflection shows the pointer", m.shown, 1);

        pointer_model_init(&m, b);
        in = none(); in.sx = 1000; in.dt_ms = 100;
        pointer_model_step(&m, &in, b);
        expect("full deflection 100 ms: 79 or 80 px", m.x - 400 >= 79 && m.x - 400 <= 80, 1);

        /* ~12 px/s (t = 0.2 -> 0.04*800 = 32? use 260: t=.075, .0056*800=4.5 px/s):
         * one 33 ms step is 0.15 px, so only the accumulator reaches 1 px. */
        pointer_model_init(&m, b);
        int first = -1;
        for (int i = 0; i < 20; i++) {
            in = none(); in.sx = 260; in.dt_ms = 33;
            pointer_model_step(&m, &in, b);
            if (first < 0 && m.x != 400) first = i;
        }
        expect("slow stick: first whole pixel arrives (accumulator)", first >= 1 && first <= 8, 1);
        expect("slow stick: ~3 px in 20 steps", m.x - 400 >= 2 && m.x - 400 <= 4, 1);

        pointer_model_init(&m, b);
        in = none(); in.sx = -1000; in.dt_ms = 100;
        pointer_model_step(&m, &in, b);
        expect("negative motion", m.x < 400, 1);

        pointer_model_init(&m, b);
        in = none(); in.sx = 1000; in.dt_ms = 100; in.nav_key = true;
        pointer_model_step(&m, &in, b);
        expect("stick plus nav key: hidden", m.shown, 0);
    }

    /* 9. What reaches the panel, on an in-memory double-buffered surface: the
     * front must equal the back everywhere except under the arrow, and the
     * back must never hold it. */
    {
        Framebuffer fb;
        memset(&fb, 0, sizeof(fb));
        fb.width = SW;
        fb.height = SH;
        fb.bytes_per_pixel = 4;
        fb.line_length = SW * 4;
        fb.double_buffering = true;
        fb.buffer = front;
        fb.back_buffer = back;
        fb.screen_size = fb.back_buffer_size = sizeof(back);
        for (int i = 0; i < SW * SH; i++) {
            back[i] = front[i] = BG;
        }

        Pointer p;
        memset(&p, 0, sizeof(p));
        p.m.shown = true;
        p.m.x = 4;
        p.m.y = 4;
        expect("the first paint draws", pointer_paint(&p, &fb), 1);
        expect("the tip is on the panel", (int)front[4 * SW + 4], (int)COLOR_BLACK);
        expect("nothing else differs", stray(4, 4), 0);
        expect("the back buffer stays clean", dirty_back(), 0);

        /* A top-bar style patch away from the arrow, then a move. */
        fb_swap_rect(&fb, 40, 0, 20, 10);
        pointer_repaint(&p);
        p.m.x = 30;
        p.m.y = 20;
        expect("the move after a patch paints", pointer_paint(&p, &fb), 1);
        expect("... and erases the arrow it left", stray(30, 20), 0);
        expect("... the tip at the new spot", (int)front[20 * SW + 30], (int)COLOR_BLACK);

        /* A patch over the arrow with no move: drawn again. */
        fb_swap_rect(&fb, 0, 0, 40, 30);
        pointer_repaint(&p);
        expect("a covered still arrow paints", pointer_paint(&p, &fb), 1);
        expect("... the tip is back", (int)front[20 * SW + 30], (int)COLOR_BLACK);
        expect("... nothing else differs", stray(30, 20), 0);
        expect("one repaint is one paint", pointer_paint(&p, &fb), 0);

        /* A full frame, then a move: the old arrow is already gone. */
        fb_swap_rect(&fb, 0, 0, SW, SH);
        pointer_invalidate(&p);
        p.m.x = 10;
        p.m.y = 12;
        expect("the move after a full frame paints", pointer_paint(&p, &fb), 1);
        expect("... nothing else differs", stray(10, 12), 0);
        expect("the back buffer is still clean", dirty_back(), 0);
    }

    printf("[10] an absolute pointer puts it on the reported point\n");
    {
        PointerModel am;
        pointer_model_init(&am, b);
        in = move(-300, 100);       /* a delta from another base is not added */
        in.abs = true; in.ax = 30; in.ay = 400;
        pointer_model_step(&am, &in, b);
        expect("lands on x", am.x, 30);
        expect("lands on y", am.y, 400);
        expect("a point shows it", am.shown, 1);
        in = none(); in.abs = true; in.ax = 0; in.ay = 479;
        pointer_model_step(&am, &in, b);
        expect("clamped to left", am.x, 10);
        expect("clamped to bottom - 1", am.y, 459);
        in = move(5, -5);
        pointer_model_step(&am, &in, b);
        expect("a relative move goes on from there, x", am.x, 15);
        expect("... y", am.y, 454);
        in = none(); in.abs = true; in.ax = 200; in.ay = 100; in.touch_press = true;
        pointer_model_step(&am, &in, b);
        expect("a finger in the same frame hides it", am.shown, 0);
        expect("... on the point", am.x, 200);
    }


    printf("[11] the shared position: encode/decode, save/load, scale, corrupt file\n");
    {
        PointerBounds sb = { 0, 0, 800, 480 }, big = { 0, 0, 1920, 1080 };
        char buf[64];
        int x = -1, y = -1;
        expect("encode fits", pointer_pos_encode(400, 240, sb, buf, sizeof buf) > 0, 1);
        expect("encode too small buffer", pointer_pos_encode(400, 240, sb, buf, 8), 0);
        pointer_pos_encode(400, 240, sb, buf, sizeof buf);
        expect("decode back x", pointer_pos_decode(buf, sb, &x, &y) && x == 400, 1);
        expect("decode back y", y == 240, 1);
        expect("scaled to a 1920x1080 surface x", pointer_pos_decode(buf, big, &x, &y) && x >= 959 && x <= 961, 1);
        expect("... y", y >= 539 && y <= 541, 1);
        pointer_pos_encode(799, 479, sb, buf, sizeof buf);
        pointer_pos_decode(buf, big, &x, &y);
        expect("far corner stays the far corner x", x, 1919);
        expect("... y", y, 1079);
        x = y = 77;
        expect("garbage refused", pointer_pos_decode("hello", sb, &x, &y), 0);
        expect("wrong version refused", pointer_pos_decode("arca-pointer 2 1 1\n", sb, &x, &y), 0);
        expect("out of range refused", pointer_pos_decode("arca-pointer 1 70000 1\n", sb, &x, &y), 0);
        expect("negative refused", pointer_pos_decode("arca-pointer 1 -1 1\n", sb, &x, &y), 0);
        expect("trailing junk refused", pointer_pos_decode("arca-pointer 1 1 1 zz\n", sb, &x, &y), 0);
        expect("refusal leaves x", x, 77);

        const char *path = "pointer_test_pos.tmp";
        remove(path);
        setenv("ARCA_POINTER_FILE", path, 1);
        expect("no file: load false", pointer_pos_load(NULL, sb, &x, &y), 0);
        expect("save", pointer_pos_save(NULL, 123, 456 - 100, sb), 1);
        expect("load true", pointer_pos_load(NULL, sb, &x, &y), 1);
        expect("loaded x", x, 123);
        expect("loaded y", y, 356);

        /* pointer_init picks it up (default bounds are SCREEN_SAFE_*). */
        Pointer p;
        pointer_pos_save(NULL, 600, 300, safe_b());
        pointer_init(&p);
        expect("init starts at the shared x", p.m.x, 600);
        expect("init starts at the shared y", p.m.y, 300);
        expect("... still hidden", p.m.shown, 0);

        /* a settled move is written; a still pointer writes nothing. */
        remove(path);
        pointer_init(&p);
        expect("no file: centre", p.m.x, SCREEN_SAFE_LEFT + (SCREEN_SAFE_RIGHT - SCREEN_SAFE_LEFT) / 2);
        InputState is; memset(&is, 0, sizeof is);
        TouchState ts; memset(&ts, 0, sizeof ts);
        pointer_update(&p, &is, false, false, &ts);
        usleep(250000);
        pointer_update(&p, &is, false, false, &ts);
        expect("a never-moved pointer writes no file", pointer_pos_load(NULL, safe_b(), &x, &y), 0);
        is.mouse_dx = 40; is.mouse_dy = -30;
        pointer_update(&p, &is, false, false, &ts);
        is.mouse_dx = is.mouse_dy = 0;
        pointer_update(&p, &is, false, false, &ts);
        expect("moving: not yet written", pointer_pos_load(NULL, safe_b(), &x, &y), 0);
        usleep(250000);
        pointer_update(&p, &is, false, false, &ts);
        expect("settled: written", pointer_pos_load(NULL, safe_b(), &x, &y), 1);
        expect("written x", x, p.m.x);
        expect("written y", y, p.m.y);

        /* a corrupt file falls back to the centre. */
        FILE *f = fopen(path, "w"); fputs("\x01\xff garbage", f); fclose(f);
        pointer_init(&p);
        expect("corrupt file: centre x", p.m.x, SCREEN_SAFE_LEFT + (SCREEN_SAFE_RIGHT - SCREEN_SAFE_LEFT) / 2);
        f = fopen(path, "w"); fclose(f);
        pointer_init(&p);
        expect("empty file: centre y", p.m.y, SCREEN_SAFE_TOP + (SCREEN_SAFE_BOTTOM - SCREEN_SAFE_TOP) / 2);
        /* the launcher outlives its child: after a run it takes up the position the child left. */
        pointer_pos_save(NULL, 600, 300, safe_b());
        pointer_init(&p);
        pointer_pos_save(NULL, 200, 150, safe_b());
        expect("resync finds the file", pointer_resync(&p), 1);
        expect("resync x", p.m.x, 200);
        expect("resync y", p.m.y, 150);
        expect("resync: not re-saved", p.saved_x, 200);
        remove(path);
        expect("resync: no file keeps the position", pointer_resync(&p), 0);
        expect("resync kept x", p.m.x, 200);
        /* a position that has not settled is shared on flush (launch, exit). */
        p.m.x = 321; p.m.y = 123;
        pointer_flush(&p);
        {
            int fx = 0, fy = 0;
            expect("flush wrote the file", pointer_pos_load(NULL, safe_b(), &fx, &fy), 1);
            expect("flush x", fx, 321);
            expect("flush y", fy, 123);
            expect("flush: saved_x tracks", p.saved_x, 321);
        }
        remove(path);
    }

    printf("\n%s (%d failure%s)\n", fails ? "REGRESSION" : "ALL PASS",
           fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
