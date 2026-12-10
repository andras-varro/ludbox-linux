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
    {   CpCaps w = { .updater = true, .winlab = true }, nw = { .updater = true };
        CHECK(cp_caps_have(&w, CP_NEED_UPDATER | CP_NEED_WINLAB));
        CHECK(!cp_caps_have(&nw, CP_NEED_UPDATER | CP_NEED_WINLAB));   /* board=unsupported: page removed */
    }
    {   /* cp_caps_select: table filter, in order, stride-aware */
        struct { int tag; unsigned needs; } t[3] = {
            { 0, CP_NEED_BACKLIGHT }, { 1, 0 }, { 2, CP_NEED_TOUCH } };
        int v[3];
        CHECK(cp_caps_select(&rw20, &t[0].needs, sizeof t[0], 3, v) == 3);
        CHECK(v[0] == 0 && v[1] == 1 && v[2] == 2);   /* rw20: all, in order */
        CHECK(cp_caps_select(&pi, &t[0].needs, sizeof t[0], 3, v) == 1);
        CHECK(v[0] == 1);
        CHECK(cp_caps_select(&mixed, &t[0].needs, sizeof t[0], 3, v) == 2);
        CHECK(v[0] == 1 && v[1] == 2);
        unsigned plain[2] = { CP_NEED_VRFB, 0 };
        CHECK(cp_caps_select(&pi, plain, sizeof plain[0], 2, v) == 1 && v[0] == 1);
    }
    printf("cp_caps_test: %d failure(s)\n", fails);
    return fails != 0;
}
