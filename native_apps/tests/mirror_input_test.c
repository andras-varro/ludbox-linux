/* Host regression for screen_mirror/mirror_input.c (keysym map, held keys, pointer model).
 *
 *   cd native_apps && gcc -Wall -Wextra -I ../screen_mirror -o build/mirror_input_test \
 *       tests/mirror_input_test.c ../screen_mirror/mirror_input.c && ./build/mirror_input_test
 */
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <string.h>

#include "mirror_input.h"

static int checks, failures;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static void test_keymap(void)
{
    CHECK(mirror_keysym_to_key('a') == KEY_A);
    CHECK(mirror_keysym_to_key('A') == KEY_A);
    CHECK(mirror_keysym_to_key('z') == KEY_Z);
    CHECK(mirror_keysym_to_key('Z') == KEY_Z);
    CHECK(mirror_keysym_to_key('q') == KEY_Q);
    CHECK(mirror_keysym_to_key('m') == KEY_M);
    CHECK(mirror_keysym_to_key('0') == KEY_0);
    CHECK(mirror_keysym_to_key('1') == KEY_1);
    CHECK(mirror_keysym_to_key('9') == KEY_9);
    CHECK(mirror_keysym_to_key('!') == KEY_1);
    CHECK(mirror_keysym_to_key('@') == KEY_2);
    CHECK(mirror_keysym_to_key('#') == KEY_3);
    CHECK(mirror_keysym_to_key('$') == KEY_4);
    CHECK(mirror_keysym_to_key('%') == KEY_5);
    CHECK(mirror_keysym_to_key('^') == KEY_6);
    CHECK(mirror_keysym_to_key('&') == KEY_7);
    CHECK(mirror_keysym_to_key('*') == KEY_8);
    CHECK(mirror_keysym_to_key('(') == KEY_9);
    CHECK(mirror_keysym_to_key(')') == KEY_0);
    CHECK(mirror_keysym_to_key(' ') == KEY_SPACE);
    CHECK(mirror_keysym_to_key('-') == KEY_MINUS);
    CHECK(mirror_keysym_to_key('_') == KEY_MINUS);
    CHECK(mirror_keysym_to_key('=') == KEY_EQUAL);
    CHECK(mirror_keysym_to_key('+') == KEY_EQUAL);
    CHECK(mirror_keysym_to_key('[') == KEY_LEFTBRACE);
    CHECK(mirror_keysym_to_key('{') == KEY_LEFTBRACE);
    CHECK(mirror_keysym_to_key(']') == KEY_RIGHTBRACE);
    CHECK(mirror_keysym_to_key('}') == KEY_RIGHTBRACE);
    CHECK(mirror_keysym_to_key('\\') == KEY_BACKSLASH);
    CHECK(mirror_keysym_to_key('|') == KEY_BACKSLASH);
    CHECK(mirror_keysym_to_key(';') == KEY_SEMICOLON);
    CHECK(mirror_keysym_to_key(':') == KEY_SEMICOLON);
    CHECK(mirror_keysym_to_key('\'') == KEY_APOSTROPHE);
    CHECK(mirror_keysym_to_key('"') == KEY_APOSTROPHE);
    CHECK(mirror_keysym_to_key(',') == KEY_COMMA);
    CHECK(mirror_keysym_to_key('<') == KEY_COMMA);
    CHECK(mirror_keysym_to_key('.') == KEY_DOT);
    CHECK(mirror_keysym_to_key('>') == KEY_DOT);
    CHECK(mirror_keysym_to_key('/') == KEY_SLASH);
    CHECK(mirror_keysym_to_key('?') == KEY_SLASH);
    CHECK(mirror_keysym_to_key('`') == KEY_GRAVE);
    CHECK(mirror_keysym_to_key('~') == KEY_GRAVE);

    CHECK(mirror_keysym_to_key(0xff0d) == KEY_ENTER);
    CHECK(mirror_keysym_to_key(0xff8d) == KEY_KPENTER);
    CHECK(mirror_keysym_to_key(0xff1b) == KEY_ESC);
    CHECK(mirror_keysym_to_key(0xff08) == KEY_BACKSPACE);
    CHECK(mirror_keysym_to_key(0xff09) == KEY_TAB);
    CHECK(mirror_keysym_to_key(0xfe20) == KEY_TAB);
    CHECK(mirror_keysym_to_key(0xffff) == KEY_DELETE);
    CHECK(mirror_keysym_to_key(0xff63) == KEY_INSERT);
    CHECK(mirror_keysym_to_key(0xff50) == KEY_HOME);
    CHECK(mirror_keysym_to_key(0xff57) == KEY_END);
    CHECK(mirror_keysym_to_key(0xff55) == KEY_PAGEUP);
    CHECK(mirror_keysym_to_key(0xff56) == KEY_PAGEDOWN);
    CHECK(mirror_keysym_to_key(0xff51) == KEY_LEFT);
    CHECK(mirror_keysym_to_key(0xff52) == KEY_UP);
    CHECK(mirror_keysym_to_key(0xff53) == KEY_RIGHT);
    CHECK(mirror_keysym_to_key(0xff54) == KEY_DOWN);
    CHECK(mirror_keysym_to_key(0xffbe) == KEY_F1);
    CHECK(mirror_keysym_to_key(0xffbf) == KEY_F2);
    CHECK(mirror_keysym_to_key(0xffc7) == KEY_F10);
    CHECK(mirror_keysym_to_key(0xffc8) == KEY_F11);
    CHECK(mirror_keysym_to_key(0xffc9) == KEY_F12);
    CHECK(mirror_keysym_to_key(0xffe1) == KEY_LEFTSHIFT);
    CHECK(mirror_keysym_to_key(0xffe2) == KEY_RIGHTSHIFT);
    CHECK(mirror_keysym_to_key(0xffe3) == KEY_LEFTCTRL);
    CHECK(mirror_keysym_to_key(0xffe4) == KEY_RIGHTCTRL);
    CHECK(mirror_keysym_to_key(0xffe9) == KEY_LEFTALT);
    CHECK(mirror_keysym_to_key(0xffea) == KEY_RIGHTALT);
    CHECK(mirror_keysym_to_key(0xffe7) == KEY_LEFTMETA);
    CHECK(mirror_keysym_to_key(0xffe8) == KEY_RIGHTMETA);
    CHECK(mirror_keysym_to_key(0xffeb) == KEY_LEFTMETA);
    CHECK(mirror_keysym_to_key(0xffec) == KEY_RIGHTMETA);
    CHECK(mirror_keysym_to_key(0xffb0) == KEY_KP0);
    CHECK(mirror_keysym_to_key(0xffb1) == KEY_KP1);
    CHECK(mirror_keysym_to_key(0xffb9) == KEY_KP9);
    CHECK(mirror_keysym_to_key(0xffaa) == KEY_KPASTERISK);
    CHECK(mirror_keysym_to_key(0xffab) == KEY_KPPLUS);
    CHECK(mirror_keysym_to_key(0xffad) == KEY_KPMINUS);
    CHECK(mirror_keysym_to_key(0xffae) == KEY_KPDOT);
    CHECK(mirror_keysym_to_key(0xffaf) == KEY_KPSLASH);

    CHECK(mirror_keysym_to_key(0) == 0);
    CHECK(mirror_keysym_to_key(0x7f) == 0);
    CHECK(mirror_keysym_to_key(0x1f) == 0);
    CHECK(mirror_keysym_to_key(0xe9) == 0);          /* not on a US layout */
    CHECK(mirror_keysym_to_key(0x20ac) == 0);
    CHECK(mirror_keysym_to_key(0xffffff) == 0);
    CHECK(mirror_keysym_to_key(0xffbf + 0x100) == 0);
}

static void test_keys(void)
{
    MirrorKeys k;
    int codes[MIRROR_HELD_MAX];

    mirror_keys_init(&k);
    CHECK(mirror_keys_down(&k, 'a') == KEY_A);
    CHECK(mirror_keys_down(&k, 'a') == 0);                 /* held: the repeat is ignored */
    CHECK(mirror_keys_up(&k, 'a') == KEY_A);
    CHECK(mirror_keys_up(&k, 'a') == 0);                   /* not held */
    CHECK(mirror_keys_down(&k, 'a') == KEY_A);             /* can be pressed again */
    CHECK(mirror_keys_up(&k, 'a') == KEY_A);

    CHECK(mirror_keys_down(&k, 0xffe1) == KEY_LEFTSHIFT);
    CHECK(mirror_keys_down(&k, 'A') == KEY_A);
    CHECK(mirror_keys_up(&k, 0xffe1) == KEY_LEFTSHIFT);    /* Shift first */
    CHECK(mirror_keys_up(&k, 'A') == KEY_A);               /* still releases the A key */

    CHECK(mirror_keys_down(&k, 'a') == KEY_A);             /* the code recorded at the down */
    CHECK(mirror_keys_down(&k, 'A') == 0);                 /* same key under another keysym */
    CHECK(mirror_keys_up(&k, 'A') == 0);
    CHECK(mirror_keys_up(&k, 'a') == KEY_A);

    CHECK(mirror_keys_down(&k, 0xe9) == 0);                /* unknown */
    CHECK(mirror_keys_up(&k, 0xe9) == 0);

    CHECK(mirror_keys_down(&k, 'b') == KEY_B);
    CHECK(mirror_keys_down(&k, 'c') == KEY_C);
    CHECK(mirror_keys_down(&k, 0xff0d) == KEY_ENTER);
    CHECK(mirror_keys_release_all(&k, codes, 2) == 2);     /* cap respected */
    mirror_keys_init(&k);
    CHECK(mirror_keys_down(&k, 'b') == KEY_B);
    CHECK(mirror_keys_down(&k, 'c') == KEY_C);
    CHECK(mirror_keys_down(&k, 0xff0d) == KEY_ENTER);
    CHECK(mirror_keys_release_all(&k, codes, MIRROR_HELD_MAX) == 3);
    CHECK((codes[0] == KEY_B || codes[1] == KEY_B || codes[2] == KEY_B));
    CHECK((codes[0] == KEY_ENTER || codes[1] == KEY_ENTER || codes[2] == KEY_ENTER));
    CHECK(mirror_keys_release_all(&k, codes, MIRROR_HELD_MAX) == 0);
    CHECK(mirror_keys_up(&k, 'b') == 0);

    /* a full table refuses a new key and keeps the held ones */
    mirror_keys_init(&k);
    for (uint32_t s = 'a'; s <= 'z'; s++) {
        CHECK(mirror_keys_down(&k, s) != 0);
    }
    for (uint32_t s = '0'; s <= '5'; s++) {
        CHECK(mirror_keys_down(&k, s) != 0);
    }
    CHECK(mirror_keys_down(&k, '6') == 0);
    CHECK(mirror_keys_up(&k, '6') == 0);
    CHECK(mirror_keys_up(&k, 'a') == KEY_A);
}

static int count_ev(const MirrorEv *e, int n, int type, int code)
{
    int c = 0;

    for (int i = 0; i < n; i++) {
        if (e[i].type == type && e[i].code == code) {
            c++;
        }
    }
    return c;
}

static int enc(int v, int n)
{
    MirrorPtr p;
    MirrorEv e[MIRROR_PTR_OUT_MAX];

    mirror_ptr_init(&p);
    if (mirror_ptr_event(&p, v, 0, n, 480, 0, e, MIRROR_PTR_OUT_MAX) < 2) {
        return -1;
    }
    return e[0].value;
}

static int enc_y(int v, int n)
{
    MirrorPtr p;
    MirrorEv e[MIRROR_PTR_OUT_MAX];

    mirror_ptr_init(&p);
    if (mirror_ptr_event(&p, 0, v, 800, n, 0, e, MIRROR_PTR_OUT_MAX) < 2) {
        return -1;
    }
    return e[1].value;
}

static int dec(int v, int w)
{
    return (int)(((long long)v * (w - 1) + MIRROR_ABS_MAX / 2) / MIRROR_ABS_MAX);
}

static void test_encoding(void)
{
    static const int widths[3] = { 480, 800, 1920 };

    CHECK(enc(0, 800) == 0);
    CHECK(enc(799, 800) == MIRROR_ABS_MAX);
    CHECK(enc(0, 1920) == 0);
    CHECK(enc(1919, 1920) == MIRROR_ABS_MAX);
    CHECK(enc_y(0, 480) == 0);
    CHECK(enc_y(479, 480) == MIRROR_ABS_MAX);

    CHECK(enc(-1, 800) == 0);
    CHECK(enc(-100000, 800) == 0);
    CHECK(enc(800, 800) == MIRROR_ABS_MAX);
    CHECK(enc(5000, 800) == MIRROR_ABS_MAX);
    CHECK(enc_y(-7, 480) == 0);
    CHECK(enc_y(480, 480) == MIRROR_ABS_MAX);

    CHECK(enc(0, 1) == 0);
    CHECK(enc(10, 1) == 0);
    CHECK(enc(-3, 1) == 0);
    CHECK(enc_y(5, 1) == 0);
    CHECK(enc(0, 0) == 0);

    for (int k = 0; k < 3; k++) {
        int w = widths[k];
        int last = -1;

        for (int x = 0; x < w; x++) {
            int v = enc(x, w);

            CHECK(v >= 0 && v <= MIRROR_ABS_MAX);
            CHECK(v > last);
            last = v;
            CHECK(dec(v, w) == x);
            CHECK(enc_y(x, w) == v);
        }
    }
}

static void test_pointer(void)
{
    MirrorPtr p;
    MirrorEv e[MIRROR_PTR_OUT_MAX];
    int n;

    /* a move: ABS_X then ABS_Y, nothing else */
    mirror_ptr_init(&p);
    n = mirror_ptr_event(&p, 400, 240, 800, 480, 0, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 2);
    CHECK(e[0].type == MIRROR_EV_ABS && e[0].code == ABS_X);
    CHECK(e[1].type == MIRROR_EV_ABS && e[1].code == ABS_Y);
    n = mirror_ptr_event(&p, 400, 240, 800, 480, 0, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 2);                                          /* the position is always sent */

    /* a press: position first, then the button */
    n = mirror_ptr_event(&p, 10, 20, 800, 480, MIRROR_MASK_LEFT, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 3);
    CHECK(e[0].code == ABS_X && e[1].code == ABS_Y);
    CHECK(e[2].type == MIRROR_EV_KEY && e[2].code == BTN_LEFT && e[2].value == 1);
    CHECK(e[0].value == enc(10, 800));
    CHECK(e[1].value == enc_y(20, 480));

    /* a drag: moves, no second press */
    n = mirror_ptr_event(&p, 11, 20, 800, 480, MIRROR_MASK_LEFT, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 2 && e[0].type == MIRROR_EV_ABS && e[1].type == MIRROR_EV_ABS);

    /* the release lands at the release position */
    n = mirror_ptr_event(&p, 12, 21, 800, 480, 0, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 3 && e[2].type == MIRROR_EV_KEY && e[2].code == BTN_LEFT && e[2].value == 0);
    CHECK(e[0].value == enc(12, 800) && e[1].value == enc_y(21, 480));

    /* all three buttons: left, middle, right order, for the presses and the releases */
    n = mirror_ptr_event(&p, 0, 0, 800, 480, MIRROR_MASK_RIGHT | MIRROR_MASK_MIDDLE | MIRROR_MASK_LEFT,
                         e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 5);
    CHECK(e[2].code == BTN_LEFT && e[2].value == 1);
    CHECK(e[3].code == BTN_MIDDLE && e[3].value == 1);
    CHECK(e[4].code == BTN_RIGHT && e[4].value == 1);
    n = mirror_ptr_event(&p, 0, 0, 800, 480, MIRROR_MASK_MIDDLE, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 4);
    CHECK(e[2].code == BTN_LEFT && e[2].value == 0);
    CHECK(e[3].code == BTN_RIGHT && e[3].value == 0);
    n = mirror_ptr_event(&p, 0, 0, 800, 480, 0, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 3 && e[2].code == BTN_MIDDLE && e[2].value == 0);

    /* the wheel: one detent per press edge of the bit, after the axes and buttons */
    mirror_ptr_init(&p);
    n = mirror_ptr_event(&p, 5, 5, 800, 480, MIRROR_MASK_WHEEL_UP, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 3 && e[2].type == MIRROR_EV_REL && e[2].code == REL_WHEEL && e[2].value == 1);
    n = mirror_ptr_event(&p, 5, 5, 800, 480, MIRROR_MASK_WHEEL_UP, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 2);                                          /* held bit: no second detent */
    n = mirror_ptr_event(&p, 5, 5, 800, 480, 0, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 2);                                          /* the release is no detent */
    n = mirror_ptr_event(&p, 5, 5, 800, 480, MIRROR_MASK_WHEEL_DOWN, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 3 && e[2].code == REL_WHEEL && e[2].value == -1);
    n = mirror_ptr_event(&p, 5, 5, 800, 480, 0, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 2);

    /* a press and a detent in one event: button before wheel */
    mirror_ptr_init(&p);
    n = mirror_ptr_event(&p, 5, 5, 800, 480,
                         MIRROR_MASK_LEFT | MIRROR_MASK_WHEEL_UP | MIRROR_MASK_WHEEL_DOWN, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 5);
    CHECK(e[2].type == MIRROR_EV_KEY && e[2].code == BTN_LEFT);
    CHECK(e[3].type == MIRROR_EV_REL && e[3].value == 1);
    CHECK(e[4].type == MIRROR_EV_REL && e[4].value == -1);

    /* the wheel does not count as a held button */
    mirror_ptr_init(&p);
    mirror_ptr_event(&p, 5, 5, 800, 480, MIRROR_MASK_WHEEL_UP, e, MIRROR_PTR_OUT_MAX);
    CHECK(mirror_ptr_release_all(&p, e, MIRROR_PTR_OUT_MAX) == 0);

    /* release_all lets go of held buttons only, once */
    mirror_ptr_init(&p);
    mirror_ptr_event(&p, 5, 5, 800, 480, MIRROR_MASK_LEFT | MIRROR_MASK_RIGHT, e, MIRROR_PTR_OUT_MAX);
    n = mirror_ptr_release_all(&p, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 2 && e[0].type == MIRROR_EV_KEY && e[0].value == 0 && e[1].value == 0);
    CHECK(count_ev(e, n, MIRROR_EV_KEY, BTN_LEFT) == 1 && count_ev(e, n, MIRROR_EV_KEY, BTN_RIGHT) == 1);
    CHECK(mirror_ptr_release_all(&p, e, MIRROR_PTR_OUT_MAX) == 0);

    /* after release_all the same mask is a fresh press */
    mirror_ptr_init(&p);
    mirror_ptr_event(&p, 5, 5, 800, 480, MIRROR_MASK_LEFT, e, MIRROR_PTR_OUT_MAX);
    mirror_ptr_release_all(&p, e, MIRROR_PTR_OUT_MAX);
    n = mirror_ptr_event(&p, 5, 5, 800, 480, MIRROR_MASK_LEFT, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 3 && e[2].code == BTN_LEFT && e[2].value == 1);

    /* no held button, nothing to release */
    mirror_ptr_init(&p);
    CHECK(mirror_ptr_release_all(&p, e, MIRROR_PTR_OUT_MAX) == 0);

    /* the most one call returns fits the bound, and a short cap writes nothing */
    mirror_ptr_init(&p);
    n = mirror_ptr_event(&p, 1, 1, 800, 480, 0x1f, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 7 && n <= MIRROR_PTR_OUT_MAX);
    CHECK(mirror_ptr_event(&p, 1, 1, 800, 480, 0x1f, e, MIRROR_PTR_OUT_MAX - 1) == 0);
}

static void test_relative(void)
{
    MirrorPtr p;
    MirrorEv e[MIRROR_PTR_OUT_MAX];
    int n;

    /* the offset is the delta: REL_X then REL_Y, nothing else */
    mirror_ptr_init(&p);
    n = mirror_rel_event(&p, MIRROR_REL_CENTER + 5, MIRROR_REL_CENTER - 3, 0, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 2);
    CHECK(e[0].type == MIRROR_EV_REL && e[0].code == REL_X && e[0].value == 5);
    CHECK(e[1].type == MIRROR_EV_REL && e[1].code == REL_Y && e[1].value == -3);

    /* one axis only */
    n = mirror_rel_event(&p, MIRROR_REL_CENTER, MIRROR_REL_CENTER + 1, 0, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 1 && e[0].code == REL_Y && e[0].value == 1);

    /* a button change without motion carries the offset in both fields */
    n = mirror_rel_event(&p, MIRROR_REL_CENTER, MIRROR_REL_CENTER, MIRROR_MASK_LEFT, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 1 && e[0].type == MIRROR_EV_KEY && e[0].code == BTN_LEFT && e[0].value == 1);
    n = mirror_rel_event(&p, MIRROR_REL_CENTER, MIRROR_REL_CENTER, MIRROR_MASK_LEFT, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 0);                                          /* held, no edge, no motion */
    n = mirror_rel_event(&p, MIRROR_REL_CENTER, MIRROR_REL_CENTER, 0, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 1 && e[0].code == BTN_LEFT && e[0].value == 0);

    /* motion first, then the button */
    n = mirror_rel_event(&p, MIRROR_REL_CENTER + 2, MIRROR_REL_CENTER, MIRROR_MASK_RIGHT, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 2 && e[0].code == REL_X && e[1].code == BTN_RIGHT && e[1].value == 1);

    /* the wheel is one detent per fresh bit */
    mirror_ptr_init(&p);
    n = mirror_rel_event(&p, MIRROR_REL_CENTER, MIRROR_REL_CENTER, MIRROR_MASK_WHEEL_UP, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 1 && e[0].type == MIRROR_EV_REL && e[0].code == REL_WHEEL && e[0].value == 1);
    n = mirror_rel_event(&p, MIRROR_REL_CENTER, MIRROR_REL_CENTER, MIRROR_MASK_WHEEL_UP, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 0);
    n = mirror_rel_event(&p, MIRROR_REL_CENTER, MIRROR_REL_CENTER, MIRROR_MASK_WHEEL_DOWN, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 1 && e[0].code == REL_WHEEL && e[0].value == -1);

    /* the extremes of the field */
    mirror_ptr_init(&p);
    n = mirror_rel_event(&p, 0, 0xFFFF, 0, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 2 && e[0].value == -32767 && e[1].value == 32768);

    /* held buttons release through the shared release, and a short cap writes nothing */
    mirror_rel_event(&p, MIRROR_REL_CENTER, MIRROR_REL_CENTER, MIRROR_MASK_MIDDLE, e, MIRROR_PTR_OUT_MAX);
    n = mirror_ptr_release_all(&p, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 1 && e[0].code == BTN_MIDDLE && e[0].value == 0);
    CHECK(mirror_rel_event(&p, 1, 1, 0x1f, e, MIRROR_PTR_OUT_MAX - 1) == 0);
    n = mirror_rel_event(&p, 1, 1, 0x1f, e, MIRROR_PTR_OUT_MAX);
    CHECK(n == 7 && n <= MIRROR_PTR_OUT_MAX);
}

static void test_mode(void)
{
    MirrorMode m;

    /* absolute until a SetEncodings lists -257 */
    mirror_mode_init(&m);
    CHECK(mirror_mode_step(&m, 0) == MIRROR_MODE_KEEP);
    CHECK(mirror_mode_step(&m, 1) == MIRROR_MODE_KEEP);

    /* message 2 lists it: the client is sent the rectangle once */
    mirror_mode_listed(&m, 2);
    CHECK(mirror_mode_step(&m, 2) == MIRROR_MODE_TO_REL && m.rel);
    CHECK(mirror_mode_step(&m, 2) == MIRROR_MODE_KEEP);

    /* the list sent again keeps the mode and sends nothing */
    mirror_mode_listed(&m, 3);
    CHECK(mirror_mode_step(&m, 3) == MIRROR_MODE_KEEP && m.rel);

    /* a later message without it is absolute again */
    CHECK(mirror_mode_step(&m, 4) == MIRROR_MODE_TO_ABS && !m.rel);
    CHECK(mirror_mode_step(&m, 4) == MIRROR_MODE_KEEP);
    CHECK(mirror_mode_step(&m, 5) == MIRROR_MODE_KEEP);

    /* a list without it that follows the one with it, seen in one step, never goes relative */
    mirror_mode_listed(&m, 6);
    CHECK(mirror_mode_step(&m, 7) == MIRROR_MODE_KEEP && !m.rel);

    /* and it can switch on again */
    mirror_mode_listed(&m, 8);
    CHECK(mirror_mode_step(&m, 8) == MIRROR_MODE_TO_REL);
}

int main(void)
{
    test_keymap();
    test_keys();
    test_encoding();
    test_pointer();
    test_relative();
    test_mode();
    printf("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
