/* board.h - which board this is, read from the device tree.
 *
 * /proc/device-tree/compatible is a list of NUL-separated strings, most
 * specific first.  The first string that names a known board decides:
 *
 *   ti,omap3-rw20                                              rw20
 *   raspberrypi,4-model-b, raspberrypi,400,
 *   raspberrypi,4-compute-module                               rpi4
 *   anything else, or unreadable                               BOARD_UNKNOWN
 *
 * The shell twin is the board helper under lib/. Per-board defaults (bezel,
 * audio devices, LED and backlight nodes) hang off board_profile() so a board
 * is a row in a table in the module that owns the default, not a literal. */
#ifndef BOARD_H
#define BOARD_H

#include <stddef.h>

typedef enum {
    BOARD_UNKNOWN = 0,
    BOARD_RW20,
    BOARD_RPI4
} BoardId;

#define BOARD_COMPAT_PATH "/proc/device-tree/compatible"

/* Pure: classify the bytes of a compatible property (NUL-separated list). */
BoardId board_from_compatible(const char *buf, size_t len);

/* The running board; read once and cached.  BOARD_UNKNOWN is reported on
 * stderr once, with the reason (unreadable, or the first string seen). */
BoardId board_id(void);

/* "rw20", "rpi4" or "unknown". */
const char *board_name(BoardId id);

/* The board whose defaults apply.  An unknown board has no defaults of its
 * own: it runs the rw20 ones (what a host build and an emulator have always
 * got), and board_id() has already said so on stderr. */
BoardId board_profile(void);

/* Point the reader at another file and drop the cache; NULL restores
 * BOARD_COMPAT_PATH.  For host tests. */
void board_set_compat_path(const char *path);

#endif
