/* tap_keys.h -- the pure half of `arca_tap key` and `arca_tap type`.
 *
 * Kernel key names (linux/input-event-codes.h, the macros themselves, so a code
 * cannot drift from the header) -> codes; a call line -> chords and steps; a
 * text -> the same steps.  No uinput, no device, no clock: tests/arca_tap_keys_test.c
 * drives all of it on the host.  The char -> key inverse (tapk_char) reads the one
 * key -> char table, common/term_keymap.h `char_keys`; it keeps no table of its own.
 *
 * Syntax of one argument: STEP[,STEP...]; STEP = CHORD[:MS]; CHORD = NAME[+NAME...].
 * A chord presses its names in order, holds MS (default 120), releases in
 * reverse.  KEY_* names go to a virtual keyboard, BTN_* to a virtual pad.
 */
#ifndef TAP_KEYS_H
#define TAP_KEYS_H

#include "common/term_keymap.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <linux/input.h>

#define TAPK_CHORD_MAX 6
#define TAPK_MAX_STEPS 256
#define TAPK_DEFAULT_MS 120
#define TAPK_MAX_MS 30000

typedef struct { const char *name; int code; bool pad; } TapKeyName;

#define TK_(x) { #x, x, false }
#define TB_(x) { #x, x, true }
static const TapKeyName tapk_names[] = {
    TK_(KEY_A), TK_(KEY_B), TK_(KEY_C), TK_(KEY_D), TK_(KEY_E), TK_(KEY_F), TK_(KEY_G),
    TK_(KEY_H), TK_(KEY_I), TK_(KEY_J), TK_(KEY_K), TK_(KEY_L), TK_(KEY_M), TK_(KEY_N),
    TK_(KEY_O), TK_(KEY_P), TK_(KEY_Q), TK_(KEY_R), TK_(KEY_S), TK_(KEY_T), TK_(KEY_U),
    TK_(KEY_V), TK_(KEY_W), TK_(KEY_X), TK_(KEY_Y), TK_(KEY_Z),
    TK_(KEY_1), TK_(KEY_2), TK_(KEY_3), TK_(KEY_4), TK_(KEY_5),
    TK_(KEY_6), TK_(KEY_7), TK_(KEY_8), TK_(KEY_9), TK_(KEY_0),
    TK_(KEY_F1), TK_(KEY_F2), TK_(KEY_F3), TK_(KEY_F4), TK_(KEY_F5), TK_(KEY_F6),
    TK_(KEY_F7), TK_(KEY_F8), TK_(KEY_F9), TK_(KEY_F10), TK_(KEY_F11), TK_(KEY_F12),
    TK_(KEY_LEFTSHIFT), TK_(KEY_RIGHTSHIFT), TK_(KEY_LEFTCTRL), TK_(KEY_RIGHTCTRL),
    TK_(KEY_LEFTALT), TK_(KEY_RIGHTALT), TK_(KEY_LEFTMETA), TK_(KEY_RIGHTMETA),
    TK_(KEY_CAPSLOCK),
    TK_(KEY_UP), TK_(KEY_DOWN), TK_(KEY_LEFT), TK_(KEY_RIGHT),
    TK_(KEY_ENTER), TK_(KEY_ESC), TK_(KEY_TAB), TK_(KEY_SPACE), TK_(KEY_BACKSPACE),
    TK_(KEY_DELETE), TK_(KEY_HOME), TK_(KEY_END), TK_(KEY_PAGEUP), TK_(KEY_PAGEDOWN),
    TK_(KEY_INSERT),
    TK_(KEY_MINUS), TK_(KEY_EQUAL), TK_(KEY_LEFTBRACE), TK_(KEY_RIGHTBRACE),
    TK_(KEY_SEMICOLON), TK_(KEY_APOSTROPHE), TK_(KEY_GRAVE), TK_(KEY_BACKSLASH),
    TK_(KEY_COMMA), TK_(KEY_DOT), TK_(KEY_SLASH),
    TB_(BTN_SOUTH), TB_(BTN_EAST), TB_(BTN_NORTH), TB_(BTN_WEST),
    TB_(BTN_A), TB_(BTN_B), TB_(BTN_X), TB_(BTN_Y),
    TB_(BTN_TL), TB_(BTN_TR), TB_(BTN_TL2), TB_(BTN_TR2),
    TB_(BTN_SELECT), TB_(BTN_START), TB_(BTN_MODE), TB_(BTN_THUMBL), TB_(BTN_THUMBR),
    TB_(BTN_DPAD_UP), TB_(BTN_DPAD_DOWN), TB_(BTN_DPAD_LEFT), TB_(BTN_DPAD_RIGHT),
};
#undef TK_
#undef TB_

#define TAPK_NNAMES ((int)(sizeof(tapk_names) / sizeof(tapk_names[0])))

typedef struct {
    int  n;
    int  code[TAPK_CHORD_MAX];
    bool pad[TAPK_CHORD_MAX];
    int  ms;
} TapChord;

typedef struct {
    int      n;
    TapChord c[TAPK_MAX_STEPS];
    bool     want_kb, want_pad;
} TapSeq;

/* The code of a kernel key name (case-insensitive), or -1; *pad says which
 * device it belongs to. */
static inline int tapk_lookup(const char *name, bool *pad) {
    for (int i = 0; i < TAPK_NNAMES; i++)
        if (strcasecmp(name, tapk_names[i].name) == 0) {
            if (pad) *pad = tapk_names[i].pad;
            return tapk_names[i].code;
        }
    return -1;
}

static inline void tapk_err(char *err, size_t n, const char *fmt, const char *a) {
    if (err && n) snprintf(err, n, fmt, a);
}

/* Start a chord in the sequence (NULL when it is full). */
static inline TapChord *tapk_new_chord(TapSeq *s, int ms, char *err, size_t en) {
    if (s->n >= TAPK_MAX_STEPS) {
        if (err && en) snprintf(err, en, "too many steps (max %d)", TAPK_MAX_STEPS);
        return NULL;
    }
    TapChord *c = &s->c[s->n++];
    memset(c, 0, sizeof(*c));
    c->ms = ms;
    return c;
}

static inline bool tapk_add_key(TapSeq *s, TapChord *c, int code, bool pad, char *err, size_t en) {
    if (c->n >= TAPK_CHORD_MAX) {
        if (err && en) snprintf(err, en, "too many keys in one chord (max %d)", TAPK_CHORD_MAX);
        return false;
    }
    c->code[c->n] = code;
    c->pad[c->n] = pad;
    c->n++;
    if (pad) s->want_pad = true; else s->want_kb = true;
    return true;
}

/* Append the steps of one argument.  0 on success; -1 with *err naming the
 * problem (an unknown name is quoted). The sequence is not to be used after -1. */
static inline int tapk_parse(const char *arg, TapSeq *s, char *err, size_t en) {
    char buf[512], *sp1, *sp2;
    if (strlen(arg) >= sizeof(buf)) { tapk_err(err, en, "%s", "argument too long"); return -1; }
    snprintf(buf, sizeof(buf), "%s", arg);
    for (char *t = strtok_r(buf, ",", &sp1); t; t = strtok_r(NULL, ",", &sp1)) {
        int ms = TAPK_DEFAULT_MS;
        char *colon = strchr(t, ':');
        if (colon) {
            *colon = 0;
            ms = atoi(colon + 1);
            if (ms < 1 || ms > TAPK_MAX_MS) ms = TAPK_DEFAULT_MS;
        }
        TapChord *c = tapk_new_chord(s, ms, err, en);
        if (!c) return -1;
        for (char *k = strtok_r(t, "+", &sp2); k; k = strtok_r(NULL, "+", &sp2)) {
            bool pad = false;
            int code = tapk_lookup(k, &pad);
            if (code < 0) { tapk_err(err, en, "unknown key '%s'", k); return -1; }
            if (!tapk_add_key(s, c, code, pad, err, en)) return -1;
        }
        if (c->n == 0) { tapk_err(err, en, "%s", "empty key name"); return -1; }
    }
    return 0;
}

/* char -> key code and whether Shift is needed, through the one table
 * (char_keys, first match: '<' is KEY_COMMA+Shift, not KEY_102ND). '\n' is
 * Enter and '\t' Tab. false for anything the US layout has no key for. */
static inline bool tapk_char(unsigned char ch, int *code, bool *shift) {
    if (ch == '\n') { *code = KEY_ENTER; *shift = false; return true; }
    if (ch == '\t') { *code = KEY_TAB;   *shift = false; return true; }
    if (ch == 0) return false;
    for (size_t i = 0; i < sizeof(char_keys) / sizeof(char_keys[0]); i++) {
        if ((unsigned char)char_keys[i].base == ch) { *code = char_keys[i].code; *shift = false; return true; }
        if ((unsigned char)char_keys[i].shifted == ch) { *code = char_keys[i].code; *shift = true; return true; }
    }
    return false;
}

/* Append one chord per character of `text` (Shift+key for a shifted glyph).
 * Nothing is trusted on failure: *err names the character. */
static inline int tapk_type(const char *text, int ms, TapSeq *s, char *err, size_t en) {
    if (ms < 1 || ms > TAPK_MAX_MS) ms = TAPK_DEFAULT_MS;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        int code;
        bool shift;
        if (!tapk_char(*p, &code, &shift)) {
            if (err && en) {
                if (*p >= 0x20 && *p < 0x7f) snprintf(err, en, "no key types '%c'", *p);
                else snprintf(err, en, "no key types byte 0x%02x", *p);
            }
            return -1;
        }
        TapChord *c = tapk_new_chord(s, ms, err, en);
        if (!c) return -1;
        if (shift && !tapk_add_key(s, c, KEY_LEFTSHIFT, false, err, en)) return -1;
        if (!tapk_add_key(s, c, code, false, err, en)) return -1;
    }
    return 0;
}

/* The events of one chord: presses in order, then releases in reverse.
 * out arrays hold 2 * TAPK_CHORD_MAX; returns the count. val 1 = press. */
static inline int tapk_chord_events(const TapChord *c, int *code, bool *pad, int *val) {
    int n = 0;
    for (int i = 0; i < c->n; i++) { code[n] = c->code[i]; pad[n] = c->pad[i]; val[n] = 1; n++; }
    for (int i = c->n - 1; i >= 0; i--) { code[n] = c->code[i]; pad[n] = c->pad[i]; val[n] = 0; n++; }
    return n;
}

/* A pad's d-pad as the library reads it: gamepad.c tracks ABS_HAT0X/ABS_HAT0Y
 * (what the xpad driver sends) and no BTN_DPAD_* key, so a BTN_DPAD_* key
 * event moves no focus in any app. Returns true and the hat axis and the
 * press value (-1 up/left, +1 down/right) for such a code; a release is 0. */
static inline bool tapk_dpad_hat(int code, int *axis, int *press_val) {
    switch (code) {
    case BTN_DPAD_UP:    *axis = ABS_HAT0Y; *press_val = -1; return true;
    case BTN_DPAD_DOWN:  *axis = ABS_HAT0Y; *press_val = 1;  return true;
    case BTN_DPAD_LEFT:  *axis = ABS_HAT0X; *press_val = -1; return true;
    case BTN_DPAD_RIGHT: *axis = ABS_HAT0X; *press_val = 1;  return true;
    default: return false;
    }
}

#endif
