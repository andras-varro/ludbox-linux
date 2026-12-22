/* cad_keys.h: the Ctrl+Alt+Del screen's key state machine.  Pure: no I/O, events in, one action out. */
#ifndef CAD_KEYS_H
#define CAD_KEYS_H

typedef enum { CAD_NONE = 0, CAD_ESC, CAD_ENTER, CAD_REBOOT } CadAction;

typedef struct {
    int ctrl[2], alt[2];   /* left, right held */
    int del_up;            /* Del has been seen released since the screen came up */
} CadKeys;

void cad_keys_init(CadKeys *k);
/* The levels read from the keyboards before the screen takes input (EVIOCGKEY): ctrl and alt are bitmasks (bit 0 left, bit 1 right);
 * a Del already up counts as seen released. */
void cad_keys_levels(CadKeys *k, int ctrl, int alt, int del);
/* One evdev event (type, code, value).  Value 2 (auto-repeat) is ignored everywhere.  Esc and Enter act on press;
 * pad BTN_EAST is Esc and BTN_SOUTH is Enter (native codes: A confirms, B backs out).  CAD_REBOOT is a Del press
 * while a Ctrl and an Alt are held, only once Del was seen released: the chord that opened the screen never counts. */
CadAction cad_keys_feed(CadKeys *k, int type, int code, int value);
#endif
