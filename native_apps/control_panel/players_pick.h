/* players_pick.h — the entries of one PLAYERS slot's drop-down on the Control Panel's Input page, as pure functions.
 *
 * A slot's entries are AUTO (unpinned), then every connected pad and keyboard in gamepad_devices()' order, then —
 * only while the slot is pinned to a device that is not in that list — the pin itself, so the choice the slot holds is
 * always an entry and the popup can open on it.  No name is stored with a pin, so an absent pinned device is shown by
 * its identity: a Bluetooth pad by its MAC (uniq), a wired one by its USB port (the phys stem's last "-" field,
 * "1.2" of "usb-musb-hdrc.1.auto-1.2/input0").
 *
 * The caller fetches the devices and the slot's state from the GamepadManager and hands them in; this file reads no
 * device.  Host test: tests/players_pick_test.c.  Header-only, so no build line lists it.
 */
#ifndef PLAYERS_PICK_H
#define PLAYERS_PICK_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../common/gamepad.h"

#define PP_TEXT_LEN    (INPUT_SCAN_NAME_LEN + 64)   /* a full device name plus " (UNPLUGGED)", "AUTO: " or a duplicate-name suffix */
#define PP_MAX_DEVS    (GAMEPAD_MAX_PADS + GAMEPAD_MAX_PER_KIND)
#define PP_MAX_ENTRIES (1 + PP_MAX_DEVS + 1)

typedef enum { PP_AUTO, PP_PINNED, PP_LOST } PpKind;   /* unpinned, pinned, pinned and not connected */

typedef struct {
    int    count;                        /* entries: AUTO, the devices, the extra pin if any */
    int    ndev;                         /* the devices passed in: entries 1..ndev are dev[0..ndev-1] */
    int    cur;                          /* the entry the slot is at now */
    PpKind kind;
    char   text[PP_TEXT_LEN];            /* the field's text: the current choice */
    char   label[PP_MAX_ENTRIES][PP_TEXT_LEN];   /* the popup's entry names */
} PlayersPick;

static inline void pp_ident_short(const InputIdent *id, char *out, size_t n) {
    const char *bus = id->bus == BUS_BLUETOOTH ? "BT"
                    : id->bus == BUS_USB       ? "USB" : "ID";
    if (id->uniq[0]) {
        snprintf(out, n, "%s %s", bus, id->uniq);
        return;
    }
    char stem[sizeof(id->phys)];
    snprintf(stem, sizeof(stem), "%s", id->phys);
    char *sl = strrchr(stem, '/');
    if (sl && strncmp(sl, "/input", 6) == 0) *sl = '\0';
    const char *port = strrchr(stem, '-');
    port = (port && port[1]) ? port + 1 : stem;
    snprintf(out, n, "%s PORT %.24s", bus, port[0] ? port : "?");
}

/* The name of dev[i] as every Input-page site shows it.  A name another listed device also has gets a suffix that
 * tells them apart: " (Pn)", n the 1-based player slot, or, for a device with no slot, " (<pp_ident_short>)".  A unique
 * name is unchanged; a device with no name is shown by pp_ident_short alone.  The one copy of this rule. */
static inline void pp_label(const GamepadDevice *dev, int n, int i, char *out, size_t sz) {
    const GamepadDevice *d = &dev[i];
    if (!d->name[0]) { pp_ident_short(&d->ident, out, sz); return; }
    bool dup = false;
    for (int j = 0; j < n && !dup; j++)
        dup = j != i && strcmp(dev[j].name, d->name) == 0;
    if (!dup) { snprintf(out, sz, "%s", d->name); return; }
    if (d->slot >= 0) { snprintf(out, sz, "%s (P%d)", d->name, d->slot + 1); return; }
    char who[40];
    pp_ident_short(&d->ident, who, sizeof(who));
    snprintf(out, sz, "%s (%s)", d->name, who);
}

/* The pad test follows whichever pad last sent input beyond the dead zone.  `norm` is an axis normalised to
 * -1000..1000 (a hat or a trigger likewise), or for a key its value (0 release, nonzero press). */
#define PP_DEAD_ZONE 250
static inline bool pp_event_active(bool key, int norm) {
    if (key) return norm != 0;
    return norm > PP_DEAD_ZONE || norm < -PP_DEAD_ZONE;
}
/* The pad the test shows after one event: `cand` when the event is active, else `cur` stays. */
static inline int pp_follow(int cur, int cand, bool active) {
    return active ? cand : cur;
}

/* held/id/pinned/present are gamepad_slot_info()'s answer for the slot.  n is clamped to PP_MAX_DEVS. */
static inline void pp_build(PlayersPick *p, const GamepadDevice *dev, int n,
                            bool held, const InputIdent *id, bool pinned, bool present) {
    if (n > PP_MAX_DEVS) n = PP_MAX_DEVS;
    if (n < 0) n = 0;
    int at = -1;
    for (int i = 0; held && i < n; i++)
        if (input_ident_equal(&dev[i].ident, id)) { at = i; break; }
    bool extra = held && pinned && at < 0;
    p->ndev = n;
    p->count = 1 + n + (extra ? 1 : 0);
    snprintf(p->label[0], PP_TEXT_LEN, "AUTO");
    for (int i = 0; i < n; i++) pp_label(dev, n, i, p->label[1 + i], PP_TEXT_LEN);
    if (held && pinned && at >= 0) {
        p->cur = 1 + at;
        p->kind = PP_PINNED;
        snprintf(p->text, PP_TEXT_LEN, "%s", p->label[1 + at]);
    } else if (extra) {
        char who[64];
        pp_ident_short(id, who, sizeof(who));
        p->cur = 1 + n;
        p->kind = present ? PP_PINNED : PP_LOST;
        snprintf(p->label[1 + n], PP_TEXT_LEN, "%s%s", who, present ? "" : " (UNPLUGGED)");
        snprintf(p->text, PP_TEXT_LEN, "%s", p->label[1 + n]);
    } else {
        p->cur = 0;
        p->kind = PP_AUTO;
        if (held && present && at >= 0)
            snprintf(p->text, PP_TEXT_LEN, "AUTO: %.*s", PP_TEXT_LEN - 8, p->label[1 + at]);
        else
            snprintf(p->text, PP_TEXT_LEN, "AUTO");
    }
}

/* What picking entry `i` does: -1 unpin the slot, 0..ndev-1 pin that device, -2 nothing (the extra pin is what the
 * slot already holds; out of range). */
static inline int pp_action(const PlayersPick *p, int i) {
    if (i == 0) return -1;
    if (i >= 1 && i <= p->ndev) return i - 1;
    return -2;
}

#endif
