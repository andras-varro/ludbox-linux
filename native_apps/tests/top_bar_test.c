/* Host-side regression for the shared top bar (common/top_bar.c): its height rule
 * and its layout.  The drawing and the /proc reads are not here; the geometry
 * they stand on is.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I. -I common \
 *       -o build/top_bar_test tests/top_bar_test.c common/top_bar.c \
 *       common/status_line.c control_panel/cpu_load.c common/common.c \
 *       common/framebuffer.c common/font.c common/touch_input.c common/hardware.c common/config.c \
 *       common/highscore.c common/keyboard.c common/audio.c common/audio_gen.c \
 *       common/audio_out.c common/audio_wav.c common/start_menu.c common/gamepad.c \
 *       common/input_slots.c common/input_scan.c -lm && ./build/top_bar_test
 *
 * What it asserts, and why:
 *   A  top_bar_bottom(): the bar is >= 44 px from the visible top AND >= 40 rows
 *      of it are below the touchable edge, at EVERY inset 0..48 (the cap
 *      FB_TOUCH_INSET_MAX), and it is tight (one of the two is exact) so it is
 *      never taller than needed.  Literal rows for the measured unit (inset 17)
 *      and for the same unit in panel coordinates (13 / 30).  And the claim the
 *      Control Panel relies on: its content never starts lower than under the
 *      old 44 px page bar, so no page lost a pixel;
 *   B  the sections run left to right in order, inside the pressable extents,
 *      without overlapping; the power button is flush with the pressable right edge;
 *   C  hits are full bar height - the row at the very top counts, the rule row
 *      under the bar does not - and a section that is absent hits nothing;
 *   D  the title: "Arca Launcher" mixed-case is centred on the screen when it
 *      fits, steps down a scale then is cut with ".." rather than overlapping
 *      its neighbours, and disappears when there is not room for three
 *      characters (portrait, message showing);
 *   E  top_bar_layout() reads the live SCREEN_* macros;
 *   F  top_bar_info_due(): once a second, wrap-safe, first call is due.
 *   G  top_bar_info_sample() follows a zone change: a long-running app never calls
 *      tzset() and glibc localtime_r() does not re-read the zone by itself
 */
#include "common/top_bar.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* The test's own mark table: the three production shapes (top_marks.c) over the exported drawers,
 * with shown() reading the same TopBar state, and a dummy 4th left mark (group L). */
static bool s_net(const TopBar *t) { return t->net != TB_NET_NONE; }
static bool s_bt(const TopBar *t)  { return t->bt != TB_BT_NONE; }
static bool s_cpu(const TopBar *t) { return t->cpu_on; }
static bool s_dummy(const TopBar *t) { (void)t; return true; }
static int  w_net(void) { return TOP_BAR_NET_W; }
static int  w_bt(void)  { return TOP_BAR_BT_W; }
static int  w_dummy(void) { return 30; }
static const char *p_any(const TopBar *t) { (void)t; return "page"; }
static void d_dummy(Framebuffer *fb, const TopBar *t, TbSpan s, int top, int h) {
    (void)t; fb_fill_rect(fb, s.x, top, s.w, h, COLOR_WHITE);
}
static const TbMark TMARKS[4] = {
    { false, w_net, s_net, top_bar_draw_net, "topbar_net", true,  NULL, NULL, NULL, p_any },
    { false, w_bt,  s_bt,  top_bar_draw_bt,  "topbar_bt",  true,  NULL, NULL, NULL, p_any },
    { true,  top_bar_cpu_chip_w, s_cpu, top_bar_draw_cpu, "topbar_cpu", false, NULL, NULL, NULL, NULL },
    { false, w_dummy, s_dummy, d_dummy, "dummy", true, NULL, NULL, NULL, p_any },
};
/* tinit() plus the first three entries: what the launcher and the CP get. */
static void tinit(TopBar *t, bool back, bool power_) {
    top_bar_init(t, back, power_);
    t->marks = TMARKS;
    t->n_marks = 3;
}

static TbExtents ext(int w, int vtop, int inset_top, int inset_x) {
    TbExtents e;
    e.vis_left = 0;           e.vis_right = w;
    e.safe_left = inset_x;    e.safe_right = w - inset_x;
    e.top = vtop;             e.bottom = top_bar_bottom(vtop, inset_top);
    return e;
}

int main(void) {
    /* A — the height rule */
    CHECK(top_bar_bottom(0, 0)   == 44, "A: uncalibrated (inset 0) bar is 44 tall, got %d", top_bar_bottom(0, 0));
    CHECK(top_bar_bottom(0, 17)  == 57, "A: inset 17 (RW09) bar ends at row 57, got %d", top_bar_bottom(0, 17));
    CHECK(top_bar_bottom(13, 30) == 70, "A: panel coordinates 13/30 end at 70 (57 tall), got %d", top_bar_bottom(13, 30));
    CHECK(top_bar_bottom(0, 4)   == 44, "A: inset 4 is still the 44 floor, got %d", top_bar_bottom(0, 4));
    CHECK(top_bar_bottom(0, 5)   == 45, "A: inset 5 is the first the touch rule decides, got %d", top_bar_bottom(0, 5));
    CHECK(top_bar_bottom(0, 48)  == 88, "A: the capped inset 48, got %d", top_bar_bottom(0, 48));
    for (int inset = 0; inset <= 48; inset++) {
        int b = top_bar_bottom(0, inset);
        CHECK(b - 0 >= TOP_BAR_MIN_H, "A: inset %d: bar %d < %d tall", inset, b, TOP_BAR_MIN_H);
        CHECK(b - inset >= TOP_BAR_MIN_TOUCH_H, "A: inset %d: only %d pressable rows", inset, b - inset);
        CHECK(b - 0 == TOP_BAR_MIN_H || b - inset == TOP_BAR_MIN_TOUCH_H,
              "A: inset %d: bar %d is taller than either rule needs", inset, b);
        /* the old page bar put the content at SAFE_TOP + 44 + 2 */
        CHECK(b + 2 <= inset + 46, "A: inset %d: content at %d starts lower than the old %d",
              inset, b + 2, inset + 46);
    }
    /* a visible top that is not 0 shifts the 44 rule with it */
    CHECK(top_bar_bottom(10, 0) == 54, "A: visible top 10, inset 0: 54, got %d", top_bar_bottom(10, 0));

    /* B — landscape launcher: msg + title + info + power */
    TopBar t;
    tinit(&t, false, true);
    t.title = "Arca Launcher"; t.title_scale = 3;
    t.message = "NOT CALIBRATED";
    t.right = "CPU 7%  14:05";
    TbExtents e = ext(800, 0, 17, 3);
    TopBarLayout L;
    top_bar_compute(&L, &t, &e);
    CHECK(L.top == 0 && L.bottom == 57 && L.h == 57, "B: rows %d..%d h %d", L.top, L.bottom, L.h);
    CHECK(L.back.w == 0, "B: no back button when has_back is false");
    CHECK(L.power.w == TOP_BAR_BTN_W && L.power.x + L.power.w == 800 - 3,
          "B: power button flush with the pressable right edge: x %d w %d", L.power.x, L.power.w);
    CHECK(L.msg.w > 0 && L.msg.x >= e.safe_left, "B: message at x %d w %d", L.msg.x, L.msg.w);
    CHECK(L.info.w == text_measure_width("CPU 7%  14:05", 2), "B: info width %d", L.info.w);
    CHECK(L.info.x + L.info.w <= L.power.x, "B: info ends %d, power starts %d", L.info.x + L.info.w, L.power.x);
    CHECK(L.title_scale == 3 && L.title_chars == -1, "B: title drawn whole at 3, scale %d chars %d", L.title_scale, L.title_chars);
    CHECK(L.title_w == text_measure_width("Arca Launcher", 3), "B: title width %d", L.title_w);
    CHECK(L.title_x == 400 - L.title_w / 2, "B: title centred on the screen: x %d (want %d)", L.title_x, 400 - L.title_w / 2);
    CHECK(L.msg.x + L.msg.w <= L.title_x, "B: message ends %d, title starts %d", L.msg.x + L.msg.w, L.title_x);
    CHECK(L.title_x + L.title_w <= L.info.x, "B: title ends %d, info starts %d", L.title_x + L.title_w, L.info.x);

    /* C — hits */
    CHECK(top_bar_hit(&L, L.power.x + 5, 0)  == TB_POWER, "C: the very top row of the power button counts");
    CHECK(top_bar_hit(&L, L.power.x + 5, 56) == TB_POWER, "C: the last row of the power button counts");
    CHECK(top_bar_hit(&L, L.power.x + 5, 57) == TB_NONE, "C: the rule row under the bar is not the bar");
    CHECK(top_bar_hit(&L, L.power.x + L.power.w, 20) == TB_NONE, "C: one past the power button's right edge");
    CHECK(top_bar_hit(&L, L.msg.x + 2, 30) == TB_MSG, "C: message target");
    CHECK(top_bar_hit(&L, L.msg.x + L.msg.w, 30) == TB_NONE, "C: one past the message target");
    CHECK(top_bar_hit(&L, L.info.x + 4, 30) == TB_NONE, "C: the info is display only");
    CHECK(top_bar_hit(&L, 10, 30) == TB_NONE || L.msg.x <= 10, "C: no back button means nothing at x 10 but the message");
    CHECK(top_bar_hit(&L, L.power.x + 5, -1) == TB_NONE, "C: above the bar");
    TopBar nomsg = t; nomsg.message = NULL;
    top_bar_compute(&L, &nomsg, &e);
    CHECK(L.msg.w == 0 && top_bar_hit(&L, 100, 30) == TB_NONE, "C: absent message hits nothing");

    /* B/C — control panel page: back + title + info, no power */
    TopBar pg;
    tinit(&pg, true, false);
    pg.title = "BLUETOOTH"; pg.title_scale = 3; pg.right = "CPU 100%  14:05";
    top_bar_compute(&L, &pg, &e);
    CHECK(L.back.w == TOP_BAR_BTN_W && L.back.x == e.safe_left, "B: back flush with the pressable left edge: x %d", L.back.x);
    CHECK(L.power.w == 0, "B: no power on a page");
    CHECK(L.back.x + L.back.w <= L.title_x, "B: title clear of back");
    CHECK(top_bar_hit(&L, L.back.x + 1, 0) == TB_BACK, "C: back counts in the untouchable band too");
    CHECK(top_bar_hit(&L, L.back.x + L.back.w - 1, 56) == TB_BACK, "C: back, last pixel");
    CHECK(top_bar_hit(&L, L.back.x - 1, 30) == TB_NONE, "C: left of back");
    /* A bar with back and no power button has no power target anywhere on it (back-only bar model). */
    {
        int power_hits = 0, back_hits = 0, grid_power = 0, grid_back = 0;
        for (int x = e.vis_left - 5; x <= e.vis_right + 5; x++)
            for (int y = -2; y <= 60; y++) {
                TbHit h = top_bar_hit(&L, x, y);
                if (h == TB_POWER) power_hits++;
                if (h == TB_BACK) back_hits++;
                int g = top_bar_grid_target(&L, x, y);
                if (g == ICON_GRID_NAV_POWER) grid_power++;
                if (g == ICON_GRID_NAV_BACK) grid_back++;
            }
        CHECK(power_hits == 0 && grid_power == 0, "B: back-only bar: no power hit anywhere (%d, grid %d)", power_hits, grid_power);
        CHECK(back_hits > 0 && grid_back == back_hits, "B: back-only bar: a back tap is ICON_GRID_NAV_BACK (%d vs %d)", back_hits, grid_back);
        CHECK(top_bar_grid_target(&L, L.back.x + 5, 20) == ICON_GRID_NAV_BACK, "B: grid target over back is NAV_BACK");
    }
    /* A launcher-style bar (power, no back) has no back target anywhere. */
    {
        TopBar lb; TopBarLayout LL;
        tinit(&lb, false, true);
        lb.title = "LAUNCHER"; lb.title_scale = 3; lb.right = "CPU 1%  14:05";
        top_bar_compute(&LL, &lb, &e);
        int back_hits = 0, grid_back = 0, grid_power = 0;
        for (int x = e.vis_left - 5; x <= e.vis_right + 5; x++)
            for (int y = -2; y <= 60; y++) {
                if (top_bar_hit(&LL, x, y) == TB_BACK) back_hits++;
                int g = top_bar_grid_target(&LL, x, y);
                if (g == ICON_GRID_NAV_BACK) grid_back++;
                if (g == ICON_GRID_NAV_POWER) grid_power++;
            }
        CHECK(back_hits == 0 && grid_back == 0, "B: launcher-style bar: no back target (%d, grid %d)", back_hits, grid_back);
        CHECK(grid_power > 0, "B: launcher-style bar: the power button is a target");
    }

    /* D — a status message in the title's place: long text steps down, then is
     * cut.  Portrait, where the room between back and info is 215 px. */
    TbExtents ep = ext(480, 0, 17, 3);
    pg.title = "BACKUP: /home/root/data/rw.conf.bak-20261012-101500";
    pg.title_scale = 2;
    pg.title_cut = true;
    top_bar_compute(&L, &pg, &ep);
    CHECK(L.title_scale == 1 && L.title_chars > 0, "D: a long status steps to scale 1 and is cut: scale %d chars %d", L.title_scale, L.title_chars);
    pg.title = "SAVED OK"; pg.title_scale = 2;
    {
        TopBarLayout S;
        top_bar_compute(&S, &pg, &ep);
        CHECK(S.title_scale == 2 && S.title_chars == -1, "D: a short status keeps scale 2 and is not cut: scale %d chars %d", S.title_scale, S.title_chars);
    }
    pg.title = "SAVED: AUDIO SETTINGS TO FILE."; pg.title_scale = 2;     /* 30 chars: 360 px at 2, 180 at 1 */
    {
        TopBarLayout S;
        top_bar_compute(&S, &pg, &ep);
        CHECK(S.title_scale == 1 && S.title_chars == -1, "D: a mid-length status steps down to scale 1 whole, uncut: scale %d chars %d", S.title_scale, S.title_chars);
        pg.title_cut = false;
        top_bar_compute(&S, &pg, &ep);
        CHECK(S.title_scale == 1 && S.title_chars == -1, "D: a fixed title steps down too: scale %d", S.title_scale);
        pg.title = "A FIXED TITLE THAT IS FAR TOO LONG FOR ANY SCALE ON THIS PORTRAIT BAR";
        top_bar_compute(&S, &pg, &ep);
        CHECK(S.title_scale == 0, "D: a fixed title that fits at no scale is dropped, not cut: scale %d", S.title_scale);
        pg.title_cut = true;
    }
    pg.title = "BACKUP: /home/root/data/rw.conf.bak-20261012-101500";
    pg.title_scale = 2;
    {
        int drawn = (L.title_chars + 2) * 6 * L.title_scale;
        CHECK(drawn <= L.info.x - (L.back.x + L.back.w) - 2 * TOP_BAR_PAD,
              "D: the cut text (%d px) must fit the room between back and info", drawn);
        CHECK(L.title_x >= L.back.x + L.back.w + TOP_BAR_PAD && L.title_x + drawn <= L.info.x - TOP_BAR_PAD,
              "D: cut title %d..%d overlaps back (%d) or info (%d)", L.title_x, L.title_x + drawn, L.back.x + L.back.w, L.info.x);
    }
    pg.title = "OK"; pg.title_scale = 3;
    top_bar_compute(&L, &pg, &ep);
    CHECK(L.title_scale == 3 && L.title_chars == -1, "D: a short title keeps its scale");

    /* D — portrait (480 wide): the launcher with the message up has no room for
     * the title, and a fixed title (title_cut false) is dropped, not mangled */
    TopBarLayout P;
    top_bar_compute(&P, &t, &ep);
    CHECK(P.title_scale == 0, "D: portrait with a message: no room, the title is not drawn (scale %d)", P.title_scale);
    CHECK(P.msg.x + P.msg.w <= P.info.x, "D: portrait message %d..%d overlaps info %d", P.msg.x, P.msg.x + P.msg.w, P.info.x);
    TopBar quiet = t; quiet.message = NULL;
    top_bar_compute(&P, &quiet, &ep);
    CHECK(P.title_scale >= 1 && P.title_x + P.title_w <= P.info.x && P.title_x >= ep.safe_left,
          "D: portrait without a message draws the title inside the room: scale %d x %d w %d info %d",
          P.title_scale, P.title_x, P.title_w, P.info.x);

    /* E — against the live screen */
    screen_base_width = 800; screen_base_height = 480;
    screen_touch_inset_top = 17; screen_touch_inset_bottom = 17;
    screen_touch_inset_left = 3; screen_touch_inset_right = 3;
    TopBar live;
    tinit(&live, true, true);
    live.title = "X";
    top_bar_layout(&live);
    CHECK(live.L.bottom == 57 && live.L.back.x == 3 && live.L.power.x == 800 - 3 - TOP_BAR_BTN_W,
          "E: live layout: bottom %d back %d power %d", live.L.bottom, live.L.back.x, live.L.power.x);
    CHECK(live.back.x == live.L.back.x && live.back.y == 0 && live.back.height == 57 && live.back.width == TOP_BAR_BTN_W,
          "E: back Button follows the layout: %d,%d %dx%d", live.back.x, live.back.y, live.back.width, live.back.height);
    CHECK(live.power.x == live.L.power.x && live.power.height == 57, "E: power Button follows the layout");
    CHECK(TOP_BAR_BOTTOM == 57 && TOP_BAR_GRID_RESERVE == 57 - 17 + TOP_BAR_GRID_GAP,
          "E: TOP_BAR_BOTTOM %d reserve %d", TOP_BAR_BOTTOM, TOP_BAR_GRID_RESERVE);
    screen_touch_inset_top = 0;
    top_bar_layout(&live);
    CHECK(live.L.bottom == 44, "E: re-layout after the inset changes: bottom %d", live.L.bottom);

    /* E2 — the buttons are DRAWN inside the bar with a margin, but keep the full hit target */
    screen_touch_inset_top = 17;
    top_bar_layout(&live);
    UiRect bd = top_bar_button_draw_rect(&live.L, TB_BACK);
    UiRect xd = top_bar_button_draw_rect(&live.L, TB_POWER);
    CHECK(bd.x == live.L.back.x + TOP_BAR_BTN_INSET && bd.y == live.L.top + TOP_BAR_BTN_INSET &&
          bd.w == TOP_BAR_BTN_W - 2 * TOP_BAR_BTN_INSET && bd.h == live.L.h - 2 * TOP_BAR_BTN_INSET,
          "E2: back drawn rect %d,%d %dx%d", bd.x, bd.y, bd.w, bd.h);
    CHECK(xd.x + xd.w == live.L.power.x + live.L.power.w - TOP_BAR_BTN_INSET && xd.h == live.L.h - 2 * TOP_BAR_BTN_INSET,
          "E2: power drawn rect %d,%d %dx%d", xd.x, xd.y, xd.w, xd.h);
    CHECK(top_bar_hit(&live.L, live.L.back.x, live.L.top) == TB_BACK &&
          top_bar_hit(&live.L, live.L.power.x + live.L.power.w - 1, live.L.bottom - 1) == TB_POWER,
          "E2: the hit target still reaches the corners the drawing no longer covers");
    CHECK(top_bar_button_draw_rect(&live.L, TB_MSG).w == 0, "E2: only back and power have a drawn rect");
    CHECK(live.back.width == TOP_BAR_BTN_W && live.back.height == live.L.h, "E2: the Button keeps its full hit rectangle");
    screen_touch_inset_top = 0;
    top_bar_layout(&live);

    /* F — the once-a-second clock */
    TopBar c;
    tinit(&c, false, false);
    CHECK(top_bar_info_due(&c, 5000), "F: first call is due");
    CHECK(!top_bar_info_due(&c, 5999), "F: 999 ms later is not");
    CHECK(top_bar_info_due(&c, 6000), "F: 1000 ms later is");
    top_bar_info_invalidate(&c);
    CHECK(top_bar_info_due(&c, 6001), "F: invalidated: due at once");
    TopBar w;
    tinit(&w, false, false);
    CHECK(top_bar_info_due(&w, 0xFFFFFF00u), "F: wrap: first");
    CHECK(!top_bar_info_due(&w, 0xFFFFFF10u), "F: wrap: before the deadline");
    CHECK(top_bar_info_due(&w, 0x00000300u), "F: wrap: past the deadline across 2^32");

    /* G — the clock follows a zone change without a restart.  A long-running app
     * (the launcher) never calls tzset() itself, and glibc's localtime_r() does
     * not re-read the zone after its first call, so the sample must.  Stand-in for
     * the device's /etc/localtime swap: the TZ variable, which tzset() re-reads
     * on a changed value (on the device TZ is unset and tzset() stats the file). */
    {
        TopBar z;
        tinit(&z, false, false);
        setenv("TZ", "UTC0", 1);
        top_bar_info_sample(&z);
        int h0 = -1, m0 = -1;
        const char *clk = z.right_buf - 1;
        CHECK(clk && sscanf(clk + 1, "%d:%d", &h0, &m0) == 2, "G: parse clock from '%s'", z.right_buf);
        setenv("TZ", "XXX-5", 1);                 /* five hours east of UTC0 */
        top_bar_info_sample(&z);
        int h1 = -1, m1 = -1;
        clk = z.right_buf - 1;
        CHECK(clk && sscanf(clk + 1, "%d:%d", &h1, &m1) == 2, "G: parse clock from '%s'", z.right_buf);
        CHECK(h1 == (h0 + 5) % 24, "G: zone change UTC0 -> UTC+5 must move the clock 5 h (%02d:%02d -> %02d:%02d)",
              h0, m0, h1, m1);
        unsetenv("TZ");
    }

    /* H — the info-only repaint leaves the back buffer equal to a full draw of the new text,
     * whichever way the text width moves (a stale glyph of the longer text is the defect) */
    {
        static uint32_t px_a[800 * 480], px_b[800 * 480];
        static const char *const seq[] = { "CPU 30%  14:05", "CPU 5%  14:05", "CPU 100%  14:06", "CPU 5%  14:06", "CPU --%  14:07", "CPU 12%  14:07" };
        static Framebuffer fa, fb2;
        Framebuffer *fbs[2] = { &fa, &fb2 };
        uint32_t *pxs[2] = { px_a, px_b };
        for (int i = 0; i < 2; i++) {
            fbs[i]->back_buffer = pxs[i]; fbs[i]->buffer = NULL;
            fbs[i]->width = 800; fbs[i]->height = 480; fbs[i]->bytes_per_pixel = 4;
            fbs[i]->double_buffering = true;
        }
        TopBar a, b;
        tinit(&a, true, true);  tinit(&b, true, true);
        a.title = b.title = "ALBUMS"; a.title_scale = b.title_scale = 3;
        strcpy(a.right_buf, seq[0]);
        top_bar_draw(&fa, &a);                               /* the full frame the repaint patches */
        for (int s = 1; s < 6; s++) {
            strcpy(a.right_buf, seq[s]);
            top_bar_layout(&a);                             /* a hit-test between the sample and the repaint, as jellyfin does every frame */
            UiRect r = { 0, 0, 0, 0 };
            bool ok = top_bar_info_redraw(&fa, &a, &r);
            strcpy(b.right_buf, seq[s]);
            top_bar_draw(&fb2, &b);                          /* the reference: that text drawn in full */
            int bad = 0;
            for (int y = 0; y < b.L.h; y++)
                for (int x = 0; x < 800; x++)
                    if (px_a[y * 800 + x] != px_b[y * 800 + x]) bad++;
            CHECK(ok, "H: step %d (%s): the repaint declined", s, seq[s]);
            CHECK(bad == 0, "H: step %d (%s): %d bar pixels differ from a full draw", s, seq[s], bad);
        }
        /* top_bar_info_present(): the same repaint, and the rectangle reaches the front buffer */
        static uint32_t front[800 * 480];
        fa.buffer = front; fa.phys_width = 800; fa.phys_height = 480; fa.line_length = 800 * 4;
        strcpy(a.right_buf, "CPU 9%  14:08");
        UiRect pr = { 0, 0, 0, 0 };
        bool pok = top_bar_info_present(&fa, &a, &pr);
        CHECK(pok && pr.w > 0, "H: top_bar_info_present declined");
        int fbad = 0;
        for (int y = pr.y; y < pr.y + pr.h; y++)
            for (int x = pr.x; x < pr.x + pr.w; x++)
                if (front[y * 800 + x] != px_a[y * 800 + x]) fbad++;
        CHECK(pok && fbad == 0, "H: %d pixels of the presented rectangle differ from the back buffer", fbad);
    }

    /* I — press and release on the same target act (top_bar_press_step / top_bar_touch) */
    {
        TopBar bt;
        tinit(&bt, true, true);
        bt.title = "Files"; bt.message = "NOT CALIBRATED";
        TopBarLayout BL;
        top_bar_compute(&BL, &bt, &e);
        bt.L = BL;
        int bx = BL.back.x + 5, ex = BL.power.x + 5, mx = BL.msg.x + 2, y = 20, off = 400;
        TbHit pr = TB_NONE;
        CHECK(BL.back.w > 0 && BL.power.w > 0 && BL.msg.w > 0, "I: fixture lacks a section");
        CHECK(top_bar_press_step(&pr, &BL, true, false, ex, y) == TB_NONE && pr == TB_POWER, "I: a press alone acts on nothing and is remembered");
        CHECK(top_bar_press_step(&pr, &BL, false, true, ex, y) == TB_POWER && pr == TB_NONE, "I: press and release on the power button fires, and clears");
        CHECK(top_bar_press_step(&pr, &BL, true, true, bx, y) == TB_BACK, "I: a quick tap (press+release in one call) on back fires");
        CHECK(top_bar_press_step(&pr, &BL, true, true, mx, y) == TB_MSG, "I: a quick tap on the message fires");
        top_bar_press_step(&pr, &BL, true, false, ex, y);
        CHECK(top_bar_press_step(&pr, &BL, false, true, bx, y) == TB_NONE && pr == TB_NONE, "I: pressed on the power button, released on back: nothing");
        top_bar_press_step(&pr, &BL, true, false, ex, y);
        CHECK(top_bar_press_step(&pr, &BL, false, true, off, y) == TB_NONE, "I: pressed on the power button, released off the bar: nothing");
        top_bar_press_step(&pr, &BL, true, false, off, y);
        CHECK(top_bar_press_step(&pr, &BL, false, true, ex, y) == TB_NONE, "I: pressed off the bar, released on the power button: nothing");
        CHECK(top_bar_press_step(&pr, &BL, false, false, ex, y) == TB_NONE, "I: held with no edge: nothing");
        TouchState ts = { ex, y, true, false, true };
        CHECK(top_bar_touch(&bt, &ts) == TB_NONE && bt.press == TB_POWER, "I: top_bar_touch keeps the press in the bar");
        ts.pressed = false; ts.held = false; ts.released = true;
        CHECK(top_bar_touch(&bt, &ts) == TB_POWER && bt.press == TB_NONE, "I: top_bar_touch releases over the same target");

        /* a bar without back or message: those spots hit nothing, so nothing fires */
        TopBar nb;
        tinit(&nb, false, true);
        TopBarLayout NL;
        top_bar_compute(&NL, &nb, &e);
        nb.L = NL;
        CHECK(NL.back.w == 0 && NL.msg.w == 0, "I: fixture without back and message has spans");
        CHECK(top_bar_press_step(&pr, &NL, true, true, bx, y) == TB_NONE, "I: has_back false: the back spot fires nothing");
        CHECK(top_bar_press_step(&pr, &NL, true, true, mx, y) == TB_NONE, "I: no message: its spot fires nothing");
        CHECK(top_bar_press_step(&pr, &NL, true, true, NL.power.x + 5, y) == TB_POWER, "I: the power button still fires");

        /* zones and the icon grid's view of the bar */
        UiZone z; memset(&z, 0, sizeof z);
        top_bar_zone_add_bar(&z, &bt);
        CHECK(z.n == 2 && z.id[0] == 0 && z.id[1] == 1, "I: zone_add_bar adds back (0) then power (1), n %d", z.n);
        memset(&z, 0, sizeof z);
        top_bar_zone_add_bar(&z, &nb);
        CHECK(z.n == 1 && z.id[0] == 1, "I: zone_add_bar without back adds only power, n %d", z.n);
        memset(&z, 0, sizeof z);
        CHECK(!top_bar_zone_add(&z, &nb, TB_MSG, 7) && !top_bar_zone_add(&z, &nb, TB_BACK, 7) && z.n == 0, "I: zone_add refuses a target the bar lacks");
        CHECK(top_bar_zone_add(&z, &bt, TB_MSG, 7) && z.n == 1 && z.id[0] == 7, "I: zone_add adds the message under the caller's id");
        CHECK(top_bar_grid_target(&BL, ex, y) == ICON_GRID_NAV_POWER, "I: grid target over the power button");
        CHECK(top_bar_grid_target(&BL, mx, y) == ICON_GRID_NAV_MSG, "I: grid target over the message");
        CHECK(top_bar_grid_target(&BL, off, y) == -1 && top_bar_grid_target(&BL, ex, 200) == -1, "I: grid target elsewhere is -1");
    }

    /* K — the Bluetooth mark: a span right of the network mark, left of the message,
     * none for TB_BT_NONE; hit, ring, zone and grid target follow it */
    {
        TopBar bt;
        tinit(&bt, true, true);
        bt.title = "Files"; bt.message = "NOT CALIBRATED";
        TopBarLayout BL2;
        top_bar_compute(&BL2, &bt, &e);
        CHECK(BL2.mark[1].w == 0 && top_bar_hit(&BL2, 100, 20) != TB_BT, "K: no mark, no span");
        bt.net = TB_NET_WIFI_ON; bt.net_lit = 3; bt.bt = TB_BT_ON;
        top_bar_compute(&BL2, &bt, &e);
        CHECK(BL2.mark[1].w == TOP_BAR_BT_W && BL2.mark[1].x == BL2.mark[0].x + BL2.mark[0].w &&
              BL2.msg.x >= BL2.mark[1].x + BL2.mark[1].w, "K: bt span %d+%d right of net %d+%d, left of msg %d",
              BL2.mark[1].x, BL2.mark[1].w, BL2.mark[0].x, BL2.mark[0].w, BL2.msg.x);
        int bx2 = BL2.mark[1].x + BL2.mark[1].w / 2, y = 20;
        CHECK(top_bar_hit(&BL2, bx2, y) == TB_BT, "K: hit on the mark");
        CHECK(top_bar_hit(&BL2, BL2.mark[0].x + 2, y) == TB_NET, "K: the network mark still hits");
        CHECK(top_bar_grid_target(&BL2, bx2, y) == ICON_GRID_NAV_BT, "K: grid target over the mark");
        UiRect rr = top_bar_ring_rect(&BL2, TB_BT);
        CHECK(rr.w > 0 && rr.x >= BL2.mark[1].x && rr.x + rr.w <= BL2.mark[1].x + BL2.mark[1].w, "K: ring inside the span");
        UiZone z; memset(&z, 0, sizeof z);
        CHECK(top_bar_zone_add(&z, &bt, TB_BT, 7) && z.n == 1 && z.id[0] == 7, "K: zone_add adds the mark");
        TopBar nb;
        tinit(&nb, true, true);
        CHECK(!top_bar_zone_add(&z, &nb, TB_BT, 7) && z.n == 1, "K: zone_add refuses a missing mark");
    }

    /* J — the network mark: a span after back and before the message, none for
     * TB_NET_NONE; its partial repaint equals a full draw, and declines when the
     * mark appears or goes */
    {
        TopBar nt;
        tinit(&nt, true, true);
        nt.title = "Files"; nt.message = "NOT CALIBRATED";
        TopBarLayout NL;
        top_bar_compute(&NL, &nt, &e);
        CHECK(NL.mark[0].w == 0, "J: no mark, no span");
        nt.net = TB_NET_WIFI_ON; nt.net_lit = 3;
        top_bar_compute(&NL, &nt, &e);
        CHECK(NL.mark[0].w == TOP_BAR_NET_W && NL.mark[0].x == NL.back.x + NL.back.w &&
              NL.msg.x >= NL.mark[0].x + NL.mark[0].w, "J: net span %d+%d after back, before msg %d",
              NL.mark[0].x, NL.mark[0].w, NL.msg.x);
        int nx = NL.mark[0].x + NL.mark[0].w / 2, y = 20;
        CHECK(top_bar_hit(&NL, nx, y) == TB_NET, "J: hit on the mark");
        CHECK(top_bar_grid_target(&NL, nx, y) == ICON_GRID_NAV_NET, "J: grid target over the mark");
        UiZone z; memset(&z, 0, sizeof z);
        CHECK(top_bar_zone_add(&z, &nt, TB_NET, 5) && z.n == 1 && z.id[0] == 5, "J: zone_add adds the mark");
        TopBar nn;
        tinit(&nn, true, true);
        CHECK(!top_bar_zone_add(&z, &nn, TB_NET, 5) && z.n == 1, "J: zone_add refuses a missing mark");

        static uint32_t px_a[800 * 480], px_b[800 * 480], front[800 * 480];
        static Framebuffer fa, fb2;
        fa.back_buffer = px_a; fb2.back_buffer = px_b;
        fa.buffer = front; fb2.buffer = NULL;
        Framebuffer *fbs[2] = { &fa, &fb2 };
        for (int i = 0; i < 2; i++) {
            fbs[i]->width = 800; fbs[i]->height = 480; fbs[i]->bytes_per_pixel = 4;
            fbs[i]->double_buffering = true;
        }
        fa.phys_width = 800; fa.phys_height = 480; fa.line_length = 800 * 4;
        TopBar a, b;
        tinit(&a, false, true);  tinit(&b, false, true);
        a.title = b.title = "Arca"; a.title_scale = b.title_scale = 3;
        strcpy(a.right_buf, "CPU 5%  14:05"); strcpy(b.right_buf, a.right_buf);
        a.net = TB_NET_WIFI_SEARCH; a.net_lit = 1;
        top_bar_draw(&fa, &a);
        static const struct { TbNet k; int lit; } steps[] = {
            { TB_NET_WIFI_SEARCH, 2 }, { TB_NET_WIFI_ON, 4 }, { TB_NET_WIFI_ON, 1 },
            { TB_NET_WIFI_OFF, 0 }, { TB_NET_WIRED_ON, 0 }, { TB_NET_WIRED_OFF, 0 },
        };
        for (size_t s = 0; s < sizeof steps / sizeof steps[0]; s++) {
            a.net = b.net = steps[s].k; a.net_lit = b.net_lit = steps[s].lit;
            bool ok = top_bar_mark_present(&fa, &a, 0, false);
            top_bar_draw(&fb2, &b);
            int bad = 0, fbad = 0;
            for (int yy = 0; yy < b.L.h; yy++) {
                for (int x = 0; x < 800; x++) {
                    bad += px_a[yy * 800 + x] != px_b[yy * 800 + x];
                }
            }
            for (int yy = a.L.top; yy < a.L.top + a.L.h; yy++) {
                for (int x = a.L.mark[0].x; x < a.L.mark[0].x + a.L.mark[0].w; x++) {
                    fbad += front[yy * 800 + x] != px_a[yy * 800 + x];
                }
            }
            CHECK(ok, "J: step %zu: net_present declined", s);
            CHECK(bad == 0, "J: step %zu: %d bar pixels differ from a full draw", s, bad);
            CHECK(fbad == 0, "J: step %zu: %d presented pixels differ from the back buffer", s, fbad);
        }
        a.net = TB_NET_NONE;
        CHECK(!top_bar_mark_present(&fa, &a, 0, false), "J: a mark that went needs the full frame");
        top_bar_draw(&fa, &a);
        a.net = TB_NET_WIFI_ON; a.net_lit = 4;
        CHECK(!top_bar_mark_present(&fa, &a, 0, false), "J: a mark that came needs the full frame");
    }

    /* K — the CPU chip: a fixed-width span left of the clock, absent when hidden, and
     * the info repaint leaves the same pixels as a full draw as the number and colour change */
    {
        TopBar off, on;
        tinit(&off, true, true);  tinit(&on, true, true);
        off.title = on.title = "Files"; on.cpu_on = true;
        off.right = on.right = "14:05";
        TopBarLayout Lo, Ln;
        top_bar_compute(&Lo, &off, &e);
        top_bar_compute(&Ln, &on, &e);
        CHECK(Lo.mark[2].w == 0, "K: a hidden chip takes no room");
        CHECK(Ln.mark[2].w > 0 && Ln.mark[2].x + Ln.mark[2].w <= Ln.info.x, "K: chip x %d w %d ends before the clock at %d", Ln.mark[2].x, Ln.mark[2].w, Ln.info.x);
        CHECK(Ln.info.x == Lo.info.x && Ln.power.x == Lo.power.x, "K: the chip does not move the clock or the power button");
        CHECK(top_bar_hit(&Ln, Ln.mark[2].x + 2, 20) == TB_NONE, "K: the chip is display only");
        top_bar_info_sample(&off);
        CHECK(off.cpu_pct == -1 && !off.cpu_seeded && off.cpu_prev.valid == 0, "K: a hidden chip reads no /proc: pct %d seeded %d", off.cpu_pct, off.cpu_seeded);
        on.right = on.right_buf;
        top_bar_info_sample(&on);
        top_bar_info_sample(&on);
        CHECK(on.cpu_prev.valid, "K: a shown chip samples /proc");

        static uint32_t px_a[800 * 480], px_b[800 * 480];
        static Framebuffer fa, fb2;
        Framebuffer *fbs[2] = { &fa, &fb2 };
        uint32_t *pxs[2] = { px_a, px_b };
        for (int i = 0; i < 2; i++) {
            fbs[i]->back_buffer = pxs[i]; fbs[i]->buffer = NULL;
            fbs[i]->width = 800; fbs[i]->height = 480; fbs[i]->bytes_per_pixel = 4;
            fbs[i]->double_buffering = true;
        }
        static const struct { const char *clk; int pct, s; } seq[] = {
            { "14:05", 3, 3 * 256 }, { "14:05", 99, 3 * 256 }, { "14:05", 99, 70 * 256 },
            { "9:59 AM", 99, 90 * 256 }, { "10:00 AM", 0, 90 * 256 }, { "10:00 AM", -1, 10 * 256 },
        };
        TopBar a, b;
        tinit(&a, true, true);  tinit(&b, true, true);
        a.title = b.title = "ALBUMS"; a.title_scale = b.title_scale = 3;
        a.cpu_on = b.cpu_on = true; a.cpu_seeded = b.cpu_seeded = true;
        strcpy(a.right_buf, "14:05"); a.cpu_pct = 50; a.cpu_s256 = 50 * 256;
        top_bar_draw(&fa, &a);
        for (size_t s = 0; s < sizeof(seq) / sizeof(seq[0]); s++) {
            strcpy(a.right_buf, seq[s].clk); a.cpu_pct = seq[s].pct; a.cpu_s256 = seq[s].s;
            UiRect r = { 0, 0, 0, 0 };
            bool ok = top_bar_info_redraw(&fa, &a, &r);
            strcpy(b.right_buf, seq[s].clk); b.cpu_pct = seq[s].pct; b.cpu_s256 = seq[s].s;
            top_bar_draw(&fb2, &b);
            int bad = 0;
            for (int y = 0; y < b.L.h; y++)
                for (int x = 0; x < 800; x++)
                    if (px_a[y * 800 + x] != px_b[y * 800 + x]) bad++;
            CHECK(ok, "K: step %zu: the repaint declined", s);
            CHECK(bad == 0, "K: step %zu: %d bar pixels differ from a full draw", s, bad);
        }
    }

    /* L: the table drives everything.  A dummy 4th LEFT mark (width 30, a solid rect) added to the
     * table gets a span right after Bluetooth, a hit id, a grid target, a focus stop in order and a
     * zone entry, with no other code naming it. */
    {
        TopBar t;
        tinit(&t, true, true);
        t.n_marks = 4;
        t.net = TB_NET_WIFI_ON; t.net_lit = 3; t.bt = TB_BT_ON;
        TbExtents e = ext(800, 0, 17, 3);
        TopBarLayout LL;
        top_bar_compute(&LL, &t, &e);
        CHECK(LL.mark[3].w == 30 && LL.mark[3].x == LL.mark[1].x + LL.mark[1].w, "L: mark[3] %d+%d should follow bt %d+%d",
              LL.mark[3].x, LL.mark[3].w, LL.mark[1].x, LL.mark[1].w);
        int y = 20, mx = LL.mark[3].x + 5;
        CHECK(top_bar_hit(&LL, mx, y) == TB_MARK(3), "L: hit inside mark 3 is TB_MARK(3), got %d", (int)top_bar_hit(&LL, mx, y));
        CHECK(top_bar_hit(&LL, LL.mark[1].x + 2, y) == TB_BT, "L: bt still hits");
        CHECK(top_bar_grid_target(&LL, mx, y) == ICON_GRID_NAV_MARK(3), "L: grid target of mark 3");
        UiZone z; memset(&z, 0, sizeof(z));
        CHECK(top_bar_zone_add(&z, &t, TB_MARK(3), 9) && z.n == 1 && z.id[0] == 9, "L: zone_add adds mark 3");
        IconGrid g; memset(&g, 0, sizeof(g)); g.cols = 3; g.rows = 2; g.per_page = 6;
        int from = 0;
        unsigned bar = ICON_GRID_BAR_MARK(3) | ICON_GRID_BAR_MARK(1) | ICON_GRID_BAR_MSG;
        int cur = ICON_GRID_NAV_POWER;
        int s1 = icon_grid_nav_bar(&g, 6, 0, cur, &from, UI_DIR_LEFT, bar, true);
        int s2 = icon_grid_nav_bar(&g, 6, 0, s1, &from, UI_DIR_LEFT, bar, true);
        int s3 = icon_grid_nav_bar(&g, 6, 0, s2, &from, UI_DIR_LEFT, bar, true);
        int s4 = icon_grid_nav_bar(&g, 6, 0, s3, &from, UI_DIR_LEFT, bar, true);
        CHECK(s1 == ICON_GRID_NAV_MSG && s2 == ICON_GRID_NAV_MARK(3) && s3 == ICON_GRID_NAV_MARK(1) && s4 == s3,
              "L: stops right to left X, msg, mark3, mark1: %d %d %d %d", s1, s2, s3, s4);
        /* it draws: its rectangle is white in a full draw */
        static uint32_t px_l[800 * 480], front_l[800 * 480];
        static Framebuffer fl;
        fl.back_buffer = px_l; fl.buffer = front_l;
        fl.width = 800; fl.height = 480; fl.bytes_per_pixel = 4; fl.double_buffering = true;
        fl.phys_width = 800; fl.phys_height = 480; fl.line_length = 800 * 4;
        top_bar_draw(&fl, &t);
        CHECK(px_l[(t.drawn.top + t.drawn.h / 2) * 800 + t.drawn.mark[3].x + 3] == COLOR_WHITE, "L: mark 3 drew its rectangle");
    }

    /* M — the CPU chip is drawn as a chip: a square body in the load colour, four legs a side
     * that are NOT the load colour (metal), a pin-1 dot in the body's top-left corner clear of
     * the number, and every pixel inside its span and the bar at every UI scale (the tightest
     * is 125 %, where text scale rounds up to 3 and the bar is 55 rows). */
    {
        static uint32_t px_m[800 * 480];
        static Framebuffer fm;
        fm.back_buffer = px_m; fm.buffer = NULL;
        fm.width = 800; fm.height = 480; fm.bytes_per_pixel = 4; fm.double_buffering = true;
        const uint32_t SENT = 0x00123456, GREEN = RGB(70, 190, 90), INK = RGB(15, 15, 25);
        TopBar c;
        tinit(&c, true, true);
        c.cpu_on = true; c.cpu_seeded = true; c.cpu_pct = 42; c.cpu_s256 = 10 * 256;   /* green band */
        static const int scales[] = { 100, 112, 125, 150, 175, 200, 250 };
        for (size_t k = 0; k < sizeof(scales) / sizeof(scales[0]); k++) {
            fb_ui_scale_test_override(scales[k]);
            for (int i = 0; i < 800 * 480; i++) px_m[i] = SENT;
            int top = 40, h = TOP_BAR_MIN_H;
            TbSpan s = { 100, top_bar_cpu_chip_w() };
            top_bar_draw_cpu(&fm, &c, s, top, h);
            int out = 0, drawn = 0, gx0 = 800, gx1 = -1, gy0 = 480, gy1 = -1;
            for (int y = 0; y < 480; y++)
                for (int x = 0; x < 800; x++) {
                    uint32_t p = px_m[y * 800 + x];
                    if (p == SENT) continue;
                    drawn++;
                    if (x < s.x || x >= s.x + s.w || y < top || y >= top + h) out++;
                    if (p == GREEN) {
                        if (x < gx0) gx0 = x;
                        if (x > gx1) gx1 = x;
                        if (y < gy0) gy0 = y;
                        if (y > gy1) gy1 = y;
                    }
                }
            CHECK(drawn > 0 && out == 0, "M: scale %d: %d of %d chip pixels outside span %d+%d x bar %d+%d",
                  scales[k], out, drawn, s.x, s.w, top, h);
            int bw = gx1 - gx0 + 1, bh = gy1 - gy0 + 1;
            CHECK(bw == bh, "M: scale %d: body %dx%d is not square", scales[k], bw, bh);
            /* legs: runs of drawn pixels just outside each side of the body */
            int runs[4] = { 0, 0, 0, 0 }, metal_ok = 1;
            for (int side = 0; side < 4; side++) {
                bool prev = false;
                int n = side < 2 ? bh : bw;
                for (int i = 0; i < n; i++) {
                    int x = side == 0 ? gx0 - 1 : side == 1 ? gx1 + 1 : gx0 + i;
                    int y = side == 2 ? gy0 - 1 : side == 3 ? gy1 + 1 : gy0 + i;
                    uint32_t p = px_m[y * 800 + x];
                    bool on = p != SENT;
                    if (on && p == GREEN) metal_ok = 0;
                    if (on && !prev) runs[side]++;
                    prev = on;
                }
            }
            CHECK(runs[0] == 4 && runs[1] == 4 && runs[2] == 4 && runs[3] == 4,
                  "M: scale %d: legs left %d right %d top %d bottom %d, want 4 each", scales[k], runs[0], runs[1], runs[2], runs[3]);
            CHECK(metal_ok, "M: scale %d: a leg is in the load colour", scales[k]);
            /* pin-1 dot: ink in the body's top-left quarter, where the centred number never reaches */
            int dot = 0;
            for (int y = gy0; y < gy0 + bh / 4; y++)
                for (int x = gx0; x < gx0 + bw / 4; x++)
                    if (px_m[y * 800 + x] == INK) dot++;
            CHECK(dot > 0, "M: scale %d: no pin-1 dot in the body's top-left corner", scales[k]);
        }
        fb_ui_scale_test_override(0);
    }

    if (fails) { printf("top_bar_test: %d FAILED\n", fails); return 1; }
    printf("top_bar_test: all passed\n");
    return 0;
}
