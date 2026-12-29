/* Host-side regression for retro/retro_slots.h: which libretro port a pad or keyboard gets.
 *
 * The defect this guards: Retro numbered pads 0/1 in scan order and put the keyboard on port 0,
 * ignoring the Control Panel Input page's player assignment (slot_p1..p4), so "P2" there was
 * not port 1 in a core.  Cases: all-AUTO pad + keyboard (pad 0, keyboard 1, whatever the scan
 * order), two pads, a keyboard pinned P1 with a pad AUTO, a computer core (keyboard on no pad
 * port, pad 0), a pinned device that is absent keeping its slot reserved, a third pad ignored.
 *
 * Build (WSL): gcc -Wall -Wextra -fsanitize=address,undefined -I common -I retro \
 *   tests/retro_slots_test.c common/input_slots.c -o /tmp/retro_slots_test && /tmp/retro_slots_test */
#include "retro_slots.h"
#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static RetroDev dev(bool kbd, const char *phys, uint16_t pid)
{
    RetroDev d; memset(&d, 0, sizeof d);
    d.kbd = kbd; d.id.bus = 3; d.id.vid = 0x045e; d.id.pid = pid;
    snprintf(d.id.phys, sizeof d.id.phys, "%s", phys);
    return d;
}

int main(void)
{
    int p[8];
    InputSlotTable t;

    /* 1: AUTO, keyboard scanned first, pad second -> pad 0, keyboard 1 */
    input_slots_clear(&t);
    { RetroDev d[2] = { dev(true, "usb-1/input0", 1), dev(false, "usb-2/input0", 2) };
      retro_assign_ports(&t, d, 2, false, p);
      CHECK(p[1] == 0 && p[0] == 1, "auto pad+kb: pad %d kb %d", p[1], p[0]); }

    /* 2: two pads -> 0, 1 */
    input_slots_clear(&t);
    { RetroDev d[2] = { dev(false, "usb-1/input0", 2), dev(false, "usb-2/input0", 2) };
      retro_assign_ports(&t, d, 2, false, p);
      CHECK(p[0] == 0 && p[1] == 1, "two pads: %d %d", p[0], p[1]); }

    /* 3: keyboard pinned P1, pad AUTO -> kb 0, pad 1 */
    input_slots_clear(&t);
    { RetroDev d[2] = { dev(false, "usb-2/input0", 2), dev(true, "usb-1/input0", 1) };
      input_slots_pin(&t, &d[1].id, 0);
      retro_assign_ports(&t, d, 2, false, p);
      CHECK(p[1] == 0 && p[0] == 1, "kb pinned P1: kb %d pad %d", p[1], p[0]); }

    /* 4: computer core -> keyboard on no pad port, pad 0 */
    input_slots_clear(&t);
    { RetroDev d[2] = { dev(true, "usb-1/input0", 1), dev(false, "usb-2/input0", 2) };
      retro_assign_ports(&t, d, 2, true, p);
      CHECK(p[0] == -1 && p[1] == 0, "computer: kb %d pad %d", p[0], p[1]); }

    /* 5: a pad pinned P1 and absent keeps the slot: the present pad gets port 1 */
    input_slots_clear(&t);
    { RetroDev gone = dev(false, "usb-9/input0", 7), d[1] = { dev(false, "usb-2/input0", 2) };
      input_slots_pin(&t, &gone.id, 0);
      retro_assign_ports(&t, d, 1, false, p);
      CHECK(p[0] == 1, "absent pinned P1: other pad %d", p[0]); }

    /* 6: a third pad is ignored (port -1), the first two keep 0 and 1 */
    input_slots_clear(&t);
    { RetroDev d[3] = { dev(false, "usb-1/input0", 2), dev(false, "usb-2/input0", 2), dev(false, "usb-3/input0", 2) };
      retro_assign_ports(&t, d, 3, false, p);
      CHECK(p[0] == 0 && p[1] == 1 && p[2] == -1, "third pad: %d %d %d", p[0], p[1], p[2]); }

    /* 7: two nodes of one keyboard share its port */
    input_slots_clear(&t);
    { RetroDev d[3] = { dev(true, "usb-1/input0", 1), dev(true, "usb-1/input1", 1), dev(false, "usb-2/input0", 2) };
      retro_assign_ports(&t, d, 3, false, p);
      CHECK(p[0] == 1 && p[1] == 1 && p[2] == 0, "kb nodes: %d %d pad %d", p[0], p[1], p[2]); }

    /* 8: a pad that drops and returns keeps its port (P1), with a second pad beside it */
    input_slots_clear(&t);
    { RetroDev both[2] = { dev(false, "usb-2/input0", 2), dev(false, "usb-3/input0", 3) };
      for (int r = 0; r < 3; r++) {
          retro_assign_ports(&t, both, 2, false, p);
          CHECK(p[0] == 0 && p[1] == 1, "two pads round %d: %d %d", r, p[0], p[1]);
          retro_assign_ports(&t, &both[1], 1, false, p);          /* P1 vanished */
          CHECK(p[0] == 1, "P2 while P1 gone, round %d: %d", r, p[0]);
      } }

    /* 9: a pad and three keyboards fill the four slots; a fourth keyboard is scanned while the
     * pad is gone.  It must not evict the pad's reservation: the pad comes back as P1. */
    input_slots_clear(&t);
    { RetroDev k[4], with[5], without[4];
      for (int i = 0; i < 4; i++) { char ph[32]; snprintf(ph, sizeof ph, "usb-%d/input0", i + 1); k[i] = dev(true, ph, (uint16_t)(20 + i)); }
      with[0] = dev(false, "usb-9/input0", 9);
      for (int i = 0; i < 4; i++) { with[i + 1] = k[i]; without[i] = k[i]; }
      for (int r = 0; r < 3; r++) {
          retro_assign_ports(&t, with, 4, false, p);              /* the pad and three keyboards */
          CHECK(p[0] == 0, "pad + 3 kbd round %d: pad %d", r, p[0]);
          retro_assign_ports(&t, without, 4, false, p);           /* pad gone, a 4th keyboard scanned */
          retro_assign_ports(&t, with, 5, false, p);              /* pad back */
          CHECK(p[0] == 0, "pad back round %d: port %d", r, p[0]);
      } }

    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
