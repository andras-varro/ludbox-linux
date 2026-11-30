/* apps_page.c — control_panel's Apps page: which launcher tiles are shown.
 *
 * One row per launcher manifest in the apps directory, read when the page opens (no list
 * of apps lives here).  A tap, Enter or the pad's A toggles SHOWN / HIDDEN and
 * the hidden-apps file (common/hidden_apps.h, no length limit) is written at
 * once; app_launcher reads it on every rescan, which happens when this panel
 * exits.  The Control Panel's own manifest is not listed (it could never be
 * hidden), nor is an app the launcher already omits for lack of a touchscreen.
 * The global RESET DEFAULTS deletes the file, so every app comes back.
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "../common/common.h"
#include "../common/list_view.h"
#include "../common/hidden_apps.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define APPS_DIR   "/opt/arca/apps"
#define MAX_ROWS   48
#define ROW_H      36
#define SCROLL_W   44

typedef struct { char stem[64]; char name[64]; } AppRow;

static AppRow  rows[MAX_ROWS];
static int     n_rows;
static char   *hidden;                   /* the saved list, as last read or written (heap) */

static ListView lv;
static bool     lv_ready;
static Button   btn_up, btn_dn;
static UiRect   list_rect;
static int      hdr_y;
static bool     prev_touch;
static int      last_x, last_y;

/* ── The manifests ──────────────────────────────────────────────────────── */

/* name/exec/requires of one manifest; false when the launcher would not make a tile of it. */
static bool read_manifest(const char *path, AppRow *r, bool *needs_touch) {
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[320], exec[256] = "";
    *needs_touch = false;
    r->name[0] = '\0';
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        if (strcmp(line, "name") == 0)          snprintf(r->name, sizeof r->name, "%s", eq + 1);
        else if (strcmp(line, "exec") == 0)     snprintf(exec, sizeof exec, "%s", eq + 1);
        else if (strcmp(line, "requires") == 0) *needs_touch = strstr(eq + 1, "touch") != NULL;
    }
    fclose(f);
    struct stat st;
    return r->name[0] && exec[0] && stat(exec, &st) == 0 && (st.st_mode & S_IXUSR);
}

static void load_hidden(void) {
    free(hidden);
    hidden = hidden_apps_load(HIDDEN_APPS_PATH);   /* NULL (no memory) reads as the empty list */
}

static void scan_rows(void) {
    n_rows = 0;
    bool has_touch = cp_caps().touch;
    DIR *d = opendir(APPS_DIR);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && n_rows < MAX_ROWS) {
        AppRow r;
        bool needs;
        char path[512];
        if (!hidden_apps_stem(e->d_name, r.stem, sizeof r.stem)) continue;
        snprintf(path, sizeof path, "%s/%s", APPS_DIR, e->d_name);
        if (!read_manifest(path, &r, &needs) || !hidden_apps_listed(r.stem, needs, has_touch)) continue;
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
    list_rect = (UiRect){ CONTENT_LEFT, y, CONTENT_WIDTH - SCROLL_W - 6, h };
    int sh = h / 2 - 3;
    if (sh > 44) sh = 44;
    if (sh < 8) sh = 8;
    button_init_full(&btn_up, CONTENT_RIGHT - SCROLL_W, y, SCROLL_W, sh, "UP",
                     RGB(80, 80, 80), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 1);
    button_init_full(&btn_dn, CONTENT_RIGHT - SCROLL_W, y + h - sh, SCROLL_W, sh, "DN",
                     RGB(80, 80, 80), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 1);
    lv_init(&lv, (LvSource){ src_count, src_row, NULL }, list_rect, ROW_H);
    lv.active = true;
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
    if (lv.count > lv_visible_rows(&lv)) {
        button_draw(fb, &btn_up);
        button_draw(fb, &btn_dn);
    }
}

/* Flips row i and saves.  The file is re-read first so an entry another writer
 * added is kept. */
static CpPageResult toggle(Config *cfg, int i) {
    (void)cfg;
    char *disk = hidden_apps_load(HIDDEN_APPS_PATH);
    char *list = disk ? hidden_apps_with(disk, rows[i].stem, !hidden_apps_has(disk, rows[i].stem)) : NULL;
    free(disk);
    if (!list || hidden_apps_save(HIDDEN_APPS_PATH, list) != 0) {
        fprintf(stderr, "control_panel: %s save failed\n", HIDDEN_APPS_PATH);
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
    if (hidden_apps_save(HIDDEN_APPS_PATH, "") != 0)
        fprintf(stderr, "control_panel: cannot remove %s\n", HIDDEN_APPS_PATH);
    free(hidden);
    hidden = NULL;
}

static bool in_list(int x, int y) {
    return x >= list_rect.x && x < list_rect.x + list_rect.w &&
           y >= list_rect.y && y < list_rect.y + list_rect.h;
}

static CpPageResult apps_input(Config *cfg, int tx, int ty, bool touching, uint32_t now) {
    if (!lv_ready) return CP_PAGE_IDLE;
    CpPageResult act = CP_PAGE_IDLE;
    int vis = lv_visible_rows(&lv);
    if (touching && !prev_touch && in_list(tx, ty)) lv_drag_begin(&lv.drag, ty);
    if (touching) {
        last_x = tx;
        last_y = ty;
        if (lv.drag.active) {
            int d = lv_drag_move(&lv.drag, ty, ROW_H);
            if (d) { lv.top = lv_clamp_top(lv.top + d, lv.count, vis); act = CP_PAGE_REDRAW; }
        }
    } else if (prev_touch && lv.drag.active) {
        lv.drag.active = false;
        if (!lv.drag.dragging && last_x < list_rect.x + list_rect.w - LV_BORDER - LV_BAR_W) {
            int row = lv_hit_row(lv.top, last_y - list_rect.y - LV_BORDER, ROW_H, vis, lv.count);
            if (row >= 0 && row < n_rows) { prev_touch = touching; lv_move_to(&lv, row); return toggle(cfg, row); }
        }
    }
    if (lv.count > vis) {
        if (button_update(&btn_up, tx, ty, touching, now)) { lv_key(&lv, LV_KEY_PGUP); act = CP_PAGE_REDRAW; }
        if (button_update(&btn_dn, tx, ty, touching, now)) { lv_key(&lv, LV_KEY_PGDN); act = CP_PAGE_REDRAW; }
    }
    prev_touch = touching;
    return act;
}

/* Visible rows (a tap toggles), then the scroll buttons while the list scrolls. */
static int apps_focusables(UiRect *out, int max) {
    int n = 0;
    if (!lv_ready) return 0;
    int vis = lv_visible_rows(&lv);
    for (int i = 0; i < vis && lv.top + i < lv.count && n < max; i++)
        out[n++] = (UiRect){ list_rect.x + LV_BORDER, list_rect.y + LV_BORDER + i * ROW_H,
                             list_rect.w - 2 * LV_BORDER - LV_BAR_W, ROW_H };
    if (lv.count > vis) {
        n = focus_add_button(out, n, max, &btn_up);
        n = focus_add_button(out, n, max, &btn_dn);
    }
    return n;
}

/* The rows are focusables() entries 0..; cp_page.h CpPage.list. */
static ListView *apps_list(int *first) {
    if (!lv_ready) return NULL;
    *first = 0;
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
