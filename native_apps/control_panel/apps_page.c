/* apps_page.c — control_panel's Apps page: which launcher tiles are shown.
 *
 * One row per launcher manifest in the grid's directory, read when the page opens (no list
 * of apps lives here).  A tap, Enter or the pad's A toggles SHOWN / HIDDEN and the grid's
 * hidden-apps file (common/hidden_apps.h, no length limit) is written at once; the launcher
 * reads it on every rescan, which happens when this panel exits.  Which grid: the home
 * (APPS_DIR and HIDDEN_APPS_PATH) unless cp_apps_set_grid() named another, as
 * `control_panel apps --grid DIR LIST` does for a folder.  Every manifest is a row, the
 * Control Panel's own included; an app the launcher omits for lack of a touchscreen is not
 * listed.  Rows are in the grid's tile order (hidden_apps.h app_order_*: the order list beside the
 * hidden list, else pinned then name); MOVE UP / MOVE DOWN swap the cursor row with its neighbour and
 * write the whole order at once.  HIDE HIDDEN (key apps_hide_hidden) leaves hidden rows out of the
 * list, so a move acts on the rows shown and hidden rows keep their place.  The global RESET DEFAULTS
 * empties the hidden list and deletes the order list, so every app comes back in the default order.
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "../common/common.h"
#include "../common/list_view.h"
#include "../common/hidden_apps.h"
#include "../common/app_manifest.h"

#include <dirent.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define APPS_DIR   "/opt/arca/apps"
#define MAX_ROWS   48
#define ROW_H      36
#define BTN_H      40
#define TOG_H      32
#define HIDE_KEY   "apps_hide_hidden"

typedef struct { char stem[64]; char name[64]; bool pinned; } AppRow;

static AppRow  rows[MAX_ROWS];
static int     n_rows;
static int     vis[MAX_ROWS];            /* the rows the list shows: indices into rows[] */
static int     n_vis;
static bool    hide_hidden;
static ToggleSwitch hide_tog;
static Button  btn_up, btn_down;
static int     tog_y, btn_y;
static char   *hidden;                   /* the saved list, as last read or written (heap) */
static const char *grid_dir  = APPS_DIR;
static const char *grid_list = HIDDEN_APPS_PATH;
static char order_file[512] = "/opt/games/" APP_ORDER_FILE;

void cp_apps_set_grid(const char *dir, const char *list) {
    grid_dir = dir;
    grid_list = list;
    if (!app_order_path(list, order_file, sizeof order_file)) order_file[0] = '\0';
}

static ListView lv;
static bool     lv_ready;
static bool     row_armed;      /* the user has chosen the cursor row (lv_reset leaves it on row 0 unchosen) */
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
        r.pinned = m.pinned;
        rows[n_rows++] = r;
    }
    closedir(d);
    for (int i = 1; i < n_rows; i++)            /* the launcher's default: pinned first, then by display name */
        for (int j = i; j > 0; j--) {
            const AppRow *p = &rows[j - 1], *q = &rows[j];
            bool before = q->pinned != p->pinned ? q->pinned : strcasecmp(q->name, p->name) < 0;
            if (!before) break;
            AppRow t = rows[j]; rows[j] = rows[j - 1]; rows[j - 1] = t;
        }
    char *order = hidden_apps_load(order_file);   /* then the order list's stems first, as the launcher does */
    if (order) app_order_sort(rows, (size_t)n_rows, sizeof rows[0], offsetof(AppRow, stem), order);
    free(order);
}

/* The rows the list shows: all of them, or without the hidden ones. */
static void build_vis(void) {
    n_vis = 0;
    for (int i = 0; i < n_rows; i++)
        if (!hide_hidden || !hidden_apps_has(hidden, rows[i].stem)) vis[n_vis++] = i;
}

/* ── The list source ────────────────────────────────────────────────────── */

static int src_count(void *ctx) { (void)ctx; return n_vis; }

static void src_row(void *ctx, int i, LvRow *out) {
    (void)ctx;
    if (i < 0 || i >= n_vis) return;
    const AppRow *r = &rows[vis[i]];
    bool h = hidden_apps_has(hidden, r->stem);
    out->title = r->name;
    out->detail = h ? "HIDDEN" : "SHOWN";
    out->glyph = LV_GLYPH_BLANK;
    out->flags = h ? LV_ROW_DIM : 0;
}

/* ── Page contract ──────────────────────────────────────────────────────── */

static void apps_load(const Config *cfg) { hide_hidden = config_get_bool(cfg, HIDE_KEY, false); }

static void apps_layout(void) {
    if (lv_ready) { lv_free(&lv); lv_ready = false; }
    hdr_y = CONTENT_Y + CONTENT_TOP_GAP;
    int y = hdr_y + 26;
    btn_y = SCREEN_SAFE_BOTTOM - BTN_H - 2;
    tog_y = btn_y - TOG_H - 4;
    int h = tog_y - 4 - y;
    list_rect = (UiRect){ CONTENT_LEFT, y, CONTENT_WIDTH - fb_ui_pc(LV_ARROW_COL), h };
    lv_init(&lv, (LvSource){ src_count, src_row, NULL }, list_rect, ROW_H);
    lv.jump_activates = true;   /* pad A activates a row, like X / Enter */
    lv.page_arrows = true;
    lv.active = true;   /* until the panel says otherwise (list_look) */
    lv_ready = true;
    int bw = (CONTENT_WIDTH - 10) / 2;
    button_init_full(&btn_up, CONTENT_LEFT, btn_y, bw, BTN_H, "MOVE UP", RGB(0, 90, 150), COLOR_WHITE,
                     BTN_COLOR_HIGHLIGHT, 2);
    button_init_full(&btn_down, CONTENT_LEFT + bw + 10, btn_y, bw, BTN_H, "MOVE DOWN", RGB(0, 90, 150),
                     COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    toggle_init(&hide_tog, CONTENT_LEFT + 5, tog_y + 2, 60, 28, "HIDE HIDDEN", hide_hidden);
    printf("control_panel: apps stack list=%dx%d rows=%d visible=%d\n",
           list_rect.w, list_rect.h, n_vis, lv_visible_rows(&lv));
}

static void apps_enter(void) {
    load_hidden();
    scan_rows();
    build_vis();
    if (lv_ready) lv_reset(&lv);
    prev_touch = false;
    row_armed = false;
}

static void apps_draw(Framebuffer *fb) {
    draw_section_header(fb, hdr_y, "LAUNCHER TILES");
    if (!lv_ready) return;
    lv_sync(&lv);
    lv_draw(fb, &lv, "NO APPS");
    hide_tog.state = hide_hidden;
    toggle_draw(fb, &hide_tog);
    int c = lv.cursor;
    btn_up.disabled = c <= 0 || c >= n_vis;
    btn_down.disabled = c < 0 || c >= n_vis - 1;
    button_draw(fb, &btn_up);
    button_draw(fb, &btn_down);
}

/* Flips row i (an index into rows[]) and saves.  The file is re-read first so an entry another
 * writer added is kept. */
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
    int keep = lv.cursor;
    build_vis();                                /* a row just hidden leaves a HIDE HIDDEN list */
    lv_sync(&lv);
    lv_move_to(&lv, keep < n_vis ? keep : n_vis - 1);
    return CP_PAGE_REDRAW;
}

/* HIDE HIDDEN: persisted to the file alone (a whole-file save of the shared cfg would persist
 * what other pages hold unsaved), and kept in cfg so a later SAVE agrees. */
static void persist_hide(Config *cfg) {
    config_set_bool(cfg, HIDE_KEY, hide_hidden);
    Config disk;
    config_init(&disk);
    config_load(&disk);
    config_set_bool(&disk, HIDE_KEY, hide_hidden);
    if (config_save(&disk) != 0) fprintf(stderr, "control_panel: apps setting save failed\n");
}

/* Swaps the cursor row with its shown neighbour (dir -1 up, +1 down) and writes the whole order;
 * hidden rows between the two keep their place.  Entries of the file that match no row are kept,
 * after the rows. */
static CpPageResult move_row(int dir) {
    row_armed = true;
    int c = lv.cursor, d = c + dir;
    if (c < 0 || c >= n_vis || d < 0 || d >= n_vis) return CP_PAGE_IDLE;
    AppRow t = rows[vis[c]]; rows[vis[c]] = rows[vis[d]]; rows[vis[d]] = t;
    char *disk = hidden_apps_load(order_file);
    char *list = calloc(1, 1);
    for (int i = 0; list && i < n_rows; i++) {
        char *n = hidden_apps_with(list, rows[i].stem, true);
        free(list);
        list = n;
    }
    size_t pos = 0, n;
    const char *s;
    while (list && disk && hidden_apps__next(disk, &pos, &s, &n)) {
        char stem[128];
        if (n >= sizeof stem) continue;
        memcpy(stem, s, n);
        stem[n] = '\0';
        char *g = hidden_apps_with(list, stem, true);   /* a duplicate is dropped */
        if (g) { free(list); list = g; }
    }
    free(disk);
    if (!list || hidden_apps_save(order_file, list) != 0) {
        fprintf(stderr, "control_panel: %s save failed\n", order_file);
        cp_status("ORDER SAVE FAILED", false);
    }
    free(list);
    lv_move_to(&lv, d);
    return CP_PAGE_REDRAW;
}

/* RESET DEFAULTS: every app comes back, in the default order, and HIDE HIDDEN is off (the cleared
 * arca_config.conf carries the key's removal).  Each list is its own file, so neither is
 * carried by that file. */
static void apps_reset_defaults(Config *cfg) {
    hide_hidden = config_get_bool(cfg, HIDE_KEY, false);
    if (hidden_apps_save(grid_list, "") != 0)
        fprintf(stderr, "control_panel: cannot remove %s\n", grid_list);
    if (hidden_apps_save(order_file, "") != 0)
        fprintf(stderr, "control_panel: cannot remove %s\n", order_file);
    free(hidden);
    hidden = NULL;
}

static CpPageResult apps_input(Config *cfg, int tx, int ty, bool touching, uint32_t now) {
    if (!lv_ready) return CP_PAGE_IDLE;
    CpPageResult act = CP_PAGE_IDLE;
    TouchState ts = { tx, ty, touching && !prev_touch, !touching && prev_touch, touching };
    prev_touch = touching;
    hide_tog.state = hide_hidden;
    if (toggle_check_press(&hide_tog, tx, ty, touching, now)) {
        hide_hidden = hide_tog.state;
        persist_hide(cfg);
        build_vis();
        lv_reset(&lv);
        row_armed = false;
        return CP_PAGE_REDRAW;
    }
    if (button_update(&btn_up, tx, ty, touching, now)) return move_row(-1);
    if (button_update(&btn_down, tx, ty, touching, now)) return move_row(1);
    /* The list owns its cursor, scroll, drag, fling and the pad's keys (cp_list_keys()). */
    LvEvent e = lv_input(&lv, &ts, cp_list_keys(), now);
    if (e != LV_EV_NONE) act = CP_PAGE_REDRAW;
    /* A tap only selects; the toggle is ACTIVATE (second tap on the cursor row, Enter, pad A).  A
     * fresh list has its cursor on row 0 unchosen, so a first touch tap there reads as ACTIVATE:
     * it selects instead. */
    bool touch_act = ts.released && e == LV_EV_ACTIVATE && !row_armed;
    if (e != LV_EV_NONE) row_armed = true;
    if (e == LV_EV_ACTIVATE && !touch_act && lv.cursor >= 0 && lv.cursor < n_vis)
        return toggle(cfg, vis[lv.cursor]);
    return act;
}

/* The list is ONE focus target: the ListView owns the cursor, so the pad's arrows scroll it
 * (cp_page.h CpPage.list); the toggle and the two buttons follow it.  The page arrows are the
 * list's own (page_arrows), touch-only.  An empty list has nothing to focus, but the toggle stays
 * (it is what refills the list). */
static int apps_focusables(UiRect *out, int max) {
    if (!lv_ready) return 0;
    int n = 0;
    if (lv.count > 0 && max >= 1) out[n++] = list_rect;
    n = focus_add_toggle(out, n, max, &hide_tog);
    if (lv.count > 0) {
        n = focus_add_button(out, n, max, &btn_up);
        n = focus_add_button(out, n, max, &btn_down);
    }
    return n;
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
