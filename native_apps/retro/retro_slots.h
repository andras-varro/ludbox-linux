/* retro_slots: which libretro port each pad and keyboard is on.  Pure: no evdev, no framebuffer.
 * The port is the Control Panel Input page's player slot (input_slots.h; P1 = port 0), so Retro and
 * the native games agree on who is player 1.  Pads are assigned first, so under all-AUTO a pad is P1
 * and a keyboard that doubles as a pad is P2.  A keyboard the core reads as a keyboard
 * (`computer`) takes no slot and is on no pad port.  A device whose slot is past the ports Retro
 * serves (RETRO_PORTS) is ignored for joypad input: its port is -1.  Test: tests/retro_slots_test.c. */
#ifndef RETRO_SLOTS_H
#define RETRO_SLOTS_H

#include <stdbool.h>
#include "input_slots.h"

#define RETRO_PORTS 2

typedef struct {
    InputIdent id;
    bool       kbd;      /* a keyboard (any of its nodes); false = a pad */
} RetroDev;

/* True when assign would give this device a slot without evicting anyone: it holds one already, or a slot is free. */
static inline bool retro_slot_open(const InputSlotTable *t, const InputIdent *id)
{
    if (input_slots_find(t, id) >= 0) return true;
    for (int i = 0; i < INPUT_SLOTS; i++) if (!t->slot[i].reserved) return true;
    return false;
}

/* One scan: port[i] = 0..RETRO_PORTS-1 for d[i], or -1 (no pad port).  Drives `t` as a rescan does. */
static inline void retro_assign_ports(InputSlotTable *t, const RetroDev *d, int n, bool computer, int *port)
{
    input_slots_begin_scan(t);
    for (int i = 0; i < n; i++) port[i] = -1;
    for (int pass = 0; pass < 2; pass++)            /* pads, then keyboards */
        for (int i = 0; i < n; i++) {
            if (d[i].kbd != (pass == 1) || (d[i].kbd && computer)) continue;
            /* A keyboard never evicts an absent reservation: with the four slots full, a pad that
             * dropped (a Bluetooth reset) would lose P1 to a keyboard scanned while it was gone,
             * and come back on P2, then on no port. */
            int s = -1;
            if (!d[i].kbd || retro_slot_open(t, &d[i].id)) s = input_slots_assign(t, &d[i].id);
            port[i] = s >= 0 && s < RETRO_PORTS ? s : -1;
        }
}

#endif /* RETRO_SLOTS_H */
