/* cad_keys.c: see cad_keys.h. */
#include "cad_keys.h"
#include <linux/input.h>
#include <string.h>

void cad_keys_init(CadKeys *k) { memset(k, 0, sizeof *k); }

void cad_keys_levels(CadKeys *k, int ctrl, int alt, int del)
{
    k->ctrl[0] = ctrl & 1; k->ctrl[1] = (ctrl >> 1) & 1;
    k->alt[0] = alt & 1;   k->alt[1] = (alt >> 1) & 1;
    if (!del) k->del_up = 1;
}

CadAction cad_keys_feed(CadKeys *k, int type, int code, int value)
{
    if (type != EV_KEY || value == 2 || (value != 0 && value != 1)) return CAD_NONE;
    switch (code) {
    case KEY_LEFTCTRL:  k->ctrl[0] = value; return CAD_NONE;
    case KEY_RIGHTCTRL: k->ctrl[1] = value; return CAD_NONE;
    case KEY_LEFTALT:   k->alt[0] = value;  return CAD_NONE;
    case KEY_RIGHTALT:  k->alt[1] = value;  return CAD_NONE;
    case KEY_DELETE:
        if (value == 0) { k->del_up = 1; return CAD_NONE; }
        if (k->del_up && (k->ctrl[0] || k->ctrl[1]) && (k->alt[0] || k->alt[1])) { k->del_up = 0; return CAD_REBOOT; }
        k->del_up = 0;
        return CAD_NONE;
    case KEY_ESC: case BTN_EAST:                   return value ? CAD_ESC : CAD_NONE;
    case KEY_ENTER: case KEY_KPENTER: case BTN_SOUTH: return value ? CAD_ENTER : CAD_NONE;
    default: return CAD_NONE;
    }
}
