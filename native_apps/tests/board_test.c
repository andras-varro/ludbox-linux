/* Host regression for common/board.c, the board identity.
 *
 *   cd native_apps && gcc -Wall -Wextra -I common -o build/board_test tests/board_test.c \
 *       common/board.c && ./build/board_test
 *
 *   A  the pure classifier: each known compatible list, list order, unknown, empty, truncated
 *   B  board_id() reads the injected file, caches it, and re-reads after the path changes
 *   C  an unreadable or unrecognised file is BOARD_UNKNOWN, never a default board
 *   D  board_profile() gives an unknown board the rw20 defaults, and a Pi 3 the rpi4 ones
 */
#include "board.h"

#include <stdio.h>
#include <string.h>

static int fails;
static int checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        fails++;
        printf("FAIL %s\n", what);
    }
}

static void write_bytes(const char *path, const char *buf, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (f) {
        fwrite(buf, 1, n, f);
        fclose(f);
    }
}

#define LIST(s) s, sizeof(s)

int main(void)
{
    /* A */
    check(board_from_compatible(LIST("ti,omap3-rw20\0ti,omap3")) == BOARD_RW20, "A1 rw20");
    check(board_from_compatible(LIST("raspberrypi,4-model-b\0brcm,bcm2711")) == BOARD_RPI4, "A2 pi 4b");
    check(board_from_compatible(LIST("raspberrypi,400\0brcm,bcm2711")) == BOARD_RPI4, "A3 pi 400");
    check(board_from_compatible(LIST("raspberrypi,4-compute-module\0brcm,bcm2711")) == BOARD_RPI4, "A4 cm4");
    check(board_from_compatible(LIST("brcm,bcm2711\0raspberrypi,4-model-b")) == BOARD_RPI4, "A5 known name not first");
    check(board_from_compatible(LIST("raspberrypi,3-model-b\0brcm,bcm2837")) == BOARD_RPI3, "A6 pi 3b");
    check(board_from_compatible(LIST("raspberrypi,3-model-b-plus\0brcm,bcm2837")) == BOARD_RPI3, "A6b pi 3b+");
    check(board_from_compatible(LIST("raspberrypi,3-model-a-plus\0brcm,bcm2837")) == BOARD_RPI3, "A6c pi 3a+");
    check(board_from_compatible(LIST("raspberrypi,3-compute-module\0brcm,bcm2837")) == BOARD_RPI3, "A6d cm3");
    check(board_from_compatible(LIST("brcm,bcm2837")) == BOARD_UNKNOWN, "A6e soc alone is unknown");
    check(board_from_compatible(LIST("ti,omap3-rw20x")) == BOARD_UNKNOWN, "A7 no prefix match");
    check(board_from_compatible(LIST("xti,omap3-rw20")) == BOARD_UNKNOWN, "A8 no suffix match");
    check(board_from_compatible("", 0) == BOARD_UNKNOWN, "A9 empty");
    check(board_from_compatible(NULL, 5) == BOARD_UNKNOWN, "A10 null");
    check(board_from_compatible("ti,omap3-rw20", 8) == BOARD_UNKNOWN, "A11 truncated name");
    check(board_from_compatible("ti,omap3-rw20", 13) == BOARD_RW20, "A12 unterminated last entry");

    /* B */
    const char *p1 = "board_test_a.bin";
    const char *p2 = "board_test_b.bin";
    write_bytes(p1, "raspberrypi,4-model-b\0brcm,bcm2711\0", 34);
    write_bytes(p2, "ti,omap3-rw20\0ti,omap3\0", 22);
    board_set_compat_path(p1);
    check(board_id() == BOARD_RPI4, "B1 reads the injected file");
    write_bytes(p1, "ti,omap3-rw20\0", 14);
    check(board_id() == BOARD_RPI4, "B2 cached");
    board_set_compat_path(p2);
    check(board_id() == BOARD_RW20, "B3 new path drops the cache");
    check(strcmp(board_name(BOARD_RW20), "rw20") == 0 && strcmp(board_name(BOARD_RPI4), "rpi4") == 0 &&
          strcmp(board_name(BOARD_UNKNOWN), "unknown") == 0, "B4 names");

    /* C */
    board_set_compat_path("/nonexistent/compatible");
    check(board_id() == BOARD_UNKNOWN, "C1 unreadable is unknown");
    write_bytes(p1, "vendor,other\0", 13);
    board_set_compat_path(p1);
    check(board_id() == BOARD_UNKNOWN, "C2 unrecognised is unknown");

    /* D */
    check(board_profile() == BOARD_RW20, "D1 unknown runs rw20 defaults");
    write_bytes(p1, "raspberrypi,400\0", 16);
    board_set_compat_path(p1);
    check(board_profile() == BOARD_RPI4, "D2 rpi4 profile");
    write_bytes(p1, "raspberrypi,3-model-b\0brcm,bcm2837\0", 34);
    board_set_compat_path(p1);
    check(board_id() == BOARD_RPI3 && board_profile() == BOARD_RPI4, "D3 pi 3 runs the rpi4 profile");
    check(strcmp(board_name(BOARD_RPI3), "rpi3") == 0, "D4 pi 3 name");

    remove(p1);
    remove(p2);
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
