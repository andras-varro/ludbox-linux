/* grid_menu.h — the decisions behind the tile menu, one set for the home launcher and
 * every folder (Wine Cellar).  Pure and header-only so a host test (tests/grid_menu_test.c)
 * sees what the device runs.
 *
 * The menu: Start, Hide, Move, "Game settings..." (a manifest with settings=), "Show/hide apps...";
 * no Cancel (a tap outside closes it).  Touch or mouse held on a tile
 * opens it; on the pad or keyboard the launch key acts on RELEASE and held
 * GRID_HOLD_MS opens it.  "Show/hide apps..." runs the Control Panel's Apps page for
 * this grid as a child (`control_panel apps --grid DIR LIST`) and the grid rescans when
 * it exits.
 */
#ifndef GRID_MENU_H
#define GRID_MENU_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "hidden_apps.h"

#define GRID_HOLD_MS 600

/* ── The launch key: release launches, a hold opens the menu ───────────────── */

typedef struct { bool armed; uint32_t since; } GridKey;
typedef enum { GRID_KEY_NONE, GRID_KEY_LAUNCH, GRID_KEY_MENU } GridKeyEv;

/* One frame: `pressed` the key went down this frame, `held` it is down now. */
static inline GridKeyEv grid_key_step(GridKey *k, bool pressed, bool held, uint32_t now) {
    if (pressed) {
        k->armed = true;
        k->since = now;
        return GRID_KEY_NONE;
    }
    if (!k->armed) return GRID_KEY_NONE;
    if (!held) {
        k->armed = false;
        return GRID_KEY_LAUNCH;
    }
    if (now - k->since >= GRID_HOLD_MS) {
        k->armed = false;
        return GRID_KEY_MENU;
    }
    return GRID_KEY_NONE;
}

/* ── Move mode ──────────────────────────────────────────────────────────────── */

/* The tile index after moving idx by delta places (-1 / +1 in reading order, -cols / +cols a row);
 * idx itself when that would leave 0..count-1, so a key at an edge does nothing. */
static inline int grid_menu_move_to(int idx, int count, int delta) {
    int to = idx + delta;
    return (idx < 0 || idx >= count || to < 0 || to >= count) ? idx : to;
}

/* ── Command line: `control_panel apps --grid DIR LIST` ────────────────────── */

/* Finds "--grid DIR LIST" anywhere in argv.  true with *dir and *list set; false when absent
 * or incomplete (then both are untouched). */
static inline bool grid_args_parse(int argc, char *const argv[], const char **dir, const char **list) {
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--grid") != 0) continue;
        if (i + 2 >= argc || argv[i + 1][0] != '/' || argv[i + 2][0] != '/') return false;
        *dir = argv[i + 1];
        *list = argv[i + 2];
        return true;
    }
    return false;
}

#endif
