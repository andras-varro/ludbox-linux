/* Host-side regression for gamepad.c's held-state model: an event-driven source
 * (pad button, D-pad hat, keyboard) keeps its level in GamepadManager.held_latched[]
 * because a key-up may be many frames away, while an absolute-position source
 * (touch region, analog stick) is rebuilt every poll so it cannot latch.  Both
 * used to write the caller's InputState and only the first kind was ever cleared,
 * which left a virtual D-pad asserted for the life of the process.
 *
 * Runs on the DEV MACHINE with native gcc, not on the device:
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I common \
 *       -o build/gamepad_latch_test tests/gamepad_latch_test.c \
 *       common/gamepad.c common/input_slots.c common/input_scan.c common/framebuffer.c common/fb_native.c \
 *       common/board.c common/font.c common/hardware.c \
 *       common/config.c common/touch_input.c -lm && ./build/gamepad_latch_test
 *
 * The bug: `.held` used to be *stored* in the caller's InputState, written
 * directly by every source and cleared by none.  For the event-driven sources
 * (keys, D-pad hat) that was correct — a key-up event clears it.  For the two
 * sources that report an absolute position it was not: a touch region and the
 * analog-stick→D-pad merge both set `.held = true` and nothing ever set it
 * false, so one tap on a virtual pad ran the player left forever, and a `.pressed`
 * reader saw its first tap and then nothing (confirmed on RW09 2026-08-02 in
 * frogger: the zones stayed highlighted and the frog jumped on its own).
 *
 * The fix splits the two kinds of source: event-driven level state lives in
 * GamepadManager.held_latched[], position-reporting sources go into a per-frame
 * array, and `state->buttons[i].held` becomes a pure output = latched||derived.
 *
 * WHY THIS IS TESTABLE ON THE HOST AT ALL, given there is no /dev/uinput on the
 * device and touch cannot be synthesised there (see CLAUDE.md): gamepad_poll()
 * takes the touch coordinate as a plain argument, and the evdev sources are just
 * read(2) on an fd.  So a temp file full of struct input_event, assigned to
 * gm.gamepad_fd, drives the real poll_gamepad() — read() returns each event and
 * then 0 at EOF, exactly like a non-blocking evdev fd going quiet.  No device,
 * no kernel support, no human at the panel.  What still needs the panel is only
 * whether a *game* feels right; the state machine is covered here.
 *
 * NOT run by build-and-deploy.sh — that cross-compiles for ARM, this is host gcc.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <linux/input.h>
#include "gamepad.h"
#include "framebuffer.h"
#include "input_scan.h"

static int fails = 0;

static void expect_bool(const char *what, bool got, bool want) {
    if (got != want) {
        printf("  FAIL %-52s got %s want %s\n", what,
               got ? "true" : "false", want ? "true" : "false");
        fails++;
    } else {
        printf("  ok   %-52s %s\n", what, got ? "true" : "false");
    }
}

static void expect_int(const char *what, int got, int want) {
    if (got != want) { printf("  FAIL %-52s got %d want %d\n", what, got, want); fails++; }
    else             { printf("  ok   %-52s %d\n", what, got); }
}

/* ── A fake evdev fd: a temp file holding a sequence of input_events ─────────
 *
 * poll_gamepad()/poll_keyboard() loop until read() returns something other than
 * sizeof(struct input_event); at EOF a regular file returns 0, which ends the
 * loop the same way EAGAIN does on a real non-blocking evdev fd. */
static int fake_fd(void) {
    char path[] = "/tmp/arca_gamepad_test_XXXXXX";
    int fd = mkstemp(path);
    if (fd < 0) { perror("mkstemp"); exit(2); }
    unlink(path);           /* keep it only as long as the fd lives */
    return fd;
}

static void feed(int fd, uint16_t type, uint16_t code, int32_t value) {
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.code = code;
    ev.value = value;
    if (write(fd, &ev, sizeof(ev)) != (ssize_t)sizeof(ev)) { perror("write"); exit(2); }
}

/* Make everything written so far readable by the next poll. */
static void rewind_fd(int fd) {
    if (lseek(fd, 0, SEEK_SET) < 0) { perror("lseek"); exit(2); }
}

/* Manager with no real devices: gamepad_init() scans /dev/input and finds
 * nothing on the host (or finds the dev box's own keyboard, which we then
 * discard), so force every fd closed and start from a known state. */
static void manager_init(GamepadManager *gm) {
    gamepad_init(gm);
    gamepad_close(gm);              /* drop whatever the host happened to have */
    memset(gm->held_latched, 0, sizeof(gm->held_latched));
    memset(gm->prev_held, 0, sizeof(gm->prev_held));
}

/* A real pad reports its axis range via EVIOCGABS, which only happens in
 * scan_devices().  A fake fd has no ioctls, so plant the range by hand —
 * without it normalize_axis_calibrated() sees min == max and returns 0. */
static void fake_stick_calibration(GamepadManager *gm) {
    for (int i = 0; i < GAMEPAD_MAX_AXES; i++) {
        gm->axis_min[0][i] = -32768;
        gm->axis_max[0][i] =  32767;
        gm->axis_calib[0][i].center = 0;
    }
}

/* ═══ 1. Touch regions must not latch ═══════════════════════════════════════ */
static void test_touch_region_releases(void) {
    printf("\nTouch region: asserted while inside, cleared on lift\n");

    GamepadManager gm;
    InputState st;
    manager_init(&gm);
    memset(&st, 0, sizeof(st));

    TouchRegion r = { 100, 100, 80, 60, BTN_ID_LEFT };
    gamepad_set_touch_regions(&gm, &r, 1);

    /* Finger down inside the region. */
    gamepad_poll(&gm, &st, 120, 120, true);
    expect_bool("in-region: LEFT held", st.buttons[BTN_ID_LEFT].held, true);
    expect_bool("in-region: LEFT pressed edge", st.buttons[BTN_ID_LEFT].pressed, true);

    /* Still down, same place — level stays, edge does not repeat. */
    gamepad_poll(&gm, &st, 120, 120, true);
    expect_bool("still down: LEFT held", st.buttons[BTN_ID_LEFT].held, true);
    expect_bool("still down: no repeated press edge", st.buttons[BTN_ID_LEFT].pressed, false);

    /* THIS is the latch the suite exists for: held used to stay true forever here. */
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("lifted: LEFT no longer held", st.buttons[BTN_ID_LEFT].held, false);
    expect_bool("lifted: LEFT released edge", st.buttons[BTN_ID_LEFT].released, true);

    /* And a second tap must produce a second press edge — the frogger/snake
     * symptom was "first tap works, every later tap is dead". */
    gamepad_poll(&gm, &st, 120, 120, true);
    expect_bool("second tap: LEFT pressed edge again", st.buttons[BTN_ID_LEFT].pressed, true);

    /* Dragging out of the region without lifting also clears it. */
    gamepad_poll(&gm, &st, 400, 400, true);
    expect_bool("dragged out: LEFT no longer held", st.buttons[BTN_ID_LEFT].held, false);

    gamepad_close(&gm);
}

/* ═══ 2. Keys and the hat must still latch across quiet frames ══════════════
 * The other half of the bug: the naive fix is to clear held at the top of every
 * poll, which breaks these — a key-down event arrives once and the key-up may be
 * hundreds of frames later. */
static void test_key_and_hat_latch(void) {
    printf("\nKeys and D-pad hat: level persists between events\n");

    GamepadManager gm;
    InputState st;
    manager_init(&gm);
    memset(&st, 0, sizeof(st));

    int fd = fake_fd();
    gm.gamepad_fd = fd;

    /* A press, then two polls with no events at all. */
    feed(fd, EV_KEY, BTN_SOUTH, 1);
    rewind_fd(fd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("key down: JUMP held", st.buttons[BTN_ID_JUMP].held, true);

    gamepad_poll(&gm, &st, 0, 0, false);   /* nothing to read */
    expect_bool("no events: JUMP still held", st.buttons[BTN_ID_JUMP].held, true);

    /* A caller that zeroes its InputState between polls must not lose it —
     * this is what lets app_launcher's drain loop use a throwaway state. */
    memset(&st, 0, sizeof(st));
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("zeroed InputState: JUMP still held", st.buttons[BTN_ID_JUMP].held, true);

    /* Release. */
    if (ftruncate(fd, 0) < 0) { perror("ftruncate"); exit(2); }
    rewind_fd(fd);
    feed(fd, EV_KEY, BTN_SOUTH, 0);
    rewind_fd(fd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("key up: JUMP released", st.buttons[BTN_ID_JUMP].held, false);

    /* Same for the hat, which reports a direction as an EV_ABS value. */
    if (ftruncate(fd, 0) < 0) { perror("ftruncate"); exit(2); }
    rewind_fd(fd);
    feed(fd, EV_ABS, ABS_HAT0X, -1);
    rewind_fd(fd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("hat left: LEFT held", st.buttons[BTN_ID_LEFT].held, true);

    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("hat left, no events: LEFT still held", st.buttons[BTN_ID_LEFT].held, true);

    if (ftruncate(fd, 0) < 0) { perror("ftruncate"); exit(2); }
    rewind_fd(fd);
    feed(fd, EV_ABS, ABS_HAT0X, 0);
    rewind_fd(fd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("hat centred: LEFT cleared", st.buttons[BTN_ID_LEFT].held, false);

    gamepad_close(&gm);
}

/* ═══ 3. The analog stick must not latch either ═════════════════════════════ */
static void test_stick_releases(void) {
    printf("\nAnalog stick: direction follows the stick back to centre\n");

    GamepadManager gm;
    InputState st;
    manager_init(&gm);
    memset(&st, 0, sizeof(st));

    int fd = fake_fd();
    gm.gamepad_fd = fd;
    fake_stick_calibration(&gm);

    /* Full left deflection. */
    feed(fd, EV_ABS, ABS_X, -32768);
    rewind_fd(fd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_int ("stick left: axis_lx normalized", st.axis_lx, -1000);
    expect_bool("stick left: LEFT held", st.buttons[BTN_ID_LEFT].held, true);

    /* Back to centre.  Pre-fix, LEFT stayed held for the life of the process. */
    if (ftruncate(fd, 0) < 0) { perror("ftruncate"); exit(2); }
    rewind_fd(fd);
    feed(fd, EV_ABS, ABS_X, 0);
    rewind_fd(fd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_int ("stick centred: axis_lx", st.axis_lx, 0);
    expect_bool("stick centred: LEFT cleared", st.buttons[BTN_ID_LEFT].held, false);
    expect_bool("stick centred: LEFT released edge", st.buttons[BTN_ID_LEFT].released, true);

    gamepad_close(&gm);
}

/* ═══ 3b. Triggers on ABS_Z / ABS_RZ are not the right stick ════════════════
 * An xpad-style pad (Xbox, 8BitDo in X-input mode) has a right stick on
 * ABS_RX/RY and its triggers on ABS_Z/ABS_RZ, resting at their MINIMUM.  The
 * stick read accepted ABS_Z/ABS_RZ as an alias, so a released trigger read as
 * the right stick pushed fully up-left and the pointer ran to the corner.  The
 * alias is only for a pad with no ABS_RX/ABS_RY of its own (D-input pads). */
static void test_trigger_is_not_right_stick(void) {
    printf("\nTriggers on ABS_Z/ABS_RZ: not the right stick when ABS_RX/RY exist\n");

    GamepadManager gm;
    InputState st;
    manager_init(&gm);
    memset(&st, 0, sizeof(st));
    int fd = fake_fd();
    gm.gamepad_fd = fd;
    fake_stick_calibration(&gm);
    int trig[2] = { 2 /* ABS_Z */, 5 /* ABS_RZ */ };
    for (int i = 0; i < 2; i++) {
        gm.axis_min[0][trig[i]] = 0;
        gm.axis_max[0][trig[i]] = 255;
        gm.axis_calib[0][trig[i]].center = 127;
    }

    /* Triggers released (at their minimum): no stick motion. */
    feed(fd, EV_ABS, ABS_Z, 0);
    feed(fd, EV_ABS, ABS_RZ, 0);
    rewind_fd(fd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_int("X-input pad, triggers at 0: axis_rx", st.axis_rx, 0);
    expect_int("X-input pad, triggers at 0: axis_ry", st.axis_ry, 0);

    /* The real right stick still works. */
    if (ftruncate(fd, 0) < 0) { perror("ftruncate"); exit(2); }
    rewind_fd(fd);
    feed(fd, EV_ABS, ABS_RX, 32767);
    feed(fd, EV_ABS, ABS_RY, -32768);
    rewind_fd(fd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_int("X-input pad, right stick right: axis_rx", st.axis_rx, 1000);
    expect_int("X-input pad, right stick up: axis_ry", st.axis_ry, -1000);

    /* A D-input pad has no ABS_RX/RY: its right stick is ABS_Z / ABS_RZ. */
    if (ftruncate(fd, 0) < 0) { perror("ftruncate"); exit(2); }
    rewind_fd(fd);
    gm.axis_min[0][3] = gm.axis_max[0][3] = 0;
    gm.axis_min[0][4] = gm.axis_max[0][4] = 0;
    feed(fd, EV_ABS, ABS_Z, 255);
    feed(fd, EV_ABS, ABS_RZ, 0);
    rewind_fd(fd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_int("D-input pad, Z at max: axis_rx", st.axis_rx, 1000);
    expect_int("D-input pad, RZ at min: axis_ry", st.axis_ry, -1000);

    gamepad_close(&gm);
}

/* ═══ 4. Unplugged while deflected / while a key is down ════════════════════ */
static void test_unplug_clears(void) {
    printf("\nUnplug: no source left to report a release\n");

    GamepadManager gm;
    InputState st;
    manager_init(&gm);
    memset(&st, 0, sizeof(st));
    fake_stick_calibration(&gm);

    /* A stick deflected at the moment the pad vanishes: the axes are stale in
     * the InputState and no further EV_ABS will ever arrive, so poll_gamepad's
     * fd < 0 branch has to zero them or the merge asserts LEFT forever. */
    st.axis_lx = -1000;
    gamepad_poll(&gm, &st, 0, 0, false);       /* gamepad_fd is -1 */
    expect_int ("no pad: axis_lx zeroed", st.axis_lx, 0);
    expect_bool("no pad: LEFT not asserted", st.buttons[BTN_ID_LEFT].held, false);

    /* A key held at unplug time: its key-up will never arrive, so a rescan has
     * to drop the latched level. */
    int fd = fake_fd();
    gm.gamepad_fd = fd;
    feed(fd, EV_KEY, BTN_SOUTH, 1);
    rewind_fd(fd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("before rescan: JUMP held", st.buttons[BTN_ID_JUMP].held, true);

    gamepad_rescan(&gm);                        /* closes fds, rescans host */
    gamepad_close(&gm);                         /* discard anything it found */
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("after rescan: JUMP cleared", st.buttons[BTN_ID_JUMP].held, false);

    gamepad_close(&gm);
}

/* ═══ 5. Sources combine rather than overwrite ══════════════════════════════ */
static void test_sources_or_together(void) {
    printf("\nCombination: a latched key and a touch region both count\n");

    GamepadManager gm;
    InputState st;
    manager_init(&gm);
    memset(&st, 0, sizeof(st));

    int fd = fake_fd();
    gm.gamepad_fd = fd;

    TouchRegion r = { 0, 0, 50, 50, BTN_ID_JUMP };
    gamepad_set_touch_regions(&gm, &r, 1);

    feed(fd, EV_KEY, BTN_SOUTH, 1);            /* JUMP down on the pad */
    rewind_fd(fd);
    gamepad_poll(&gm, &st, 10, 10, true);      /* and a finger in the JUMP region */
    expect_bool("both sources: JUMP held", st.buttons[BTN_ID_JUMP].held, true);

    /* Lift the finger — the physically held key must keep it asserted. */
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("finger lifted, key down: JUMP still held", st.buttons[BTN_ID_JUMP].held, true);

    /* Release the key while the finger is back down — the region keeps it. */
    if (ftruncate(fd, 0) < 0) { perror("ftruncate"); exit(2); }
    rewind_fd(fd);
    feed(fd, EV_KEY, BTN_SOUTH, 0);
    rewind_fd(fd);
    gamepad_poll(&gm, &st, 10, 10, true);
    expect_bool("key up, finger down: JUMP still held", st.buttons[BTN_ID_JUMP].held, true);

    /* Both gone. */
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("both gone: JUMP cleared", st.buttons[BTN_ID_JUMP].held, false);

    gamepad_close(&gm);
}

/* ═══ 6. Mouse bounds follow the logical surface ════════════════════════════ */
/* gamepad_init() used to plant a compile-time 800x480 in mouse_screen_w/h, so a
 * component running a smaller surface — a game on a 400x240 fb1 that a scaling
 * DSS overlay upscales to fill the panel — let a USB mouse range over twice the
 * surface and clamped it at coordinates no pixel occupies. Six of the nine call
 * sites never called gamepad_set_mouse_bounds() to correct it, and the one that
 * actually feeds mouse_x/y into hit-testing (app_launcher), re-inits
 * the manager after every child exits, which re-runs apply_defaults() and would
 * discard a startup-only call. So the bounds are taken from the framebuffer's
 * own logical size instead, which no call site can forget.
 *
 * ⚠️ The 800x480 case is the NEGATIVE CONTROL and it cannot fail on this defect:
 * screen_base_width/height default to exactly the constants that were there
 * before, so at full size the change is byte-identical and every ratio is the
 * identity. The 400x227 cases carry the whole assertion. Measured against the
 * pre-fix source: 8 failures, every one of them on the small surface, and the
 * clearest of them is the symptom itself — a warp to 799,479 landed there
 * instead of on the surface's last pixel at 399,226. */
static void test_mouse_bounds_follow_surface(void) {
    printf("\n6. mouse bounds come from the framebuffer, not a constant\n");

    int save_w = screen_base_width, save_h = screen_base_height;
    GamepadManager gm;

    /* The control: a full-size surface must behave exactly as before. */
    screen_base_width = 800; screen_base_height = 480;
    gamepad_init(&gm); gamepad_close(&gm);
    expect_int("800x480: bounds width",   gm.mouse_screen_w, 800);
    expect_int("800x480: bounds height",  gm.mouse_screen_h, 480);
    expect_int("800x480: cursor centred", gm.mouse_x, 400);

    /* The defect: .188's measured 400x240 fb1 less its scaled bezel. */
    screen_base_width = 400; screen_base_height = 227;
    gamepad_init(&gm); gamepad_close(&gm);
    expect_int("400x227: bounds width",   gm.mouse_screen_w, 400);
    expect_int("400x227: bounds height",  gm.mouse_screen_h, 227);
    expect_int("400x227: cursor centred", gm.mouse_x, 200);
    expect_int("400x227: cursor centred y", gm.mouse_y, 113);

    /* The symptom itself: a warp past the surface must land on its last pixel,
     * not on a coordinate the smaller surface has no room for. */
    gamepad_set_mouse_position(&gm, 799, 479);
    expect_int("400x227: warp clamps x", gm.mouse_x, 399);
    expect_int("400x227: warp clamps y", gm.mouse_y, 226);

    /* Survives the re-init that the launcher apps perform on every child exit. */
    gamepad_init(&gm); gamepad_close(&gm);
    expect_int("re-init keeps the surface width",  gm.mouse_screen_w, 400);
    expect_int("re-init keeps the surface height", gm.mouse_screen_h, 227);

    /* The fallback: globals that were never published leave the constants. */
    screen_base_width = 0; screen_base_height = 0;
    gamepad_init(&gm); gamepad_close(&gm);
    expect_int("unset globals fall back to 800", gm.mouse_screen_w,
               GAMEPAD_DEFAULT_SCREEN_W);
    expect_int("unset globals fall back to 480", gm.mouse_screen_h,
               GAMEPAD_DEFAULT_SCREEN_H);

    screen_base_width = save_w; screen_base_height = save_h;
}

/* ═══ 7. Every mouse and every keyboard node is bound ═══════════════════════
 * Reported on .188: a touchpad keyboard (its mouse node event3) and a 2.4 GHz
 * mouse receiver (event6) attached together, and only one of them moved the
 * cursor in games — the scan bound the FIRST node of each kind and closed the
 * rest.  This walks that attach order through input_select() with gamepad's
 * own caps and running counts, exactly as input_scan() does for scan_devices().
 * The touchscreen's exclusion is input_classify()'s, covered in
 * tests/input_scan_test.c. */
static void test_bind_every_mouse_and_keyboard(void) {
    printf("\n7. scan binds every mouse and keyboard, one pad\n");

    const int *cap = gamepad_scan_caps();
    struct { InputKind kind; const char *name; InputKind want; } nodes[] = {
        { INPUT_KIND_NONE,     "twl4030_pwrbutton",          INPUT_KIND_NONE     },
        { INPUT_KIND_KEYBOARD, "touchpad keyboard",          INPUT_KIND_KEYBOARD },
        { INPUT_KIND_MOUSE,    "touchpad keyboard Mouse",    INPUT_KIND_MOUSE    },
        { INPUT_KIND_PAD,      "Microsoft X-Box 360 pad",    INPUT_KIND_PAD      },
        { INPUT_KIND_KEYBOARD, "Compx 2.4G Receiver",        INPUT_KIND_KEYBOARD },
        { INPUT_KIND_MOUSE,    "Compx 2.4G Receiver Mouse",  INPUT_KIND_MOUSE    },
        { INPUT_KIND_PAD,      "second pad",                 INPUT_KIND_PAD      },
    };
    int held[INPUT_KIND_COUNT] = {0};
    for (size_t i = 0; i < sizeof(nodes) / sizeof(nodes[0]); i++) {
        InputKind got = input_select(nodes[i].kind, held, cap);
        char what[80];
        snprintf(what, sizeof(what), "node %zu '%s'", i, nodes[i].name);
        expect_int(what, (int)got, (int)nodes[i].want);
        if (got != INPUT_KIND_NONE) held[got]++;
    }
    expect_int("mice bound", held[INPUT_KIND_MOUSE], 2);
    expect_int("keyboards bound", held[INPUT_KIND_KEYBOARD], 2);
    expect_int("pads bound", held[INPUT_KIND_PAD], 2);

    /* The cap refuses rather than overruns the fd arrays. */
    int full[INPUT_KIND_COUNT] = {0};
    full[INPUT_KIND_MOUSE] = full[INPUT_KIND_KEYBOARD] = GAMEPAD_MAX_PER_KIND;
    expect_int("mouse past the cap refused",
               (int)input_select(INPUT_KIND_MOUSE, full, cap), (int)INPUT_KIND_NONE);
    expect_int("keyboard past the cap refused",
               (int)input_select(INPUT_KIND_KEYBOARD, full, cap), (int)INPUT_KIND_NONE);
    /* ...and exactly at it: the cap is GAMEPAD_MAX_PER_KIND, not one less. */
    full[INPUT_KIND_MOUSE] = full[INPUT_KIND_KEYBOARD] = GAMEPAD_MAX_PER_KIND - 1;
    expect_int("last mouse under the cap kept",
               (int)input_select(INPUT_KIND_MOUSE, full, cap), (int)INPUT_KIND_MOUSE);
    expect_int("last keyboard under the cap kept",
               (int)input_select(INPUT_KIND_KEYBOARD, full, cap), (int)INPUT_KIND_KEYBOARD);
}

/* ═══ 8. Two mice drive one cursor; two keyboards latch the same buttons ════
 * The poll half of the same defect: binding a second node is useless if the
 * poll reads only the first. */
static void test_two_mice_two_keyboards(void) {
    printf("\n8. two mice move one cursor, buttons OR, both keyboards latch\n");

    GamepadManager gm;
    InputState st;
    manager_init(&gm);
    memset(&st, 0, sizeof(st));
    gm.mouse_accel.low_threshold = 1000;     /* 1:1, so deltas add exactly */
    gamepad_set_mouse_position(&gm, 100, 100);

    int m0 = fake_fd(), m1 = fake_fd(), k0 = fake_fd(), k1 = fake_fd();
    gm.mouse_fds[0] = m0; gm.mouse_fds[1] = m1; gm.mouse_count = 2;
    gm.keyboard_fds[0] = k0; gm.keyboard_fds[1] = k1; gm.keyboard_count = 2;

    feed(m0, EV_REL, REL_X, 5);  feed(m0, EV_SYN, SYN_REPORT, 0);
    feed(m1, EV_REL, REL_X, 7);  feed(m1, EV_REL, REL_Y, 3);
    feed(m1, EV_KEY, BTN_LEFT, 1); feed(m1, EV_SYN, SYN_REPORT, 0);
    feed(k1, EV_KEY, KEY_SPACE, 1);
    rewind_fd(m0); rewind_fd(m1); rewind_fd(k1);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_int("cursor x moved by both mice", st.mouse_x, 112);
    expect_int("cursor y moved by the second mouse", st.mouse_y, 103);
    expect_bool("second mouse's left button held", st.mouse_left_held != 0, true);
    expect_bool("second mouse's left button press edge", st.mouse_left_pressed != 0, true);
    expect_bool("second keyboard's SPACE latches JUMP", st.buttons[BTN_ID_JUMP].held, true);

    /* Left pressed on the first mouse too, then released on the second: still
     * held, because the first is holding it. */
    int m0b = fake_fd(), m1b = fake_fd();
    close(m0); close(m1);
    gm.mouse_fds[0] = m0b; gm.mouse_fds[1] = m1b;
    feed(m0b, EV_KEY, BTN_LEFT, 1);
    feed(m1b, EV_KEY, BTN_LEFT, 0);
    rewind_fd(m0b); rewind_fd(m1b);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("released on one mouse, held on the other: held",
                st.mouse_left_held != 0, true);

    gamepad_close(&gm);
    expect_int("close drops every mouse", gm.mouse_count, 0);
    expect_int("close drops every keyboard", gm.keyboard_count, 0);
    expect_int("close resets the fd slots", gm.mouse_fds[1], -1);
    /* gamepad_close() closed k0/k1/m0b/m1b; a second close must fail EBADF. */
    expect_bool("close actually closed the fds", close(m1b) < 0 && close(k0) < 0, true);
}

/* ═══ 9. A tap shorter than the poll interval is still one press and release ═══
 * A key or pad button that goes down and up between two gamepad_poll() calls
 * leaves no level to see; the press and the release must both come out, once,
 * on that poll, and not again on the next. */
static void tap_check(const InputState *st, const char *who) {
    char what[96];
    snprintf(what, sizeof(what), "%s tap: JUMP not held after the poll", who);
    expect_bool(what, st->buttons[BTN_ID_JUMP].held, false);
    snprintf(what, sizeof(what), "%s tap: JUMP pressed on that poll", who);
    expect_bool(what, st->buttons[BTN_ID_JUMP].pressed, true);
    snprintf(what, sizeof(what), "%s tap: JUMP released on that poll", who);
    expect_bool(what, st->buttons[BTN_ID_JUMP].released, true);
}

static void test_quick_tap_in_one_poll(void) {
    printf("\nA tap between two polls: pressed and released once, on that poll\n");

    GamepadManager gm;
    InputState st;
    manager_init(&gm);
    memset(&st, 0, sizeof(st));

    /* (a) a pad button: down and up both read in one poll */
    int pfd = fake_fd();
    gm.gamepad_fd = pfd;
    feed(pfd, EV_KEY, BTN_SOUTH, 1);
    feed(pfd, EV_KEY, BTN_SOUTH, 0);
    rewind_fd(pfd);
    gamepad_poll(&gm, &st, 0, 0, false);
    tap_check(&st, "pad");

    gamepad_poll(&gm, &st, 0, 0, false);   /* nothing to read */
    expect_bool("pad tap: no second press on the next poll", st.buttons[BTN_ID_JUMP].pressed, false);
    expect_bool("pad tap: no second release on the next poll", st.buttons[BTN_ID_JUMP].released, false);

    /* (b) a keyboard key, same shape */
    int kfd = fake_fd();
    gm.keyboard_fds[0] = kfd;
    gm.keyboard_count = 1;
    feed(kfd, EV_KEY, KEY_SPACE, 1);
    feed(kfd, EV_KEY, KEY_SPACE, 0);
    rewind_fd(kfd);
    gamepad_poll(&gm, &st, 0, 0, false);
    tap_check(&st, "keyboard");

    gamepad_poll(&gm, &st, 0, 0, false);   /* nothing to read */
    expect_bool("keyboard tap: no second press on the next poll", st.buttons[BTN_ID_JUMP].pressed, false);
    expect_bool("keyboard tap: no second release on the next poll", st.buttons[BTN_ID_JUMP].released, false);

    /* (c) negative control: a press that is still held at the poll is a
     * press with no release, and it stays held */
    feed(kfd, EV_KEY, KEY_SPACE, 1);
    rewind_fd(kfd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("held key: JUMP held", st.buttons[BTN_ID_JUMP].held, true);
    expect_bool("held key: JUMP pressed once", st.buttons[BTN_ID_JUMP].pressed, true);
    expect_bool("held key: JUMP not released", st.buttons[BTN_ID_JUMP].released, false);

    gamepad_close(&gm);
}

static void test_tab_and_shift_tab(void) {
    printf("\nTab = next pane, Shift+Tab = previous pane (PREV, not NEXT with RUN)\n");

    GamepadManager gm;
    InputState st;
    manager_init(&gm);
    memset(&st, 0, sizeof(st));
    int kfd = fake_fd();
    gm.keyboard_fds[0] = kfd;
    gm.keyboard_count = 1;

    feed(kfd, EV_KEY, KEY_TAB, 1);
    rewind_fd(kfd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("Tab: NEXT pressed", st.buttons[BTN_ID_NEXT].pressed, true);
    expect_bool("Tab: PREV not pressed", st.buttons[BTN_ID_PREV].pressed, false);

    if (ftruncate(kfd, 0) < 0) { perror("ftruncate"); exit(2); }
    rewind_fd(kfd);
    feed(kfd, EV_KEY, KEY_TAB, 0);
    rewind_fd(kfd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("Tab up: NEXT released", st.buttons[BTN_ID_NEXT].held, false);

    if (ftruncate(kfd, 0) < 0) { perror("ftruncate"); exit(2); }
    rewind_fd(kfd);
    feed(kfd, EV_KEY, KEY_LEFTSHIFT, 1);
    feed(kfd, EV_KEY, KEY_TAB, 1);
    rewind_fd(kfd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("Shift+Tab: PREV pressed", st.buttons[BTN_ID_PREV].pressed, true);
    expect_bool("Shift+Tab: NEXT not pressed", st.buttons[BTN_ID_NEXT].pressed, false);

    if (ftruncate(kfd, 0) < 0) { perror("ftruncate"); exit(2); }
    rewind_fd(kfd);
    feed(kfd, EV_KEY, KEY_LEFTSHIFT, 0);
    feed(kfd, EV_KEY, KEY_TAB, 0);
    rewind_fd(kfd);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("Shift+Tab up: PREV released", st.buttons[BTN_ID_PREV].held, false);
    expect_bool("Shift+Tab up: NEXT not held", st.buttons[BTN_ID_NEXT].held, false);

    gamepad_close(&gm);
}

/* ═══ 9. The mouse follows a surface that changes size at runtime ══════════
 * fb_set_size() re-publishes screen_base_width/height on an initialised fb,
 * with no gamepad_init() after it. The cursor's bounds were copied once at
 * init, so after a switch to 1920x1200 a USB mouse stayed clamped to 800x480.
 * The position is carried across the switch in proportion (400,240 on 800x480
 * is 960,600 on 1920x1200), then the relative motion applies at the new size.
 * Measured against the pre-fix source: the two cursor expectations and the
 * bounds expectations fail (see the report), the 800x480 control passes. */
static void test_mouse_follows_runtime_resize(void) {
    printf("\n9. mouse follows a runtime framebuffer resize\n");

    int save_w = screen_base_width, save_h = screen_base_height;
    GamepadManager gm;
    InputState st;

    screen_base_width = 800; screen_base_height = 480;
    manager_init(&gm);
    memset(&st, 0, sizeof(st));
    gm.mouse_accel.low_threshold  = 100000;   /* 1:1, so deltas add exactly */
    gm.mouse_accel.high_threshold = 100000;
    gamepad_set_mouse_position(&gm, 400, 240);
    expect_int("800x480: bounds width before switch", gm.mouse_screen_w, 800);

    /* The runtime switch: the globals change, nothing re-inits. */
    screen_base_width = 1920; screen_base_height = 1200;
    int m0 = fake_fd();
    gm.mouse_fds[0] = m0; gm.mouse_count = 1;
    feed(m0, EV_REL, REL_X, 100); feed(m0, EV_REL, REL_Y, 50);
    feed(m0, EV_SYN, SYN_REPORT, 0);
    rewind_fd(m0);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_int("1920x1200: bounds width follow", gm.mouse_screen_w, 1920);
    expect_int("1920x1200: bounds height follow", gm.mouse_screen_h, 1200);
    expect_int("1920x1200: cursor x past the old 800 edge", st.mouse_x, 1060);
    expect_int("1920x1200: cursor y past the old 480 edge", st.mouse_y, 650);

    /* A warp far past the corner lands on the new last pixel. */
    gamepad_set_mouse_position(&gm, 5000, 5000);
    expect_int("1920x1200: warp clamps x", gm.mouse_x, 1919);
    expect_int("1920x1200: warp clamps y", gm.mouse_y, 1199);

    close(m0);
    gamepad_close(&gm);
    screen_base_width = save_w; screen_base_height = save_h;
}

/* ═══ 10. An absolute pointer lands where it reports ════════════════════════
 * The screen mirror's virtual pointer reports ABS_X/ABS_Y over 0..32767. The
 * pointer goes to that point through the touch chain (input_abs_point), with no
 * acceleration and no native-mode scale; the kernel drops an ABS event whose
 * value did not change, so a lone axis combines with the last known other one;
 * opening the node moves nothing; a relative mouse beside it stays accelerated. */
static int abs_enc(int x, int w) {
    return (x * 32767 + (w - 1) / 2) / (w - 1);
}

static void refill(int fd) {
    if (ftruncate(fd, 0) < 0) { perror("ftruncate"); exit(2); }
    rewind_fd(fd);
}

static void test_absolute_pointer(void) {
    printf("\n10. an absolute pointer lands exactly, a relative mouse is accelerated\n");

    int save_w = screen_base_width, save_h = screen_base_height;
    int save_pw = screen_panel_width, save_ph = screen_panel_height;
    int save_vx = screen_view_x, save_vy = screen_view_y, save_rot = screen_rotation;
    GamepadManager gm;
    InputState st;

    screen_base_width = 800; screen_base_height = 480;
    screen_panel_width = 800; screen_panel_height = 480;
    screen_view_x = 0; screen_view_y = 0; screen_rotation = 0;
    manager_init(&gm);
    memset(&st, 0, sizeof(st));
    gm.mouse_accel.sensitivity    = 1.5f;
    gm.mouse_accel.acceleration   = 2.0f;
    gm.mouse_accel.low_threshold  = 3;
    gm.mouse_accel.high_threshold = 15;
    gamepad_set_mouse_position(&gm, 100, 100);

    int ab = fake_fd(), om = fake_fd();
    gm.mouse_fds[0] = ab; gm.mouse_count = 1;
    gm.mouse_abs[0].on = true;
    gm.mouse_abs[0].min_x = 0; gm.mouse_abs[0].max_x = 32767;
    gm.mouse_abs[0].min_y = 0; gm.mouse_abs[0].max_y = 32767;
    gm.mouse_abs_x[0] = abs_enc(700, 800);
    gm.mouse_abs_y[0] = abs_enc(400, 480);

    gamepad_poll(&gm, &st, 0, 0, false);
    expect_int("open seed: x unmoved", st.mouse_x, 100);
    expect_int("open seed: y unmoved", st.mouse_y, 100);
    expect_int("open seed: no point reported", st.mouse_abs, 0);

    feed(ab, EV_ABS, ABS_X, abs_enc(400, 800)); feed(ab, EV_ABS, ABS_Y, abs_enc(240, 480));
    feed(ab, EV_SYN, SYN_REPORT, 0);
    rewind_fd(ab);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_int("abs: x lands", st.mouse_x, 400);
    expect_int("abs: y lands", st.mouse_y, 240);
    expect_int("abs: a point reported", st.mouse_abs, 1);
    expect_int("abs: dx is the change", st.mouse_dx, 300);
    expect_int("abs: dy is the change", st.mouse_dy, 140);

    /* A native-mode scale changes nothing; a lone ABS_X keeps Y. */
    fb_ui_scale_test_override(240);
    refill(ab);
    feed(ab, EV_ABS, ABS_X, abs_enc(100, 800)); feed(ab, EV_SYN, SYN_REPORT, 0);
    rewind_fd(ab);
    gamepad_poll(&gm, &st, 0, 0, false);
    fb_ui_scale_test_override(0);
    expect_int("abs at 240 %: x lands", st.mouse_x, 100);
    expect_int("lone ABS_X: y kept", st.mouse_y, 240);
    expect_int("lone ABS_X: dx", st.mouse_dx, -300);
    expect_int("lone ABS_X: dy", st.mouse_dy, 0);

    refill(ab);
    feed(ab, EV_ABS, ABS_Y, abs_enc(50, 480)); feed(ab, EV_SYN, SYN_REPORT, 0);
    rewind_fd(ab);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_int("lone ABS_Y: x kept", st.mouse_x, 100);
    expect_int("lone ABS_Y: y lands", st.mouse_y, 50);

    /* No event, no motion. */
    refill(ab);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_int("quiet poll: x kept", st.mouse_x, 100);
    expect_int("quiet poll: dx 0", st.mouse_dx, 0);
    expect_int("quiet poll: no point reported", st.mouse_abs, 0);

    /* A relative mouse beside it: 100 is past high_threshold, so 3x. */
    gm.mouse_fds[1] = om; gm.mouse_count = 2;
    memset(&gm.mouse_abs[1], 0, sizeof(gm.mouse_abs[1]));
    feed(om, EV_REL, REL_X, 100); feed(om, EV_SYN, SYN_REPORT, 0);
    rewind_fd(om);
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_int("relative mouse beside it: accelerated", st.mouse_x, 400);
    expect_int("relative move: no point reported", st.mouse_abs, 0);

    close(ab); close(om);
    gm.mouse_fds[0] = gm.mouse_fds[1] = -1; gm.mouse_count = 0;
    gamepad_close(&gm);
    screen_base_width = save_w; screen_base_height = save_h;
    screen_panel_width = save_pw; screen_panel_height = save_ph;
    screen_view_x = save_vx; screen_view_y = save_vy; screen_rotation = save_rot;
}

/* ═══ 12. Key repeat on the navigation buttons ══════════════════════════════
 * The clock is a stub, so time steps without sleeping.  A kernel autorepeat
 * (EV_KEY value 2) re-sets an already set latch and must add no pulse of its
 * own: only the central clock makes `.repeat`. */
static uint32_t fake_now;
static uint32_t fake_clock(void) { return fake_now; }

static void key_event(int fd, int code, int value) {
    if (ftruncate(fd, 0) < 0) { perror("ftruncate"); exit(2); }
    rewind_fd(fd);
    if (code) feed(fd, EV_KEY, code, value);
    rewind_fd(fd);
}

/* Hold `code` from t=0 for `ms`, polling every 10 ms; `kernel_repeat` also
 * feeds value 2 each poll.  Returns the pulses of `id`; *first gets the time of
 * the first, *step the gap to the second (0 when there are fewer). */
static int hold_pulses(int code, ButtonId id, int ms, bool kernel_repeat,
                       uint32_t *first, uint32_t *step) {
    GamepadManager gm;
    InputState st;
    manager_init(&gm);
    memset(&st, 0, sizeof(st));
    gm.clock_ms = fake_clock;
    int kfd = fake_fd();
    gm.keyboard_fds[0] = kfd;
    gm.keyboard_count = 1;

    int n = 0, pressed_polls = 0;
    uint32_t t_first = 0, t_second = 0;
    fake_now = 1000;                       /* not 0: a clock may start anywhere */
    key_event(kfd, code, 1);
    for (int t = 0; t <= ms; t += 10) {
        fake_now = 1000 + t;
        gamepad_poll(&gm, &st, 0, 0, false);
        if (st.buttons[id].pressed) pressed_polls++;
        if (st.buttons[id].repeat) {
            if (n == 0) t_first = t; else if (n == 1) t_second = t;
            n++;
        }
        key_event(kfd, kernel_repeat ? code : 0, 2);
    }
    if (pressed_polls != 1) { printf("  FAIL pressed fired %d times\n", pressed_polls); fails++; }
    /* release stops it */
    key_event(kfd, code, 0);
    fake_now += 10;
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("release: no repeat pulse", st.buttons[id].repeat, false);
    key_event(kfd, 0, 0);
    fake_now += 1000;
    gamepad_poll(&gm, &st, 0, 0, false);
    expect_bool("after release: still none", st.buttons[id].repeat, false);

    close(kfd);
    gamepad_close(&gm);
    if (first) *first = t_first;
    if (step) *step = n > 1 ? t_second - t_first : 0;
    return n;
}

static void test_key_repeat(void) {
    printf("\nKey repeat: navigation buttons pulse at 400 ms, then every 80 ms\n");
    uint32_t first, step;

    /* 400, 480, ... 960 inside 1000 ms = 8 pulses */
    expect_int("DOWN held 1 s: pulses", hold_pulses(KEY_DOWN, BTN_ID_DOWN, 1000, false, &first, &step), 8);
    expect_int("DOWN: first pulse at the delay", (int)first, GAMEPAD_REPEAT_DELAY_MS);
    expect_int("DOWN: pulses are one interval apart", (int)step, GAMEPAD_REPEAT_INTERVAL_MS);
    expect_int("DOWN held 390 ms: no pulse yet", hold_pulses(KEY_DOWN, BTN_ID_DOWN, 390, false, NULL, NULL), 0);

    expect_int("kernel autorepeat: DOWN still 8 pulses", hold_pulses(KEY_DOWN, BTN_ID_DOWN, 1000, true, NULL, NULL), 8);
    expect_int("kernel autorepeat: LEFT still 8 pulses", hold_pulses(KEY_LEFT, BTN_ID_LEFT, 1000, true, NULL, NULL), 8);
    expect_int("PGDN held 1 s: pulses", hold_pulses(KEY_PAGEDOWN, BTN_ID_PGDN, 1000, false, NULL, NULL), 8);
    expect_int("HOME held 1 s: pulses", hold_pulses(KEY_HOME, BTN_ID_HOME, 1000, false, NULL, NULL), 8);

    /* activate and pane switch never repeat, with or without the kernel's */
    expect_int("SPACE (JUMP) held 2 s: no pulse", hold_pulses(KEY_SPACE, BTN_ID_JUMP, 2000, true, NULL, NULL), 0);
    expect_int("ENTER (ACTION) held 2 s: no pulse", hold_pulses(KEY_ENTER, BTN_ID_ACTION, 2000, true, NULL, NULL), 0);
    expect_int("TAB (NEXT) held 2 s: no pulse", hold_pulses(KEY_TAB, BTN_ID_NEXT, 2000, true, NULL, NULL), 0);
    expect_int("ESC (PAUSE) held 2 s: no pulse", hold_pulses(KEY_ESC, BTN_ID_PAUSE, 2000, true, NULL, NULL), 0);
}

int main(void) {
    printf("gamepad held-state regression (latched events vs per-frame positions)\n");

    test_touch_region_releases();
    test_key_and_hat_latch();
    test_quick_tap_in_one_poll();
    test_stick_releases();
    test_trigger_is_not_right_stick();
    test_unplug_clears();
    test_sources_or_together();
    test_mouse_bounds_follow_surface();
    test_bind_every_mouse_and_keyboard();
    test_two_mice_two_keyboards();
    test_tab_and_shift_tab();
    test_mouse_follows_runtime_resize();
    test_absolute_pointer();
    test_key_repeat();

    printf("\n%s (%d failure%s)\n", fails ? "FAILED" : "PASSED",
           fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
