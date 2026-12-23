/* display_page.c — control_panel's Display page: backlight, orientation, what
 * is visible and what is touchable, SCREEN EDGES, and the display tests.
 *
 * Opened from the home grid's Display tile, and the one home for the panel's
 * own look and its two rectangles; touch calibration and whether it has been
 * done are the Input page's (input_page.c).  Exposed only as cp_display_page
 * (cp_page.h); its state lives in this file.
 *
 * ⚠️ There is no SAVE button, on purpose.  -/+ writes backlight_brightness to
 * the config file the moment it changes and reloads common/hardware.c's cache,
 * because the BACKLIGHT RAMP on the same screen drives the panel through
 * hw_set_backlight(), which is scaled by the SAVED value.  The ROTATION row
 * writes its key at once for the same reason: what the page
 * shows is what the next launch gets.
 *
 * OUTPUT, RESOLUTION and PICTURE are shown only on a unit with a KMS display
 * (kms_probe()), OUTPUT only when the card has more than one HDMI connector.
 * They write the system keys display_output, display_mode and display_fit,
 * which common/framebuffer.c reads at fb_init, so a change applies when the
 * Control Panel returns to the launcher.  RESOLUTION lists the modes of the
 * connector the saved OUTPUT picks.  The row logic is display_modes.h.
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "display_modes.h"
#include "../common/ui_flow.h"
#include "../common/common.h"
#include "../common/hardware.h"
#include "../common/profile_blank.h"
#include "../common/kms_probe.h"
#include "../common/rotation.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* Legacy flag, read at launch only when the rotation key is absent
 * (config_rotation_stored()); the page deletes it whenever it writes the key. */
#define PORTRAIT_FLAG_FILE  "/opt/games/portrait.mode"

#define DEFAULT_BACKLIGHT_BRIGHTNESS 100
#define BACKLIGHT_MIN                20   /* below this the panel reads as off */

/* ── The tests ──────────────────────────────────────────────────────────────
 * Blocking full-screen routines, run through run_fullscreen. */

static void test_backlight_run(Framebuffer *fb, TouchInput *touch) {
    int original = hw_get_backlight();
    int x, y;
    for (int i = 100; i >= 20; i -= 5) {
        char s[64]; snprintf(s, sizeof(s), "BRIGHTNESS: %d%%", i);
        draw_test_screen(fb, "BACKLIGHT TEST", s, 100 - i);
        hw_set_backlight(i); usleep(50000);
        if (check_touch(touch, &x, &y)) { hw_set_backlight(original); return; }
    }
    for (int i = 20; i <= 100; i += 5) {
        char s[64]; snprintf(s, sizeof(s), "BRIGHTNESS: %d%%", i);
        draw_test_screen(fb, "BACKLIGHT TEST", s, i);
        hw_set_backlight(i); usleep(50000);
        if (check_touch(touch, &x, &y)) { hw_set_backlight(original); return; }
    }
    hw_set_backlight(original);
    draw_test_screen(fb, "BACKLIGHT TEST", "COMPLETE!", 100);
    while (!check_touch(touch, &x, &y)) usleep(10000);
}

static const char *pat_title;   /* the page's name: drawn in the test bar over the pattern */
static int pat_footer_y;        /* row of the shared footer; the safe-area page lifts it clear of its lines */
static bool pat_edge;           /* a pattern that tests the panel edges: no bar over them, a centre BACK button instead */
static Button pat_back;         /* that button; its box is also the tap hit-test */

static void draw_pattern_frame(Framebuffer *fb, const char *title) {
    pat_title = title;
    pat_footer_y = fb->height - 20;
    pat_edge = false;
}

static void test_display(Framebuffer *fb, TouchInput *touch) {
    int page = 0;
    const int pages = 6;
    bool disp_running = true;

    while (disp_running) {
        fb_clear(fb, COLOR_BLACK);
        switch (page) {
        case 0: {
            draw_pattern_frame(fb, "DISPLAY INFO");
            char buf[96]; int row = 60;
            #define INFO_LINE(fmt, ...) \
                snprintf(buf, sizeof(buf), fmt, __VA_ARGS__); \
                fb_draw_text(fb, 40, row, buf, COLOR_CYAN, 2); row += 30;
            INFO_LINE("Resolution:  %dx%d", fb->width, fb->height);
            INFO_LINE("BPP:         %d", (int)fb->bytes_per_pixel * 8);
            INFO_LINE("Line length: %d bytes", fb->line_length);
            INFO_LINE("Screen size: %d bytes", (int)fb->screen_size);
            INFO_LINE("Bytes/pixel: %d", fb->bytes_per_pixel);
            INFO_LINE("Visible:     (%d,%d)-(%d,%d)",
                       SCREEN_VISIBLE_LEFT, SCREEN_VISIBLE_TOP,
                       SCREEN_VISIBLE_RIGHT, SCREEN_VISIBLE_BOTTOM);
            INFO_LINE("Touch-safe:  (%d,%d)-(%d,%d)",
                       SCREEN_SAFE_LEFT, SCREEN_SAFE_TOP,
                       SCREEN_SAFE_RIGHT, SCREEN_SAFE_BOTTOM);
            INFO_LINE("Double buf:  %s", fb->double_buffering ? "yes" : "no");
            #undef INFO_LINE
            break;
        }
        case 1: {
            draw_pattern_frame(fb, "COLOR BARS");
            int bw = fb->width / 4;
            fb_fill_rect(fb, 0*bw, 40, bw, fb->height - 80, RGB(255,0,0));
            fb_fill_rect(fb, 1*bw, 40, bw, fb->height - 80, RGB(0,255,0));
            fb_fill_rect(fb, 2*bw, 40, bw, fb->height - 80, RGB(0,0,255));
            fb_fill_rect(fb, 3*bw, 40, bw, fb->height - 80, RGB(255,255,255));
            break;
        }
        case 2: {
            draw_pattern_frame(fb, "GRADIENT");
            for (int col = 0; col < (int)fb->width; col++) {
                uint8_t v = (col * 255) / (fb->width - 1);
                fb_fill_rect(fb, col, 50, 1, fb->height - 100, RGB(v,v,v));
            }
            break;
        }
        case 3: {
            draw_pattern_frame(fb, "PIXEL GRID");
            for (int gx = 0; gx < (int)fb->width; gx += 2)
                fb_fill_rect(fb, gx, 40, 1, fb->height - 80, RGB(200,200,200));
            for (int gy = 40; gy < (int)fb->height - 40; gy += 2)
                fb_fill_rect(fb, 0, gy, fb->width, 1, RGB(200,200,200));
            break;
        }
        case 4: {
            /* The two rectangles: red = SCREEN_VISIBLE_* (everything drawable),
             * green = SCREEN_SAFE_* (visible AND touchable). The gap between
             * them is the digitizer's dead band — good screen area, just not
             * somewhere to put a button. */
            draw_pattern_frame(fb, "SAFE AREA");
            /* Footer above the green bottom line and its B= label (which sit at SAFE_BOTTOM-16), not at the panel bottom. */
            pat_footer_y = SCREEN_SAFE_BOTTOM - 40;
            fb_draw_rect(fb, SCREEN_VISIBLE_LEFT, SCREEN_VISIBLE_TOP,
                         SCREEN_VISIBLE_WIDTH, SCREEN_VISIBLE_HEIGHT, COLOR_RED);
            fb_draw_rect(fb, SCREEN_VISIBLE_LEFT+1, SCREEN_VISIBLE_TOP+1,
                         SCREEN_VISIBLE_WIDTH-2, SCREEN_VISIBLE_HEIGHT-2, COLOR_RED);
            fb_draw_rect(fb, SCREEN_SAFE_LEFT, SCREEN_SAFE_TOP,
                         SCREEN_SAFE_WIDTH, SCREEN_SAFE_HEIGHT, COLOR_GREEN);
            fb_draw_rect(fb, SCREEN_SAFE_LEFT+1, SCREEN_SAFE_TOP+1,
                         SCREEN_SAFE_WIDTH-2, SCREEN_SAFE_HEIGHT-2, COLOR_GREEN);
            { char buf[64];
            snprintf(buf, sizeof(buf), "L=%d", SCREEN_SAFE_LEFT);
            fb_draw_text(fb, SCREEN_SAFE_LEFT+4, 240, buf, COLOR_GREEN, 1);
            snprintf(buf, sizeof(buf), "R=%d", SCREEN_SAFE_RIGHT);
            fb_draw_text(fb, SCREEN_SAFE_RIGHT-40, 240, buf, COLOR_GREEN, 1);
            snprintf(buf, sizeof(buf), "T=%d", SCREEN_SAFE_TOP);
            fb_draw_text(fb, 370, SCREEN_SAFE_TOP+4, buf, COLOR_GREEN, 1);
            snprintf(buf, sizeof(buf), "B=%d", SCREEN_SAFE_BOTTOM);
            fb_draw_text(fb, 370, SCREEN_SAFE_BOTTOM-16, buf, COLOR_GREEN, 1);
            snprintf(buf, sizeof(buf), "RED %dx%d VISIBLE  GREEN %dx%d TOUCHABLE",
                     SCREEN_VISIBLE_WIDTH, SCREEN_VISIBLE_HEIGHT,
                     SCREEN_SAFE_WIDTH, SCREEN_SAFE_HEIGHT);
            text_draw_centered(fb, fb->width/2, 170, buf, COLOR_WHITE, 1);
            text_draw_centered(fb, fb->width/2, 310,
                               "THE GAP IS DRAWABLE BUT NOT PRESSABLE",
                               COLOR_YELLOW, 1); }
            /* This page shows the panel edges, so no bar over them: a BACK button in the centre of the
             * touchable area leaves instead, and the page name sits small above it. */
            pat_edge = true;
            {
                int bw = 150, bh = 44;
                int cx = (SCREEN_SAFE_LEFT + SCREEN_SAFE_RIGHT) / 2;
                int cy = (SCREEN_SAFE_TOP + SCREEN_SAFE_BOTTOM) / 2;
                button_init_full(&pat_back, cx - bw / 2, cy - bh / 2, bw, bh, "BACK",
                                 BTN_COLOR_WARNING, COLOR_WHITE, RGB(255,200,0), 3);
                button_draw(fb, &pat_back);
                text_draw_centered(fb, cx, pat_back.y - 22, pat_title, COLOR_GRAY, 1);
            }
            break;
        }
        case 5: {
            draw_pattern_frame(fb, "ALPHA BLEND");
            fb_fill_rect(fb, 100, 80, 300, 300, COLOR_RED);
            fb_fill_rect(fb, 400, 80, 300, 300, COLOR_BLUE);
            fb_fill_rect_alpha(fb, 200, 150, 400, 200, RGB(0,255,0), 128);
            fb_draw_text(fb, 300, 250, "alpha=128", COLOR_WHITE, 2);
            break;
        }
        }
        if (pat_edge) {
            const char *f = cp_caps().touch ? "TAP: NEXT   BACK BUTTON, ESC OR B: RETURN   LEFT: PREVIOUS"
                                            : "RIGHT: NEXT   LEFT: PREVIOUS   ESC OR B: RETURN";
            text_draw_centered(fb, fb->width / 2, pat_footer_y, f, RGB(140,140,140), 1);
        } else {
            test_footer_draw(fb, pat_footer_y, true);
            test_bar_draw(fb, pat_title);   /* over the pattern: the back arrow and the page's name */
        }
        fb_swap(fb);
        bool back_down = false;   /* a press landed on the centre BACK button (edge pattern only) */
        while (disp_running) {
            bool advanced = false;
            if (touch_present(touch) && touch_poll(touch) > 0) {
                TouchState ts = touch_get_state(touch);
                bool on_bar = !pat_edge && test_bar_contains(ts.x, ts.y);
                bool on_back = pat_edge && ts.x >= pat_back.x && ts.x < pat_back.x + pat_back.width &&
                               ts.y >= pat_back.y && ts.y < pat_back.y + pat_back.height;
                if (pat_edge) {
                    if (ts.pressed && on_back) back_down = true;
                    if (ts.released && back_down) {
                        back_down = false;
                        if (on_back) { disp_running = false; break; }
                    }
                } else if (test_bar_back_step(ts.pressed, ts.released, ts.x, ts.y)) { disp_running = false; break; }
                if (ts.pressed && !on_bar && !on_back) {   /* a tap elsewhere advances (wraps after the last) */
                    page++;
                    if (page >= pages) page = 0;   /* past the last pattern: wrap, only the arrow or a back key leaves */
                    break;
                }
            }
            CpKey k = cp_key_step();
            if (k == CP_KEY_BACK) { disp_running = false; break; }   /* Esc leaves */
            if (k == CP_KEY_NEXT) {
                page++;
                if (page >= pages) page = 0;   /* past the last pattern: wrap, only the arrow or a back key leaves */
                advanced = true;
            } else if (k == CP_KEY_PREV && page > 0) {
                page--;
                advanced = true;
            }
            if (advanced) break;
            usleep(FRAME_DELAY_IDLE_US);
        }
    }
}

/* The calibration wizard, edges only: it measures what is drawable, so it sits
 * with the rows it changes.  cp_run_touch_tool() posts the outcome and lays
 * every page out again, this one included. */
static void run_screen_edges(Framebuffer *fb, TouchInput *touch) {
    cp_run_touch_tool(fb, touch, CP_TOUCH_EDGES);
}

/* Name and routine in one row, so the button a finger presses and the routine
 * that runs cannot drift apart the way two parallel lists can. */
static const struct {
    const char *name;
    unsigned    needs;   /* CP_NEED_*: shown only on a unit that has them */
    void      (*run)(Framebuffer *, TouchInput *);
} disp_tests[] = {
    { "BACKLIGHT RAMP", CP_NEED_BACKLIGHT, test_backlight_run },
    { "TEST PATTERNS",  0,                test_display       },
    { "SCREEN EDGES",   CP_NEED_TOUCH,    run_screen_edges   },
};
#define DISP_TEST_COUNT ((int)(sizeof(disp_tests) / sizeof(disp_tests[0])))

/* ── State and persistence ─────────────────────────────────────────────── */

static int  backlight;           /* config key backlight_brightness, 20..100 */
static int  rot_deg;             /* config key rotation: 0/90/180/270 (config_rotation_stored) */
static bool rot_vrfb;            /* /sys/class/graphics/fb0/rotate_type == 2 */
static int  queued_test = -1;    /* test to run full-screen, -1 none */
static int  blank_min;           /* config key blank_minutes: 0 = never */
static bool kms_on;              /* a KMS display is attached: OUTPUT, RESOLUTION and PICTURE are shown */
static char kms_conn[128];       /* the connector directory the saved OUTPUT picks, for the mode list */
static KmsConn out_list[DOUT_MAX];    /* entry 0 is Auto, then the card's HDMI connectors */
static int  out_n;
static int  out_sel;             /* entry of out_list that config key display_output names */
static char out_stored[CONFIG_VAL_LEN];   /* display_output as saved; not in out_list shows as Auto */
static KmsSize res_list[DMODE_MAX];   /* entry 0 is Auto, then the connector's modes */
static int  res_n;
static int  res_sel;             /* entry of res_list that config key display_mode names */
static char res_stored[CONFIG_VAL_LEN];   /* display_mode as saved; not in res_list shows as Auto */
static bool fit_fill;            /* config key display_fit: fill, else fit */

/* What the SCREEN OFF button cycles through. */
static const int blank_choices[] = { 0, 1, 2, 5, 10, 30 };
#define BLANK_CHOICE_COUNT ((int)(sizeof(blank_choices) / sizeof(blank_choices[0])))

static int clamp_backlight(int v) {
    return v < BACKLIGHT_MIN ? BACKLIGHT_MIN : v > 100 ? 100 : v;
}

/* Live preview of the chosen value — unscaled on purpose: the value IS the
 * scale factor, so hw_set_backlight() would apply the outgoing one.  The raw
 * setter also owns the sysfs path; a private copy here named a node that does
 * not exist on this device and the preview silently did nothing. */
static void apply_backlight(int brightness_pct) {
    if (brightness_pct < 0)   brightness_pct = 0;
    if (brightness_pct > 100) brightness_pct = 100;
    if (hw_set_backlight_raw((uint8_t)brightness_pct) < 0)
        fprintf(stderr, "control_panel: backlight preview write failed\n");
}

/* The card's HDMI connectors as OUTPUT's choices and the picked connector's
 * modes as RESOLUTION's, the saved choices found in them.  The connector is the
 * one kms_probe() picks for the saved OUTPUT.  Runs when the page opens, so a
 * display connected since the panel started is offered its own modes, and again
 * after OUTPUT changes. */
static void kms_scan(void) {
    char card[32];
    kms_on = kms_probe("", out_stored, card, sizeof(card), kms_conn, sizeof(kms_conn)) == 0;

    KmsConn conns[DOUT_RAW_MAX];
    int nc = kms_on ? kms_connectors_read("", conns, DOUT_RAW_MAX) : 0;
    out_n   = dout_build(out_list, DOUT_MAX, conns, nc);
    out_sel = dout_index(out_list, out_n, out_stored);

    KmsSize modes[KMS_MODES_MAX];
    int n = kms_on ? kms_modes_read(kms_conn, modes, KMS_MODES_MAX) : 0;
    res_n   = dmode_build(res_list, DMODE_MAX, modes, n);
    res_sel = dmode_index(res_list, res_n, res_stored);
}

static void display_page_load(const Config *cfg) {
    backlight = clamp_backlight(config_get_int(cfg, "backlight_brightness",
                                               DEFAULT_BACKLIGHT_BRIGHTNESS));
    blank_min = profile_blank_minutes(cfg);   /* the active profile's own delay, else the account's */
    rot_deg   = rotation_from_degrees(config_rotation_stored()) * 90;
    rot_vrfb  = false;
    FILE *rt = fopen("/sys/class/graphics/fb0/rotate_type", "r");
    if (rt) {
        int v = -1;
        if (fscanf(rt, "%d", &v) == 1) rot_vrfb = (v == 2);
        fclose(rt);
    }

    snprintf(out_stored, sizeof(out_stored), "%s", config_get(cfg, "display_output", "auto"));
    snprintf(res_stored, sizeof(res_stored), "%s", config_get(cfg, "display_mode", "auto"));
    fit_fill = dmode_fit_is_fill(config_get(cfg, "display_fit", "fit"));
    kms_scan();
}

static void display_page_enter(void) {
    kms_scan();
}

/* Writes the key into the FILE by re-reading it, not by saving the caller's
 * Config: every page shares that one, and a whole-file save of it from here
 * would persist whatever another page holds in it unsaved.  The in-memory copy
 * is updated too, so a later SAVE elsewhere writes this value, not the old. */
static void backlight_persist(Config *mem) {
    config_set_int(mem, "backlight_brightness", backlight);

    Config disk;
    config_init(&disk);
    config_load(&disk);                 /* a missing file just starts empty */
    config_set_int(&disk, "backlight_brightness", backlight);
    if (config_save(&disk) != 0) {
        fprintf(stderr, "control_panel: backlight save failed\n");
        cp_status("BACKLIGHT SAVE FAILED", false);
    }
    hw_reload_config();                 /* the ramp scales by the saved value */
}

/* Same shape as backlight_persist(): the key goes into the file by re-reading
 * it, then hardware.c's cache is reloaded so the new delay applies at once. */
static void blank_persist(Config *mem) {
    if (arca_profile_id()) {            /* the delay belongs to the active profile, like the lock delay */
        if (profile_blank_save(blank_min) != 0) {
            fprintf(stderr, "control_panel: blank_minutes save failed\n");
            cp_status("SCREEN OFF SAVE FAILED", false);
        }
        hw_reload_config();
        return;
    }
    config_set_int(mem, "blank_minutes", blank_min);

    Config disk;
    config_init(&disk);
    config_load(&disk);
    config_set_int(&disk, "blank_minutes", blank_min);
    if (config_save(&disk) != 0) {
        fprintf(stderr, "control_panel: blank_minutes save failed\n");
        cp_status("SCREEN OFF SAVE FAILED", false);
    }
    hw_reload_config();
}

static void blank_label(char *out, size_t n, int minutes) {
    if (minutes <= 0) snprintf(out, n, "SCREEN OFF: NEVER");
    else              snprintf(out, n, "SCREEN OFF: %d MIN", minutes);
}

/* Writes key rotation= into the file (same re-read shape as the two above) and
 * removes the legacy portrait flag, so it cannot win later: with the key absent
 * config_rotation_stored() reads the flag as 270. */
static void rotation_persist(Config *mem) {
    config_set_int(mem, "rotation", rot_deg);

    Config disk;
    config_init(&disk);
    config_load(&disk);
    config_set_int(&disk, "rotation", rot_deg);
    bool ok = (config_save(&disk) == 0);
    if (unlink(PORTRAIT_FLAG_FILE) != 0 && access(PORTRAIT_FLAG_FILE, F_OK) == 0)
        ok = false;
    if (!ok) {
        fprintf(stderr, "control_panel: rotation save failed\n");
        cp_status("ROTATION SAVE FAILED - SEE LOG", false);
    }
}

/* display_output, display_mode and display_fit are system-class keys (config.h),
 * saved the same re-read way.  A panel that is not root hands them to the
 * privileged helper, which can refuse; the caller then keeps the old choice, and
 * so does the in-memory Config, since what the page shows is what the next
 * launch gets. */
static bool kms_apply_due;       /* a saved display key waits for the next draw, which holds the fb */

static bool display_key_persist(Config *mem, const char *key, const char *value) {
    Config disk;
    config_init(&disk);
    config_load(&disk);
    config_set(&disk, key, value);
    if (config_save(&disk) != 0) {
        fprintf(stderr, "control_panel: %s save failed\n", key);
        cp_status("SAVE FAILED (NEEDS ROOT)", false);
        return false;
    }
    config_set(mem, key, value);
    kms_apply_due = true;
    return true;
}

/* For the control panel's RESET DEFAULTS, called AFTER config_clear(cfg):
 * removes the key from the file as well, reloads hardware.c's cache and
 * re-applies, so page, file and panel agree on the default — otherwise the
 * backlight keeps a value no longer in the file.  Rotation 0 is the factory
 * state, so the key and the legacy flag file go too; the next launch is
 * landscape. */
static void display_page_reset_defaults(Config *cfg) {
    Config disk;
    config_init(&disk);
    if (config_load(&disk) == 0) {
        config_remove(&disk, "backlight_brightness");
        config_remove(&disk, "blank_minutes");
        profile_blank_forget();
        config_remove(&disk, "rotation");
        config_remove(&disk, "display_output");
        config_remove(&disk, "display_mode");
        config_remove(&disk, "display_fit");
        if (config_save(&disk) != 0)
            fprintf(stderr, "control_panel: backlight default save failed\n");
    }
    hw_reload_config();
    unlink(PORTRAIT_FLAG_FILE);
    display_page_load(cfg);
    apply_backlight(backlight);
    kms_apply_due = true;
}

static void display_page_run_fullscreen(Framebuffer *fb, TouchInput *touch) {
    int test = queued_test;
    queued_test = -1;
    if (test >= 0 && test < DISP_TEST_COUNT)
        disp_tests[test].run(fb, touch);
}

/* ── The two rectangles: EDGES and TOUCHABLE ───────────────────────────── */

/* The screen area the digitiser can actually reach, in LOGICAL pixels — what an
 * app author lays out in.
 *
 * This is NOT expected to be the whole logical screen. The digitiser saturates
 * before the physical panel edge, so a band at each end of Y is visible but not
 * pressable; on RW09 that is ~17 rows at the top and ~16 at the bottom. It is
 * measured per panel, never assumed.
 *
 * Read straight off the published inset rather than re-derived from the curve:
 * that is the same number every app's SCREEN_SAFE_* resolves to, so this row
 * cannot disagree with what layouts actually get. */
static void display_touchable_rect(int *lx0, int *lx1, int *ly0, int *ly1) {
    *lx0 = screen_touch_inset_left;
    *ly0 = screen_touch_inset_top;
    *lx1 = screen_base_width  - 1 - screen_touch_inset_right;
    *ly1 = screen_base_height - 1 - screen_touch_inset_bottom;
}

/* Both rows' values, and the TOUCHABLE colour: one formatter, read by the draw
 * and by the layout receipt, so the width the receipt checks is the text drawn.
 *
 * Visible is not the same as touchable, and the TOUCHABLE row is the only place
 * a reader finds that out without rediscovering it the hard way. A non-zero
 * inset is the CORRECT answer on this hardware — the digitiser saturates before
 * the panel edge — so it is only amber once it is large enough to be
 * suspicious. The band stays drawable either way. */
static uint32_t geom_rows_format(char *edges, size_t elen, char *reach, size_t rlen) {
    snprintf(edges, elen, "T:%d  B:%d  L:%d  R:%d",
             screen_bezel_top, screen_bezel_bottom,
             screen_bezel_left, screen_bezel_right);
    int tx0, tx1, ty0, ty1;
    display_touchable_rect(&tx0, &tx1, &ty0, &ty1);
    snprintf(reach, rlen, "X %d..%d  Y %d..%d", tx0, tx1, ty0, ty1);
    int worst_inset = screen_touch_inset_top;
    if (screen_touch_inset_bottom > worst_inset) worst_inset = screen_touch_inset_bottom;
    if (screen_touch_inset_left   > worst_inset) worst_inset = screen_touch_inset_left;
    if (screen_touch_inset_right  > worst_inset) worst_inset = screen_touch_inset_right;
    return worst_inset > DISP_INSET_SUSPECT ? COLOR_ORANGE : COLOR_GREEN;
}

/* ── Layout ─────────────────────────────────────────────────────────────── */

static Button       rot_btn;
static Button       out_btn, res_btn, fit_btn;
static Button       bl_minus_btn, bl_plus_btn;
static Button       blank_btn;
static Button       test_btns[DISP_TEST_COUNT];

static int  sec_disp_y, bl_label_y, bar_x, bar_y, bar_w;
static int  note_y, visible_y, edges_y, reach_y, sec_tests_y;
static bool stacked;      /* backlight controls on their own row under the label */
/* The rows a unit may lack, filtered once per layout by cp_caps_select().  A KMS
 * display is no capability of cp_caps.h, so the last three are cut by kms_on after. */
enum { DROW_BL, DROW_ROT, DROW_GEOM, DROW_OUT, DROW_RES, DROW_FIT, DROW_COUNT };
static const unsigned disp_row_needs[DROW_COUNT] = {
    CP_NEED_BACKLIGHT, CP_NEED_VRFB, CP_NEED_TOUCH, 0, 0, 0
};
static bool row_on[DROW_COUNT];
static int  test_vis[DISP_TEST_COUNT];    /* disp_tests[] index of each shown test */
static int  test_n;                       /* how many are shown */

#define DISP_BL_LABEL        "BACKLIGHT"
#define DISP_ROT_WIDEST      "ROTATION: 180 (UNSUPPORTED)"
#define DISP_OUT_WIDEST      "OUTPUT: HDMI 2 (NO DISPLAY)"
#define DISP_RES_WIDEST      "RESOLUTION: 3840x2160"
#define DISP_FIT_WIDEST      "PICTURE: FILL"
#define DISP_PORTRAIT_NOTE   "ON NEXT LAUNCH - CALIBRATE AT ROTATION 0"
#define DISP_STEP_BTN_W      45
#define DISP_STEP_BTN_H      30
#define DISP_TEST_BTN_H      50
#define DISP_TEST_GAP        10
#define DISP_INFO_ROW_H      28   /* draw_info_row()'s advance */

/* Re-run whenever the logical screen changes (rebuild_ui()). */
static void display_page_layout(void) {
    int pct_w   = text_measure_width("100%", 2);   /* draw_brightness_bar()'s widest */
    int label_w = text_measure_width(DISP_BL_LABEL, 2);

    CpCaps caps = cp_caps();
    int row_vis[DROW_COUNT];
    int row_n = cp_caps_select(&caps, disp_row_needs, sizeof(unsigned),
                               DROW_COUNT, row_vis);
    for (int i = 0; i < DROW_COUNT; i++) row_on[i] = false;
    for (int i = 0; i < row_n; i++) row_on[row_vis[i]] = true;
    if (!kms_on) {
        row_on[DROW_RES] = false;
        row_on[DROW_FIT] = false;
    }
    row_on[DROW_OUT] = dout_row_shown(kms_on, out_n);
    test_n = cp_caps_select(&caps, &disp_tests[0].needs, sizeof(disp_tests[0]),
                            DISP_TEST_COUNT, test_vis);

    sec_disp_y = CONTENT_Y + CONTENT_TOP_GAP;

    /* One row — label, [-], bar, percentage, [+] — when that fits the content
     * width, otherwise the controls drop under the label.  Decided from
     * measured widths rather than from "is this portrait", so a wide inset
     * cannot push [+] off the touchable rect. */
    bl_label_y    = sec_disp_y + 30;
    int row_bar_x = CONTENT_LEFT + 5 + label_w + 10 + DISP_STEP_BTN_W + 10;
    int row_right = row_bar_x + BAR_WIDTH + 10 + pct_w + 12 + DISP_STEP_BTN_W;
    stacked = (row_right > CONTENT_RIGHT);
    if (!stacked) {
        bar_x = row_bar_x;
        bar_y = bl_label_y;
        bar_w = BAR_WIDTH;
    } else {
        bar_x = CONTENT_LEFT + DISP_STEP_BTN_W + 10;
        bar_y = bl_label_y + 30;
        bar_w = CONTENT_RIGHT - DISP_STEP_BTN_W - 12 - pct_w - 10 - bar_x;
        if (bar_w < 80) bar_w = 80;
    }
    int step_y = bar_y + (BAR_HEIGHT - DISP_STEP_BTN_H) / 2;
    if (!row_on[DROW_BL])   /* no backlight node: no bar, the next row takes its place */
        step_y = sec_disp_y + 30 - DISP_STEP_BTN_H - 12;
    if (row_on[DROW_BL]) button_init_full(&bl_minus_btn, bar_x - 10 - DISP_STEP_BTN_W, step_y,
                     DISP_STEP_BTN_W, DISP_STEP_BTN_H, "-", RGB(80, 80, 80),
                     COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    if (row_on[DROW_BL]) button_init_full(&bl_plus_btn, bar_x + bar_w + 10 + pct_w + 12, step_y,
                     DISP_STEP_BTN_W, DISP_STEP_BTN_H, "+", RGB(80, 80, 80),
                     COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);

    /* The toggle, and under it the note it shows when on — on its own line,
     * because beside the toggle it runs past a portrait content width. */
    int blank_y = step_y + DISP_STEP_BTN_H + 12;
    int blank_w = text_measure_width("SCREEN OFF: NEVER", 2) + 24;
    button_init_full(&blank_btn, CONTENT_LEFT + 5, blank_y, blank_w, DISP_STEP_BTN_H,
                     "", RGB(80, 80, 80), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    int rot_w = text_measure_width(DISP_ROT_WIDEST, 2) + 24;
    if (rot_w > CONTENT_WIDTH - 10) rot_w = CONTENT_WIDTH - 10;
    if (row_on[DROW_ROT]) {
        int rot_y = blank_y + DISP_STEP_BTN_H + 16;
        button_init_full(&rot_btn, CONTENT_LEFT + 5, rot_y,
                         rot_w, DISP_STEP_BTN_H, "", RGB(80, 80, 80), COLOR_WHITE,
                         BTN_COLOR_HIGHLIGHT, 2);
        note_y    = rot_y + DISP_STEP_BTN_H + 8;   /* the note's slot exists only with rotation */
        visible_y = note_y + 20;
    } else {
        note_y    = blank_y;   /* unused */
        visible_y = blank_y + DISP_STEP_BTN_H + 12;
    }

    /* OUTPUT, RESOLUTION and PICTURE take the slot above the info rows. */
    int next_y = row_on[DROW_ROT] ? visible_y : blank_y + DISP_STEP_BTN_H + 16;
    int out_w = text_measure_width(DISP_OUT_WIDEST, 2) + 24;
    if (out_w > CONTENT_WIDTH - 10) {
        out_w = CONTENT_WIDTH - 10;
    }
    int res_w = text_measure_width(DISP_RES_WIDEST, 2) + 24;
    if (res_w > CONTENT_WIDTH - 10) {
        res_w = CONTENT_WIDTH - 10;
    }
    int fit_w = text_measure_width(DISP_FIT_WIDEST, 2) + 24;
    if (fit_w > CONTENT_WIDTH - 10) {
        fit_w = CONTENT_WIDTH - 10;
    }
    if (row_on[DROW_OUT]) {
        button_init_full(&out_btn, CONTENT_LEFT + 5, next_y, out_w, DISP_STEP_BTN_H,
                         "", RGB(80, 80, 80), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
        next_y += DISP_STEP_BTN_H + 16;
    }
    if (row_on[DROW_RES]) {
        button_init_full(&res_btn, CONTENT_LEFT + 5, next_y, res_w, DISP_STEP_BTN_H,
                         "", RGB(80, 80, 80), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
        next_y += DISP_STEP_BTN_H + 16;
    }
    if (row_on[DROW_FIT]) {
        button_init_full(&fit_btn, CONTENT_LEFT + 5, next_y, fit_w, DISP_STEP_BTN_H,
                         "", RGB(80, 80, 80), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
        next_y += DISP_STEP_BTN_H + 16;
    }
    if (row_on[DROW_OUT] || row_on[DROW_RES] || row_on[DROW_FIT]) {
        visible_y = next_y - 4;
    }
    int info_bottom = visible_y + DISP_INFO_ROW_H;
    if (row_on[DROW_GEOM]) {
        edges_y     = visible_y + DISP_INFO_ROW_H;
        reach_y     = edges_y + DISP_INFO_ROW_H;
        info_bottom = reach_y + DISP_INFO_ROW_H;
    }

    /* The tests: one row of three where every label fits a third at scale 2
     * (landscape), otherwise two columns, each as wide as half the content. */
    sec_tests_y = info_bottom + 12;
    int cols    = 3;
    int btn_w   = (CONTENT_WIDTH - (cols - 1) * DISP_TEST_GAP) / cols;
    for (int i = 0; i < test_n; i++)
        if (!ui_label_fits(disp_tests[test_vis[i]].name, 2, btn_w)) cols = 2;
    btn_w       = (CONTENT_WIDTH - (cols - 1) * DISP_TEST_GAP) / cols;
    int grid_y  = sec_tests_y + 26;
    UiRect test_r[test_n];
    ui_flow_place(test_n, btn_w, DISP_TEST_BTN_H, DISP_TEST_GAP,
                  DISP_TEST_GAP, CONTENT_LEFT, grid_y, CONTENT_WIDTH, cols, 0,
                  test_r);
    for (int i = 0; i < test_n; i++)
        button_init_full(&test_btns[i], test_r[i].x, test_r[i].y,
                         test_r[i].w, test_r[i].h, disp_tests[test_vis[i]].name,
                         RGB(34, 34, 34), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);

    /* ⚠️ THE RECEIPT, in the settings stack's shape.  Everything here hangs off
     * CONTENT_Y, which comes from a per-unit touch inset, so a row pushed past
     * the touchable rect looks perfect in a screenshot and is dead to a finger.
     * The last test button is the lowest widget; the right edge is the widest of
     * the toggle's hit box, the note, [+] and the test grid, each read off the
     * widget as placed, not re-derived.  A test label wider than its button, or
     * an EDGES / TOUCHABLE value past the content edge, is cut, and counted. */
    {
        int clipped = 0;
        for (int i = 0; i < test_n; i++)
            if (!ui_label_fits(disp_tests[test_vis[i]].name, 2, test_btns[i].width))
                clipped++;
        char edges[48], reach[48], cut[48];
        int value_x = CONTENT_LEFT + (CONTENT_WIDTH < 600 ? 150 : 270);   /* draw_info_row()'s */
        geom_rows_format(edges, sizeof(edges), reach, sizeof(reach));
        if (row_on[DROW_GEOM]) {
            if (fit_value(edges, value_x, 2, cut, sizeof(cut))) clipped++;
            if (fit_value(reach, value_x, 2, cut, sizeof(cut))) clipped++;
        }
        const Button *last = &test_btns[test_n - 1];
        int bottom = (last->y + last->height) - CONTENT_Y;
        int right  = blank_btn.x + blank_btn.width;
        if (row_on[DROW_ROT]) {
            if (rot_btn.x + rot_btn.width > right) right = rot_btn.x + rot_btn.width;
            int note_r = CONTENT_LEFT + 5 + text_measure_width(DISP_PORTRAIT_NOTE, 1);
            if (note_r > right) right = note_r;
        }
        if (row_on[DROW_BL] && bl_plus_btn.x + bl_plus_btn.width > right)
            right = bl_plus_btn.x + bl_plus_btn.width;
        const struct { int on; const Button *btn; const char *widest; } kms_rows[] = {
            { row_on[DROW_OUT], &out_btn, DISP_OUT_WIDEST },
            { row_on[DROW_RES], &res_btn, DISP_RES_WIDEST },
            { row_on[DROW_FIT], &fit_btn, DISP_FIT_WIDEST },
        };
        for (size_t i = 0; i < sizeof(kms_rows) / sizeof(kms_rows[0]); i++) {
            if (!kms_rows[i].on) {
                continue;
            }
            if (!ui_label_fits(kms_rows[i].widest, 2, kms_rows[i].btn->width)) {
                clipped++;
            }
            if (kms_rows[i].btn->x + kms_rows[i].btn->width > right) {
                right = kms_rows[i].btn->x + kms_rows[i].btn->width;
            }
        }
        for (int i = 0; i < test_n; i++)
            if (test_btns[i].x + test_btns[i].width > right)
                right = test_btns[i].x + test_btns[i].width;
        const char *verdict = bottom > CONTENT_H     ? "⚠ PAST CONTENT BOTTOM"
                            : right  > CONTENT_RIGHT ? "⚠ PAST CONTENT RIGHT"
                            : "fits";
        printf("control_panel: display stack %s — bottom +%d of CONTENT_H %d, "
               "right %d of CONTENT_RIGHT %d, %d label(s) cut, tests in %d "
               "column(s) (safe %dx%d, %s)\n",
               verdict, bottom, CONTENT_H, right, CONTENT_RIGHT, clipped, cols,
               SCREEN_SAFE_WIDTH, SCREEN_SAFE_HEIGHT,
               CONTENT_WIDTH < 600 ? "portrait" : "landscape");
    }
}

/* ── Draw and input ─────────────────────────────────────────────────────── */

static void display_page_draw(Framebuffer *fb) {
    if (kms_apply_due) {
        kms_apply_due = false;
        if (fb_kms_apply(fb) != 0) {
            cp_status("DISPLAY CHANGE FAILED", false);
        }
    }
    draw_section_header(fb, sec_disp_y, "DISPLAY");

    if (row_on[DROW_BL]) {
    fb_draw_text(fb, CONTENT_LEFT + 5, bl_label_y + 2, DISP_BL_LABEL, COLOR_LABEL, 2);
    button_draw(fb, &bl_minus_btn);
    draw_brightness_bar(fb, bar_x, bar_y, backlight, BACKLIGHT_MIN, 100, bar_w, true);
    button_draw(fb, &bl_plus_btn);
    }

    char bl[32];
    blank_label(bl, sizeof(bl), blank_min);
    button_set_text(&blank_btn, bl);
    button_draw(fb, &blank_btn);

    if (row_on[DROW_ROT]) {
    char rl[48];
    rotation_label(rl, sizeof(rl), rot_deg, rot_vrfb);
    button_set_text(&rot_btn, rl);
    button_draw(fb, &rot_btn);
    }
    if (row_on[DROW_ROT] && rot_deg != 0)
        fb_draw_text(fb, CONTENT_LEFT + 5, note_y, DISP_PORTRAIT_NOTE,
                     RGB(255, 200, 80), 1);

    if (row_on[DROW_OUT]) {
        char ol[48], txt[64];
        dout_label(out_list, out_n, out_sel, ol, sizeof(ol));
        snprintf(txt, sizeof(txt), "OUTPUT: %s", ol);
        button_set_text(&out_btn, txt);
        button_draw(fb, &out_btn);
    }
    if (row_on[DROW_RES]) {
        char rv[24], txt[48];
        dmode_value(res_list, res_n, res_sel, rv, sizeof(rv));
        snprintf(txt, sizeof(txt), "RESOLUTION: %s", rv);
        button_set_text(&res_btn, txt);
        button_draw(fb, &res_btn);
    }
    if (row_on[DROW_FIT]) {
        button_set_text(&fit_btn, fit_fill ? "PICTURE: FILL" : "PICTURE: FIT");
        button_draw(fb, &fit_btn);
    }

    char buf[48];
    snprintf(buf, sizeof(buf), "%dx%d OF %dx%d",
             (int)fb->width, (int)fb->height,
             screen_panel_width, screen_panel_height);
    draw_info_row(fb, visible_y, "VISIBLE:", buf, COLOR_WHITE);

    char edges[48], reach[48];
    uint32_t reach_color = geom_rows_format(edges, sizeof(edges), reach, sizeof(reach));
    if (row_on[DROW_GEOM]) {
        draw_info_row(fb, edges_y, "EDGES:", edges, COLOR_WHITE);
        draw_info_row(fb, reach_y, "TOUCHABLE:", reach, reach_color);
    }

    draw_section_header(fb, sec_tests_y, "TESTS");
    for (int i = 0; i < test_n; i++)
        button_draw(fb, &test_btns[i]);
}

static CpPageResult display_page_input(Config *cfg, int tx, int ty,
                                       bool touching, uint32_t now) {
    CpPageResult act = CP_PAGE_IDLE;

    if (row_on[DROW_ROT] && button_update(&rot_btn, tx, ty, touching, now)) {
        rot_deg = rotation_next_degrees(rot_deg);
        rotation_persist(cfg);
        act = CP_PAGE_REDRAW;
    }

    if (row_on[DROW_OUT] && button_update(&out_btn, tx, ty, touching, now)) {
        char v[CONFIG_VAL_LEN];
        dout_value(out_list, out_n, dmode_next(out_sel, out_n), v, sizeof(v));
        if (display_key_persist(cfg, "display_output", v)) {
            snprintf(out_stored, sizeof(out_stored), "%s", v);
            kms_scan();   /* the new connector offers its own modes */
        }
        act = CP_PAGE_REDRAW;
    }

    if (row_on[DROW_RES] && button_update(&res_btn, tx, ty, touching, now)) {
        int next = dmode_next(res_sel, res_n);
        char v[CONFIG_VAL_LEN];
        dmode_value(res_list, res_n, next, v, sizeof(v));
        if (strcmp(v, res_stored) != 0 && display_key_persist(cfg, "display_mode", v)) {
            snprintf(res_stored, sizeof(res_stored), "%s", v);
            res_sel = next;
        }
        act = CP_PAGE_REDRAW;
    }

    if (row_on[DROW_FIT] && button_update(&fit_btn, tx, ty, touching, now)) {
        if (display_key_persist(cfg, "display_fit", dmode_fit_value(!fit_fill))) {
            fit_fill = !fit_fill;
        }
        act = CP_PAGE_REDRAW;
    }

    int step = 0;
    if (row_on[DROW_BL] && button_update(&bl_minus_btn, tx, ty, touching, now)) step = -10;
    if (row_on[DROW_BL] && button_update(&bl_plus_btn, tx, ty, touching, now))  step = +10;
    if (step) {
        int before = backlight;
        backlight = clamp_backlight(backlight + step);
        if (backlight != before) {
            backlight_persist(cfg);
            apply_backlight(backlight);
            act = CP_PAGE_REDRAW;
        }
    }

    if (button_update(&blank_btn, tx, ty, touching, now)) {
        int at = 0;
        for (int i = 0; i < BLANK_CHOICE_COUNT; i++)
            if (blank_choices[i] == blank_min) at = i;
        blank_min = blank_choices[(at + 1) % BLANK_CHOICE_COUNT];
        blank_persist(cfg);
        act = CP_PAGE_REDRAW;
    }

    for (int i = 0; i < test_n; i++) {
        if (button_update(&test_btns[i], tx, ty, touching, now)) {
            queued_test = test_vis[i];
            act = CP_PAGE_FULLSCREEN;
        }
    }
    return act;
}

/* Keyboard focus: what input() hit-tests. */
static int display_page_focusables(UiRect *out, int max) {
    int n = row_on[DROW_ROT] ? focus_add_button(out, 0, max, &rot_btn) : 0;
    if (row_on[DROW_BL]) n = focus_add_button(out, n, max, &bl_minus_btn);
    if (row_on[DROW_BL]) n = focus_add_button(out, n, max, &bl_plus_btn);
    n = focus_add_button(out, n, max, &blank_btn);
    if (row_on[DROW_OUT]) {
        n = focus_add_button(out, n, max, &out_btn);
    }
    if (row_on[DROW_RES]) {
        n = focus_add_button(out, n, max, &res_btn);
    }
    if (row_on[DROW_FIT]) {
        n = focus_add_button(out, n, max, &fit_btn);
    }
    for (int i = 0; i < test_n; i++)
        n = focus_add_button(out, n, max, &test_btns[i]);
    return n;
}

const CpPage cp_display_page = {
    .name           = "Display",
    .icon           = "cp_display",
    .load           = display_page_load,
    .enter          = display_page_enter,
    .layout         = display_page_layout,
    .draw           = display_page_draw,
    .input          = display_page_input,
    .focusables     = display_page_focusables,
    .run_fullscreen = display_page_run_fullscreen,
    .reset_defaults = display_page_reset_defaults,
};
