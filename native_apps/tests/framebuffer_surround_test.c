/* Host-side regression for fb_black_surround(): the bezel bands go black and the
 * logical rectangle keeps what the previous app left there.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I common \
 *       -o build/framebuffer_surround_test tests/framebuffer_surround_test.c \
 *       common/framebuffer.c common/font.c common/hardware.c common/config.c \
 *       common/touch_input.c -lm && ./build/framebuffer_surround_test
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/mman.h>
#include "framebuffer.h"
#include "rotation.h"

int main(void) {
    enum { PW = 40, PH = 30, BPP = 4, VX = 3, VY = 2, LW = 30, LH = 24 };
    size_t line = PW * BPP + 16;                    /* stride wider than the row */
    uint8_t *panel = malloc(line * PH);
    memset(panel, 0xAB, line * PH);                 /* the previous app's frame */
    Framebuffer fb;
    memset(&fb, 0, sizeof fb);
    fb.buffer = (uint32_t *)panel;
    fb.screen_size = line * PH;
    fb.line_length = line;
    fb.bytes_per_pixel = BPP;
    fb.phys_width = PW; fb.phys_height = PH;
    fb.view_x = VX; fb.view_y = VY; fb.width = LW; fb.height = LH;
    fb.rotation = ROT_0;

    fb_black_surround(&fb);

    int bad_band = 0, bad_inside = 0;
    for (int y = 0; y < PH; y++)
        for (int x = 0; x < PW; x++) {
            int inside = x >= VX && x < VX + LW && y >= VY && y < VY + LH;
            uint8_t b = panel[line * y + x * BPP];
            if (inside && b != 0xAB) bad_inside++;
            if (!inside && b != 0) bad_band++;
        }
    printf("band pixels not black: %d, logical pixels disturbed: %d\n", bad_band, bad_inside);
    free(panel);
    return (bad_band || bad_inside) ? 1 : 0;
}
