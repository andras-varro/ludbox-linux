/* Host regression for fb_native.c: EDID preferred-size parse and the size decision.
 * cd native_apps && gcc -Wall -Wextra -I common -o build/fb_native_test \
 *     tests/fb_native_test.c common/fb_native.c common/board.c && ./build/fb_native_test */
#include <stdio.h>
#include <string.h>
#include "fb_native.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void fix_sum(uint8_t *e) {
    unsigned s = 0; e[127] = 0;
    for (int i = 0; i < 127; i++) s += e[i];
    e[127] = (uint8_t)(256 - (s & 0xFF));
}
static void make(uint8_t *e, int w, int h, int pclk) {
    static const uint8_t m[8] = { 0, 255, 255, 255, 255, 255, 255, 0 };
    memset(e, 0, 128); memcpy(e, m, 8);
    e[54] = pclk & 0xFF; e[55] = pclk >> 8;
    e[56] = w & 0xFF; e[58] = (w >> 8) << 4;
    e[59] = h & 0xFF; e[61] = (h >> 8) << 4;
    fix_sum(e);
}

int main(void) {
    uint8_t e[128]; int w = -1, h = -1, ow, oh;
    make(e, 1920, 1200, 15400);
    CHECK(edid_preferred_size(e, 128, &w, &h) == 0 && w == 1920 && h == 1200);
    w = h = -1;
    make(e, 1920, 1200, 15400); e[1] = 0;  fix_sum(e);
    CHECK(edid_preferred_size(e, 128, &w, &h) == -1 && w == -1);
    make(e, 1920, 1200, 15400); e[127] ^= 1;
    CHECK(edid_preferred_size(e, 128, &w, &h) == -1);
    make(e, 1920, 1200, 0);
    CHECK(edid_preferred_size(e, 128, &w, &h) == -1);
    make(e, 1920, 1200, 15400);
    CHECK(edid_preferred_size(e, 127, &w, &h) == -1);
    CHECK(edid_preferred_size(NULL, 128, &w, &h) == -1);
    make(e, 3840, 2160, 59400);
    CHECK(edid_preferred_size(e, 128, &w, &h) == 0 && w == 3840 && h == 2160);

    fb_native_decide(BOARD_RPI4, 800, 480, 1920, 1200, &ow, &oh);
    CHECK(ow == 1920 && oh == 1200);
    fb_native_decide(BOARD_RPI4, 800, 480, 3840, 2160, &ow, &oh);
    CHECK(ow == 1920 && oh == 1080);
    fb_native_decide(BOARD_RW20, 800, 480, 1920, 1200, &ow, &oh);
    CHECK(ow == 800 && oh == 480);
    fb_native_decide(BOARD_UNKNOWN, 800, 480, 1920, 1200, &ow, &oh);
    CHECK(ow == 800 && oh == 480);
    fb_native_decide(BOARD_RPI4, 800, 480, 640, 400, &ow, &oh);
    CHECK(ow == 800 && oh == 480);
    fb_native_decide(BOARD_RPI4, 800, 480, 0, 0, &ow, &oh);
    CHECK(ow == 800 && oh == 480);
    { int a = 100, b = 100;
      fb_size_clamp(&a, &b); CHECK(a == 800 && b == 480);
      a = 5000; b = 5000; fb_size_clamp(&a, &b); CHECK(a == 1920 && b == 1200);
      a = 1281; b = 721; fb_size_clamp(&a, &b); CHECK(a == 1280 && b == 720);
      a = 1280; b = 720; fb_size_clamp(&a, &b); CHECK(a == 1280 && b == 720);
      a = 800; b = 480; fb_size_clamp(&a, &b); CHECK(a == 800 && b == 480);
      a = 1920; b = 300; fb_size_clamp(&a, &b); CHECK(a == 1920 && b == 480);
      a = 801; b = 481; fb_size_clamp(&a, &b); CHECK(a == 800 && b == 480); }
    printf("%d checks, %d failures\n", checks, fails);
    return fails != 0;
}
