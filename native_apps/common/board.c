/* board.c - see board.h. */
#include "board.h"
#include <stdio.h>
#include <string.h>

#define COMPAT_MAX 1024

typedef struct {
    const char *compatible;
    BoardId     id;
} BoardRow;

static const BoardRow board_table[] = {
    { "ti,omap3-rw20",                BOARD_RW20 },
    { "raspberrypi,4-model-b",        BOARD_RPI4 },
    { "raspberrypi,400",              BOARD_RPI4 },
    { "raspberrypi,4-compute-module", BOARD_RPI4 },
    { "raspberrypi,3-model-b",        BOARD_RPI3 },
    { "raspberrypi,3-model-b-plus",   BOARD_RPI3 },
    { "raspberrypi,3-model-a-plus",   BOARD_RPI3 },
    { "raspberrypi,3-compute-module", BOARD_RPI3 },
};

static const char *compat_path = BOARD_COMPAT_PATH;
static BoardId     cached_id;
static int         cached;

BoardId board_from_compatible(const char *buf, size_t len) {
    size_t off = 0;
    while (buf && off < len) {
        size_t n = strnlen(buf + off, len - off);
        for (size_t i = 0; i < sizeof(board_table) / sizeof(board_table[0]); i++) {
            if (strlen(board_table[i].compatible) == n &&
                memcmp(buf + off, board_table[i].compatible, n) == 0) {
                return board_table[i].id;
            }
        }
        off += n + 1;
    }
    return BOARD_UNKNOWN;
}

BoardId board_id(void) {
    if (cached) {
        return cached_id;
    }
    char buf[COMPAT_MAX];
    size_t len = 0;
    FILE *f = fopen(compat_path, "r");
    if (f) {
        len = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
    }
    buf[len] = '\0';
    cached_id = board_from_compatible(buf, len);
    cached = 1;
    if (cached_id == BOARD_UNKNOWN) {
        if (len == 0) {
            fprintf(stderr, "board: cannot read %s, board unknown\n", compat_path);
        } else {
            fprintf(stderr, "board: unrecognised compatible \"%s\", board unknown\n", buf);
        }
    }
    return cached_id;
}

const char *board_name(BoardId id) {
    switch (id) {
    case BOARD_RW20: return "rw20";
    case BOARD_RPI4: return "rpi4";
    case BOARD_RPI3: return "rpi3";
    default:         return "unknown";
    }
}

BoardId board_profile(void) {
    BoardId id = board_id();
    if (id == BOARD_RPI3) return BOARD_RPI4;    /* same image, same defaults */
    return id == BOARD_UNKNOWN ? BOARD_RW20 : id;
}

void board_set_compat_path(const char *path) {
    compat_path = path ? path : BOARD_COMPAT_PATH;
    cached = 0;
}
