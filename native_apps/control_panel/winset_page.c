/* winset_page.c — the Wine Cellar's "Game settings" page, opened only by
 * `control_panel --game-settings <apps dir> <tile stem>` (the tile menu's GAME SETTINGS...
 * button, a `settings=` manifest key), never from the home grid.  Like --grid, leaving it
 * exits the process so the launcher resumes.
 *
 * One list: the screen size of that game (Auto or a fixed size, <stem>.size) and whether
 * the pad drives the mouse (<stem>.pad, `pad_mouse=`), fast sound mixing (<stem>.audio, ON/OFF), and its Windows version (<stem>.winver; a tap cycles
 * "Same as common (<the prefix's version>)", 95 ... 10).  Activating a row writes at once.
 * The files and their rules are winset_logic.c, host-tested.
 *
 * START (bottom left) leaves the process with LAUNCHER_SETTINGS_START_CODE (priv_argv.h): the launcher then starts
 * this very tile (the install tile: the installer); the back arrow exits 0 and the launcher starts nothing.
 *
 * Room for later: per-button mapping rows (the other keys of <stem>.pad, which
 * ws_pad_set already keeps) go below WINDOWS VERSION as more rows of this list.
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "winset_logic.h"
#include "../common/common.h"
#include "../common/wine_paths.h"
#include "../app_launcher/priv_argv.h"   /* LAUNCHER_SETTINGS_START_CODE */

#include <stdio.h>
#include <string.h>

#define ROW_H 30
#define BTN_H 34

enum { ROW_PAD = WS_SCREEN_COUNT, ROW_VER, ROW_AUDIO, ROW_COUNT };

static char dir[400], stem[64];
static bool args_ok;
static int  screen_sel;
static bool pad_on, audio_on;
static int  ver_sel;
static char common[24];

static ListView lv;
static bool     lv_ready, prev_touch;
static UiRect   list_rect;
static int      hdr_y, text_y;
static Button   start_btn;   /* START: leave with LAUNCHER_SETTINGS_START_CODE, the launcher then starts this tile */

void cp_winset_set(const char *apps_dir, const char *tile) {
    snprintf(dir, sizeof dir, "%s", apps_dir);
    snprintf(stem, sizeof stem, "%s", tile);
    args_ok = ws_stem_valid(tile) && strlen(tile) < sizeof stem;
}

static void reread(void) {
    screen_sel = args_ok ? ws_read_screen(dir, stem) : 0;
    pad_on = args_ok ? ws_read_pad(dir, stem) : true;
    ver_sel = args_ok ? ws_read_ver(dir, stem) : 0;
    audio_on = args_ok ? ws_read_audio(dir, stem) : false;
    snprintf(common, sizeof common, "10");
    char home[300], reg[400];
    if (wine_paths_home(home, sizeof home) && snprintf(reg, sizeof reg, "%s/.wine/user.reg", home) < (int)sizeof reg)
        (void)ws_common_label_file(reg, common, sizeof common);
}

static int src_count(void *ctx) { (void)ctx; return ROW_COUNT; }

static void src_row(void *ctx, int i, LvRow *out) {
    (void)ctx;
    static char title[WS_SCREEN_COUNT][24];
    if (i == ROW_VER) {
        static char det[48];
        out->title = "WINDOWS VERSION";
        if (ver_sel) snprintf(det, sizeof det, "%s", ws_ver_label(ver_sel));
        else snprintf(det, sizeof det, "SAME AS COMMON (%s)", common);
        out->detail = det;
        return;
    }
    if (i == ROW_AUDIO) {
        out->title = "FAST SOUND MIXING";
        out->detail = audio_on ? "ON" : "OFF";
        return;
    }
    if (i == ROW_PAD) {
        out->title = "PAD AS MOUSE";
        out->detail = pad_on ? "ON" : "OFF";
        return;
    }
    if (i < 0 || i >= WS_SCREEN_COUNT) return;
    snprintf(title[i], sizeof title[i], "%s", ws_screen_label(i));
    out->title = title[i];
    out->detail = i == screen_sel ? "SELECTED" : "";
    out->glyph = i == screen_sel ? LV_GLYPH_PLAYING : LV_GLYPH_NONE;
}

static void winset_load(const Config *cfg) { (void)cfg; }

static void winset_layout(void) {
    hdr_y = CONTENT_Y + CONTENT_TOP_GAP;
    text_y = hdr_y + 34;
    int btn_y = SCREEN_SAFE_BOTTOM - BTN_H - 4;
    button_init_full(&start_btn, CONTENT_LEFT, btn_y, 160, BTN_H, "START", BTN_COLOR_PRIMARY, COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    int top = text_y + 6, h = btn_y - 6 - top;
    list_rect = (UiRect){ CONTENT_LEFT, top, CONTENT_WIDTH - fb_ui_pc(LV_ARROW_COL), h < ROW_H ? ROW_H : h };
    if (lv_ready) lv_free(&lv);
    lv_ready = false;
    lv_init(&lv, (LvSource){ src_count, src_row, NULL }, list_rect, ROW_H);
    lv.page_arrows = true;
    lv.active = true;
    lv_ready = true;
}

static void winset_enter(void) {
    reread();
    if (lv_ready) lv_reset(&lv);
}

static void winset_draw(Framebuffer *fb) {
    char fit[160];
    draw_section_header(fb, hdr_y, "GAME SETTINGS");
    fit_value(args_ok ? "SCREEN, PAD, WINDOWS VERSION AND SOUND, FOR THIS GAME" : "NO GAME GIVEN", CONTENT_LEFT, 1, fit, sizeof fit);
    fb_draw_text(fb, CONTENT_LEFT, text_y - 8, fit, COLOR_LABEL, 1);
    lv_sync(&lv);
    lv_draw(fb, &lv, "NOTHING HERE");
    start_btn.disabled = !args_ok;
    button_draw(fb, &start_btn);
}

static void activate(int row) {
    if (!args_ok) { cp_status("NO GAME GIVEN", false); return; }
    bool ok;
    if (row == ROW_PAD) ok = ws_write_pad(dir, stem, !pad_on);
    else if (row == ROW_VER) ok = ws_write_ver(dir, stem, (ver_sel + 1) % WS_VER_COUNT);
    else if (row == ROW_AUDIO) ok = ws_write_audio(dir, stem, !audio_on);
    else if (row >= 0 && row < WS_SCREEN_COUNT) ok = ws_write_screen(dir, stem, row);
    else return;
    reread();
    if (!ok) cp_status("COULD NOT SAVE", false);
}

static CpPageResult winset_input(Config *cfg, int tx, int ty, bool touching, uint32_t now) {
    (void)cfg;
    TouchState ts = { tx, ty, touching && !prev_touch, !touching && prev_touch, touching };
    prev_touch = touching;
    int ev = lv_input(&lv, &ts, cp_list_keys(), now);
    if (ev == LV_EV_TAP || ev == LV_EV_ACTIVATE) activate(lv.cursor);
    if (button_update(&start_btn, tx, ty, touching, now)) { cp_quit_code(LAUNCHER_SETTINGS_START_CODE); return CP_PAGE_REDRAW; }
    return ev != LV_EV_NONE ? CP_PAGE_REDRAW : CP_PAGE_IDLE;
}

static int winset_focusables(UiRect *out, int max) {
    if (max < 2 || !lv_ready) return 0;
    out[0] = list_rect;
    return focus_add_button(out, 1, max, &start_btn);   /* the list, then START (a disabled button adds nothing) */
}

static ListView *winset_list(int *idx) {
    if (!lv_ready) return NULL;
    *idx = 0;
    return &lv;
}

/* Tab / RB: the list, then START. */
static int winset_pane_split(void) { return lv_ready ? 1 : 0; }

static bool winset_back(void) { return false; }      /* leave the page: the process exits */

const CpPage cp_winset_page = {
    .name       = "Game settings",
    .icon       = NULL,
    .load       = winset_load,
    .layout     = winset_layout,
    .enter      = winset_enter,
    .draw       = winset_draw,
    .input      = winset_input,
    .focusables = winset_focusables,
    .list       = winset_list,
    .pane_split = winset_pane_split,
    .back       = winset_back,
};
