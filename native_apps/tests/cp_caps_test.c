/* Host test for control_panel/cp_caps.h.  Build line:
 *   gcc -Wall -Wextra -o /tmp/cp_caps_test tests/cp_caps_test.c && /tmp/cp_caps_test */
#include "../control_panel/cp_caps.h"
#include <stdio.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(void) {
    CpCaps rw20 = { true, true, true, true };      /* touch, backlight, leds, vrfb */
    CpCaps pi   = { false, false, false, false };
    CpCaps mixed = { true, false, true, false };
    unsigned all = CP_NEED_TOUCH | CP_NEED_BACKLIGHT | CP_NEED_LEDS | CP_NEED_VRFB;
    for (unsigned n = 0; n <= all; n++)
        CHECK(cp_caps_have(&rw20, n));              /* rw20 shows everything */
    CHECK(cp_caps_have(&pi, 0));                    /* no needs: always shown */
    CHECK(!cp_caps_have(&pi, CP_NEED_TOUCH));
    CHECK(!cp_caps_have(&pi, CP_NEED_BACKLIGHT));
    CHECK(!cp_caps_have(&pi, CP_NEED_LEDS));
    CHECK(!cp_caps_have(&pi, CP_NEED_VRFB));
    CHECK(cp_caps_have(&mixed, CP_NEED_TOUCH | CP_NEED_LEDS));
    CHECK(!cp_caps_have(&mixed, CP_NEED_TOUCH | CP_NEED_BACKLIGHT));
    printf("cp_caps_test: %d failure(s)\n", fails);
    return fails != 0;
}
