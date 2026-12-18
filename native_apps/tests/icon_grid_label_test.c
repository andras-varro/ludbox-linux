/* Host-side regression for icon_grid_fit_label() — the label a tile draws.
 *
 * Runs on the DEV MACHINE with native gcc, from ../tests/run-all.sh (the link
 * set is the one icon_grid_nav_test uses).
 *
 * A label that fits is drawn as it is; a longer one keeps whole code points,
 * drops the spaces before the cut and ends in "...", and the result never
 * draws wider than the tile less its padding. Case is kept. A small buffer
 * cuts too, on a code-point boundary, and a zero-size buffer is not written.
 *
 * What it cannot see: the pixels — the label is centred by text_draw_centered()
 * as before.
 */
#include "icon_grid.h"
#include "common.h"
#include <stdio.h>
#include <string.h>

static int fails;

static void expect_str(const char *what, const char *got, const char *want) {
    if (strcmp(got, want) != 0) {
        printf("  FAIL %-40s got \"%s\" want \"%s\"\n", what, got, want);
        fails++;
    }
}

static void expect_le(const char *what, int got, int max) {
    if (got > max) {
        printf("  FAIL %-40s got %d, more than %d\n", what, got, max);
        fails++;
    }
}

int main(void) {
    char out[128];
    const int tile = 200;              /* the widest tile, MAX_TILE_W */
    const int inner = tile - 2 * 4;    /* less LABEL_PAD on both sides */

    icon_grid_fit_label(out, sizeof out, "Snake", tile);
    expect_str("short label", out, "Snake");

    icon_grid_fit_label(out, sizeof out, "Abcdefghijklmnop", tile);
    expect_str("label exactly as wide as the tile", out, "Abcdefghijklmnop");

    icon_grid_fit_label(out, sizeof out, "Abcdefghijklmnopq", tile);
    expect_str("one code point too wide", out, "Abcdefghijklm...");
    expect_le("cut label width", text_measure_width(out, 2), inner);

    icon_grid_fit_label(out, sizeof out, "Abcdefghijkl Mnopqrst", tile);
    expect_str("space before the cut is dropped", out, "Abcdefghijkl...");

    icon_grid_fit_label(out, sizeof out, "\xc3\x89\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9"
                        "\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9", tile);
    expect_str("two-byte code points are kept whole", out,
               "\xc3\x89\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9"
               "\xc3\xa9\xc3\xa9...");

    char small[8];
    icon_grid_fit_label(small, sizeof small, "Abcdefgh", tile);
    expect_str("buffer shorter than the label", small, "Abcd...");

    icon_grid_fit_label(small, sizeof small, "A\xc3\x89\xc3\xa9\xc3\xa9\xc3\xa9", tile);
    expect_str("buffer cut on a code-point boundary", small, "A\xc3\x89...");

    char none[1] = { 'x' };
    icon_grid_fit_label(none, 0, "Abc", tile);
    if (none[0] != 'x') {
        printf("  FAIL zero-size buffer was written\n");
        fails++;
    }

    icon_grid_fit_label(out, sizeof out, "Abcdefghij", 100);
    expect_str("narrower tile", out, "Abcd...");
    expect_le("narrower tile, cut label width", text_measure_width(out, 2), 100 - 8);

    char l1[128], l2[128];
    icon_grid_wrap_label(l1, l2, sizeof l1, "Snake", 112);
    expect_str("wrap: fits, line 1", l1, "Snake");
    expect_str("wrap: fits, line 2", l2, "");
    icon_grid_wrap_label(l1, l2, sizeof l1, "Control Panel", 112);
    expect_str("wrap: break at space, line 1", l1, "Control");
    expect_str("wrap: break at space, line 2", l2, "Panel");
    icon_grid_wrap_label(l1, l2, sizeof l1, "Abcdefghijklmnop", 112);
    expect_str("wrap: no space, line 1", l1, "Abcdefghi");
    expect_str("wrap: no space, line 2", l2, "jklmnop");
    icon_grid_wrap_label(l1, l2, sizeof l1, "Abcdefghijklmnopqrstuvwx", 112);
    expect_str("wrap: too long, line 2", l2, "jklmno...");
    expect_le("wrap: line 1 width", text_measure_width(l1, 2), 112 - 4);
    expect_le("wrap: line 2 width", text_measure_width(l2, 2), 112 - 4);

    if (fails) {
        printf("icon_grid_label_test: %d FAILED\n", fails);
        return 1;
    }
    printf("icon_grid_label_test: all passed\n");
    return 0;
}
