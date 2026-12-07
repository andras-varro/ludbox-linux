/* customization_page.c — control_panel's CUSTOMIZATION page: how this unit looks.
 *
 * Exposed only as cp_customization_page (cp_page.h).  The page is a list of
 * ROWS (rows[] below); each row is one setting with a name, a value text, an
 * EDIT action and, while the value is not the default, a DEFAULT action.  To add
 * a setting (colour mode, icon set) add a row: a value function, an edit
 * function, a reset function.  Layout, drawing, hit-testing, the keyboard/pad
 * focus order and the receipt all walk the table.
 *
 * Row 1, LAUNCHER TITLE: the text of the launcher's title bar, kept as
 * launcher_title in /home/root/data/customization.conf (common/customization.h).
 * /etc/os-release is never written, and the Update page and the logs keep
 * showing the product name.  The launcher is alive behind this panel and
 * re-reads the title when the app that started it returns.
 *
 * The keyboard is the same full-screen entry as the SSH page's HOST NAME.
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "../common/common.h"
#include "../common/customization.h"
#include "../common/keyboard.h"
#include "../common/product.h"

#include <stdio.h>
#include <string.h>

#define CUST_HEADER_H   26
#define CUST_VALUE_H    28
#define CUST_BAND_H     38
#define CUST_BTN_H      34
#define CUST_BTN_W      104
#define CUST_GAP         6
#define CUST_ROW_GAP    10
#define NOTE_RETURN     "THE LAUNCHER SHOWS THE NEW TITLE WHEN YOU RETURN TO IT"

typedef struct CustRow {
    const char *name;                       /* section header */
    /* The value as shown, and whether it is the default. */
    void (*value)(char *out, size_t cap, bool *is_default);
    void (*edit)(Framebuffer *fb, TouchInput *touch);   /* run full-screen */
    void (*reset)(void);
    /* layout and state */
    Button edit_btn, reset_btn;
    int head_y, value_y;
    bool at_default;
} CustRow;

/* ── Row: launcher title ────────────────────────────────────────────────── */

static void title_value(char *out, size_t cap, bool *is_default) {
    *is_default = !customization_title_is_set_in(CUSTOM_CONF_PATH);
    snprintf(out, cap, "%s", customization_launcher_title());
}

static const char *why(int rc) {
    return rc == CUSTOM_ERR_CHARS ? "NOT SAVED: NO CONTROL CHARACTERS"
         : rc == CUSTOM_ERR_LONG  ? "NOT SAVED: TOO LONG"
         : "NOT SAVED: CANNOT WRITE THE FILE";
}

static void title_edit(Framebuffer *fb, TouchInput *touch) {
    char buf[CUSTOM_TITLE_MAX + 1];
    snprintf(buf, sizeof(buf), "%s", customization_launcher_title());
    if (keyboard_enter(fb, touch, cp_gamepad(), "LAUNCHER TITLE", buf, CUSTOM_TITLE_MAX, KB_LAYOUT_FULL) != KB_RESULT_OK)
        return;
    int rc = customization_set_title(buf);
    if (rc != CUSTOM_OK) cp_status(why(rc), false);
    else cp_status(customization_title_is_set_in(CUSTOM_CONF_PATH) ? "LAUNCHER TITLE SAVED" : "LAUNCHER TITLE: DEFAULT", true);
}

static void title_reset(void) {
    int rc = customization_clear_title();
    if (rc != CUSTOM_OK) cp_status(why(rc), false);
    else cp_status("LAUNCHER TITLE: DEFAULT", true);
}

static CustRow rows[] = {
    { .name = "LAUNCHER TITLE", .value = title_value, .edit = title_edit, .reset = title_reset },
};
#define ROW_N ((int)(sizeof(rows) / sizeof(rows[0])))

static int note_y;
static int edit_row = -1;               /* queued for run_fullscreen */

/* ── State, layout ──────────────────────────────────────────────────────── */

static void refresh(void) {
    for (int i = 0; i < ROW_N; i++) {
        char v[96];
        rows[i].value(v, sizeof(v), &rows[i].at_default);
    }
}

static void cust_load(const Config *cfg) { (void)cfg; refresh(); }
static void cust_enter(void) { refresh(); }

static void cust_layout(void) {
    int y = CONTENT_Y + CONTENT_TOP_GAP;
    for (int i = 0; i < ROW_N; i++) {
        CustRow *r = &rows[i];
        r->head_y = y;   y += CUST_HEADER_H;
        r->value_y = y;  y += CUST_VALUE_H;
        button_init_full(&r->edit_btn, CONTENT_LEFT, y, CUST_BTN_W, CUST_BTN_H, "EDIT",
                         RGB(0, 110, 60), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
        button_init_full(&r->reset_btn, CONTENT_LEFT + CUST_BTN_W + CUST_GAP, y, CUST_BTN_W, CUST_BTN_H, "DEFAULT",
                         RGB(80, 80, 80), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
        y += CUST_BAND_H + CUST_ROW_GAP;
    }
    note_y = y;
    y += 8 + CUST_GAP;                                  /* one scale-1 line */

    /* The receipt, in the settings stack's shape: everything hangs off CONTENT_Y,
     * which comes from a per-unit touch inset, so a control past the touchable
     * rect looks fine in a screenshot and is dead to a finger. */
    {
        int bottom = y - CONTENT_Y;
        int right = rows[0].reset_btn.x + rows[0].reset_btn.width;
        int w = CONTENT_LEFT + text_measure_width(NOTE_RETURN, 1);
        if (w > right) right = w;
        const char *clash = NULL;
        if (text_measure_width("DEFAULT", 2) + 8 > CUST_BTN_W) clash = "DEFAULT BUTTON";
        const char *verdict = bottom > CONTENT_H     ? "⚠ PAST CONTENT BOTTOM"
                            : right  > CONTENT_RIGHT ? "⚠ PAST CONTENT RIGHT"
                            : clash                  ? "⚠ OVERLAPS A BUTTON"
                            : "fits";
        printf("control_panel: customization stack %s — bottom +%d of CONTENT_H %d, "
               "right %d of CONTENT_RIGHT %d, %d row(s)%s%s (safe %dx%d, %s)\n",
               verdict, bottom, CONTENT_H, right, CONTENT_RIGHT, ROW_N,
               clash ? ", clash " : "", clash ? clash : "",
               SCREEN_SAFE_WIDTH, SCREEN_SAFE_HEIGHT,
               CONTENT_WIDTH < 600 ? "portrait" : "landscape");
    }
}

/* ── Draw ───────────────────────────────────────────────────────────────── */

static void cust_draw(Framebuffer *fb) {
    for (int i = 0; i < ROW_N; i++) {
        CustRow *r = &rows[i];
        char v[96], shown[160];
        bool dflt;
        r->value(v, sizeof(v), &dflt);
        r->at_default = dflt;
        draw_section_header(fb, r->head_y, r->name);
        if (dflt) snprintf(v + strlen(v), sizeof(v) - strlen(v), " (DEFAULT)");
        fit_value(v, CONTENT_LEFT + 10, 2, shown, sizeof(shown));
        fb_draw_text(fb, CONTENT_LEFT + 10, r->value_y, shown, dflt ? COLOR_LABEL : COLOR_WHITE, 2);
        button_draw(fb, &r->edit_btn);
        if (!dflt) button_draw(fb, &r->reset_btn);      /* nothing to reset: not offered */
    }
    fb_draw_text(fb, CONTENT_LEFT, note_y, NOTE_RETURN, COLOR_LABEL, 1);
}

/* ── Input ──────────────────────────────────────────────────────────────── */

static CpPageResult cust_input(Config *cfg, int tx, int ty, bool touching, uint32_t now) {
    (void)cfg;
    for (int i = 0; i < ROW_N; i++) {
        CustRow *r = &rows[i];
        if (button_update(&r->edit_btn, tx, ty, touching, now)) {
            edit_row = i;
            return CP_PAGE_FULLSCREEN;
        }
        if (!r->at_default && button_update(&r->reset_btn, tx, ty, touching, now)) {
            r->reset();
            refresh();
            return CP_PAGE_REDRAW;
        }
    }
    return CP_PAGE_IDLE;
}

static void cust_run_fullscreen(Framebuffer *fb, TouchInput *touch) {
    if (edit_row >= 0 && edit_row < ROW_N) {
        int i = edit_row;
        edit_row = -1;
        rows[i].edit(fb, touch);
        refresh();
    }
}

/* Keyboard focus: every control that takes a tap now, in reading order. */
static int cust_focusables(UiRect *out, int max) {
    int n = 0;
    for (int i = 0; i < ROW_N; i++) {
        n = focus_add_button(out, n, max, &rows[i].edit_btn);
        if (!rows[i].at_default) n = focus_add_button(out, n, max, &rows[i].reset_btn);
    }
    return n;
}

const CpPage cp_customization_page = {
    .name           = "Customization",
    .icon           = "cp_customization",
    .load           = cust_load,
    .layout         = cust_layout,
    .enter          = cust_enter,
    .draw           = cust_draw,
    .input          = cust_input,
    .run_fullscreen = cust_run_fullscreen,
    .focusables     = cust_focusables,
};
