/* apps_page.c — control_panel's Apps page: which launcher tiles are shown.
 *
 * One row per launcher manifest in the grid's directory, read when the page opens (no list
 * of apps lives here).  A tap, Enter or the pad's A toggles SHOWN / HIDDEN and the grid's
 * hidden-apps file (common/hidden_apps.h, no length limit) is written at once; the launcher
 * reads it on every rescan, which happens when this panel exits.  Which grid: the home
 * (APPS_DIR and HIDDEN_APPS_PATH) unless cp_apps_set_grid() named another, as
 * `control_panel apps --grid DIR LIST` does for a folder.  Every manifest is a row, the
 * Control Panel's own included; an app the launcher omits for lack of a touchscreen is not
 * listed.  The global RESET DEFAULTS empties the list, so every app comes back.
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "../common/common.h"
#include "../common/list_view.h"
#include "../common/hidden_apps.h"
#include "../common/app_manifest.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define APPS_DIR   "/opt/arca/apps"
#define MAX_ROWS   48
#define ROW_H      36

typedef struct { char stem[64]; char name[64]; } AppRow;

static AppRow  rows[MAX_ROWS];
static int     n_rows;
static char   *hidden;                   /* the saved list, as last read or written (heap) */
static const char *grid_dir  = APPS_DIR;
static const char *grid_list = HIDDEN_APPS_PATH;

void cp_apps_set_grid(const char *dir, const char *list) { grid_dir = dir; grid_list = list; }

static ListView lv;
static bool     lv_ready;
static UiRect   list_rect;
static int      hdr_y;
static bool     prev_touch;

/* ── The manifests ──────────────────────────────────────────────────────── */

static void load_hidden(void) {
    free(hidden);
    hidden = hidden_apps_load(grid_list);   /* NULL (no memory) reads as the empty list */
}

static void scan_rows(void) {
    n_rows = 0;
    bool has_touch = cp_caps().touch;
    DIR *d = opendir(grid_dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && n_rows < MAX_ROWS) {
        AppRow r;
        AppManifest m;
        char path[512];
        if (!hidden_apps_stem(e->d_name, r.stem, sizeof r.stem)) continue;
        snprintf(path, sizeof path, "%s/%s", grid_dir, e->d_name);
        if (app_manifest_load(path, &m) != 0 || !hidden_apps_listed(r.stem, m.needs_touch, has_touch)) continue;
        snprintf(r.name, sizeof r.name, "%s", m.name);
        rows[n_rows++] = r;
    }
    closedir(d);
    for (int i = 1; i < n_rows; i++)            /* by display name, as the launcher sorts */
        for (int j = i; j > 0 && strcasecmp(rows[j - 1].name, rows[j].name) > 0; j--) {
            AppRow t = rows[j]; rows[j] = rows[j - 1]; rows[j - 1] = t;
        }
}

/* ── The list source ────────────────────────────────────────────────────── */

static int src_count(void *ctx) { (void)ctx; return n_rows; }

static void src_row(void *ctx, int i, LvRow *out) {
    (void)ctx;
    if (i < 0 || i >= n_rows) return;
    bool h = hidden_apps_has(hidden, rows[i].stem);
    out->title = rows[i].name;
    out->detail = h ? "HIDDEN" : "SHOWN";
    out->glyph = LV_GLYPH_BLANK;
    out->flags = h ? LV_ROW_DIM : 0;
}

/* ── Page contract ──────────────────────────────────────────────────────── */

static void apps_load(const Config *cfg) { (void)cfg; }

static void apps_layout(void) {
    if (lv_ready) { lv_free(&lv); lv_ready = false; }
    hdr_y = CONTENT_Y + CONTENT_TOP_GAP;
    int y = hdr_y + 26;
    int h = SCREEN_SAFE_BOTTOM - 2 - y;
    list_rect = (UiRect){ CONTENT_LEFT, y, CONTENT_WIDTH - fb_ui_pc(LV_ARROW_COL), h };
    lv_init(&lv, (LvSource){ src_count, src_row, NULL }, list_rect, ROW_H);
    lv.jump_activates = true;   /* pad A activates a row, like X / Enter */
    lv.page_arrows = true;
    lv.active = true;   /* until the panel says otherwise (list_look) */
    lv_ready = true;
    printf("control_panel: apps stack list=%dx%d rows=%d visible=%d\n",
           list_rect.w, list_rect.h, n_rows, lv_visible_rows(&lv));
}

static void apps_enter(void) {
    load_hidden();
    scan_rows();
    if (lv_ready) lv_reset(&lv);
    prev_touch = false;
}

static void apps_draw(Framebuffer *fb) {
    draw_section_header(fb, hdr_y, "LAUNCHER TILES");
    if (!lv_ready) return;
    lv_sync(&lv);
    lv_draw(fb, &lv, "NO APPS");
}

/* Flips row i and saves.  The file is re-read first so an entry another writer
 * added is kept. */
static CpPageResult toggle(Config *cfg, int i) {
    (void)cfg;
    char *disk = hidden_apps_load(grid_list);
    char *list = disk ? hidden_apps_with(disk, rows[i].stem, !hidden_apps_has(disk, rows[i].stem)) : NULL;
    free(disk);
    if (!list || hidden_apps_save(grid_list, list) != 0) {
        fprintf(stderr, "control_panel: %s save failed\n", grid_list);
        free(list);
        cp_status("APPS SAVE FAILED", false);
        return CP_PAGE_REDRAW;
    }
    free(hidden);
    hidden = list;
    return CP_PAGE_REDRAW;
}

/* RESET DEFAULTS: every app comes back.  The list is its own file, so the
 * cleared arca_config.conf does not carry it. */
static void apps_reset_defaults(Config *cfg) {
    (void)cfg;
    if (hidden_apps_save(grid_list, "") != 0)
        fprintf(stderr, "control_panel: cannot remove %s\n", grid_list);
    free(hidden);
    hidden = NULL;
}

static CpPageResult apps_input(Config *cfg, int tx, int ty, bool touching, uint32_t now) {
    if (!lv_ready) return CP_PAGE_IDLE;
    CpPageResult act = CP_PAGE_IDLE;
    TouchState ts = { tx, ty, touching && !prev_touch, !touching && prev_touch, touching };
    prev_touch = touching;
    /* The list owns its cursor, scroll, drag, fling and the pad's keys (cp_list_keys()). */
    LvEvent e = lv_input(&lv, &ts, cp_list_keys(), now);
    if (e != LV_EV_NONE) act = CP_PAGE_REDRAW;
    if ((e == LV_EV_TAP || e == LV_EV_ACTIVATE) && lv.cursor >= 0 && lv.cursor < n_rows)
        return toggle(cfg, lv.cursor);
    return act;
}

/* The list is ONE focus target: the ListView owns the cursor, so the pad's
 * arrows scroll it (cp_page.h CpPage.list).  The page arrows are the list's own (page_arrows), touch-only:
 * the pad has the list's own keys.  An empty list has nothing to focus. */
static int apps_focusables(UiRect *out, int max) {
    if (!lv_ready || lv.count <= 0 || max < 1) return 0;
    out[0] = list_rect;
    return 1;
}

static ListView *apps_list(int *idx) {
    if (!lv_ready || lv.count <= 0) return NULL;
    *idx = 0;
    return &lv;
}

const CpPage cp_apps_page = {
    .list       = apps_list,
    .name       = "Apps",
    .icon       = "cp_apps",
    .load       = apps_load,
    .layout     = apps_layout,
    .enter      = apps_enter,
    .draw       = apps_draw,
    .input      = apps_input,
    .focusables = apps_focusables,
    .reset_defaults = apps_reset_defaults,
};
