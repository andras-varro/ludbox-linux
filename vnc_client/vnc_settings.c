/*
 * VNC Settings GUI — touch-driven settings screen
 *
 * Renders directly to the 800×480 RGB565 framebuffer using existing
 * rendering primitives.  Allows viewing and editing VNC connection
 * parameters without SSH access.
 *
 * Layout: the constants block below.  Everything bottom-anchored, and the row
 * block itself, is computed at runtime from SCREEN_SAFE_BOTTOM.
 *
 * Keypad modes:
 *   NUMERIC — 0-9, dot, colon (for HOST and PORT)
 *   FULL    — letters (with shift), digits, symbols (for PASSWORD)
 *   ALPHA   — letters, digits, space (for ENCODINGS)
 */

#include "vnc_settings.h"
#include "vnc_settings_back.h"
#include "top_bar.h"
#include "vnc_renderer.h"
#include "vnc_input.h"
#include "vnc_ui.h"
#include "config.h"
#include "../native_apps/common/framebuffer.h"
#include "../native_apps/common/touch_input.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <ctype.h>

/* ── UI scale ──────────────────────────────────────────────────────── */
/* This screen is laid out for an 800x480 panel.  On a larger native surface
 * (Raspberry Pi) the chrome must keep its physical size, so every pixel
 * constant goes through VNC_U() and every text scale through fb_ui_text().  Both are
 * the identity at 100 %, i.e. on the RW20.  fb_ui_scale_pct() is used directly,
 * not fb_ui_px_x(): that one also folds in the bezel shrink, which this layout
 * already absorbs through SCREEN_SAFE_*. */
static void ui_text(Framebuffer *fb, int x, int y, const char *text,
                    uint16_t color, int scale) {
    vnc_renderer_draw_text(fb, x, y, text, color, fb_ui_text(scale));
}

static int ui_text_w(const char *text, int scale) {
    return vnc_renderer_text_width(text, fb_ui_text(scale));
}

/* ── Layout constants ──────────────────────────────────────────────── */
/*
 * SCREEN SIZE IS RUNTIME.  fb->width / fb->height are the logical (visible)
 * surface, which shrinks with the bezel margins (800x450 at the shipped
 * 15/15/0/0).  Not all of it is PRESSABLE, though: the digitizer saturates
 * before the panel edge, so everything on this screen — it is nothing but
 * buttons — is laid out inside SCREEN_SAFE_*, the measured visible-and-
 * touchable rectangle.  The bottom-anchored parts (action button row, numeric
 * keypad, full keypad panel) and the settings-row pitch are therefore computed
 * from SCREEN_SAFE_BOTTOM by the helpers below rather than from fb->height or a
 * constant.
 * Both the draw path and the hit-test path must call the SAME helper, or a
 * button will be drawn somewhere it cannot be tapped.
 *
 * SCREEN_SAFE_* is only correct after touch_init(), which vnc_client.c does
 * before this screen can ever open.  It is zero-inset on an unswept panel, so
 * the layout then matches what it always was.
 */

/* The page header is the shared top bar (common/top_bar.c): back arrow and title, laid out from
 * SCREEN_VISIBLE_* / SCREEN_SAFE_*.  Kept out of SettingsState: top_bar_draw rewrites its own
 * layout fields and the redraw test is a memcmp of the whole state. */
static TopBar g_bar;
#define ROW_COUNT         8
#define ROW_GAP           VNC_U(4)        /* vertical gap between rows */
#define ROW_H_MAX        VNC_U(48)        /* row height where there is room to spare */
#define ROW_H_MIN        VNC_U(30)        /* floor — below this a row stops being a target */
#define ROW_BLOCK_GAP     VNC_U(6)        /* clearance between the last row and the status line */
/*
 * ROW HEIGHT IS RUNTIME, for the same reason the button row is.  The block has to
 * fit between the first row and the status line, and the status line is anchored to
 * SCREEN_SAFE_BOTTOM, which is per-unit.  A seventh row at the old fixed 52 px
 * pitch would run to y=408 and land on top of the status line (366 on RW09) —
 * which is exactly why the content-area control was config-file-only until now.
 * settings_row_pitch() divides the space that is
 * actually there and caps at the old 52, so a taller surface looks unchanged.
 */

/* Row internal layout */
#define LABEL_X           VNC_U(20)
#define VALUE_FIELD_X     VNC_U(160)
#define VALUE_FIELD_W     VNC_U(520)
#define VALUE_TEXT_X      VNC_U(168)      /* 8px padding inside value field */
#define ROW_BTN_X         VNC_U(700)
#define ROW_BTN_W         VNC_U(80)

/* In-row control column, shared by the COMPRESS/QUALITY +/- pair and the
 * CONTENT toggle.  Both the draw path and the hit-test path read these — a
 * literal in one and a constant in the other is how a button ends up drawn
 * where it cannot be tapped. */
#define PM_BTN_W          VNC_U(60)
#define PM_MINUS_X        VNC_U(620)
#define PM_PLUS_X         VNC_U(700)
#define PM_BTN_INSET       VNC_U(4)       /* vertical inset inside the row */
#define TOGGLE_BTN_X      PM_MINUS_X
#define TOGGLE_BTN_W      VNC_U(140)      /* spans the [-] and [+] columns */

/* Action buttons.  BOTTOM_GAP is a visual gap only — SCREEN_SAFE_BOTTOM already
 * excludes the band where the digitizer stops reporting, so the 20 px this used
 * to reserve by hand is no longer needed (and reserving it twice would push the
 * status line onto the last settings row). */
#define ACT_BTN_H         VNC_U(48)
#define ACT_BTN_BOTTOM_GAP VNC_U(4)
#define ACT_BTN_MARGIN    VNC_U(20)       /* the page's side margin (LABEL_X, KP_INPUT_X) */
#define ACT_BTN_W         VNC_U(200)
/* LEAVE VNC is the only button: alone, right-aligned in the row. */
#define ACT_BTN_EXIT_X    (SCREEN_SAFE_RIGHT - ACT_BTN_MARGIN - ACT_BTN_W)

/* ── Numeric keypad overlay (anchored to the bottom of the safe rect) ── */
#define KP_BLOCK_H        VNC_U(192)      /* key rows: 0, 54, 108 + a 30px-tall row */
#define KP_BOTTOM_GAP     VNC_U(4)        /* visual gap; the dead band is already out */
#define KP_INPUT_X        VNC_U(20)
#define KP_INPUT_W        VNC_U(760)
#define KP_INPUT_H        VNC_U(36)
#define KP_KEY_W          VNC_U(80)
#define KP_KEY_H          VNC_U(48)
#define KP_MAX_LEN        255

/* ── Full/Alpha keypad overlay (larger, nearly full screen) ────────── */
#define FKP_X             VNC_U(50)
#define FKP_Y             VNC_U(40)
#define FKP_W             VNC_U(700)
#define FKP_BOTTOM_GAP    VNC_U(10)

/* Full/Alpha key grid sizing */
#define FKP_COLS          10
#define FKP_KEY_W         VNC_U(66)
#define FKP_KEY_H         VNC_U(44)
#define FKP_KEY_PAD       VNC_U(4)       /* padding between keys */

/* Input field within full keypad overlay */
#define FKP_INPUT_X       (FKP_X + VNC_U(10))
#define FKP_INPUT_Y       (FKP_Y + VNC_U(30))
#define FKP_INPUT_W       (FKP_W - VNC_U(20))
#define FKP_INPUT_H       VNC_U(36)

/* First row of letter keys Y position */
#define FKP_KEYS_Y        (FKP_INPUT_Y + FKP_INPUT_H + VNC_U(10))

/* ── Runtime layout helpers ────────────────────────────────────────── */
/* The draw path and the hit-test path must both call these; a constant in one
 * and a helper in the other draws buttons where they cannot be tapped.
 * They anchor to SCREEN_SAFE_BOTTOM, not fb->height: the last ~16 logical rows
 * are visible but unreachable on a swept panel. */

static int settings_act_btn_y(const Framebuffer *fb) {
    (void)fb;
    return SCREEN_SAFE_BOTTOM - ACT_BTN_BOTTOM_GAP - ACT_BTN_H;
}

/* The first row sits a row gap under the top bar's rule (the bar's bottom row). */
static int settings_first_row_y(const Framebuffer *fb) {
    (void)fb;
    return TOP_BAR_BOTTOM + ROW_GAP;
}

static int settings_status_y(const Framebuffer *fb) {
    return settings_act_btn_y(fb) - 20;
}

/* Row block geometry.  The pitch is derived from the space between the first row
 * and the status line rather than fixed, so seven rows fit on the shortest safe
 * rectangle a swept panel can produce. */
static int settings_row_pitch(const Framebuffer *fb) {
    int avail = settings_status_y(fb) - ROW_BLOCK_GAP - settings_first_row_y(fb);
    int pitch = avail / ROW_COUNT;
    if (pitch > ROW_H_MAX + ROW_GAP) pitch = ROW_H_MAX + ROW_GAP;
    if (pitch < ROW_H_MIN + ROW_GAP) pitch = ROW_H_MIN + ROW_GAP;
    return pitch;
}

static int settings_row_h(const Framebuffer *fb) {
    return settings_row_pitch(fb) - ROW_GAP;
}

static int settings_row_y(const Framebuffer *fb, int row) {
    return settings_first_row_y(fb) + row * settings_row_pitch(fb);
}

/* Height of the in-row controls (+/- and TOGGLE), inset inside the row. */
static int settings_pm_h(const Framebuffer *fb) {
    return settings_row_h(fb) - 2 * PM_BTN_INSET;
}

/* Top of the numeric keypad's key block; everything else hangs off it. */
static int kp_top(const Framebuffer *fb) {
    (void)fb;
    return SCREEN_SAFE_BOTTOM - KP_BLOCK_H - KP_BOTTOM_GAP;
}
/* Panel top sits far enough above the input field for the title to clear it
 * (title is drawn at panel_y + 1 and is 8 px tall at scale 1). */
static int kp_panel_y(const Framebuffer *fb) { return kp_top(fb) - VNC_U(62); }
static int kp_input_y(const Framebuffer *fb) { return kp_top(fb) - VNC_U(44); }

/* Full/alpha keypad panel height (its top edge FKP_Y is fixed). */
static int fkp_panel_h(const Framebuffer *fb) {
    (void)fb;
    return SCREEN_SAFE_BOTTOM - FKP_Y - FKP_BOTTOM_GAP;
}

/* ── Keypad button geometry for NUMERIC mode ───────────────────────── */

typedef struct {
    const char *label;
    int x, dy, w, h;    /* 800x480 design pixels (VNC_U() at every use); dy = offset below kp_top(fb) */
} KeypadButton;

/* Row 1: digits 1-5 */
/* Row 2: digits 6-0 */
/* Row 3: . : CLEAR */
/* BACKSPACE spans rows 1-2 on the right */
/* Row 4: CANCEL  OK */
static const KeypadButton kp_buttons[] = {
    /* Row 1: digits */
    { "1",    20,   0,  80, 48 },
    { "2",   110,   0,  80, 48 },
    { "3",   200,   0,  80, 48 },
    { "4",   290,   0,  80, 48 },
    { "5",   380,   0,  80, 48 },
    /* Row 2: digits */
    { "6",    20,  54,  80, 48 },
    { "7",   110,  54,  80, 48 },
    { "8",   200,  54,  80, 48 },
    { "9",   290,  54,  80, 48 },
    { "0",   380,  54,  80, 48 },
    /* Row 3: . : CLEAR */
    { ".",    20, 108,  80, 48 },
    { ":",   110, 108,  80, 48 },
    { "CLR", 200, 108, 170, 48 },
    /* BACKSPACE (tall, spanning rows 1-2) */
    { "<-",  520,   0, 140, 102 },
    /* Bottom row: CANCEL, OK */
    { "CANCEL", 200, 162, 160, 28 },
    { "OK",     440, 162, 160, 28 },
};
#define KP_NUM_BUTTONS  (sizeof(kp_buttons) / sizeof(kp_buttons[0]))

/* Absolute Y of a numeric-keypad button on the current surface. */
static int kp_btn_y(const Framebuffer *fb, const KeypadButton *btn) {
    return kp_top(fb) + VNC_U(btn->dy);
}

/* ── Keypad mode enum ──────────────────────────────────────────────── */

typedef enum {
    KEYPAD_NUMERIC,    /* 0-9, dot, colon — for HOST and PORT */
    KEYPAD_FULL,       /* Letters (with shift), digits, symbols — for PASSWORD */
    KEYPAD_ALPHA,      /* Letters, digits, space — for ENCODINGS */
} KeypadMode;

/* ── State ─────────────────────────────────────────────────────────── */

typedef enum {
    SCREEN_MAIN,
    SCREEN_KEYPAD
} SettingsScreen;

typedef struct {
    VNCConfig       working;        /* Working copy of config */
    VNCConfig      *live;           /* Pointer to the live config */
    Framebuffer    *fb;
    TouchInput     *touch;
    const char     *config_path;
    SettingsScreen  screen;
    int             editing_field;  /* 0=HOST, 1=PORT, 2=PASSWORD, 3=ENCODINGS */
    char            keypad_buf[KP_MAX_LEN + 1];
    int             keypad_cursor;
    int             keypad_max_len; /* max input length for current field */
    KeypadMode      keypad_mode;
    bool            shift_active;   /* For FULL mode: uppercase vs lowercase */
    int             save_error;     /* >0 = show error countdown (frames) */
    /* Pad / keyboard focus (focus_rects() order).  Hidden until the first
     * navigation key, hidden again by a touch.  Kept in the struct so a move
     * schedules a repaint through the same memcmp as everything else. */
    int             focus;          /* index on the current screen */
    int             focus_main;     /* the main screen's, kept while a keypad is up */
    bool            focus_on;       /* ring shown */
    /* Mouse pointer, copied from VncNavInput each frame so a move schedules a
     * repaint through the same memcmp.  Shown from the first motion, hidden
     * by a finger or a nav key. */
    bool            ptr_on;
    int             ptr_x, ptr_y;   /* logical, inside SCREEN_SAFE_* */
} SettingsState;

/* Forward declarations */
static void draw_main_screen(SettingsState *st);
static void draw_keypad(SettingsState *st);
static void draw_keypad_full(SettingsState *st);
static void draw_focus(SettingsState *st);
static void draw_pointer(SettingsState *st);
static int  handle_main_touch(SettingsState *st, int tx, int ty);
static int  handle_keypad_touch(SettingsState *st, int tx, int ty);
static int  handle_keypad_full_touch(SettingsState *st, int tx, int ty);
static int  save_config_file(const VNCConfig *cfg, const char *path);

/* ── Draw the main settings screen ─────────────────────────────────── */

static void draw_main_screen(SettingsState *st) {
    Framebuffer *fb = st->fb;
    const int sw = (int)fb->width;
    const int act_btn_y = settings_act_btn_y(fb);
    const int status_y  = settings_status_y(fb);
    const int rh        = settings_row_h(fb);
    const int pm_h      = settings_pm_h(fb);
    /* Baseline that centres 16px-tall scale-2 text in a row of height rh. */
    const int text_dy   = (rh - 8 * fb_ui_text(2)) / 2;

    vnc_renderer_clear_screen(fb);

    /* ── Top bar: back arrow + title ────────────────────────── */
    g_bar.title = "VNC SETTINGS";
    g_bar.title_color = COLOR_WHITE;
    g_bar.title_scale = 3;
    g_bar.title_cut = false;
    top_bar_draw(fb, &g_bar);

    /* ── Settings rows ──────────────────────────────────────── */
    const char *labels[] = { "HOST", "PORT", "PASSWORD", "ENCODINGS", "COMPRESS",
                             "QUALITY", "CONTENT", "KEEP ON" };

    for (int i = 0; i < ROW_COUNT; i++) {
        int ry = settings_row_y(fb, i);

        /* Alternating row background for readability */
        uint16_t row_bg = (i % 2 == 0) ? RGB565(15, 15, 15) : RGB565(25, 25, 25);
        vnc_renderer_fill_rect(fb, 0, ry, sw, rh, row_bg);

        /* Label column */
        ui_text(fb, LABEL_X, ry + text_dy, labels[i], RGB565_WHITE, 2);

        /* Value field background */
        vnc_renderer_fill_rect(fb, VALUE_FIELD_X, ry, VALUE_FIELD_W, rh, RGB565(30, 30, 30));

        char val_str[256];
        switch (i) {
        case 0: /* HOST — editable via keypad */
            snprintf(val_str, sizeof(val_str), "%.42s", st->working.host);
            ui_text(fb, VALUE_TEXT_X, ry + text_dy, val_str, RGB565_YELLOW, 2);
            vnc_draw_button(fb, ROW_BTN_X, ry, ROW_BTN_W, rh,
                        "[>]", RGB565(0, 60, 120), RGB565_WHITE, 2);
            break;

        case 1: /* PORT — editable via keypad */
            snprintf(val_str, sizeof(val_str), "%d", st->working.port);
            ui_text(fb, VALUE_TEXT_X, ry + text_dy, val_str, RGB565_YELLOW, 2);
            vnc_draw_button(fb, ROW_BTN_X, ry, ROW_BTN_W, rh,
                        "[>]", RGB565(0, 60, 120), RGB565_WHITE, 2);
            break;

        case 2: /* PASSWORD — editable via FULL keypad */
            ui_text(fb, VALUE_TEXT_X, ry + text_dy, "********", RGB565_YELLOW, 2);
            vnc_draw_button(fb, ROW_BTN_X, ry, ROW_BTN_W, rh,
                        "[>]", RGB565(0, 60, 120), RGB565_WHITE, 2);
            break;

        case 3: /* ENCODINGS — editable via ALPHA keypad */
            snprintf(val_str, sizeof(val_str), "%.42s", st->working.encodings);
            ui_text(fb, VALUE_TEXT_X, ry + text_dy, val_str, RGB565_YELLOW, 2);
            vnc_draw_button(fb, ROW_BTN_X, ry, ROW_BTN_W, rh,
                        "[>]", RGB565(0, 60, 120), RGB565_WHITE, 2);
            break;

        case 4: /* COMPRESS — +/- buttons (1-9) */
            snprintf(val_str, sizeof(val_str), "%d", st->working.compress_level);
            ui_text(fb, VALUE_TEXT_X, ry + text_dy, val_str, RGB565_YELLOW, 2);
            vnc_draw_button(fb, PM_MINUS_X, ry + PM_BTN_INSET, PM_BTN_W, pm_h,
                        "-", RGB565(0, 80, 80), RGB565_WHITE, 2);
            vnc_draw_button(fb, PM_PLUS_X, ry + PM_BTN_INSET, PM_BTN_W, pm_h,
                        "+", RGB565(0, 80, 80), RGB565_WHITE, 2);
            break;

        case 5: /* QUALITY — +/- buttons (1-9) */
            snprintf(val_str, sizeof(val_str), "%d", st->working.quality_level);
            ui_text(fb, VALUE_TEXT_X, ry + text_dy, val_str, RGB565_YELLOW, 2);
            vnc_draw_button(fb, PM_MINUS_X, ry + PM_BTN_INSET, PM_BTN_W, pm_h,
                        "-", RGB565(0, 80, 80), RGB565_WHITE, 2);
            vnc_draw_button(fb, PM_PLUS_X, ry + PM_BTN_INSET, PM_BTN_W, pm_h,
                        "+", RGB565(0, 80, 80), RGB565_WHITE, 2);
            break;

        case 6: /* CONTENT — where the remote desktop is drawn */
            /* SAFE keeps every pixel of the remote desktop inside finger reach;
             * FULL gives it the whole visible surface and accepts that a band at
             * each end cannot be tapped.  Moves the PICTURE only — this screen's
             * own buttons stay in the safe rect either way. */
            ui_text(fb, VALUE_TEXT_X, ry + text_dy,
                                   st->working.content_full ? "FULL (EDGES UNTAPPABLE)"
                                                            : "SAFE (ALL TAPPABLE)",
                                   st->working.content_full ? RGB565(255, 140, 0)
                                                            : RGB565_YELLOW, 2);
            vnc_draw_button(fb, TOGGLE_BTN_X, ry + PM_BTN_INSET, TOGGLE_BTN_W, pm_h,
                        "TOGGLE", RGB565(0, 80, 80), RGB565_WHITE, 2);
            break;

        case 7: /* KEEP ON — this app's own blanking choice; OFF follows the system */
            ui_text(fb, VALUE_TEXT_X, ry + text_dy,
                                   st->working.keep_screen_on ? "ON (NEVER BLANKS)"
                                                              : "OFF (FOLLOWS SYSTEM)",
                                   st->working.keep_screen_on ? RGB565(255, 140, 0)
                                                              : RGB565_YELLOW, 2);
            vnc_draw_button(fb, TOGGLE_BTN_X, ry + PM_BTN_INSET, TOGGLE_BTN_W, pm_h,
                        "TOGGLE", RGB565(0, 80, 80), RGB565_WHITE, 2);
            break;
        }
    }

    /* ── Status / hint line ──────────────────────────────────── */
    {
        /* One status band, shared: the error replaces the hint rather than
         * stacking above it, which on a 450-row surface would collide with
         * the last settings row. */
        if (st->save_error > 0) {
            const char *err = "SAVE FAILED — config file not writable";
            int tw = ui_text_w(err, 2);
            ui_text(fb, (sw - tw) / 2, status_y, err,
                                   RGB565_RED, 2);
        } else {
            const char *hint = "TOUCH A ROW TO EDIT  |  CONTENT APPLIES ON BACK";
            int tw = ui_text_w(hint, 1);
            ui_text(fb, (sw - tw) / 2, status_y, hint,
                                   RGB565_GREY, 1);
        }
    }

    /* ── Action buttons ──────────────────────────────────────── */
    /* Secondary action: dark fill and a grey outline, so it does not compete
     * with the rows.  Back is the top bar's arrow. */
    vnc_draw_button(fb, ACT_BTN_EXIT_X, act_btn_y, ACT_BTN_W, ACT_BTN_H,
                "LEAVE VNC", RGB565(20, 20, 20), RGB565_GREY, 2);

    draw_focus(st);
    draw_pointer(st);
    fb_swap(fb);
}

/* ── Handle touch on main screen ───────────────────────────────────── */
/*
 * Returns:
 *   -1              no action (continue loop)
 *   SETTINGS_BACK   user pressed Back (the top bar's arrow)
 *   SETTINGS_EXIT   user pressed Leave VNC
 *   99              switch to keypad screen
 */
static int handle_main_touch(SettingsState *st, int tx, int ty) {
    const int act_btn_y = settings_act_btn_y(st->fb);
    const int rh        = settings_row_h(st->fb);
    const int pm_h      = settings_pm_h(st->fb);

    /* ── Top bar's back arrow: the only Back ───────────────── */
    if (top_bar_hit(&g_bar.L, tx, ty) == TB_BACK)
        return SETTINGS_BACK;

    /* ── Action buttons ────────────────────────────────────── */
    if (vnc_hit_rect(tx, ty, ACT_BTN_EXIT_X, act_btn_y, ACT_BTN_W, ACT_BTN_H))
        return SETTINGS_EXIT;

    /* ── Row touches ───────────────────────────────────────── */
    for (int i = 0; i < ROW_COUNT; i++) {
        int ry = settings_row_y(st->fb, i);
        if (ty < ry || ty >= ry + rh)
            continue;

        switch (i) {
        case 0: /* HOST — open NUMERIC keypad */
            st->editing_field = 0;
            st->keypad_mode = KEYPAD_NUMERIC;
            st->keypad_max_len = (int)(sizeof(st->working.host) - 1);
            strncpy(st->keypad_buf, st->working.host, KP_MAX_LEN);
            st->keypad_buf[KP_MAX_LEN] = '\0';
            st->keypad_cursor = (int)strlen(st->keypad_buf);
            st->shift_active = false;
            st->screen = SCREEN_KEYPAD;
            return 99;

        case 1: /* PORT — open NUMERIC keypad */
            st->editing_field = 1;
            st->keypad_mode = KEYPAD_NUMERIC;
            st->keypad_max_len = 5; /* max 65535 */
            snprintf(st->keypad_buf, KP_MAX_LEN + 1, "%d", st->working.port);
            st->keypad_cursor = (int)strlen(st->keypad_buf);
            st->shift_active = false;
            st->screen = SCREEN_KEYPAD;
            return 99;

        case 2: /* PASSWORD — open FULL keypad */
            st->editing_field = 2;
            st->keypad_mode = KEYPAD_FULL;
            st->keypad_max_len = 8; /* VncAuth limit */
            strncpy(st->keypad_buf, st->working.password, KP_MAX_LEN);
            st->keypad_buf[KP_MAX_LEN] = '\0';
            st->keypad_cursor = (int)strlen(st->keypad_buf);
            st->shift_active = false;
            st->screen = SCREEN_KEYPAD;
            return 99;

        case 3: /* ENCODINGS — open ALPHA keypad */
            st->editing_field = 3;
            st->keypad_mode = KEYPAD_ALPHA;
            st->keypad_max_len = (int)(sizeof(st->working.encodings) - 1);
            strncpy(st->keypad_buf, st->working.encodings, KP_MAX_LEN);
            st->keypad_buf[KP_MAX_LEN] = '\0';
            st->keypad_cursor = (int)strlen(st->keypad_buf);
            st->shift_active = false;
            st->screen = SCREEN_KEYPAD;
            return 99;

        case 4: /* COMPRESS +/- */
            if (vnc_hit_rect(tx, ty, PM_MINUS_X, ry + PM_BTN_INSET, PM_BTN_W, pm_h)) {
                if (st->working.compress_level > 1)
                    st->working.compress_level--;
            }
            if (vnc_hit_rect(tx, ty, PM_PLUS_X, ry + PM_BTN_INSET, PM_BTN_W, pm_h)) {
                if (st->working.compress_level < 9)
                    st->working.compress_level++;
            }
            break;

        case 5: /* QUALITY +/- */
            if (vnc_hit_rect(tx, ty, PM_MINUS_X, ry + PM_BTN_INSET, PM_BTN_W, pm_h)) {
                if (st->working.quality_level > 1)
                    st->working.quality_level--;
            }
            if (vnc_hit_rect(tx, ty, PM_PLUS_X, ry + PM_BTN_INSET, PM_BTN_W, pm_h)) {
                if (st->working.quality_level < 9)
                    st->working.quality_level++;
            }
            break;

        case 6: /* CONTENT — toggle safe rect vs whole visible surface */
            if (vnc_hit_rect(tx, ty, TOGGLE_BTN_X, ry + PM_BTN_INSET, TOGGLE_BTN_W, pm_h))
                st->working.content_full = !st->working.content_full;
            break;

        case 7: /* KEEP ON — toggle: keep the screen lit */
            if (vnc_hit_rect(tx, ty, TOGGLE_BTN_X, ry + PM_BTN_INSET, TOGGLE_BTN_W, pm_h))
                st->working.keep_screen_on = !st->working.keep_screen_on;
            break;

        default:
            break;
        }
        break;  /* only one row can match */
    }

    return -1;
}

/* ── Draw NUMERIC keypad overlay (original layout) ─────────────────── */

static void draw_keypad(SettingsState *st) {
    Framebuffer *fb = st->fb;
    const int sw       = (int)fb->width;
    const int sh       = (int)fb->height;
    const int panel_y  = kp_panel_y(fb);
    const int input_y  = kp_input_y(fb);

    /* Dim the entire screen as overlay background */
    vnc_renderer_fill_rect(fb, 0, 0, sw, sh, RGB565(10, 10, 10));

    /* Keypad panel background — runs from panel_y to the bottom edge */
    vnc_renderer_fill_rect(fb, 0, panel_y, sw, sh - panel_y, RGB565(20, 20, 20));
    /* Top border line */
    vnc_renderer_fill_rect(fb, 0, panel_y, sw, VNC_U(2), RGB565_WHITE);

    /* Title above input field */
    const char *title = (st->editing_field == 0) ? "EDIT HOST" : "EDIT PORT";
    ui_text(fb, KP_INPUT_X, panel_y + VNC_U(1), title, RGB565_YELLOW, 1);

    /* Input field */
    vnc_renderer_fill_rect(fb, KP_INPUT_X, input_y, KP_INPUT_W, KP_INPUT_H,
                           RGB565(0, 0, 40));
    /* Border */
    vnc_renderer_fill_rect(fb, KP_INPUT_X, input_y, KP_INPUT_W, 1, RGB565_GREEN);
    vnc_renderer_fill_rect(fb, KP_INPUT_X, input_y + KP_INPUT_H - 1, KP_INPUT_W, 1,
                           RGB565_GREEN);
    vnc_renderer_fill_rect(fb, KP_INPUT_X, input_y, 1, KP_INPUT_H, RGB565_GREEN);
    vnc_renderer_fill_rect(fb, KP_INPUT_X + KP_INPUT_W - 1, input_y, 1, KP_INPUT_H,
                           RGB565_GREEN);

    /* Input text */
    ui_text(fb, KP_INPUT_X + VNC_U(8), input_y + VNC_U(10),
                           st->keypad_buf, RGB565_GREEN, 2);

    /* Blinking cursor (always shown — no real blink needed) */
    {
        int cx = KP_INPUT_X + VNC_U(8) + ui_text_w(st->keypad_buf, 2);
        vnc_renderer_fill_rect(fb, cx, input_y + VNC_U(8), VNC_U(2), VNC_U(20), RGB565_GREEN);
    }

    /* ── Draw keypad buttons ────────────────────────────────── */
    for (int i = 0; i < (int)KP_NUM_BUTTONS; i++) {
        const KeypadButton *btn = &kp_buttons[i];

        /* Choose colors per button type */
        uint16_t bg, fg;
        if (strcmp(btn->label, "OK") == 0) {
            bg = RGB565(0, 100, 0);
            fg = RGB565_GREEN;
        } else if (strcmp(btn->label, "CANCEL") == 0) {
            bg = RGB565(160, 0, 0);
            fg = RGB565_RED;
        } else if (strcmp(btn->label, "<-") == 0 || strcmp(btn->label, "CLR") == 0) {
            bg = RGB565(80, 60, 0);
            fg = RGB565_YELLOW;
        } else {
            bg = RGB565(50, 50, 50);
            fg = RGB565_WHITE;
        }

        vnc_draw_button(fb, VNC_U(btn->x), kp_btn_y(fb, btn), VNC_U(btn->w), VNC_U(btn->h),
                    btn->label, bg, fg, 2);
    }

    draw_focus(st);
    draw_pointer(st);
    fb_swap(fb);
}

/* ── Keypad edits: one implementation for a tap and a physical key ───── */

/* Append ch.  The PORT field takes digits only; every other field takes what
 * its keypad offers. */
static void kp_type(SettingsState *st, char ch) {
    if (st->keypad_mode == KEYPAD_NUMERIC && st->editing_field == 1 &&
        !isdigit((unsigned char)ch))
        return;
    (void)vnc_kp_insert(st->keypad_buf, (int)sizeof(st->keypad_buf),
                        &st->keypad_cursor, st->keypad_max_len, ch);
}

_Static_assert((int)KEYPAD_NUMERIC == VNC_KP_NUMERIC && (int)KEYPAD_FULL == VNC_KP_FULL &&
               (int)KEYPAD_ALPHA == VNC_KP_ALPHA, "vnc_pad.h modes mirror KEYPAD_*");

static void kp_backspace(SettingsState *st) {
    (void)vnc_kp_backspace(st->keypad_buf, &st->keypad_cursor);
}

/* OK: commit the buffer into the field being edited and leave the keypad. */
static int kp_commit(SettingsState *st) {
    if (st->keypad_mode == KEYPAD_NUMERIC) {
        if (st->editing_field == 0) {
            /* HOST: reject empty */
            if (st->keypad_buf[0] != '\0') {
                strncpy(st->working.host, st->keypad_buf,
                        sizeof(st->working.host) - 1);
                st->working.host[sizeof(st->working.host) - 1] = '\0';
            }
        } else {
            /* PORT: clamp to 1-65535 */
            int p = atoi(st->keypad_buf);
            if (p < 1) p = 1;
            if (p > 65535) p = 65535;
            st->working.port = p;
        }
    } else if (st->keypad_mode == KEYPAD_FULL) {
        strncpy(st->working.password, st->keypad_buf,
                sizeof(st->working.password) - 1);
        st->working.password[sizeof(st->working.password) - 1] = '\0';
    } else {
        strncpy(st->working.encodings, st->keypad_buf,
                sizeof(st->working.encodings) - 1);
        st->working.encodings[sizeof(st->working.encodings) - 1] = '\0';
    }
    st->screen = SCREEN_MAIN;
    return 1;
}

/* CANCEL: discard and leave the keypad. */
static int kp_cancel(SettingsState *st) {
    st->screen = SCREEN_MAIN;
    return 0;
}

/* ── Handle touch on NUMERIC keypad ────────────────────────────────── */
/*
 * Returns:
 *   -1  no action (key pressed, or miss — keep keypad open)
 *    0  CANCEL — discard, return to main screen
 *    1  OK — commit value, return to main screen
 */
static int handle_keypad_touch(SettingsState *st, int tx, int ty) {
    for (int i = 0; i < (int)KP_NUM_BUTTONS; i++) {
        const KeypadButton *btn = &kp_buttons[i];
        if (!vnc_hit_rect(tx, ty, VNC_U(btn->x), kp_btn_y(st->fb, btn), VNC_U(btn->w), VNC_U(btn->h)))
            continue;

        const char *k = btn->label;

        /* OK — commit edit */
        if (strcmp(k, "OK") == 0)
            return kp_commit(st);

        /* CANCEL — discard */
        if (strcmp(k, "CANCEL") == 0)
            return kp_cancel(st);

        /* BACKSPACE */
        if (strcmp(k, "<-") == 0) {
            kp_backspace(st);
            return -1;
        }

        /* CLEAR */
        if (strcmp(k, "CLR") == 0) {
            st->keypad_buf[0] = '\0';
            st->keypad_cursor = 0;
            return -1;
        }

        /* Digit or punctuation (single char labels: 0-9, '.', ':') */
        if (strlen(k) == 1) {
            kp_type(st, k[0]);
            return -1;
        }

        return -1;
    }

    return -1;  /* touch missed all buttons */
}

/* ── FULL / ALPHA keypad: letter grid definitions ──────────────────── */

/* Letters A-Z laid out in 10-column rows */
static const char full_letters_upper[26] = {
    'A','B','C','D','E','F','G','H','I','J',
    'K','L','M','N','O','P','Q','R','S','T',
    'U','V','W','X','Y','Z'
};
static const char full_letters_lower[26] = {
    'a','b','c','d','e','f','g','h','i','j',
    'k','l','m','n','o','p','q','r','s','t',
    'u','v','w','x','y','z'
};

/* FULL mode row 3 symbols (positions 26-29): .  -  _  ! */
static const char full_symbols[4] = { '.', '-', '_', '!' };

/* FULL mode row 4 digits (positions 30-39): 0-9 */
static const char full_digits[10] = { '0','1','2','3','4','5','6','7','8','9' };

/* ALPHA mode row 3 symbols (positions 26-29): _  -  .  (space) */
static const char alpha_symbols[4] = { '_', '-', '.', ' ' };

/* ── Helper: get key grid position for full/alpha modes ────────────── */

static void fkp_key_pos(int index, int *kx, int *ky) {
    int col = index % FKP_COLS;
    int row = index / FKP_COLS;
    *kx = FKP_X + VNC_U(10) + col * (FKP_KEY_W + FKP_KEY_PAD);
    *ky = FKP_KEYS_Y + row * (FKP_KEY_H + FKP_KEY_PAD);
}

/* ── FULL / ALPHA keypad: the action row ───────────────────────────── */
/* One table for the draw path, the hit-test path and the focus ring.
 * FULL:  SHIFT(120) DEL(80)  CLR(80)  CANCEL(120) OK(120), 8 px apart
 * ALPHA:            DEL(100) CLR(100) CANCEL(130) OK(130), 12 px apart */

typedef enum { FKA_SHIFT, FKA_DEL, FKA_CLR, FKA_CANCEL, FKA_OK } FkpAction;

static const FkpAction fka_full[]  = { FKA_SHIFT, FKA_DEL, FKA_CLR, FKA_CANCEL, FKA_OK };
static const int       fka_full_w[] = { 120, 80, 80, 120, 120 };
static const FkpAction fka_alpha[] = { FKA_DEL, FKA_CLR, FKA_CANCEL, FKA_OK };
static const int       fka_alpha_w[] = { 100, 100, 130, 130 };

static int fkp_action_count(bool is_full) {
    return is_full ? (int)(sizeof(fka_full) / sizeof(fka_full[0]))
                   : (int)(sizeof(fka_alpha) / sizeof(fka_alpha[0]));
}

static FkpAction fkp_action_kind(bool is_full, int i) {
    return is_full ? fka_full[i] : fka_alpha[i];
}

/* The action row sits below the key rows: row 4 in FULL (digits are row 3),
 * row 3 in ALPHA. */
static UiRect fkp_action_rect(bool is_full, int i) {
    const int *w = is_full ? fka_full_w : fka_alpha_w;
    int pad = VNC_U(is_full ? 8 : 12);
    int row = is_full ? 4 : 3;
    UiRect r = { FKP_X + VNC_U(10), FKP_KEYS_Y + row * (FKP_KEY_H + FKP_KEY_PAD), VNC_U(w[i]), FKP_KEY_H };
    for (int k = 0; k < i; k++)
        r.x += VNC_U(w[k]) + pad;
    return r;
}

/* ── Pad / keyboard focus ──────────────────────────────────────────── */
/* Every focusable target of the current screen, from the same geometry the
 * hit-test reads, so a synthetic tap at a rectangle's centre (ui_tap_*) lands
 * on the thing the ring is drawn around.  *back gets the index of the target
 * B / Esc taps: the top bar's back arrow on the main screen, CANCEL on a keypad. */

#define FOCUS_MAX  48   /* 40 keys + 5 actions on the FULL keypad */

static int focus_rects(const SettingsState *st, UiRect *r, int *back) {
    const Framebuffer *fb = st->fb;
    int n = 0;

    if (st->screen == SCREEN_MAIN) {
        const int rh   = settings_row_h(fb);
        const int pm_h = settings_pm_h(fb);
        const int ay   = settings_act_btn_y(fb);
        for (int i = 0; i < 4; i++)         /* HOST, PORT, PASSWORD, ENCODINGS: [>] */
            r[n++] = (UiRect){ ROW_BTN_X, settings_row_y(fb, i), ROW_BTN_W, rh };
        for (int i = 4; i < 6; i++) {       /* COMPRESS, QUALITY: - + */
            int y = settings_row_y(fb, i) + PM_BTN_INSET;
            r[n++] = (UiRect){ PM_MINUS_X, y, PM_BTN_W, pm_h };
            r[n++] = (UiRect){ PM_PLUS_X,  y, PM_BTN_W, pm_h };
        }
        r[n++] = (UiRect){ TOGGLE_BTN_X, settings_row_y(fb, 6) + PM_BTN_INSET,
                           TOGGLE_BTN_W, pm_h };
        r[n++] = (UiRect){ TOGGLE_BTN_X, settings_row_y(fb, 7) + PM_BTN_INSET,
                           TOGGLE_BTN_W, pm_h };
        r[n++] = (UiRect){ ACT_BTN_EXIT_X, ay, ACT_BTN_W, ACT_BTN_H };
        *back = n;                          /* Esc and pad B: the top bar's back arrow */
        r[n++] = top_bar_ring_rect(&g_bar.L, TB_BACK);   /* last: the rows keep their indices; Up from the first row reaches it */
    } else if (st->keypad_mode == KEYPAD_NUMERIC) {
        *back = 0;
        for (int i = 0; i < (int)KP_NUM_BUTTONS; i++) {
            const KeypadButton *b = &kp_buttons[i];
            if (strcmp(b->label, "CANCEL") == 0) *back = n;
            r[n++] = (UiRect){ VNC_U(b->x), kp_btn_y(fb, b), VNC_U(b->w), VNC_U(b->h) };
        }
    } else {
        bool is_full = (st->keypad_mode == KEYPAD_FULL);
        int keys = is_full ? 40 : 30;       /* FULL adds the digit row */
        for (int i = 0; i < keys; i++) {
            int kx, ky;
            fkp_key_pos(i, &kx, &ky);
            r[n++] = (UiRect){ kx, ky, FKP_KEY_W, FKP_KEY_H };
        }
        *back = n;
        for (int i = 0; i < fkp_action_count(is_full); i++) {
            if (fkp_action_kind(is_full, i) == FKA_CANCEL) *back = n;
            r[n++] = fkp_action_rect(is_full, i);
        }
    }
    return n;
}

/* The ring: a 3 px outline just inside the focused target, so it never
 * overlaps a neighbour 4 px away. */
static void draw_focus(SettingsState *st) {
    UiRect r[FOCUS_MAX];
    int back;
    int n = focus_rects(st, r, &back);
    if (!st->focus_on || st->focus < 0 || st->focus >= n) return;
    vnc_draw_focus_ring(st->fb, &r[st->focus]);
}

void vnc_draw_focus_ring(Framebuffer *fb, const UiRect *f) {
    const uint16_t c = RGB565(0, 255, 255);
    const int t = VNC_U(3);   /* ring thickness, physical size */
    vnc_renderer_fill_rect(fb, f->x, f->y, f->w, t, c);
    vnc_renderer_fill_rect(fb, f->x, f->y + f->h - t, f->w, t, c);
    vnc_renderer_fill_rect(fb, f->x, f->y, t, f->h, c);
    vnc_renderer_fill_rect(fb, f->x + f->w - t, f->y, t, f->h, c);
}

/* The mouse pointer: a 9x13 arrow, hot spot at its tip (top-left), white with
 * a black outline so it shows on every background here.  Drawn last, straight
 * into the RGB565 back buffer like vnc_renderer_fill_rect() — not through
 * common/pointer.c, which works at 32bpp over a saved copy, whereas this screen
 * repaints in full on every change anyway. */
static void draw_pointer(SettingsState *st) {
    if (st->ptr_on) vnc_draw_pointer(st->fb, st->ptr_x, st->ptr_y);
}

void vnc_draw_pointer(Framebuffer *fb, int px, int py) {
    static const char *const arrow[] = {
        "B",
        "BB",
        "BWB",
        "BWWB",
        "BWWWB",
        "BWWWWB",
        "BWWWWWB",
        "BWWWWWWB",
        "BWWWWBBBB",
        "BWWBWB",
        "BWB BWB",
        "BB  BWB",
        "B    BB",
    };
    if (!fb || !fb->back_buffer) return;
    uint16_t *buf = (uint16_t *)fb->back_buffer;
    const int sw = (int)fb->width;
    const int sh = (int)fb->height;
    const int k = fb_ui_text(1);     /* each arrow cell is k x k pixels (1 on the RW20) */
    for (int r = 0; r < (int)(sizeof(arrow) / sizeof(arrow[0])); r++) {
        for (int c = 0; arrow[r][c]; c++) {
            if (arrow[r][c] == ' ') continue;
            const uint16_t col = (arrow[r][c] == 'W') ? RGB565_WHITE : RGB565(0, 0, 0);
            for (int dy = 0; dy < k; dy++) {
                int y = py + r * k + dy;
                if (y < 0 || y >= sh) continue;
                for (int dx = 0; dx < k; dx++) {
                    int x = px + c * k + dx;
                    if (x < 0 || x >= sw) continue;
                    buf[y * sw + x] = col;
                }
            }
        }
    }
}

/* ── Draw FULL/ALPHA keypad overlay ────────────────────────────────── */

static void draw_keypad_full(SettingsState *st) {
    Framebuffer *fb = st->fb;
    bool is_full = (st->keypad_mode == KEYPAD_FULL);
    const int fkp_h = fkp_panel_h(fb);

    /* Dim entire screen */
    vnc_renderer_fill_rect(fb, 0, 0, (int)fb->width, (int)fb->height,
                           RGB565(10, 10, 10));

    /* Overlay panel background */
    vnc_renderer_fill_rect(fb, FKP_X, FKP_Y, FKP_W, fkp_h, RGB565(20, 20, 20));
    /* Border */
    vnc_renderer_fill_rect(fb, FKP_X, FKP_Y, FKP_W, 2, RGB565_WHITE);
    vnc_renderer_fill_rect(fb, FKP_X, FKP_Y + fkp_h - 2, FKP_W, 2, RGB565_WHITE);
    vnc_renderer_fill_rect(fb, FKP_X, FKP_Y, 2, fkp_h, RGB565_WHITE);
    vnc_renderer_fill_rect(fb, FKP_X + FKP_W - 2, FKP_Y, 2, fkp_h, RGB565_WHITE);

    /* Title */
    const char *title;
    switch (st->editing_field) {
    case 2:  title = "EDIT PASSWORD (MAX 8 CHARS)"; break;
    case 3:  title = "EDIT ENCODINGS"; break;
    default: title = "EDIT FIELD"; break;
    }
    ui_text(fb, FKP_X + VNC_U(10), FKP_Y + VNC_U(8), title, RGB565_YELLOW, 2);

    /* Input field */
    vnc_renderer_fill_rect(fb, FKP_INPUT_X, FKP_INPUT_Y, FKP_INPUT_W, FKP_INPUT_H,
                           RGB565(0, 0, 40));
    /* Border */
    vnc_renderer_fill_rect(fb, FKP_INPUT_X, FKP_INPUT_Y, FKP_INPUT_W, 1, RGB565_GREEN);
    vnc_renderer_fill_rect(fb, FKP_INPUT_X, FKP_INPUT_Y + FKP_INPUT_H - 1, FKP_INPUT_W, 1,
                           RGB565_GREEN);
    vnc_renderer_fill_rect(fb, FKP_INPUT_X, FKP_INPUT_Y, 1, FKP_INPUT_H, RGB565_GREEN);
    vnc_renderer_fill_rect(fb, FKP_INPUT_X + FKP_INPUT_W - 1, FKP_INPUT_Y, 1, FKP_INPUT_H,
                           RGB565_GREEN);

    /* Input text — for PASSWORD show actual text in keypad edit mode */
    ui_text(fb, FKP_INPUT_X + VNC_U(8), FKP_INPUT_Y + VNC_U(10),
                           st->keypad_buf, RGB565_GREEN, 2);

    /* Cursor */
    {
        int cx = FKP_INPUT_X + VNC_U(8) + ui_text_w(st->keypad_buf, 2);
        vnc_renderer_fill_rect(fb, cx, FKP_INPUT_Y + VNC_U(8), VNC_U(2), VNC_U(20), RGB565_GREEN);
    }

    /* ── Draw letter keys (rows 0-2: A-Z + symbols) ─────────── */
    int total_letter_keys;
    if (is_full) {
        /* FULL: 26 letters + 4 symbols = 30 keys (3 rows) */
        total_letter_keys = 30;
    } else {
        /* ALPHA: 26 letters + 4 symbols = 30 keys (3 rows) */
        total_letter_keys = 30;
    }

    for (int idx = 0; idx < total_letter_keys; idx++) {
        int kx, ky;
        fkp_key_pos(idx, &kx, &ky);

        char label[4];
        uint16_t bg = RGB565(50, 50, 50);
        uint16_t fg = RGB565_WHITE;

        if (idx < 26) {
            /* Letter key */
            if (st->shift_active)
                label[0] = full_letters_upper[idx];
            else
                label[0] = full_letters_lower[idx];
            label[1] = '\0';
        } else {
            /* Symbol keys (index 26-29) */
            int sym_idx = idx - 26;
            if (is_full) {
                label[0] = full_symbols[sym_idx];
                label[1] = '\0';
            } else {
                if (alpha_symbols[sym_idx] == ' ') {
                    strcpy(label, "SPC");
                } else {
                    label[0] = alpha_symbols[sym_idx];
                    label[1] = '\0';
                }
            }
            bg = RGB565(60, 50, 30);
            fg = RGB565_YELLOW;
        }

        vnc_draw_button(fb, kx, ky, FKP_KEY_W, FKP_KEY_H, label, bg, fg, 2);
    }

    /* ── FULL mode: draw digit row (row 3, keys 30-39) ───────── */
    if (is_full) {
        for (int d = 0; d < 10; d++) {
            int kx, ky;
            fkp_key_pos(30 + d, &kx, &ky);

            char label[2] = { full_digits[d], '\0' };
            vnc_draw_button(fb, kx, ky, FKP_KEY_W, FKP_KEY_H, label,
                        RGB565(50, 50, 50), RGB565_WHITE, 2);
        }
    }

    /* ── Action row ──────────────────────────────────────────── */
    for (int i = 0; i < fkp_action_count(is_full); i++) {
        UiRect b = fkp_action_rect(is_full, i);
        const char *label;
        uint16_t bg, fg;
        switch (fkp_action_kind(is_full, i)) {
        case FKA_SHIFT:
            label = "SHIFT";
            bg = st->shift_active ? RGB565(0, 80, 120) : RGB565(60, 60, 60);
            fg = st->shift_active ? RGB565(100, 200, 255) : RGB565_WHITE;
            break;
        case FKA_DEL:    label = "DEL";    bg = RGB565(80, 60, 0);  fg = RGB565_YELLOW; break;
        case FKA_CLR:    label = "CLR";    bg = RGB565(80, 60, 0);  fg = RGB565_YELLOW; break;
        case FKA_CANCEL: label = "CANCEL"; bg = RGB565(160, 0, 0);  fg = RGB565_RED;    break;
        default:         label = "OK";     bg = RGB565(0, 100, 0);  fg = RGB565_GREEN;  break;
        }
        vnc_draw_button(fb, b.x, b.y, b.w, b.h, label, bg, fg, 2);
    }

    draw_focus(st);
    draw_pointer(st);
    fb_swap(fb);
}

/* ── Handle touch on FULL/ALPHA keypad ─────────────────────────────── */
/*
 * Returns:
 *   -1  no action (key pressed, or miss — keep keypad open)
 *    0  CANCEL — discard, return to main screen
 *    1  OK — commit value, return to main screen
 */
static int handle_keypad_full_touch(SettingsState *st, int tx, int ty) {
    bool is_full = (st->keypad_mode == KEYPAD_FULL);
    int total_letter_keys = 30; /* 26 letters + 4 symbols */

    /* ── Test letter/symbol/digit key hits ───────────────────── */
    for (int idx = 0; idx < total_letter_keys; idx++) {
        int kx, ky;
        fkp_key_pos(idx, &kx, &ky);

        if (!vnc_hit_rect(tx, ty, kx, ky, FKP_KEY_W, FKP_KEY_H))
            continue;

        char ch;
        if (idx < 26) {
            ch = st->shift_active ? full_letters_upper[idx] : full_letters_lower[idx];
        } else {
            int sym_idx = idx - 26;
            ch = is_full ? full_symbols[sym_idx] : alpha_symbols[sym_idx];
        }

        kp_type(st, ch);
        return -1;
    }

    /* ── FULL mode: test digit key hits (row 3) ──────────────── */
    if (is_full) {
        for (int d = 0; d < 10; d++) {
            int kx, ky;
            fkp_key_pos(30 + d, &kx, &ky);

            if (!vnc_hit_rect(tx, ty, kx, ky, FKP_KEY_W, FKP_KEY_H))
                continue;

            kp_type(st, full_digits[d]);
            return -1;
        }
    }

    /* ── Test action row buttons ─────────────────────────────── */
    for (int i = 0; i < fkp_action_count(is_full); i++) {
        UiRect b = fkp_action_rect(is_full, i);
        if (!vnc_hit_rect(tx, ty, b.x, b.y, b.w, b.h))
            continue;

        switch (fkp_action_kind(is_full, i)) {
        case FKA_SHIFT:
            st->shift_active = !st->shift_active;
            return -1;

        case FKA_DEL:
            kp_backspace(st);
            return -1;

        case FKA_CLR:
            st->keypad_buf[0] = '\0';
            st->keypad_cursor = 0;
            return -1;

        case FKA_CANCEL:
            return kp_cancel(st);

        case FKA_OK:
            return kp_commit(st);
        }
    }

    return -1;  /* touch missed all buttons */
}

/* ── Save config file ──────────────────────────────────────────────── */

static int save_config_file(const VNCConfig *cfg, const char *path) {
    /* The file holds the password in clear: create it 0600, and tighten a
     * file that already exists with a looser mode before writing. */
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -1;
    if (fchmod(fd, 0600) != 0) { close(fd); return -1; }
    FILE *f = fdopen(fd, "w");
    if (!f) { close(fd); return -1; }

    fprintf(f, "# VNC Client Configuration (written by settings GUI)\n\n");
    fprintf(f, "host = %s\n", cfg->host);
    fprintf(f, "port = %d\n", cfg->port);
    fprintf(f, "password = %s\n", cfg->password);
    fprintf(f, "encodings = %s\n", cfg->encodings);
    fprintf(f, "compress_level = %d\n", cfg->compress_level);
    fprintf(f, "quality_level = %d\n", cfg->quality_level);
    /* Edited by the CONTENT row.  It was written even when nothing edited it,
     * because this function rewrites the whole file — omitting the key would
     * silently reset a hand-edited choice on every SAVE. */
    fprintf(f, "content_area = %s\n", cfg->content_full ? "visible" : "safe");
    /* Edited by the KEEP ON row; written always, for the same reason as content_area. */
    fprintf(f, "keep_screen_on = %s\n", cfg->keep_screen_on ? "on" : "off");

    fclose(f);
    return 0;
}

/* ── Main entry point ──────────────────────────────────────────────── */

int vnc_settings_run(VNCConfig *config, Framebuffer *fb, TouchInput *touch,
                     const char *config_path) {
    SettingsState st;
    memset(&st, 0, sizeof(st));

    /* Copy config to working buffer */
    memcpy(&st.working, config, sizeof(VNCConfig));
    st.live = config;
    st.fb = fb;
    st.touch = touch;
    st.config_path = config_path;
    st.screen = SCREEN_MAIN;
    st.save_error = 0;
    st.keypad_mode = KEYPAD_NUMERIC;
    st.shift_active = false;

    top_bar_init(&g_bar, true, false);   /* back arrow; no power button */
    top_bar_layout(&g_bar);

    /* Pad / keyboard focus.  The ring starts hidden, on the HOST row. */
    UiRect rects[FOCUS_MAX];
    int back_idx = 0;
    int nrects = focus_rects(&st, rects, &back_idx);
    st.focus = st.focus_main = 0;   /* the HOST row, as before the bar joined the targets */
    st.focus_on = false;
    int screen_key = -1;            /* -1 main, else the keypad mode */
    UiTap tap = { 0, 0, 0 };        /* A / B as a tap: outside st, it is not drawn */

    /* The session's USB nodes are already closed (vnc_input_cleanup()), so
     * this screen opens its own.  Whatever is held now — Select from the hold
     * that opened Settings, A — is seeded and never acts. */
    VncNavInput nav;
    vnc_nav_open(&nav);
    st.ptr_x = nav.ptr_x;
    st.ptr_y = nav.ptr_y;
    bool mouse_was_down = nav.ptr_down;   /* held on entry: no press edge */
    bool mouse_armed = false;             /* a press was seen; its release taps */

    /* Drain any pending touch events */
    if (touch)
        touch_drain_events(touch);

    /* Redraw only when the state that determines the picture has changed.
     * This loop used to repaint the whole screen every 33 ms, which costs a
     * double-digit percentage of the single 600 MHz core for a settings form
     * that changes only when a button is pressed.
     *
     * The dirty test is a snapshot of the whole SettingsState rather than a list
     * of fields: nothing outside the struct affects what is drawn (there is no
     * animation or blink), so a memcmp cannot miss a visible change the way an
     * enumerated list silently does when a field is added later.  The struct is
     * memset above, so padding bytes compare equal. */
    SettingsState prev;
    memcpy(&prev, &st, sizeof(prev));
    bool needs_redraw = true;
    int ret = -1;

    while (ret < 0) {
        /* Draw current screen */
        if (needs_redraw) {
            if (st.screen == SCREEN_MAIN) {
                draw_main_screen(&st);
            } else {
                /* Keypad screen — choose layout based on mode */
                if (st.keypad_mode == KEYPAD_NUMERIC)
                    draw_keypad(&st);
                else
                    draw_keypad_full(&st);
            }
            memcpy(&prev, &st, sizeof(prev));
            needs_redraw = false;
        }

        /* Poll touch input */
        TouchState ts;
        memset(&ts, 0, sizeof(ts));
        if (touch) {
            touch_poll(touch);
            ts = touch_get_state(touch);
        }
        bool finger = ts.pressed || ts.held;
        if (finger) {
            st.focus_on = false;    /* a finger hides the ring */
            st.ptr_on = false;      /* and the pointer */
        }

        /* Pad and keyboard: moves act at once; A and B queue a tap, and
         * nothing more is taken until that tap has been delivered. */
        VncNav acts[16];
        char   chs[16];
        nav.kp_mode = (st.screen == SCREEN_MAIN) ? -1 : (int)st.keypad_mode;
        int nact = vnc_nav_poll(&nav, acts, chs, 16);

        /* The mouse is a finger at the pointer: the left button's press and
         * release become this frame's touch, so a click acts on release over
         * the same target a tap would.  A finger wins; a button already held
         * when the screen opened (or while a finger was down) never acts. */
        if (nav.ptr_moved) {
            st.ptr_on = true;
            st.ptr_x = nav.ptr_x;
            st.ptr_y = nav.ptr_y;
        }
        bool m_pressed = false, m_released = false;
        if (finger) {
            mouse_armed = false;
        } else if (nav.ptr_down && !mouse_was_down) {
            m_pressed = mouse_armed = true;
            st.focus_on = false;    /* a click hides the ring */
        } else if (!nav.ptr_down && mouse_was_down && mouse_armed) {
            m_released = true;
            mouse_armed = false;
        }
        mouse_was_down = nav.ptr_down;
        if (m_pressed || m_released || mouse_armed) {
            ts.x = nav.ptr_x;
            ts.y = nav.ptr_y;
            ts.pressed = m_pressed;
            ts.released = m_released;
            ts.held = mouse_armed && !m_pressed;
        }
        bool real_touching = finger || mouse_armed;

        for (int i = 0; i < nact && tap.phase == 0 && !real_touching; i++) {
            UiDir d;
            if (acts[i] == VNC_NAV_CHAR || acts[i] == VNC_NAV_BKSP ||
                acts[i] == VNC_NAV_OK || acts[i] == VNC_NAV_CANCEL) {
                /* A physical key typed into the open keypad.  Only polled
                 * with a keypad open, but OK / CANCEL earlier in this batch
                 * may have closed it: the rest of the batch is then dropped. */
                if (st.screen == SCREEN_MAIN)
                    break;
                if (acts[i] == VNC_NAV_CHAR)      kp_type(&st, chs[i]);
                else if (acts[i] == VNC_NAV_BKSP) kp_backspace(&st);
                else if (acts[i] == VNC_NAV_OK)   (void)kp_commit(&st);
                else                              (void)kp_cancel(&st);
            } else if (vnc_nav_dir(acts[i], &d)) {
                if (st.focus_on)
                    st.focus = ui_focus_move(rects, nrects, st.focus, d);
                st.focus_on = true;     /* the first press only shows the ring */
                st.ptr_on = false;      /* and hides the pointer */
            } else if (acts[i] == VNC_NAV_ACTIVATE) {
                if (st.focus_on && st.focus >= 0 && st.focus < nrects)
                    ui_tap_begin(&tap, &rects[st.focus]);
                st.focus_on = true;
                st.ptr_on = false;
            } else if (acts[i] == VNC_NAV_BACK && back_idx < nrects) {
                ui_tap_begin(&tap, &rects[back_idx]);
            }
        }

        /* A queued tap stands in for the finger: a press frame, then a
         * release frame at the same point, through the ordinary path below. */
        int tx = -1, ty = -1;
        {
            int x = ts.x, y = ts.y;
            bool touching = real_touching, pressed = ts.pressed, released = ts.released;
            ui_tap_frame(&tap, real_touching, &x, &y, &touching, &pressed, &released);
            if (released) {
                tx = x;
                ty = y;
            }
        }

        /* Decrement save error display counter */
        if (st.save_error > 0)
            st.save_error--;

        if (tx >= 0 && ty >= 0) {
            if (st.screen == SCREEN_MAIN) {
                st.focus_main = st.focus;
                int result = handle_main_touch(&st, tx, ty);

                if (result == SETTINGS_BACK || result == SETTINGS_EXIT) {
                    /* Back and Leave save what was edited, quietly: nothing is
                     * discarded.  A file that cannot be written keeps the screen
                     * up with the error. */
                    if (!vnc_settings_back_needs_save(&st.working, config)) {
                        ret = result;
                    } else if (save_config_file(&st.working, config_path) < 0) {
                        st.save_error = 60;
                    } else {
                        memcpy(config, &st.working, sizeof(VNCConfig));
                        ret = result;
                    }
                }
                /* result == 99 means switched to keypad, will redraw next loop */
                /* result == -1 means no action or +/- button pressed */
            } else {
                /* Keypad screen — dispatch to correct handler */
                if (st.keypad_mode == KEYPAD_NUMERIC)
                    handle_keypad_touch(&st, tx, ty);
                else
                    handle_keypad_full_touch(&st, tx, ty);
                /* Keypad handler manages its own screen transitions */
            }
        }
        if (ret >= 0)
            break;

        /* A screen switch changes the targets: a keypad starts on its
         * top-left key, the main screen gets back the row that opened it. */
        int key = (st.screen == SCREEN_MAIN) ? -1 : (int)st.keypad_mode;
        nrects = focus_rects(&st, rects, &back_idx);
        if (key != screen_key) {
            st.focus = (key == -1) ? st.focus_main : ui_focus_first(rects, nrects);
            screen_key = key;
        }
        if (st.focus < 0 || st.focus >= nrects)
            st.focus = ui_focus_first(rects, nrects);

        /* Any change to the state that feeds the drawing code — a field edit, a
         * screen switch, the save-error counter ticking down — schedules exactly
         * one repaint. */
        if (memcmp(&prev, &st, sizeof(prev)) != 0)
            needs_redraw = true;

        /* ~30 Hz input poll; the redraw above is gated on state changes */
        usleep(33000);
    }

    vnc_nav_close(&nav);
    return ret;
}
