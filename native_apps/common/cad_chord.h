/* cad_chord.h: drop the Delete of a Ctrl+Alt+Del from every app's own key stream.  Pure, header-only: no I/O.
 *
 * The kernel hands the chord to init (which starts the Ctrl+Alt+Del screen) and, in the same instant, hands every
 * key of it to every reader of the keyboard, so the foreground app reads the Del too (measured on a Pi 400: ScummVM's
 * list opened "remove this game configuration?" and the dialog was still up after Esc).  Nothing outside the app can
 * take the event back, so each reader runs its keyboard events through this and skips what it returns true for.
 * Ctrl and Alt themselves pass (the app needs their releases).  A Del press with a Ctrl and an Alt down is dropped,
 * and so are its repeats and its release; a Del that began without the chord is never touched, so no key sticks.
 * ScummVM includes this header and links nothing for it. */
#ifndef CAD_CHORD_H
#define CAD_CHORD_H

#include <linux/input.h>

typedef struct {
    unsigned char ctrl, alt;   /* bit 0 left, bit 1 right: held */
    unsigned char swallowed;   /* the Del being held began inside the chord */
} CadChord;

/* One EV_KEY (code, value).  Returns 1 when the event must not reach the app. */
static inline int cad_chord_drop(CadChord *c, int code, int value)
{
    int on = value != 0;
    switch (code) {
    case KEY_LEFTCTRL:  if (value != 2) c->ctrl = (unsigned char)((c->ctrl & ~1) | on);        return 0;
    case KEY_RIGHTCTRL: if (value != 2) c->ctrl = (unsigned char)((c->ctrl & ~2) | (on << 1)); return 0;
    case KEY_LEFTALT:   if (value != 2) c->alt = (unsigned char)((c->alt & ~1) | on);          return 0;
    case KEY_RIGHTALT:  if (value != 2) c->alt = (unsigned char)((c->alt & ~2) | (on << 1));   return 0;
    case KEY_DELETE:
        if (value == 1) { c->swallowed = (unsigned char)(c->ctrl && c->alt); return c->swallowed; }
        if (value == 2) return c->swallowed;
        if (c->swallowed) { c->swallowed = 0; return 1; }
        return 0;
    default: return 0;
    }
}
#endif
