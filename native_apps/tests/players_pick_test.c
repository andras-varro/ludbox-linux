/* Host test for control_panel/players_pick.h: the entries of one PLAYERS slot's drop-down on the Input page.
 * Header-only, libc plus input_slots.c (input_ident_equal).  Build and run:
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I control_panel -I common -o build/players_pick_test \
 *       tests/players_pick_test.c common/input_slots.c && ./build/players_pick_test
 *
 * What it cannot see: the field's look and the popup on the panel, and that the page hands pp_build() what
 * gamepad_slot_info() says.
 *
 *   A  AUTO is always entry 0 and the devices follow in the order given
 *   B  unpinned slot: current is AUTO, text "AUTO" (or "AUTO: <name>" when it follows a device)
 *   C  pinned to a listed device: current is that device's entry, its name is the field text
 *   D  pinned to an unplugged device: one extra entry LAST, current, "(UNPLUGGED)", kind LOST
 *   E  pp_action: AUTO unpins, a device entry pins that device, the extra entry and out of range do nothing
 *   F  a nameless device is listed by its identity; a full table is clamped
 *   G  same-named devices get " (Pn)" or, slotless, " (<identity>)"; unique names unchanged
 *   H  the pad test follows the last pad active beyond the dead zone (pp_event_active, pp_follow)
 */
#include "players_pick.h"

static int fails, checks;
#define CHECK(cond) do { checks++; if (!(cond)) { fails++; \
    printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

static void mkdev(GamepadDevice *d, const char *name, uint16_t pid, const char *phys) {
    memset(d, 0, sizeof(*d));
    snprintf(d->name, sizeof(d->name), "%s", name);
    d->ident.bus = BUS_USB;
    d->ident.vid = 0x045e;
    d->ident.pid = pid;
    snprintf(d->ident.phys, sizeof(d->ident.phys), "%s", phys);
}

int main(void) {
    GamepadDevice dev[3];
    mkdev(&dev[0], "XBOX PAD", 1, "usb-x-1.1/input0");
    mkdev(&dev[1], "KEYBOARD", 2, "usb-x-1.2/input0");
    mkdev(&dev[2], "", 3, "usb-musb-hdrc.1.auto-1.3/input0");
    PlayersPick p;

    /* A, B: unpinned, nothing held */
    pp_build(&p, dev, 2, false, NULL, false, false);
    CHECK(p.count == 3 && p.ndev == 2 && p.cur == 0 && p.kind == PP_AUTO);
    CHECK(strcmp(p.label[0], "AUTO") == 0 && strcmp(p.label[1], "XBOX PAD") == 0 && strcmp(p.label[2], "KEYBOARD") == 0);
    CHECK(strcmp(p.text, "AUTO") == 0);

    /* B: unpinned but following device 1 */
    pp_build(&p, dev, 2, true, &dev[1].ident, false, true);
    CHECK(p.cur == 0 && p.kind == PP_AUTO && strcmp(p.text, "AUTO: KEYBOARD") == 0 && p.count == 3);

    /* C: pinned to a listed device */
    pp_build(&p, dev, 2, true, &dev[1].ident, true, true);
    CHECK(p.cur == 2 && p.kind == PP_PINNED && strcmp(p.text, "KEYBOARD") == 0 && p.count == 3);

    /* D: pinned, not in the list (unplugged) */
    pp_build(&p, dev, 1, true, &dev[1].ident, true, false);
    CHECK(p.count == 3 && p.cur == 2 && p.kind == PP_LOST);
    CHECK(strcmp(p.label[2], "USB PORT 1.2 (UNPLUGGED)") == 0 && strcmp(p.text, p.label[2]) == 0);
    CHECK(strcmp(p.label[0], "AUTO") == 0 && strcmp(p.label[1], "XBOX PAD") == 0);

    /* E: what a pick does */
    CHECK(pp_action(&p, 0) == -1);
    CHECK(pp_action(&p, 1) == 0);
    CHECK(pp_action(&p, 2) == -2);     /* the extra entry: already the slot's */
    CHECK(pp_action(&p, 3) == -2 && pp_action(&p, -1) == -2);
    pp_build(&p, dev, 2, false, NULL, false, false);
    CHECK(pp_action(&p, 2) == 1);

    /* F: nameless device listed by identity; clamp */
    pp_build(&p, dev, 3, false, NULL, false, false);
    CHECK(strcmp(p.label[3], "USB PORT 1.3") == 0);
    GamepadDevice many[PP_MAX_DEVS + 3];
    for (int i = 0; i < PP_MAX_DEVS + 3; i++) mkdev(&many[i], "PAD", (uint16_t)(10 + i), "usb-x-1.1/input0");
    pp_build(&p, many, PP_MAX_DEVS + 3, false, NULL, false, false);
    CHECK(p.ndev == PP_MAX_DEVS && p.count == 1 + PP_MAX_DEVS);

    /* G: devices sharing a name are told apart by player slot, else by identity; unique names are untouched */
    {
        GamepadDevice t[4];
        mkdev(&t[0], "8BitDo Pro 2", 1, "usb-x-1.1/input0");
        mkdev(&t[1], "8BitDo Pro 2", 2, "usb-x-1.2/input0");
        mkdev(&t[2], "KEYBOARD", 3, "usb-x-1.3/input0");
        t[0].slot = 0; t[1].slot = 1; t[2].slot = 2;
        char b[PP_TEXT_LEN];
        pp_label(t, 3, 0, b, sizeof(b)); CHECK(strcmp(b, "8BitDo Pro 2 (P1)") == 0);
        pp_label(t, 3, 1, b, sizeof(b)); CHECK(strcmp(b, "8BitDo Pro 2 (P2)") == 0);
        pp_label(t, 3, 2, b, sizeof(b)); CHECK(strcmp(b, "KEYBOARD") == 0);
        pp_build(&p, t, 3, false, NULL, false, false);
        CHECK(strcmp(p.label[1], "8BitDo Pro 2 (P1)") == 0 && strcmp(p.label[2], "8BitDo Pro 2 (P2)") == 0);
        CHECK(strcmp(p.label[3], "KEYBOARD") == 0);
        pp_build(&p, t, 3, true, &t[1].ident, true, true);          /* the field text uses the same label */
        CHECK(strcmp(p.text, "8BitDo Pro 2 (P2)") == 0);
        pp_build(&p, t, 3, true, &t[1].ident, false, true);
        CHECK(strcmp(p.text, "AUTO: 8BitDo Pro 2 (P2)") == 0);
        t[1].slot = -1;                                              /* one slotless: identity */
        pp_label(t, 3, 0, b, sizeof(b)); CHECK(strcmp(b, "8BitDo Pro 2 (P1)") == 0);
        pp_label(t, 3, 1, b, sizeof(b)); CHECK(strcmp(b, "8BitDo Pro 2 (USB PORT 1.2)") == 0);
        GamepadDevice u[3];                                          /* three of a name */
        for (int i = 0; i < 3; i++) { mkdev(&u[i], "PAD", (uint16_t)i, "usb-x-1.1/input0"); u[i].slot = i; }
        for (int i = 0; i < 3; i++) {
            char want[32]; snprintf(want, sizeof(want), "PAD (P%d)", i + 1);
            pp_label(u, 3, i, b, sizeof(b)); CHECK(strcmp(b, want) == 0);
        }
        mkdev(&t[0], "A", 1, "usb-x-1.1/input0"); mkdev(&t[1], "B", 2, "usb-x-1.2/input0");
        t[0].slot = 0; t[1].slot = 1;                                /* unique: unchanged */
        pp_label(t, 2, 0, b, sizeof(b)); CHECK(strcmp(b, "A") == 0);
    }

    /* H: the pad test follows the last pad active beyond the dead zone */
    CHECK(!pp_event_active(false, 0) && !pp_event_active(false, PP_DEAD_ZONE) && !pp_event_active(false, -PP_DEAD_ZONE));
    CHECK(pp_event_active(false, PP_DEAD_ZONE + 1) && pp_event_active(false, -1000));
    CHECK(pp_event_active(true, 1) && !pp_event_active(true, 0));
    CHECK(pp_follow(-1, 3, true) == 3 && pp_follow(2, 3, false) == 2 && pp_follow(2, 3, true) == 3);

    printf("players_pick_test: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
