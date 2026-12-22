/* cad_pad_test: the pad Ctrl+Alt+Del hold (Select+Start, 2 s). */
#include <stdio.h>
#include "arca_cad/cad_pad.h"
static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)
int main(void)
{
    CadPad p; cadpad_init(&p, false);
    CHECK(cadpad_timeout(&p, 0) == -1, "idle: poll may block forever");
    CHECK(!cadpad_update(&p, true, 1000), "press alone does not fire");
    CHECK(cadpad_timeout(&p, 1000) == CADPAD_HOLD_MS, "timeout is the full hold at the press");
    CHECK(cadpad_timeout(&p, 2500) == 500, "timeout counts down");
    CHECK(!cadpad_update(&p, true, 2999), "1999 ms does not fire");
    CHECK(cadpad_update(&p, true, 3000), "2000 ms fires");
    CHECK(!cadpad_update(&p, true, 3001) && !cadpad_update(&p, true, 9000), "fires once per hold");
    CHECK(cadpad_timeout(&p, 9000) == -1 && cadpad_wait_release(&p), "after firing: no timer, waiting for release");
    cadpad_update(&p, false, 9100);
    CHECK(!cadpad_wait_release(&p), "release ends the wait");
    CHECK(!cadpad_update(&p, true, 10000) && cadpad_update(&p, true, 12000), "a second hold fires again");
    /* a short press, a release, then another short press must not add up */
    cadpad_init(&p, false);
    cadpad_update(&p, true, 0); cadpad_update(&p, false, 1500);
    CHECK(!cadpad_update(&p, true, 1600) && !cadpad_update(&p, true, 3200), "release resets the hold (1.6 s since the last press)");
    CHECK(cadpad_update(&p, true, 3600), "and the new hold fires 2 s after its own press");
    /* repeated reports of one state (evdev sends a frame per change of anything) change nothing */
    cadpad_init(&p, false);
    for (uint32_t t = 0; t < 1900; t += 100) cadpad_update(&p, true, t);
    CHECK(cadpad_update(&p, true, 2000), "repeated reports do not restart the hold");
    /* the screen opened on the held chord: only a fresh hold, after a release, counts */
    cadpad_init(&p, true);
    CHECK(!cadpad_update(&p, true, 0) && !cadpad_update(&p, true, 2000) && !cadpad_update(&p, true, 5000),
          "need_release: the opening hold never reboots");
    CHECK(cadpad_timeout(&p, 5000) == -1, "need_release: no timer while unarmed");
    cadpad_update(&p, false, 6000);
    CHECK(!cadpad_update(&p, true, 7000) && cadpad_update(&p, true, 9000), "after a release a 2 s hold fires");
    /* clock wrap */
    cadpad_init(&p, false);
    cadpad_update(&p, true, 0xFFFFFF00u);
    CHECK(!cadpad_update(&p, true, 0x00000100u) && cadpad_update(&p, true, 0x000006F0u), "32-bit clock wrap");
    printf(fails ? "cad_pad_test: %d FAILED\n" : "cad_pad_test: all passed\n", fails);
    return fails != 0;
}
