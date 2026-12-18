/* grid_view.h — the view of a launcher grid (normal icons, small icons, list): the setting
 * and the layout arithmetic, pure and header-only so a host test (tests/grid_view_test.c)
 * sees what the device runs.  icon_grid.c draws and hit-tests whatever these numbers say;
 * the home and every folder keep their own choice in GRID_VIEW_FILE beside their hidden list.
 *
 * File: one word, "small" or "list" (a trailing newline is fine).  Normal icons is the
 * absence of the file, as an empty hidden list is: saving NORMAL deletes it.  Anything
 * unreadable or unknown reads as NORMAL.
 */
#ifndef GRID_VIEW_H
#define GRID_VIEW_H

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "hidden_apps.h"

#define GRID_VIEW_FILE "grid_view"

typedef enum { GRID_VIEW_NORMAL = 0, GRID_VIEW_SMALL = 1, GRID_VIEW_LIST = 2, GRID_VIEW_COUNT } GridView;

/* The view after v when the switch is pressed: normal -> small -> list -> normal. */
static inline GridView grid_view_next(GridView v) {
    return (GridView)(((int)v + 1) % GRID_VIEW_COUNT);
}

static inline const char *grid_view_name(GridView v) {
    return v == GRID_VIEW_SMALL ? "small" : v == GRID_VIEW_LIST ? "list" : "normal";
}

/* Text of the file (or NULL) -> view; surrounding blanks ignored, case ignored, unknown = NORMAL. */
static inline GridView grid_view_parse(const char *text) {
    if (!text) return GRID_VIEW_NORMAL;
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') text++;
    if (strncasecmp(text, "small", 5) == 0) return GRID_VIEW_SMALL;
    if (strncasecmp(text, "list", 4) == 0) return GRID_VIEW_LIST;
    return GRID_VIEW_NORMAL;
}

/* The view file beside the hidden list at list_path; false when it does not fit. */
static inline bool grid_view_path(const char *list_path, char *out, size_t cap) {
    const char *slash = list_path ? strrchr(list_path, '/') : NULL;
    size_t dir = slash ? (size_t)(slash - list_path) + 1 : 0;
    if (dir + sizeof GRID_VIEW_FILE > cap) return false;
    memcpy(out, list_path, dir);
    memcpy(out + dir, GRID_VIEW_FILE, sizeof GRID_VIEW_FILE);
    return true;
}

static inline GridView grid_view_load(const char *list_path) {
    char path[512], buf[32] = "";
    if (!grid_view_path(list_path, path, sizeof path)) return GRID_VIEW_NORMAL;
    FILE *f = hidden_apps__open_read(path);
    if (!f) return GRID_VIEW_NORMAL;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = '\0';
    fclose(f);
    return grid_view_parse(buf);
}

/* Temp file + rename; NORMAL deletes the file.  0 on success, -1 on failure (file untouched). */
static inline int grid_view_save(const char *list_path, GridView v) {
    char path[512], tmp[520];
    if (!grid_view_path(list_path, path, sizeof path)) return -1;
    char old[512];
    bool shadow = v == GRID_VIEW_NORMAL && hidden_apps__legacy(path, old, sizeof old);   /* an old-home file would show through */
    if (v == GRID_VIEW_NORMAL && !shadow) return (unlink(path) == 0 || access(path, F_OK) != 0) ? 0 : -1;
    (void)hidden_apps__mkparent(path);
    if ((size_t)snprintf(tmp, sizeof tmp, "%s.tmp", path) >= sizeof tmp) return -1;
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    bool ok = fprintf(f, "%s\n", grid_view_name(v)) > 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok = (fclose(f) == 0) && ok;
    if (!ok || rename(tmp, path) != 0) { unlink(tmp); return -1; }
    return 0;
}

/* ── Layout arithmetic ──────────────────────────────────────────────────────
 * One grid of slots per page, whatever the view: icon_grid.c places slot i at
 * left + (i % cols) * (tile_w + gap_x), top + (i / cols) * (tile_h + gap_y).
 * The block is kept inside the safe width minus a page-flip band on each side
 * (the band is a touch target of its own, so no slot may sit in it). */
typedef struct {
    int cols, rows;
    int tile_w, tile_h;
    int gap_x, gap_y;
    int icon;            /* icon edge in px: 96, 48 or 36 */
} GridViewDims;

#define GRID_VIEW_PAGE_BAND 50   /* = PAGE_EDGE_BAND in icon_grid.c */
#define GRID_VIEW_SMALL_ICON 48
#define GRID_VIEW_LIST_ICON  36

/* `safe_w` the touchable width, `avail_h` the height under the bar less the page-dot band,
 * `portrait` the orientation.  NORMAL reproduces the launcher's fixed 3x2 (2x3) of up to
 * 200x150 with 20 px gaps. */
static inline GridViewDims grid_view_dims(GridView v, bool portrait, int safe_w, int avail_h) {
    GridViewDims d;
    memset(&d, 0, sizeof d);
    if (v == GRID_VIEW_NORMAL) {
        d.cols = portrait ? 2 : 3;
        d.rows = portrait ? 3 : 2;
        d.gap_x = d.gap_y = 20;
        int mw = (safe_w - (d.cols - 1) * d.gap_x) / d.cols;
        int mh = (avail_h - (d.rows - 1) * d.gap_y) / d.rows;
        d.tile_w = mw < 200 ? mw : 200;
        d.tile_h = mh < 150 ? mh : 150;
        d.icon = 96;
        return d;
    }
    int block_w = safe_w - 2 * GRID_VIEW_PAGE_BAND;
    if (v == GRID_VIEW_SMALL) {
        d.icon = GRID_VIEW_SMALL_ICON;
        d.gap_x = d.gap_y = 12;
        d.tile_w = 112;
        d.tile_h = 94;          /* 6 + icon + 8 + two label lines (30) */
    } else {
        d.icon = GRID_VIEW_LIST_ICON;
        d.gap_x = 0;
        d.gap_y = 6;
        d.tile_w = block_w < 560 ? block_w : 560;
        d.tile_h = 48;
    }
    d.cols = (block_w + d.gap_x) / (d.tile_w + d.gap_x);
    if (d.cols < 1) d.cols = 1;
    if (v == GRID_VIEW_SMALL && d.cols > 6) d.cols = 6;
    if (v == GRID_VIEW_LIST) d.cols = 1;
    d.rows = (avail_h + d.gap_y) / (d.tile_h + d.gap_y);
    if (d.rows < 1) d.rows = 1;
    return d;
}

#endif
