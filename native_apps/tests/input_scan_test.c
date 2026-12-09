/* Host-side regression for common/input_scan.c's pure layer: classifying an
 * evdev node from its capability bits and name, and choosing which nodes a
 * scan keeps.
 *
 * The defect this guards: a scanner that keeps only the FIRST keyboard and
 * the FIRST mouse, so a second mouse (a touchpad keyboard's pointer node plus
 * a separate receiver, say) is closed and does nothing.  input_scan() keeps a
 * node when input_select() says so, fed the running per-kind count, so the
 * selection cases below replay that loop over a list of synthetic nodes built
 * as InputCaps fixtures — the same classify-then-select composition, with no
 * ioctl.  What this cannot see: the open()/EVIOCGBIT walk itself, and the
 * rescan's skip-what-is-held path through real device nodes (only
 * input_scan_holds() is exercised).
 *
 * Also the pad button layout: input_pad_layout() must call the measured 8BitDo
 * X-mode bitmap SEQUENTIAL, and input_pad_key() must move its Select/Start
 * (0x136/0x137) to BTN_SELECT/BTN_START — while an xpad bitmap stays NATIVE
 * and NATIVE stays the identity over every code (the negative controls).  The
 * read-time call sites are gamepad_rescan_hold_test.c's case 7.
 *
 * Build (this line is the CTEST_ROWS row in tests/run-all.sh):
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I common \
 *       -o build/input_scan_test tests/input_scan_test.c common/input_scan.c -lm
 */
#include <stdio.h>
#include <string.h>
#include "input_scan.h"
#include "rotation.h"

static int g_pass, g_fail;

static void check(int cond, const char *what) {
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

/* ── Fixtures ───────────────────────────────────────────────────────────── */

static InputCaps caps_keyboard(int letters) {
    static const int keys[] = {
        KEY_Q, KEY_W, KEY_E, KEY_R, KEY_T, KEY_Y, KEY_U, KEY_I, KEY_O, KEY_P,
        KEY_A, KEY_S, KEY_D, KEY_F, KEY_G, KEY_H, KEY_J, KEY_K, KEY_L,
        KEY_Z, KEY_X, KEY_C, KEY_V, KEY_B, KEY_N, KEY_M
    };
    InputCaps c;
    memset(&c, 0, sizeof(c));
    input_caps_set(c.ev, EV_KEY);
    for (int i = 0; i < letters && i < 26; i++)
        input_caps_set(c.key, keys[i]);
    input_caps_set(c.key, KEY_ENTER);
    return c;
}

static InputCaps caps_mouse(void) {
    InputCaps c;
    memset(&c, 0, sizeof(c));
    input_caps_set(c.ev, EV_KEY);
    input_caps_set(c.ev, EV_REL);
    input_caps_set(c.rel, REL_X);
    input_caps_set(c.rel, REL_Y);
    input_caps_set(c.rel, REL_WHEEL);
    input_caps_set(c.key, BTN_LEFT);
    input_caps_set(c.key, BTN_RIGHT);
    return c;
}

static InputCaps caps_pad(void) {
    InputCaps c;
    memset(&c, 0, sizeof(c));
    input_caps_set(c.ev, EV_KEY);
    input_caps_set(c.ev, EV_ABS);
    input_caps_set(c.abs, ABS_X);
    input_caps_set(c.abs, ABS_Y);
    input_caps_set(c.key, BTN_SOUTH);
    return c;
}

/* What the built-in panel reports: absolute X/Y and BTN_TOUCH. */
static InputCaps caps_touchscreen(void) {
    InputCaps c;
    memset(&c, 0, sizeof(c));
    input_caps_set(c.ev, EV_KEY);
    input_caps_set(c.ev, EV_ABS);
    input_caps_set(c.abs, ABS_X);
    input_caps_set(c.abs, ABS_Y);
    input_caps_set(c.key, BTN_TOUCH);
    return c;
}

/* What the screen mirror's virtual pointer reports: absolute X/Y, buttons, wheel, no BTN_TOUCH. */
static InputCaps caps_abs_pointer(void) {
    InputCaps c;
    memset(&c, 0, sizeof(c));
    input_caps_set(c.ev, EV_KEY);
    input_caps_set(c.ev, EV_ABS);
    input_caps_set(c.ev, EV_REL);
    input_caps_set(c.abs, ABS_X);
    input_caps_set(c.abs, ABS_Y);
    input_caps_set(c.rel, REL_WHEEL);
    input_caps_set(c.key, BTN_LEFT);
    input_caps_set(c.key, BTN_RIGHT);
    input_caps_set(c.key, BTN_MIDDLE);
    return c;
}

typedef struct { InputCaps caps; const char *name; } FakeNode;

/* Replay input_scan()'s keep/close decision over nodes[] in order.
 * kept[] receives the index of every kept node; returns how many. */
static int replay_scan(const FakeNode *nodes, int n, const int cap[INPUT_KIND_COUNT],
                       int held[INPUT_KIND_COUNT], int *kept) {
    int k = 0;
    for (int i = 0; i < n; i++) {
        InputKind kind = input_select(input_classify(&nodes[i].caps, nodes[i].name),
                                      held, cap);
        if (kind == INPUT_KIND_NONE) continue;
        held[kind]++;
        kept[k++] = i;
    }
    return k;
}

int main(void) {
    printf("input_scan_test\n");

    /* ── Classification ─────────────────────────────────────────────── */
    InputCaps kb = caps_keyboard(26), kb19 = caps_keyboard(19), kb20 = caps_keyboard(20);
    InputCaps ms = caps_mouse(), pad = caps_pad(), ts = caps_touchscreen();
    InputCaps empty;
    memset(&empty, 0, sizeof(empty));

    check(input_classify(&kb, "USB Keyboard") == INPUT_KIND_KEYBOARD, "full keyboard is a keyboard");
    check(input_classify(&kb20, "k") == INPUT_KIND_KEYBOARD, "20 letter keys is a keyboard");
    check(input_classify(&kb19, "k") == INPUT_KIND_NONE, "19 letter keys is not a keyboard");
    check(input_classify(&ms, "USB Mouse") == INPUT_KIND_MOUSE, "REL_X+REL_Y+BTN_LEFT is a mouse");
    check(input_classify(&pad, "Xbox 360 pad") == INPUT_KIND_PAD, "ABS_X+ABS_Y+BTN_SOUTH is a pad");
    check(input_classify(&ts, "some touch panel") == INPUT_KIND_NONE,
          "ABS_X+ABS_Y+BTN_TOUCH (touchscreen caps) is nothing");
    check(input_classify(&empty, "x") == INPUT_KIND_NONE, "no capabilities is nothing");
    check(input_classify(NULL, "x") == INPUT_KIND_NONE, "NULL caps is nothing");
    check(input_classify(&kb, NULL) == INPUT_KIND_KEYBOARD, "NULL name does not crash");

    /* Pad precedence over mouse, as in gamepad.c: a node with both. */
    InputCaps both = caps_pad();
    input_caps_set(both.ev, EV_REL);
    input_caps_set(both.rel, REL_X);
    input_caps_set(both.rel, REL_Y);
    input_caps_set(both.key, BTN_LEFT);
    check(input_classify(&both, "combo") == INPUT_KIND_PAD, "pad rule is tested before mouse rule");

    /* A Bluetooth keyboard with a touchpad is ONE node with both sets of bits:
     * it stays a MOUSE (one kind per node), and carries a keyboard besides. */
    InputCaps kbms = caps_keyboard(26);
    input_caps_set(kbms.ev, EV_REL);
    input_caps_set(kbms.rel, REL_X);
    input_caps_set(kbms.rel, REL_Y);
    input_caps_set(kbms.key, BTN_LEFT);
    check(input_classify(&kbms, "BT Keyboard 5.1") == INPUT_KIND_MOUSE, "keyboard+touchpad node is a mouse");
    check(input_caps_is_keyboard(&kbms), "keyboard+touchpad node also carries a keyboard");
    check(input_caps_is_keyboard(&kb), "a plain keyboard carries a keyboard");
    check(!input_caps_is_keyboard(&ms), "a plain mouse carries no keyboard");
    check(!input_caps_is_keyboard(&kb19), "19 letter keys carry no keyboard");
    check(!input_caps_is_keyboard(&pad), "a pad carries no keyboard");
    check(!input_caps_is_keyboard(NULL), "NULL caps carry no keyboard");

    /* Touchscreen by name, whatever its bits say. */
    check(input_classify(&kb, "Panjit TouchScreen") == INPUT_KIND_NONE, "\"Panjit\" name is excluded");
    check(input_classify(&ms, "panjit ts") == INPUT_KIND_NONE, "\"panjit\" name is excluded");
    check(input_classify(&pad, "PANJIT") == INPUT_KIND_NONE, "\"PANJIT\" name is excluded");
    check(input_name_is_touchscreen("Logitech USB Receiver") == false, "ordinary name is not the touchscreen");

    /* ── Selection over a scan ──────────────────────────────────────── */
    const int cap_vnc[INPUT_KIND_COUNT] = { [INPUT_KIND_KEYBOARD] = 4, [INPUT_KIND_MOUSE] = 4 };
    int kept[16];

    {   /* touchscreen, two mice, a keyboard, a pad: the unit-188 shape */
        FakeNode nodes[] = {
            { caps_touchscreen(), "Panjit TouchScreen" },
            { caps_mouse(),       "Logitech USB Receiver Mouse" },
            { caps_keyboard(26),  "Logitech USB Receiver" },
            { caps_mouse(),       "Keyboard With Touchpad Mouse" },
            { caps_pad(),         "Xbox 360 pad" },
        };
        int held[INPUT_KIND_COUNT] = {0};
        int k = replay_scan(nodes, 5, cap_vnc, held, kept);
        check(held[INPUT_KIND_MOUSE] == 2, "two mice: BOTH are kept");
        check(held[INPUT_KIND_KEYBOARD] == 1, "the keyboard is kept");
        check(held[INPUT_KIND_PAD] == 0, "pad cap 0: pad is not kept");
        check(k == 3 && kept[0] == 1 && kept[1] == 2 && kept[2] == 3,
              "kept nodes are exactly 1,2,3 in node order (touchscreen 0 never)");
    }
    {   /* two keyboards */
        FakeNode nodes[] = { { caps_keyboard(26), "a" }, { caps_keyboard(26), "b" } };
        int held[INPUT_KIND_COUNT] = {0};
        replay_scan(nodes, 2, cap_vnc, held, kept);
        check(held[INPUT_KIND_KEYBOARD] == 2, "two keyboards: BOTH are kept");
    }
    {   /* six mice against a cap of 4 */
        FakeNode nodes[6];
        for (int i = 0; i < 6; i++) { nodes[i].caps = caps_mouse(); nodes[i].name = "m"; }
        int held[INPUT_KIND_COUNT] = {0};
        int k = replay_scan(nodes, 6, cap_vnc, held, kept);
        check(k == 4 && kept[3] == 3, "six mice, cap 4: the first four are kept");
    }
    {   /* rescan: four mice already held, so a fifth is refused */
        FakeNode nodes[] = { { caps_mouse(), "late" }, { caps_keyboard(26), "k" } };
        int held[INPUT_KIND_COUNT] = { [INPUT_KIND_MOUSE] = 4 };
        int k = replay_scan(nodes, 2, cap_vnc, held, kept);
        check(k == 1 && kept[0] == 1, "rescan: held mice count against the cap");
    }
    {   /* pad cap 1 (gamepad.c's one-pad rule) */
        const int cap_pad1[INPUT_KIND_COUNT] = { [INPUT_KIND_PAD] = 1 };
        FakeNode nodes[] = { { caps_pad(), "p1" }, { caps_pad(), "p2" }, { caps_mouse(), "m" } };
        int held[INPUT_KIND_COUNT] = {0};
        int k = replay_scan(nodes, 3, cap_pad1, held, kept);
        check(k == 1 && kept[0] == 0, "pad cap 1: first pad only; unwanted mouse refused");
    }
    check(input_select(INPUT_KIND_NONE, (int[INPUT_KIND_COUNT]){0}, cap_vnc) == INPUT_KIND_NONE,
          "NONE is never selected");
    check(input_select(INPUT_KIND_COUNT, (int[INPUT_KIND_COUNT]){0}, cap_vnc) == INPUT_KIND_NONE,
          "out-of-range kind is never selected");

    /* ── Rescan bookkeeping ─────────────────────────────────────────── */
    InputNode held_nodes[3];
    memset(held_nodes, 0, sizeof(held_nodes));
    const char *paths[3] = { "/dev/input/event2", "/dev/input/event5", "/dev/input/event7" };
    for (int i = 0; i < 3; i++) {
        snprintf(held_nodes[i].path, sizeof(held_nodes[i].path), "%s", paths[i]);
        held_nodes[i].fd = -1;   /* no real fd: drop must not close anything */
        held_nodes[i].kind = INPUT_KIND_MOUSE;
    }
    check(input_scan_holds(held_nodes, 3, "/dev/input/event5"), "held path is recognised");
    check(!input_scan_holds(held_nodes, 3, "/dev/input/event1"), "unheld path is not");
    check(!input_scan_holds(held_nodes, 3, "/dev/input/event50"), "prefix of a longer path is not a match");
    int n = input_scan_drop(held_nodes, 3, 1);
    check(n == 2 && strcmp(held_nodes[0].path, paths[0]) == 0 &&
          strcmp(held_nodes[1].path, paths[2]) == 0, "drop removes one entry, keeps order");
    check(input_scan_drop(held_nodes, n, 5) == n, "drop out of range is a no-op");

    /* ── Pad button layout ──────────────────────────────────────────── */
    /* The 8BitDo Pro 2 in Bluetooth X mode, as measured: hid-generic, keys
     * 0x130..0x139 plus KEY_MENU. */
    InputCaps bitdo = caps_pad();
    for (int c = BTN_SOUTH; c <= BTN_TR2; c++) input_caps_set(bitdo.key, c);
    input_caps_set(bitdo.key, KEY_MENU);
    /* An Xbox 360 pad under xpad. */
    InputCaps x360 = caps_pad();
    static const int x360_keys[] = { BTN_A, BTN_B, BTN_X, BTN_Y, BTN_TL, BTN_TR,
        BTN_SELECT, BTN_START, BTN_MODE, BTN_THUMBL, BTN_THUMBR };
    for (size_t i = 0; i < sizeof(x360_keys) / sizeof(x360_keys[0]); i++)
        input_caps_set(x360.key, x360_keys[i]);
    /* xpad with triggers mapped to buttons: has BTN_TL2/BTN_TR2 AND Select/Start. */
    InputCaps x360trig = x360;
    input_caps_set(x360trig.key, BTN_TL2);
    input_caps_set(x360trig.key, BTN_TR2);
    /* A four-button clone with neither BTN_TR2 nor Select/Start. */
    InputCaps four = caps_pad();
    for (int c = BTN_SOUTH; c <= BTN_NORTH; c++) input_caps_set(four.key, c);

    check(input_pad_layout(&bitdo) == INPUT_PAD_SEQUENTIAL, "8BitDo X-mode bitmap is SEQUENTIAL");
    check(input_pad_layout(&x360) == INPUT_PAD_NATIVE, "Xbox 360 bitmap is NATIVE");
    check(input_pad_layout(&x360trig) == INPUT_PAD_NATIVE,
          "BTN_TR2 with Select/Start (xpad triggers-as-buttons) is NATIVE");
    check(input_pad_layout(&four) == INPUT_PAD_NATIVE, "pad with neither is NATIVE");
    check(input_pad_layout(&pad) == INPUT_PAD_NATIVE, "one-button pad is NATIVE");
    check(input_pad_layout(NULL) == INPUT_PAD_NATIVE, "NULL caps are NATIVE");
    {   /* Only Start present: one of the two is enough to say NATIVE. */
        InputCaps half = bitdo;
        input_caps_set(half.key, BTN_START);
        check(input_pad_layout(&half) == INPUT_PAD_NATIVE, "SEQUENTIAL bits plus BTN_START is NATIVE");
    }

    /* raw hid-generic code -> the native code a consumer expects */
    static const struct { int raw, native; const char *what; } seq[] = {
        { 0x130, BTN_A,      "A 0x130 stays BTN_A"           },
        { 0x131, BTN_B,      "B 0x131 stays BTN_B"           },
        { 0x132, BTN_X,      "X 0x132 -> BTN_X"              },
        { 0x133, BTN_Y,      "Y 0x133 -> BTN_Y"              },
        { 0x134, BTN_TL,     "LB 0x134 -> BTN_TL"            },
        { 0x135, BTN_TR,     "RB 0x135 -> BTN_TR"            },
        { 0x136, BTN_SELECT, "View 0x136 -> BTN_SELECT"      },
        { 0x137, BTN_START,  "Menu 0x137 -> BTN_START"       },
        { 0x138, BTN_THUMBL, "LS 0x138 -> BTN_THUMBL"        },
        { 0x139, BTN_THUMBR, "RS 0x139 -> BTN_THUMBR"        },
        { KEY_MENU, KEY_MENU, "KEY_MENU is left alone"       },
        { BTN_LEFT, BTN_LEFT, "a code outside the block is left alone" },
    };
    for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
        char what[96];
        snprintf(what, sizeof(what), "SEQUENTIAL: %s", seq[i].what);
        check(input_pad_key(INPUT_PAD_SEQUENTIAL, seq[i].raw) == seq[i].native, what);
    }
    /* Negative control: NATIVE is the identity over the whole button block,
     * so an xpad pad's Select/Start/LB/RB are untouched. */
    {
        int moved = 0;
        for (int c = 0; c <= KEY_MAX; c++)
            if (input_pad_key(INPUT_PAD_NATIVE, c) != c) moved++;
        check(moved == 0, "NATIVE: identity for every code 0..KEY_MAX");
    }
    /* A translated code is never translated again into something else: the
     * native Select/Start a SEQUENTIAL pad cannot report map to themselves. */
    check(input_pad_key(INPUT_PAD_SEQUENTIAL, BTN_SELECT) == BTN_SELECT &&
          input_pad_key(INPUT_PAD_SEQUENTIAL, BTN_START) == BTN_START,
          "SEQUENTIAL: 0x13a/0x13b are left alone");

    /* ── Absolute pointer ───────────────────────────────────────────── */
    InputCaps ap = caps_abs_pointer();
    check(input_classify(&ap, "virtual pointer") == INPUT_KIND_MOUSE,
          "ABS_X+ABS_Y+BTN_LEFT, no BTN_TOUCH, is a mouse");
    InputCaps ap_touch = caps_abs_pointer();
    input_caps_set(ap_touch.key, BTN_TOUCH);
    check(input_classify(&ap_touch, "touch") == INPUT_KIND_NONE,
          "the same bits with BTN_TOUCH are a touchscreen: nothing");
    InputCaps ap_pad = caps_abs_pointer();
    input_caps_set(ap_pad.key, BTN_SOUTH);
    check(input_classify(&ap_pad, "combo") == INPUT_KIND_PAD,
          "abs pointer plus a gamepad button is a pad");
    InputCaps ap_nowheel = caps_abs_pointer();
    memset(ap_nowheel.rel, 0, sizeof(ap_nowheel.rel));
    memset(ap_nowheel.ev, 0, sizeof(ap_nowheel.ev));
    input_caps_set(ap_nowheel.ev, EV_KEY);
    input_caps_set(ap_nowheel.ev, EV_ABS);
    check(input_classify(&ap_nowheel, "p") == INPUT_KIND_MOUSE, "abs pointer without a wheel is a mouse");
    InputCaps ap_noleft = caps_abs_pointer();
    memset(ap_noleft.key, 0, sizeof(ap_noleft.key));
    input_caps_set(ap_noleft.key, BTN_RIGHT);
    check(input_classify(&ap_noleft, "p") == INPUT_KIND_NONE, "abs without BTN_LEFT is nothing");

    {
        InputAbs r = { true, 0, 32767, 0, 32767 };
        int lx, ly;
        input_abs_point(&r, 0, 0, ROT_0, 800, 480, 0, 0, 800, 480, &lx, &ly);
        check(lx == 0 && ly == 0, "abs point: origin");
        input_abs_point(&r, 32767, 32767, ROT_0, 800, 480, 0, 0, 800, 480, &lx, &ly);
        check(lx == 799 && ly == 479, "abs point: far corner");
        input_abs_point(&r, 16384, 16384, ROT_0, 800, 480, 0, 0, 800, 480, &lx, &ly);
        check(lx == 400 && ly == 240, "abs point: middle");
        input_abs_point(&r, 16384, 16384, ROT_0, 800, 480, 10, 20, 780, 440, &lx, &ly);
        check(lx == 390 && ly == 220, "abs point: view offset subtracted");
        input_abs_point(&r, 0, 0, ROT_0, 800, 480, 10, 20, 780, 440, &lx, &ly);
        check(lx == 0 && ly == 0, "abs point: under the bezel clamps to 0");
        input_abs_point(&r, 32767, 32767, ROT_0, 800, 480, 10, 20, 780, 440, &lx, &ly);
        check(lx == 779 && ly == 439, "abs point: past the surface clamps to w-1, h-1");
        input_abs_point(&r, -50, 40000, ROT_0, 800, 480, 0, 0, 800, 480, &lx, &ly);
        check(lx == 0 && ly == 479, "abs point: raw outside the range clamps");
        input_abs_point(&r, 32767, 0, ROT_90, 800, 480, 0, 0, 480, 800, &lx, &ly);
        check(lx == 0 && ly == 0, "abs point: ROT_90 right/top is logical 0,0");
        input_abs_point(&r, 0, 32767, ROT_90, 800, 480, 0, 0, 480, 800, &lx, &ly);
        check(lx == 479 && ly == 799, "abs point: ROT_90 left/bottom is logical far corner");
        int px, py, rx, ry;
        input_abs_point(&r, 5000, 12000, ROT_0, 800, 480, 0, 0, 800, 480, &px, &py);
        rotation_point(ROT_270, 800, 480, px, py, &rx, &ry);
        input_abs_point(&r, 5000, 12000, ROT_270, 800, 480, 0, 0, 480, 800, &lx, &ly);
        check(lx == rx && ly == ry, "abs point: ROT_270 is rotation_point of the panel pixel");
        InputAbs off = { true, 100, 100, 7, 7 };
        input_abs_point(&off, 100, 5, ROT_0, 800, 480, 0, 0, 800, 480, &lx, &ly);
        check(lx == 0 && ly == 0, "abs point: an empty range maps to 0 without dividing by zero");

        static const int widths[] = { 480, 800, 1920 };
        for (int wi = 0; wi < 3; wi++) {
            int W = widths[wi], bad = 0;
            for (int x = 0; x < W; x++) {
                int v = (x * 32767 + (W - 1) / 2) / (W - 1);
                input_abs_point(&r, v, 0, ROT_0, W, 480, 0, 0, W, 480, &lx, &ly);
                if (lx != x) bad++;
            }
            char what[64];
            snprintf(what, sizeof(what), "abs point: round trip over width %d", W);
            check(bad == 0, what);
        }
    }

    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
