/* apps_page.c — control_panel's Apps page: which launcher tiles are shown.
 *
 * One row per tile of the grid's TileSet (common/tile_set.h: the manifests of the grid's directory,
 * read when the page opens; the rules, pinned rows hideable included, are in that header).  A tap,
 * Enter or the pad's A toggles SHOWN / HIDDEN and the grid's hidden-apps file is written at once;
 * the launcher reads it on every rescan, which happens when this panel exits.  Which grid: the home
 * (APPS_DIR and HIDDEN_APPS_PATH) unless cp_apps_set_grid() named another, as
 * `control_panel apps --grid DIR LIST` does for a folder.  Every manifest is a row, the
 * Control Panel's own included; an app the launcher omits for lack of a touchscreen is not
 * listed.  Rows are in the grid's tile order; MOVE UP / MOVE DOWN swap the cursor row with its
 * neighbour and write the whole order at once.  HIDE HIDDEN (key apps_hide_hidden) leaves hidden
 * rows out of the list, so a move acts on the rows shown and hidden rows keep their place.  The
 * global RESET DEFAULTS empties the hidden list and the order list, so every app comes back in the
 * default order.  REMOVE deletes a shortcut (shortcut.h: manifest shortcut=yes) and is disabled on a built-in tile;
 * RENAME (keyboard) and ICON... (full-screen icon picker) edit one and show only on a shortcut row.
 * Tab / RB walk the bar, the list and the controls (CpPage.pane_split, cp_pane.h).
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "../common/common.h"
#include "../common/list_view.h"
#include "../common/tile_set.h"
#include "../common/tile_remove.h"
#include "../common/grid_view.h"
#include "../common/shortcut.h"
#include "../common/keyboard.h"
#include "../common/icon_grid.h"
#include "../common/top_bar.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <string.h>

#define APPS_DIR   "/opt/arca/apps"
#define MAX_ROWS   TILE_SET_MAX
#define ROW_H      36
#define BTN_H      40
#define TOG_H      32
#define HIDE_KEY   "apps_hide_hidden"
#define ICON_DIR   "/opt/arca/icons/retro"

static TileSet ts_set;                   /* every tile of the grid, hidden ones included */
static bool    ts_ready;
static int     vis[MAX_ROWS];            /* the rows the list shows: indices into ts_set.t[] */
static int     n_vis;
static bool    hide_hidden;
static ToggleSwitch hide_tog;
static Button  btn_up, btn_down, btn_rm;
static Button  btn_view;                 /* VIEW: the grid's NORMAL / SMALL / LIST (grid_view.h), written at once */
static Button  btn_ren, btn_icon;       /* RENAME and ICON...: a shortcut row only (shortcut.h), neither shown on a built-in tile */
static bool    rename_queued, icon_queued;   /* input() asked for the keyboard / the icon picker: run_fullscreen takes it */
static GridView view_now;
static int     tog_y, btn_y;
static const char *grid_dir  = APPS_DIR;
static const char *grid_list = NULL;   /* NULL = the home list, resolved at first use */
static bool cp_mode;                     /* CONTROL PANEL SETTINGS: the rows are the Control Panel home tiles, the list CP_TILES_LIST */

/* The list file in force, and a directory for it that exists before any save (CP_TILES_DIR is ours). */
static const char *list_path(void) { return cp_mode ? CP_TILES_LIST : grid_list ? grid_list : hidden_apps_default_path(); }
static void ensure_dir(void) { if (cp_mode) (void)arca_mkdirs(CP_TILES_DIR); }

void cp_apps_set_grid(const char *dir, const char *list) {
    grid_dir = dir;
    grid_list = list;
}

static ListView lv;
static bool     lv_ready;
static bool     row_armed;      /* the user has chosen the cursor row (lv_reset leaves it on row 0 unchosen) */
static UiRect   list_rect;
static int      hdr_y;
static bool     prev_touch;

/* ── The tiles ──────────────────────────────────────────────────────────── */

static void scan_rows(void) {
    if (ts_ready) tile_set_free(&ts_set);
    tile_set_init(&ts_set, list_path());
    ts_ready = true;
    if (cp_mode) cp_home_tiles(&ts_set);
    else if (strcmp(grid_dir, APPS_DIR) == 0) tile_set_scan_merged(&ts_set, grid_dir, arca_plauncher_path("apps"), cp_caps().touch);
    else tile_set_scan(&ts_set, grid_dir, cp_caps().touch);
    tile_set_compose(&ts_set);
}

/* The rows the list shows: all of them, or without the hidden ones. */
static void build_vis(void) {
    n_vis = 0;
    for (int i = 0; i < ts_set.n; i++)
        if (!hide_hidden || !ts_set.t[i].hidden) vis[n_vis++] = i;
}

/* ── The list source ────────────────────────────────────────────────────── */

static int src_count(void *ctx) { (void)ctx; return n_vis; }

static void src_row(void *ctx, int i, LvRow *out) {
    (void)ctx;
    if (i < 0 || i >= n_vis) return;
    const Tile *r = &ts_set.t[vis[i]];
    out->title = r->m.name;
    out->detail = r->hidden ? "HIDDEN" : "SHOWN";
    out->glyph = LV_GLYPH_BLANK;
    out->flags = r->hidden ? LV_ROW_DIM : 0;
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
    int bw = (CONTENT_WIDTH - 20) / 3;
    button_init_full(&btn_up, CONTENT_LEFT, btn_y, bw, BTN_H, "MOVE UP", RGB(0, 90, 150), COLOR_WHITE,
                     BTN_COLOR_HIGHLIGHT, 2);
    button_init_full(&btn_down, CONTENT_LEFT + bw + 10, btn_y, bw, BTN_H, "MOVE DOWN", RGB(0, 90, 150),
                     COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    button_init_full(&btn_rm, CONTENT_LEFT + 2 * (bw + 10), btn_y, bw, BTN_H, "REMOVE", RGB(160, 90, 0),
                     COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    toggle_init(&hide_tog, CONTENT_LEFT + 5, tog_y + 2, 60, 28, "HIDE HIDDEN", hide_hidden);
    button_init_full(&btn_view, CONTENT_LEFT + CONTENT_WIDTH - 230, tog_y + 1, 230 - fb_ui_pc(LV_ARROW_COL), TOG_H - 2,
                     "VIEW", RGB(0, 90, 150), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    int vx = CONTENT_LEFT + CONTENT_WIDTH - 230, bx = CONTENT_LEFT + 170, bw2 = (vx - bx - 10) / 2;
    button_init_full(&btn_ren, bx, tog_y + 1, bw2, TOG_H - 2, "RENAME", RGB(0, 90, 150), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    button_init_full(&btn_icon, bx + bw2 + 10, tog_y + 1, bw2, TOG_H - 2, "ICON...", RGB(0, 90, 150), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    printf("control_panel: apps stack list=%dx%d rows=%d visible=%d\n",
           list_rect.w, list_rect.h, n_vis, lv_visible_rows(&lv));
}

static void enter_mode(bool cp) {
    cp_mode = cp;
    view_now = grid_view_load(list_path());
    scan_rows();
    build_vis();
    if (lv_ready) lv_reset(&lv);
    prev_touch = false;
    row_armed = false;
}

static void apps_enter(void) { enter_mode(false); }
static void cpset_enter(void) { enter_mode(true); }

/* RENAME and ICON... belong to a shortcut row (the REMOVE rule); a built-in tile shows neither. */
static bool cursor_is_shortcut(void) {
    int c = lv_ready ? lv.cursor : -1;
    return c >= 0 && c < n_vis && tile_set_can_remove(&ts_set, vis[c]);
}

/* Re-reads the tiles after a manifest edit and keeps the cursor on the same row. */
static void rescan_keep(void) {
    int keep = lv.cursor;
    scan_rows();
    build_vis();
    lv_sync(&lv);
    lv_move_to(&lv, keep < n_vis ? keep : n_vis - 1);
}

/* ICON...: a full-screen picker on the shared icon grid (icon_grid.h).  One tile per pickable icon
 * (shortcut_icon_list), its preview above its label.  Tap, Enter or pad A picks and writes it at
 * once; Esc, pad B, the CANCEL button or Back leave the icon as it was. */
static int pick_icon(Framebuffer *fb, TouchInput *touch, const ShortcutIcon *ic, int n, int cur) {
    static uint32_t *prev[SHORTCUT_ICON_MAX];
    IconGrid g;
    icon_grid_layout(&g, fb, 48, "control_panel icon picker");
    for (int i = 0; i < n; i++) prev[i] = ic[i].path[0] ? icon_grid_load_icon(ic[i].path) : NULL;
    Button cancel;
    button_init_full(&cancel, SCREEN_SAFE_RIGHT - 150, SCREEN_SAFE_TOP + 4, 150, 36, "CANCEL", RGB(160, 90, 0),
                     COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    IconGridTouch it;
    memset(&it, 0, sizeof it);
    GamepadManager *gm = cp_gamepad();
    int sel = cur >= 0 ? cur : 0, page = sel / g.per_page, result = -1;
    bool shown = false, held[BTN_ID_COUNT] = { false };
    for (bool done = false; !done; ) {
        int pages = icon_grid_pages(&g, n);
        fb_clear(fb, COLOR_BLACK);
        fb_draw_text(fb, SCREEN_SAFE_LEFT, SCREEN_SAFE_TOP + 10, "PICK AN ICON", COLOR_WHITE, 3);
        button_draw(fb, &cancel);
        int start = page * g.per_page, on = n - start > g.per_page ? g.per_page : n - start;
        for (int i = 0; i < on; i++) {
            int x, y;
            icon_grid_tile_xy(&g, i, &x, &y);
            icon_grid_draw_tile(fb, &g, x, y, ic[start + i].label, prev[start + i],
                                icon_grid_letter_color(ic[start + i].label), shown && start + i == sel);
        }
        icon_grid_draw_paging(fb, &g, page, pages);
        fb_swap(fb);
        ui_frame_service();
        touch_poll(touch);
        TouchState ts = touch_get_state(touch);
        InputState in;
        memset(&in, 0, sizeof in);
        if (gm) { gamepad_tick(gm, get_time_ms()); gamepad_poll(gm, &in, 0, 0, false); }   /* hot-plug, as keyboard.c */
        bool edge[BTN_ID_COUNT];
        for (int b = 0; b < BTN_ID_COUNT; b++) {
            bool h = in.buttons[b].held || in.buttons[b].pressed;
            edge[b] = h && !held[b];
            held[b] = h;
        }
        if (ts.pressed && button_is_touched(&cancel, ts.x, ts.y)) break;
        int r = icon_grid_touch(&it, &g, n, &page, &ts, -1);
        if (r >= 0 && r < n) { result = r; break; }
        int dir = icon_grid_focus_dir(edge[BTN_ID_UP], edge[BTN_ID_DOWN], edge[BTN_ID_LEFT], edge[BTN_ID_RIGHT]);
        if (edge[BTN_ID_BACK]) break;
        if (dir >= 0) {
            if (!shown) shown = true;        /* the first arrow only shows the ring */
            else {
                int next = icon_grid_nav(&g, n, sel, (UiDir)dir, false);
                if (next >= 0 && next < n) { sel = next; page = sel / g.per_page; }
            }
        } else if (edge[BTN_ID_JUMP] || edge[BTN_ID_ACTION] || edge[BTN_ID_PAUSE]) {
            result = sel;
            break;
        }
        usleep(FRAME_DELAY_ACTIVE_US);
    }
    for (int i = 0; i < n; i++) free(prev[i]);
    return result;
}

static void apps_run_fullscreen(Framebuffer *fb, TouchInput *touch) {
    bool ren = rename_queued, ico = icon_queued;
    rename_queued = icon_queued = false;
    if ((!ren && !ico) || !cursor_is_shortcut()) return;
    const Tile *t = &ts_set.t[vis[lv.cursor]];
    char buf[40], stem[64];
    snprintf(buf, sizeof buf, "%.39s", t->m.name);
    snprintf(stem, sizeof stem, "%s", t->stem);
    if (ico) {
        static ShortcutIcon ic[SHORTCUT_ICON_MAX];
        int n = shortcut_icon_list(ICON_DIR, grid_dir, ic, SHORTCUT_ICON_MAX), cur = -1;
        for (int i = 0; i < n; i++) if (ic[i].path[0] && strcmp(ic[i].path, t->m.icon_path) == 0) cur = i;
        int pick = pick_icon(fb, touch, ic, n, cur);
        if (pick < 0) return;
        if (shortcut_set_icon(grid_dir, stem, ic[pick].path) != 0) { cp_status("ICON NOT CHANGED", false); return; }
        rescan_keep();
        return;
    }
    if (keyboard_enter(fb, touch, cp_gamepad(), "TILE NAME", buf, 39, KB_LAYOUT_FULL) != KB_RESULT_OK) return;
    if (shortcut_rename(grid_dir, stem, buf) != 0) { cp_status("NAME KEPT", false); return; }
    rescan_keep();
}

static void apps_draw(Framebuffer *fb) {
    draw_section_header(fb, hdr_y, "TILE MANAGEMENT");
    if (!lv_ready) return;
    lv_sync(&lv);
    lv_draw(fb, &lv, "NO APPS");
    hide_tog.state = hide_hidden;
    toggle_draw(fb, &hide_tog);
    snprintf(btn_view.text, sizeof btn_view.text, "VIEW: %s",
             view_now == GRID_VIEW_SMALL ? "SMALL" : view_now == GRID_VIEW_LIST ? "LIST" : "NORMAL");
    button_draw(fb, &btn_view);
    int c = lv.cursor;
    btn_up.disabled = c <= 0 || c >= n_vis;
    btn_down.disabled = c < 0 || c >= n_vis - 1;
    btn_rm.disabled = c < 0 || c >= n_vis || !tile_set_can_remove(&ts_set, vis[c]);   /* built-in tiles: hide only */
    button_draw(fb, &btn_up);
    button_draw(fb, &btn_down);
    button_draw(fb, &btn_rm);
    if (cursor_is_shortcut()) { button_draw(fb, &btn_ren); button_draw(fb, &btn_icon); }
}

/* Flips row i (an index into ts_set.t[]) and saves.  tile_set_hide re-reads the file first so an
 * entry another writer added is kept. */
static CpPageResult toggle(Config *cfg, int i) {
    (void)cfg;
    ensure_dir();
    if (tile_set_hide(&ts_set, i, !ts_set.t[i].hidden) != 0) {
        fprintf(stderr, "control_panel: %s save failed\n", list_path());
        cp_status("APPS SAVE FAILED", false);
        return CP_PAGE_REDRAW;
    }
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
    ensure_dir();
    tile_set_swap(&ts_set, vis[c], vis[d]);
    if (tile_set_save_order(&ts_set) != 0) {
        fprintf(stderr, "control_panel: order save failed\n");
        cp_status("ORDER SAVE FAILED", false);
    }
    lv_move_to(&lv, d);
    return CP_PAGE_REDRAW;
}

/* REMOVE: deletes the cursor row's shortcut (manifest, wrapper, icon); only a shortcut can go, a
 * built-in tile is hidden instead (tile_set_can_remove is the rule; the button is disabled otherwise). */
static CpPageResult remove_row(void) {
    row_armed = true;
    int c = lv.cursor;
    if (c < 0 || c >= n_vis || !tile_set_can_remove(&ts_set, vis[c])) return CP_PAGE_IDLE;
    if (tile_set_remove_priv(&ts_set, vis[c]) != 0) {
        cp_status("REMOVE FAILED", false);
        return CP_PAGE_REDRAW;
    }
    build_vis();
    lv_sync(&lv);
    lv_move_to(&lv, c < n_vis ? c : n_vis - 1);
    return CP_PAGE_REDRAW;
}

/* Brings one grid's lists back to the default (hidden list, order list, view file): `list` is the grid's
 * hidden-apps path.  Leaves ts_set on that list. */
static void reset_list(const char *list) {
    if (ts_ready) tile_set_free(&ts_set);
    tile_set_init(&ts_set, list);
    ts_ready = true;
    if (tile_set_reset(&ts_set) != 0)
        fprintf(stderr, "control_panel: cannot remove %s or its order list\n", list);
    tile_set_compose(&ts_set);
    if (grid_view_save(list, GRID_VIEW_NORMAL) != 0) fprintf(stderr, "control_panel: cannot remove the view file beside %s\n", list);
}

/* RESET DEFAULTS: every app comes back, in the default order, and HIDE HIDDEN is off (the cleared
 * arca_config.conf carries the key's removal).  Each list is its own file, so neither is
 * carried by that file. */
static void apps_reset_defaults(Config *cfg) {
    hide_hidden = config_get_bool(cfg, HIDE_KEY, false);
    cp_mode = false;
    reset_list(list_path());
    view_now = GRID_VIEW_NORMAL;
}

/* The Control Panel's own tiles: the global reset shows every applet again, in the default order, in the
 * normal view (the files are removed, so a unit that never used the page is unchanged). */
static void cpset_reset_defaults(Config *cfg) {
    (void)cfg;
    cp_mode = true;
    reset_list(CP_TILES_LIST);
    view_now = GRID_VIEW_NORMAL;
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
    if (button_update(&btn_view, tx, ty, touching, now)) {
        GridView nv = grid_view_next(view_now);
        ensure_dir();
        if (grid_view_save(list_path(), nv) != 0) {
            fprintf(stderr, "control_panel: view save failed\n");
            cp_status("VIEW SAVE FAILED", false);
        } else {
            view_now = nv;
        }
        return CP_PAGE_REDRAW;
    }
    if (cursor_is_shortcut()) {
        if (button_update(&btn_ren, tx, ty, touching, now)) { row_armed = true; rename_queued = true; return CP_PAGE_FULLSCREEN; }
        if (button_update(&btn_icon, tx, ty, touching, now)) { row_armed = true; icon_queued = true; return CP_PAGE_FULLSCREEN; }
    }
    if (button_update(&btn_up, tx, ty, touching, now)) return move_row(-1);
    if (button_update(&btn_down, tx, ty, touching, now)) return move_row(1);
    if (button_update(&btn_rm, tx, ty, touching, now)) return remove_row();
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
    if (cursor_is_shortcut()) {
        n = focus_add_button(out, n, max, &btn_ren);
        n = focus_add_button(out, n, max, &btn_icon);
    }
    n = focus_add_button(out, n, max, &btn_view);
    if (lv.count > 0) {
        n = focus_add_button(out, n, max, &btn_up);
        n = focus_add_button(out, n, max, &btn_down);
        n = focus_add_button(out, n, max, &btn_rm);
    }
    return n;
}

/* Tab / RB panes: the list, then the controls under it (HIDE HIDDEN, RENAME, ICON..., VIEW, MOVE, REMOVE). */
static int apps_pane_split(void) { return lv_ready && lv.count > 0 ? 1 : 0; }

static ListView *apps_list(int *idx) {
    if (!lv_ready || lv.count <= 0) return NULL;
    *idx = 0;
    return &lv;
}

const CpPage cp_apps_page = {
    .list       = apps_list,
    .pane_split = apps_pane_split,
    .run_fullscreen = apps_run_fullscreen,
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

/* CONTROL PANEL SETTINGS: this page's code on the Control Panel's own home tiles (cp_home_tiles()), the
 * list CP_TILES_LIST.  Table tiles have no manifest directory, so REMOVE, RENAME and ICON... stay off
 * (tile_set_can_remove is false for them); VIEW, show / hide, MOVE and the Tab panes are the Apps page's. */
const CpPage cp_cpset_page = {
    .list       = apps_list,
    .pane_split = apps_pane_split,
    .run_fullscreen = apps_run_fullscreen,
    .name       = "Control Panel Settings",
    .icon       = "cp_cpset",
    .load       = apps_load,
    .layout     = apps_layout,
    .enter      = cpset_enter,
    .draw       = apps_draw,
    .input      = apps_input,
    .focusables = apps_focusables,
    .reset_defaults = cpset_reset_defaults,
};
