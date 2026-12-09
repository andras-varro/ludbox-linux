/* mirror_input.c: see mirror_input.h. */
#include "mirror_input.h"

#include <linux/input-event-codes.h>

static const unsigned short letter_key[26] = {
    KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M,
    KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z
};

static const unsigned short digit_key[10] = {
    KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9
};

static const unsigned short fkey[12] = {
    KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12
};

static const unsigned short kp_digit[10] = {
    KEY_KP0, KEY_KP1, KEY_KP2, KEY_KP3, KEY_KP4, KEY_KP5, KEY_KP6, KEY_KP7, KEY_KP8, KEY_KP9
};

/* ASCII 0x21..0x7e that are not letters: the key each sits on, shifted ones included. */
static int ascii_symbol_key(uint32_t c)
{
    switch (c) {
    case '!': return KEY_1;
    case '@': return KEY_2;
    case '#': return KEY_3;
    case '$': return KEY_4;
    case '%': return KEY_5;
    case '^': return KEY_6;
    case '&': return KEY_7;
    case '*': return KEY_8;
    case '(': return KEY_9;
    case ')': return KEY_0;
    case '-': case '_': return KEY_MINUS;
    case '=': case '+': return KEY_EQUAL;
    case '[': case '{': return KEY_LEFTBRACE;
    case ']': case '}': return KEY_RIGHTBRACE;
    case '\\': case '|': return KEY_BACKSLASH;
    case ';': case ':': return KEY_SEMICOLON;
    case '\'': case '"': return KEY_APOSTROPHE;
    case ',': case '<': return KEY_COMMA;
    case '.': case '>': return KEY_DOT;
    case '/': case '?': return KEY_SLASH;
    case '`': case '~': return KEY_GRAVE;
    default: return 0;
    }
}

int mirror_keysym_to_key(uint32_t s)
{
    if (s >= 'a' && s <= 'z') {
        return letter_key[s - 'a'];
    }
    if (s >= 'A' && s <= 'Z') {
        return letter_key[s - 'A'];
    }
    if (s >= '0' && s <= '9') {
        return digit_key[s - '0'];
    }
    if (s == ' ') {
        return KEY_SPACE;
    }
    if (s > 0x20 && s < 0x7f) {
        return ascii_symbol_key(s);
    }
    if (s >= 0xffbe && s <= 0xffc9) {
        return fkey[s - 0xffbe];
    }
    if (s >= 0xffb0 && s <= 0xffb9) {
        return kp_digit[s - 0xffb0];
    }
    switch (s) {
    case 0xff0d: return KEY_ENTER;
    case 0xff8d: return KEY_KPENTER;
    case 0xff1b: return KEY_ESC;
    case 0xff08: return KEY_BACKSPACE;
    case 0xff09: case 0xfe20: return KEY_TAB;
    case 0xffff: return KEY_DELETE;
    case 0xff63: return KEY_INSERT;
    case 0xff50: return KEY_HOME;
    case 0xff57: return KEY_END;
    case 0xff55: return KEY_PAGEUP;
    case 0xff56: return KEY_PAGEDOWN;
    case 0xff51: return KEY_LEFT;
    case 0xff52: return KEY_UP;
    case 0xff53: return KEY_RIGHT;
    case 0xff54: return KEY_DOWN;
    case 0xffe1: return KEY_LEFTSHIFT;
    case 0xffe2: return KEY_RIGHTSHIFT;
    case 0xffe3: return KEY_LEFTCTRL;
    case 0xffe4: return KEY_RIGHTCTRL;
    case 0xffe9: return KEY_LEFTALT;
    case 0xffea: return KEY_RIGHTALT;
    case 0xffe7: case 0xffeb: return KEY_LEFTMETA;
    case 0xffe8: case 0xffec: return KEY_RIGHTMETA;
    case 0xffaa: return KEY_KPASTERISK;
    case 0xffab: return KEY_KPPLUS;
    case 0xffad: return KEY_KPMINUS;
    case 0xffae: return KEY_KPDOT;
    case 0xffaf: return KEY_KPSLASH;
    case 0xffbd: return KEY_KPEQUAL;
    /* the keypad keys without Num Lock */
    case 0xff95: return KEY_KP7;
    case 0xff96: return KEY_KP4;
    case 0xff97: return KEY_KP8;
    case 0xff98: return KEY_KP6;
    case 0xff99: return KEY_KP2;
    case 0xff9a: return KEY_KP9;
    case 0xff9b: return KEY_KP3;
    case 0xff9c: return KEY_KP1;
    case 0xff9d: return KEY_KP5;
    case 0xff9e: return KEY_KP0;
    case 0xff9f: return KEY_KPDOT;
    default: return 0;
    }
}

void mirror_keys_init(MirrorKeys *k)
{
    k->n = 0;
}

int mirror_keys_down(MirrorKeys *k, uint32_t keysym)
{
    int code = mirror_keysym_to_key(keysym);

    if (code == 0 || k->n >= MIRROR_HELD_MAX) {
        return 0;
    }
    for (int i = 0; i < k->n; i++) {
        if (k->sym[i] == keysym || k->code[i] == code) {
            return 0;
        }
    }
    k->sym[k->n] = keysym;
    k->code[k->n] = code;
    k->n++;
    return code;
}

int mirror_keys_up(MirrorKeys *k, uint32_t keysym)
{
    for (int i = 0; i < k->n; i++) {
        if (k->sym[i] == keysym) {
            int code = k->code[i];

            k->n--;
            k->sym[i] = k->sym[k->n];
            k->code[i] = k->code[k->n];
            return code;
        }
    }
    return 0;
}

int mirror_keys_release_all(MirrorKeys *k, int *codes, int cap)
{
    int n = k->n < cap ? k->n : cap;

    for (int i = 0; i < n; i++) {
        codes[i] = k->code[i];
    }
    k->n = 0;
    return n;
}

void mirror_ptr_init(MirrorPtr *p)
{
    *p = (MirrorPtr){ 0 };
}

static const struct {
    int bit;
    int code;
} button_bits[3] = {
    { MIRROR_MASK_LEFT, BTN_LEFT },
    { MIRROR_MASK_MIDDLE, BTN_MIDDLE },
    { MIRROR_MASK_RIGHT, BTN_RIGHT },
};

static int enc_axis(int v, int n)
{
    if (n <= 1) {
        return 0;
    }
    if (v < 0) {
        v = 0;
    } else if (v > n - 1) {
        v = n - 1;
    }
    return (int)(((long long)v * MIRROR_ABS_MAX + (n - 1) / 2) / (n - 1));
}

/* Button edges, then wheel detents, appended at out[n]. */
static int buttons_wheel(MirrorPtr *p, int mask, MirrorEv *out, int n)
{
    int wheel = MIRROR_MASK_WHEEL_UP | MIRROR_MASK_WHEEL_DOWN;
    int fresh = mask & ~p->mask & wheel;

    for (int i = 0; i < 3; i++) {
        int now = mask & button_bits[i].bit;

        if (now != (p->held & button_bits[i].bit)) {
            out[n++] = (MirrorEv){ MIRROR_EV_KEY, button_bits[i].code, now ? 1 : 0 };
            p->held = (p->held & ~button_bits[i].bit) | now;
        }
    }
    if (fresh & MIRROR_MASK_WHEEL_UP) {
        out[n++] = (MirrorEv){ MIRROR_EV_REL, REL_WHEEL, 1 };
    }
    if (fresh & MIRROR_MASK_WHEEL_DOWN) {
        out[n++] = (MirrorEv){ MIRROR_EV_REL, REL_WHEEL, -1 };
    }
    p->mask = mask;
    return n;
}

int mirror_ptr_event(MirrorPtr *p, int x, int y, int w, int h, int mask, MirrorEv *out, int cap)
{
    int n = 0;

    if (cap < MIRROR_PTR_OUT_MAX) {
        return 0;
    }
    out[n++] = (MirrorEv){ MIRROR_EV_ABS, ABS_X, enc_axis(x, w) };
    out[n++] = (MirrorEv){ MIRROR_EV_ABS, ABS_Y, enc_axis(y, h) };
    return buttons_wheel(p, mask, out, n);
}

int mirror_rel_event(MirrorPtr *p, int x, int y, int mask, MirrorEv *out, int cap)
{
    int dx = x - MIRROR_REL_CENTER;
    int dy = y - MIRROR_REL_CENTER;
    int n = 0;

    if (cap < MIRROR_PTR_OUT_MAX) {
        return 0;
    }
    if (dx != 0) {
        out[n++] = (MirrorEv){ MIRROR_EV_REL, REL_X, dx };
    }
    if (dy != 0) {
        out[n++] = (MirrorEv){ MIRROR_EV_REL, REL_Y, dy };
    }
    return buttons_wheel(p, mask, out, n);
}

void mirror_mode_init(MirrorMode *m)
{
    *m = (MirrorMode){ 0 };
}

void mirror_mode_listed(MirrorMode *m, uint32_t seq)
{
    m->listed_seq = seq;
}

int mirror_mode_step(MirrorMode *m, uint32_t seq)
{
    int want = seq != 0 && m->listed_seq == seq;

    if (want == m->rel) {
        return MIRROR_MODE_KEEP;
    }
    m->rel = want;
    return want ? MIRROR_MODE_TO_REL : MIRROR_MODE_TO_ABS;
}

int mirror_ptr_release_all(MirrorPtr *p, MirrorEv *out, int cap)
{
    int n = 0;

    if (cap < MIRROR_PTR_OUT_MAX) {
        return 0;
    }
    for (int i = 0; i < 3; i++) {
        if (p->held & button_bits[i].bit) {
            out[n++] = (MirrorEv){ MIRROR_EV_KEY, button_bits[i].code, 0 };
        }
    }
    mirror_ptr_init(p);
    return n;
}
