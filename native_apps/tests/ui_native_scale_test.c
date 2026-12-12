/* Host regression: the shared widgets (start menu, list view, modal dialog,
 * top bar) scale with fb_ui_scale_pct() and are exactly the old geometry at 100.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I. -I common \
 *       -o build/ui_native_scale_test tests/ui_native_scale_test.c \
 *       common/top_bar.c common/status_line.c control_panel/cpu_load.c \
 *       common/list_view.c common/icon_grid.c common/ppm.c common/pointer.c \
 *       common/common.c common/framebuffer.c common/fb_native.c common/board.c \
 *       common/font.c common/touch_input.c common/hardware.c common/config.c \
 *       common/highscore.c common/keyboard.c common/audio.c common/audio_gen.c \
 *       common/audio_out.c common/audio_eq.c common/audio_enh.c common/audio_wav.c \
 *       common/start_menu.c common/gamepad.c \
 *       common/input_slots.c common/input_scan.c -lm && ./build/ui_native_scale_test
 *
 * fb_ui_scale_test_override() stands in for a native-mode surface.  Pixels are
 * not seen here; the rectangles and text scales the widgets choose are. */
#include "common/common.h"
#include "common/start_menu.h"
#include "common/list_view.h"
#include "common/top_bar.h"
#include <stdio.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int cnt(void *ctx) { (void)ctx; return 5; }
static void rowfill(void *ctx, int i, LvRow *r) { (void)ctx; (void)i; (void)r; }

static void geometry(int w, int h)
{
    screen_base_width = w; screen_base_height = h;
    screen_touch_inset_top = screen_touch_inset_bottom = 0;
    screen_touch_inset_left = screen_touch_inset_right = 0;
}

static void modal_at(int pct, int w, int h)
{
    fb_ui_scale_test_override(pct);
    ModalDialog d;
    modal_dialog_init(&d, "QUEUE", "ARE YOU SURE?", 2);
    modal_dialog_set_button(&d, 0, "OK", 0, 0);
    modal_dialog_set_button(&d, 1, "NO", 0, 0);
    ModalDialogLayout L;
    modal_dialog_layout(&d, w, h, &L);
    if (pct == 100) {
        CHECK(L.dialog.w == 420 && L.dialog.h == 200, "100: dialog 420x200, got %dx%d", L.dialog.w, L.dialog.h);
        CHECK(L.button[0].w == 150 && L.button[0].h == 50, "100: button 150x50");
        CHECK(L.title_cy - L.dialog.y == 45, "100: title cy 45");
    } else {
        int sw = 420 * pct / 100;
        CHECK(L.dialog.w == (sw < w ? sw : w), "%d: dialog width %d, got %d", pct, sw, L.dialog.w);
        CHECK(L.button[0].h == 50 * pct / 100, "%d: button height %d, got %d", pct, 50 * pct / 100, L.button[0].h);
        CHECK(L.button[0].w == 150 * pct / 100, "%d: button width scaled, got %d", pct, L.button[0].w);
        CHECK(L.title_cy - L.dialog.y == 45 * pct / 100, "%d: title cy scaled, got %d", pct, L.title_cy - L.dialog.y);
        CHECK(L.title.h > text_measure_height(3), "%d: title text larger than scale 3", pct);
        CHECK(L.dialog.x >= 0 && L.dialog.x + L.dialog.w <= w && L.dialog.y >= 0 && L.dialog.y + L.dialog.h <= h,
              "%d: dialog on screen", pct);
    }
}

static void menu_at(int pct, int w, int h)
{
    fb_ui_scale_test_override(pct);
    geometry(w, h);
    StartMenu m;
    start_menu_init(&m, "TITLE", "SUB", 0);
    start_menu_add_action(&m, "ONE");
    start_menu_add_action(&m, "TWO");
    bool ping;
    start_menu_step(&m, NULL, 0, 0, false, 1, 0, &ping);
    int title_h = m.sub_y - m.title_y;
    if (pct == 100) {
        CHECK(m.rect[0].h == 52, "100: pitch 52, got %d", m.rect[0].h);
        CHECK(m.rect[0].w == 280, "100: row width 280, got %d", m.rect[0].w);
        CHECK(m.title_y == 50, "100: title top 50, got %d", m.title_y);
        CHECK(title_h == text_measure_height(4) + 16, "100: title block, got %d", title_h);
    } else {
        CHECK(m.rect[0].h == 52 * pct / 100, "%d: pitch %d, got %d", pct, 52 * pct / 100, m.rect[0].h);
        CHECK(m.rect[0].w >= 280 * pct / 100, "%d: row width >= %d, got %d", pct, 280 * pct / 100, m.rect[0].w);
        CHECK(m.title_y == 50 * pct / 100, "%d: title top scaled, got %d", pct, m.title_y);
        CHECK(title_h > text_measure_height(4) * 2, "%d: title text scale > 4, block %d", pct, title_h);
    }
}

static void list_at(int pct, int row_h)
{
    fb_ui_scale_test_override(pct);
    ListView lv;
    lv_init(&lv, (LvSource){ cnt, rowfill, NULL }, (UiRect){ 0, 0, 400, 400 }, row_h);
    if (pct == 100) {
        CHECK(lv.scale == 2, "100: row 40 -> text scale 2, got %d", lv.scale);
        lv_init(&lv, (LvSource){ cnt, rowfill, NULL }, (UiRect){ 0, 0, 400, 400 }, 24);
        CHECK(lv.scale == 1, "100: row 24 -> text scale 1, got %d", lv.scale);
    } else {
        CHECK(lv.scale == (2 * pct + 50) / 100, "%d: text scale follows the screen, got %d", pct, lv.scale);
    }
}

static void bar_at(int pct)
{
    fb_ui_scale_test_override(pct);
    geometry(pct == 100 ? 800 : 800 * pct / 100, pct == 100 ? 480 : 480 * pct / 100);
    int b = top_bar_bottom(0, 0);
    if (pct == 100) CHECK(b == 44, "100: bar 44, got %d", b);
    else CHECK(b == 44 * pct / 100, "%d: bar %d tall, got %d", pct, 44 * pct / 100, b);
    TopBar t;
    top_bar_init(&t, true, true);
    t.title = "Arca";
    TbExtents e = { 0, screen_base_width, 0, screen_base_width, 0, b };
    TopBarLayout L;
    top_bar_compute(&L, &t, &e);
    CHECK(L.power.w == TOP_BAR_BTN_W, "%d: power button width macro", pct);
    CHECK(TOP_BAR_BTN_W == 55 * pct / 100, "%d: button width %d, got %d", pct, 55 * pct / 100, TOP_BAR_BTN_W);
    if (pct != 100) CHECK(L.title_scale > 3, "%d: title text scale above 3, got %d", pct, L.title_scale);
    else CHECK(L.title_scale == 3, "100: title scale 3, got %d", L.title_scale);
}

int main(void)
{
    modal_at(100, 800, 480);
    modal_at(240, 1920, 1200);
    modal_at(150, 1280, 720);
    menu_at(100, 800, 480);
    menu_at(240, 1920, 1200);
    menu_at(150, 1280, 720);
    list_at(100, 40);
    list_at(240, 96);
    list_at(150, 60);
    bar_at(100);
    bar_at(240);
    bar_at(150);
    fb_ui_scale_test_override(0);
    printf("%s (%d failure%s)\n", fails ? "REGRESSION" : "ALL PASS", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
