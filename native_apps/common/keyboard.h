#ifndef KEYBOARD_H
#define KEYBOARD_H

#include "framebuffer.h"
#include "touch_input.h"
#include "gamepad.h"
#include <stdbool.h>

/* Predefined keyboard layouts */
typedef enum {
    KB_LAYOUT_ALPHA,        /* A-Z + space (high-score compatible) */
    KB_LAYOUT_ALPHANUM,     /* A-Z, 0-9, common symbols, space */
    KB_LAYOUT_FULL,         /* A-Z/a-z (shift toggle), 0-9, symbols */
    KB_LAYOUT_NUMERIC,      /* 0-9, dot, colon (for IP/port) */
    KB_LAYOUT_PIN,          /* the PIN pad: 1 2 3 / 4 5 6 / 7 8 9 / BKSP 0 ENTER, and a side
                             * column on the right with USE PASSWORD (returns
                             * KB_RESULT_ALT) and CANCEL.  A PIN of KB_PIN_MIN..KB_PIN_MAX
                             * digits: ENTER stays greyed until the entry is that long, and
                             * the length is capped at KB_PIN_MAX whatever max_len says.
                             * Keypad Enter is ENTER.  Meant for keyboard_enter_masked(). */
} KeyboardLayout;

/* A PIN is this many digits, at least and at most. */
#define KB_PIN_MIN 4
#define KB_PIN_MAX 8

/* Result codes */
#define KB_RESULT_OK        0
#define KB_RESULT_CANCEL    1
#define KB_RESULT_ALT       2   /* KB_LAYOUT_PIN only: USE PASSWORD was chosen */

/*
 * Show an on-screen keyboard and let the user type a string.
 * Blocks until the user presses OK or Cancel.
 *
 * @param fb       Framebuffer to draw on (32bpp)
 * @param touch    Touch input device
 * @param title    Title text shown above input field
 * @param buf      Buffer with initial value; result written on OK
 * @param max_len  Maximum string length (not counting NUL)
 * @param layout   Which keyboard layout to show
 * @param gm       Pad / keyboard input, or NULL for touch only.  With it:
 *                 UP/DOWN/LEFT/RIGHT move a focus frame over the keys (the
 *                 action row included), JUMP / ACTION press the focused key,
 *                 BACK deletes a character, PAUSE and CANCEL (Esc, Start, pad B) cancel.  The frame starts on
 *                 the first key; a touch hides it and the next key shows it
 *                 again.  Buttons already down on entry need a fresh press.
 * @return         KB_RESULT_OK or KB_RESULT_CANCEL
 */
int keyboard_enter(Framebuffer *fb, TouchInput *touch, GamepadManager *gm,
                   const char *title, char *buf, int max_len, KeyboardLayout layout);

/* Same as keyboard_enter(), but the field shows one '*' per character (a
 * password).  The returned text in buf is the real one. */
int keyboard_enter_masked(Framebuffer *fb, TouchInput *touch, GamepadManager *gm,
                          const char *title, char *buf, int max_len, KeyboardLayout layout);

/* keyboard_enter_masked() with a red line (msg, may be NULL) under the field: a retry after a wrong
 * password says so inside the dialog.  buf starts as given (pass it empty to clear the field). */
int keyboard_enter_masked_msg(Framebuffer *fb, TouchInput *touch, GamepadManager *gm,
                              const char *title, const char *msg, char *buf, int max_len,
                              KeyboardLayout layout);

#endif /* KEYBOARD_H */
