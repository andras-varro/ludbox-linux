/**
 * Control Panel — Unified Hardware App for Arca
 *
 * Two views: the home icon grid, and one open page (a CpPage module, cp_page.h)
 * under a bar carrying BACK and the page's name.  Each tile opens a page:
 *   Audio        — enable, music/effects, output device, the TEST chime and
 *                  the MIX BUS TEST launch (audio_page.c)
 *   Display      — backlight, orientation, what is visible and touchable,
 *                  SCREEN EDGES and the display tests (display_page.c)
 *   LED          — enable, brightness and the LED tests (led_page.c)
 *   USB          — the bus list and RESCAN (usb_page.c)
 *   Bluetooth    — power, scan, pair/trust/connect/remove, agent prompts,
 *                  USE FOR AUDIO (bluetooth_page.c, over bt_ctl.c)
 *   Input        — the keyboard/mouse/pad testers, on any bus (input_page.c)
 *   Network      — gateway, DNS and every interface (network_page.c)
 *   Monitor      — live uptime, load, memory and storage (monitor_page.c)
 *   Log          — syslog, respawn log and kernel ring, read-only (log_page.c)
 *   Information  — what this unit is (info_page.c)
 */

/* â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•
 * Includes & Constants
 * â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â• */

#include "status_hold.h"
#include "../common/framebuffer.h"
#include "../common/touch_input.h"
#include "../common/touch_calib.h"
#include "../common/hardware.h"
#include "../common/board.h"
#include "../common/common.h"
#include "../common/config.h"
#include "../common/icon_grid.h"
#include "../common/gamepad.h"
#include "../common/pointer.h"
#include "../common/ui_focus.h"
#include "../common/top_marks.h"
#include "../common/grid_menu.h"
#include "cp_ui.h"
#include "cp_page.h"
#include "cp_list_nav.h"
#include "cp_back.h"
#include "cp_pane.h"
#include "touch_wizard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <signal.h>
#include <unistd.h>
#include <stdbool.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <linux/fb.h>
#include <math.h>
#include <errno.h>
#include <time.h>
#include <linux/input.h>
#include <poll.h>
#include "cp_page_name.h"
#include "../common/priv_ui.h"
#include "../common/priv_client.h"

/* SCREEN_W / SCREEN_H removed — use screen_base_width / screen_base_height
   runtime globals (from framebuffer.h) or fb->width / fb->height instead. */

/* â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•
 * Color Palette
 * â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â• */

#define COLOR_SECTION_LINE   RGB(60, 60, 80)
#define COLOR_HEADER_TEXT    COLOR_CYAN
#define COLOR_BAR_BG         RGB(40, 40, 40)
#define COLOR_BAR_FILL       RGB(0, 180, 60)
#define COLOR_BAR_WARN       COLOR_YELLOW
#define COLOR_BAR_CRIT       COLOR_RED

/* â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•
 * Layout Constants
 * â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â• */

/* CONTENT_*, BAR_WIDTH/BAR_HEIGHT and COLOR_LABEL live in cp_ui.h,
 * which the page modules share. */

/* How long a status message stays up.  A page's message is held longer: the
 * one that exists names a file path, which a 2 s flash does not let anyone
 * read. */
#define STATUS_HOLD_MS       2000
#define STATUS_PAGE_HOLD_MS  6000

/* The old 40 px calibration-target inset lived here. It is gone on purpose:
 * targets that close to the edge sit inside the band where raw compresses, and
 * fitting through them is what produced a phantom horizontal inset for months.
 * Target geometry now comes from common/touch_calib.h. */
/* The uncalibrated diagnostic, launched from the Input page. Deployed by
 * build-and-deploy.sh with no manifest, so the launcher does not show it —
 * its DIAGNOSTIC button is the discoverable route to it. */
#define TOUCH_DIAG_PATH   "/opt/games/touch_raw"

/* â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•
 * State Machine
 * â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â• */

typedef enum {
    CONFIRM_NONE,
    CONFIRM_PAGE             /* a page's cp_confirm(): its on_ok runs on OK */
} ConfirmAction;

/* The home grid, and the page registry: one tile per CpPage, in this order,
 * taking its label and icon from the page (one name, one home); every page
 * named here is loaded, laid out and reset through it.  A page's icon NULL =
 * the grid's letter tile. */
static const CpPage *const all_home_pages[] = {
    &cp_audio_page,
    &cp_display_page,
    &cp_customization_page,
    &cp_led_page,
    &cp_usb_page,
    &cp_bluetooth_page,
    &cp_wifi_page,
    &cp_apps_page,
    &cp_update_page,
    &cp_winlab_page,
    &cp_input_page,
    &cp_network_page,
    &cp_ssh_page,
    &cp_users_page,
    &cp_profiles_page,
    &cp_mirror_page,
    &cp_monitor_page,
    &cp_system_page,
    &cp_backup_page,
    &cp_log_page,
    &cp_info_page,
    &cp_cpset_page,
};
#define HOME_PAGE_MAX ((int)(sizeof(all_home_pages) / sizeof(all_home_pages[0])))

/* The pages this board shows: all_home_pages minus the rw20-only ones, filled by
 * home_pages_select() before anything reads them. */
static const CpPage *home_pages[sizeof(all_home_pages) / sizeof(all_home_pages[0])];
static int home_page_count;
#define HOME_PAGE_COUNT home_page_count

static void home_pages_select(void) {
    CpCaps caps = cp_caps();
    home_page_count = 0;
    for (int i = 0; i < HOME_PAGE_MAX; i++) {
        if (cp_caps_have(&caps, all_home_pages[i]->needs)) {
            home_pages[home_page_count++] = all_home_pages[i];
        }
    }
}

typedef struct {
    const CpPage *page;               /* the open page; NULL = the home grid */
    bool          page_dirty;         /* the page asked to be repainted */
    bool          page_fullscreen;    /* its input() queued a full-screen run */
    char          status_msg[64];
    uint32_t      status_time_ms;
    uint32_t      status_hold_ms;     /* how long it shows; 0 = STATUS_HOLD_MS */
    bool          status_ok;          /* a page's message: success or failure colour */
    int           home_page;         /* page of the home grid */
    Config        cfg;
    ConfirmAction confirm_action;
} AppState;

/* â”€â”€ Globals â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€ */

static volatile bool running = true;
static Framebuffer  *g_fb    = NULL;
static TouchInput   *g_touch = NULL;
static AppState     *g_state = NULL;   /* for cp_status() / cp_reset_all_defaults() */

static void signal_handler(int sig) {
    (void)sig;
    running = false;
}

bool cp_running(void) { return running; }

CpCaps cp_caps(void) {
    CpCaps c;
    c.touch     = g_touch != NULL && touch_present(g_touch);
    c.backlight = hw_backlight_present();
    c.leds      = hw_leds_present();
    c.vrfb      = false;
    c.updater   = access("/usr/sbin/arca-update", X_OK) == 0;
    c.winlab    = c.updater && cp_winlab_supported();
    FILE *rt = fopen("/sys/class/graphics/fb0/rotate_type", "r");
    if (rt) {
        int v = -1;
        if (fscanf(rt, "%d", &v) == 1) c.vrfb = (v == 2);
        fclose(rt);
    }
    return c;
}

/* â”€â”€ UI Elements â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€ */

static TopBar bar;              /* the shared top bar: BACK on every view */
/* A hidden mark has no sockets and no polling: apply the switches in cfg to this
 * panel's own bar at once (the launcher re-reads them when it restarts). */
void cp_topbar_sync(const Config *cfg) {
    top_marks_sync(&bar, cfg);
}

/* The CP page mark i opens: the table names it, all_home_pages holds it (this board's
 * hidden pages included: the tap never depended on the home grid). */
static const CpPage *mark_page(int i) {
    if (i < 0 || i >= top_marks_n || !top_marks[i].page) return NULL;
    const char *name = top_marks[i].page(&bar);
    for (int p = 0; name && p < HOME_PAGE_MAX; p++)
        if (!strcasecmp(all_home_pages[p]->name, name)) return all_home_pages[p];
    return NULL;
}

/* A mark with a stop (showing, with a page of its own) ... */
static bool mark_stop(int i) {
    return top_marks[i].page && top_marks[i].shown(&bar) && mark_page(i);
}

/* ... is a target unless its page is open. */
static bool mark_live(int i, const CpPage *page) {
    return mark_stop(i) && page != mark_page(i);
}

/* How many marks before i are targets: home (page NULL) uses mark_stop, a page mark_live. */
static int marks_before(int i, const CpPage *page) {
    int c = 0;
    for (int j = 0; j < i; j++)
        if (page ? mark_live(j, page) : mark_stop(j)) c++;
    return c;
}

/* The mark at focus index idx, the first mark target sitting at `base`; TB_NONE if none. */
static TbHit mark_at(int idx, int base, const CpPage *page) {
    for (int i = 0; i < top_marks_n; i++) {
        if (!(page ? mark_live(i, page) : mark_stop(i))) continue;
        if (idx == base++) return TB_MARK(i);
    }
    return TB_NONE;
}

/* The panel's one confirmation dialog: every page's cp_confirm() (cp_page.h)
 * opens this same instance.  While
 * confirm_action is not CONFIRM_NONE main() draws it over everything and routes
 * all input to it — the page bar and the page included, so BACK under the
 * overlay cannot leave the page with the question still open. */
static ModalDialog  confirm_dialog;
static CpConfirmFn  confirm_on_ok;   /* CONFIRM_PAGE: run on OK, then NULL */
static CpChoiceFn   confirm_on_pick;   /* cp_choice(): run with the button index, then NULL */
static const CpPage *return_to;        /* cp_goto_page(): where BACK from the page it opened lands */
static bool grid_mode;                 /* --grid: the Apps page for a launcher grid; leaving it exits */
static bool winadd_mode;                /* --wine-add: the Add program page, not in home_pages[], so rebuild_ui() lays it out itself */
static bool winset_mode;                /* --game-settings: the Game settings page, laid out by rebuild_ui() like winadd */

static int cp_exit_code;               /* the process exit status: 0, or LAUNCHER_SETTINGS_START_CODE from the Game settings START button */
void cp_quit(void) { running = false; }
void cp_quit_code(int code) { cp_exit_code = code; running = false; }

static void confirm_open(AppState *state, ConfirmAction action, const char *title,
                         const char *message, const char *ok_text, CpConfirmFn on_ok) {
    modal_dialog_init_confirm(&confirm_dialog, title, message,
                              ok_text, BTN_COLOR_DANGER,
                              "CANCEL", RGB(100, 100, 100));
    modal_dialog_set_focus(&confirm_dialog, 1);   /* CANCEL: the safe answer */
    modal_dialog_show(&confirm_dialog);
    confirm_on_ok = on_ok;
    confirm_on_pick = NULL;
    state->confirm_action = action;
}

/* â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•
 * Shared Drawing Helpers
 * â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â• */

void draw_section_header(Framebuffer *fb, int y, const char *title) {
    draw_section_header_to(fb, y, title, CONTENT_RIGHT);
}

void draw_section_header_to(Framebuffer *fb, int y, const char *title, int right) {
    int left = CONTENT_LEFT;
    fb_draw_text(fb, left, y, title, COLOR_HEADER_TEXT, 2);
    int text_w = text_measure_width(title, 2);
    int line_x = left + text_w + 12;
    if (line_x < right) {
        fb_draw_line(fb, line_x, y + 8, right, y + 8, COLOR_SECTION_LINE);
    }
}

void draw_brightness_bar(Framebuffer *fb, int x, int y, int value,
                         int min_val, int max_val, int bar_width, bool active) {
    fb_fill_rect(fb, x, y, bar_width, BAR_HEIGHT, COLOR_BAR_BG);
    int range = max_val - min_val;
    int fill_w = (range > 0) ? ((value - min_val) * bar_width) / range : 0;
    if (fill_w > bar_width) fill_w = bar_width;
    if (fill_w < 0) fill_w = 0;
    if (fill_w > 0)
        fb_fill_rect(fb, x, y, fill_w, BAR_HEIGHT,
                     active ? COLOR_BAR_FILL : COLOR_DISABLED);
    char pct[8];
    snprintf(pct, sizeof(pct), "%d%%", value);
    fb_draw_text(fb, x + bar_width + 10, y + 2, pct,
                 active ? COLOR_WHITE : COLOR_DISABLED, 2);
}

void cp_fmt_mb(char *out, size_t n, long long bytes) {
    int t = (int)((bytes * 10) >> 20);
    snprintf(out, n, "%d.%d", t / 10, t % 10);
}

bool fit_value(const char *src, int x, int scale, char *out, size_t len) {
    snprintf(out, len, "%s", src);
    int room = CONTENT_RIGHT - x;
    if (text_measure_width(out, scale) <= room) return false;
    size_t n = strlen(out);
    while (n > 2 && text_measure_width(out, scale) > room) {
        out[--n] = '\0';
        out[n - 1] = '.';
        out[n - 2] = '.';
    }
    return true;
}

int draw_info_row(Framebuffer *fb, int y, const char *label,
                  const char *value, uint32_t value_color) {
    return draw_info_row_at(fb, y, label, value, value_color,
                            CONTENT_LEFT + (CONTENT_WIDTH < 600 ? 150 : 270));
}

int draw_info_row_at(Framebuffer *fb, int y, const char *label,
                     const char *value, uint32_t value_color, int value_x) {
    fb_draw_text(fb, CONTENT_LEFT + 10, y, label, COLOR_LABEL, 2);
    fb_draw_text(fb, value_x, y, value, value_color, 2);
    return y + 28;
}

void draw_usage_bar(Framebuffer *fb, int x, int y, int width,
                    int height, unsigned long used,
                    unsigned long total, const char *label) {
    if (label && label[0])
        fb_draw_text(fb, x, y - 18, label, COLOR_LABEL, 2);
    fb_fill_rect(fb, x, y, width, height, COLOR_BAR_BG);
    int fill = (total > 0) ? (int)((unsigned long long)used * width / total) : 0;
    if (fill > width) fill = width;
    uint32_t color;
    if (width > 0) {
        int pct_fill = fill * 100 / width;
        if (pct_fill > 90) color = COLOR_BAR_CRIT;
        else if (pct_fill > 70) color = COLOR_BAR_WARN;
        else color = COLOR_GREEN;
    } else {
        color = COLOR_GREEN;
    }
    if (fill > 0)
        fb_fill_rect(fb, x, y, fill, height, color);
    int percent = (total > 0) ? (int)((unsigned long long)used * 100 / total) : 0;
    char pct[16];
    snprintf(pct, sizeof(pct), "%d%%", percent);
    text_draw_centered(fb, x + width / 2, y + height / 2, pct, COLOR_WHITE, 1);
}

/* â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•
 * Page Bar
 * â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â• */

/* The pressable screen, for a title drop-down's header and popup. */
static TpExt pick_ext(void) {
    TpExt te = { SCREEN_SAFE_LEFT, SCREEN_SAFE_TOP, SCREEN_SAFE_RIGHT, SCREEN_SAFE_BOTTOM };
    return te;
}

/* The bar is BACK on every view (a page goes home, home leaves); no power button.
 * Re-run after any fb_set_bezel(), by rebuild_ui(). */
static void bar_configure(const CpPage *page) {
    (void)page;                      /* back on every view: a page goes home, home leaves */
    bar.has_back = true;
    bar.has_power = false;
    bar.title_extra = 0;
    top_bar_layout(&bar);
}

static void create_page_bar(const AppState *state) {
    bar_configure(state->page);
    top_bar_receipt(&bar, "control_panel");   /* how much of the bar is pressable */
}

/* The open page's title drop-down (cp_page.h header hook), NULL when the page
 * has none or its status line is up — the line takes the title's place, so there
 * is no header to press.  Lays the bar out with the page's title and room for
 * the arrow, and writes the pressable header to *head. */
static TopPick *page_header(AppState *state, UiRect *head) {
    const char *title = NULL;
    if (!state->page || !state->page->header || state->status_msg[0]) return NULL;
    TopPick *tp = state->page->header(&title);
    bar.title = title;
    bar.title_color = COLOR_WHITE;
    bar.title_scale = 3;
    bar.title_cut = false;
    bar.title_extra = TP_EXTRA;
    top_bar_layout(&bar);
    TpExt te = pick_ext();
    *head = tp_head_rect(bar.L.title_x, bar.L.title_w, bar.L.top, bar.L.bottom, &te, true);
    return tp;
}

/* Drawn over an open page only: BACK, and the page's name — which is also its
 * tile's label — or the page's status line while one shows. */
static void draw_page_bar(Framebuffer *fb, AppState *state) {
    UiRect head;
    bool arrow = page_header(state, &head) != NULL;
    if (state->status_msg[0]) {
        /* A page's status line takes the title's place while it shows: the
         * page owns the whole content rect, so the bar is the one spot that is
         * free in both orientations.  Scale 2 where it fits between BACK and
         * the info, else scale 1, cut with ".." if even that is too wide. */
        bar.title = state->status_msg;
        bar.title_color = state->status_ok ? COLOR_GREEN : COLOR_ORANGE;
        bar.title_scale = 2;
        bar.title_cut = true;
    } else if (!arrow) {
        bar.title = state->page->name;
        bar.title_color = COLOR_WHITE;
        bar.title_scale = 3;
        bar.title_cut = false;
    }
    if (!arrow) bar.title_extra = 0;
    top_bar_draw(fb, &bar);
    if (arrow)   /* the drop-down arrow after the title: the header opens the list */
        tp_draw_arrow(fb, bar.L.title_x, bar.L.title_w, bar.L.top, bar.L.h);
}

/* The one place a view changes — page NULL is the home grid — so entering and
 * leaving keep their side effects whether a home tile or BACK asked. */
static bool cp_page_is_locked(const CpPage *p) { return p && p->locked && p->locked(); }

static void home_recompose(AppState *state);

static void set_view(AppState *state, const CpPage *page) {
    const CpPage *prev_page = state->page;
    /* A locked page (cp_page.h CpPage.locked) is not left, whoever asks. */
    if (prev_page && prev_page != page && cp_page_is_locked(prev_page)) return;
    if (prev_page && prev_page != page && prev_page->leave)
        prev_page->leave();
    /* A message belongs to the page that posted it: the page bar draws the one
     * status_msg, so a page's BACKUP line must not follow BACK out of it.  The
     * view change repaints anyway. */
    if (page != prev_page) {
        priv_ui_forget();   /* the admin password is remembered for one page visit only */
        return_to = NULL;
        state->status_msg[0]  = '\0';
        state->status_hold_ms = 0;
    }
    state->page = page;
    if (!page) home_recompose(state);   /* the home is shown again: pick up the lists and the view */
    bar.press = TB_NONE;
    bar_configure(page);
    /* BACK was last pressed on the page just left; home never updates this button, so a PRESSED
     * look would stay on screen (yellow) until another page opened.  A no-touch update clears it. */
    button_update(&bar.back, -1, -1, false, 0);
    state->page_fullscreen = false;
    if (page && page != prev_page) {
        if (page->enter) page->enter();
        state->page_dirty = true;
    }
}

/* BACK from a page, however asked (the bar, Esc, the pad's B): one level up.
 * A page with a sub-view open closes it and stays (cp_page.h CpPage.back);
 * only a page at its own top goes home.  The one place that decides. */
static void page_back(AppState *state) {
    if (cp_page_is_locked(state->page)) {   /* the page's own answer (cancel), never home */
        if (state->page->back) state->page->back();
        state->page_dirty = true;
        return;
    }
    if (state->page && cp_subview_closed(state->page->back)) {
        state->page_dirty = true;
        return;
    }
    if (grid_mode) { running = false; return; }   /* the caller resumes */
    const CpPage *back = return_to;   /* set_view forgets it */
    set_view(state, back);
}

/* True when it changed the view. */
static bool handle_page_bar_input(AppState *state, int tx, int ty, bool touching,
                                  bool pressed, bool released, uint32_t now) {
    if (cp_page_is_locked(state->page)) {   /* BACK and the marks are inert under a modal */
        bar.press = TB_NONE;
        return false;
    }
    /* A kept message (cp_status_keep) stays until the bar is tapped anywhere
     * but on BACK, which leaves the page and clears it anyway.  The bar was
     * laid out by the last draw, with the message in the title's place. */
    if (pressed && state->status_msg[0] && status_hold_is_kept(state->status_hold_ms) &&
        ty >= bar.L.top && ty < bar.L.bottom && top_bar_hit(&bar.L, tx, ty) != TB_BACK) {
        state->status_msg[0]  = '\0';
        state->status_hold_ms = 0;
        return false;
    }
    TbHit pressed_on = top_bar_press_step(&bar.press, &bar.L, pressed, released, tx, ty);
    if (pressed_on >= TB_MARK0 && pressed_on < TB_MARK(top_marks_n) && mark_live((int)pressed_on - TB_MARK0, state->page)) {
        set_view(state, mark_page((int)pressed_on - TB_MARK0));
        return true;
    }
    if (button_update(&bar.back, tx, ty, touching, now)) {
        page_back(state);
        return true;
    }
    return false;
}

/* ── Home grid ─────────────────────────────────────────────────────────────── */

static IconGrid  home_grid;
static uint32_t *home_icons[HOME_PAGE_MAX];   /* by home_pages[] index */

/* The home's tiles: the shared tile set (hidden list, order list, view; the keep fallback is
 * Control Panel Settings).  home_vis[v] = the home_pages[] index of visible tile v, so a tile maps
 * back to its page by stem; home_pages[] itself stays unfiltered (argv and the top-bar marks reach
 * a hidden page). */
/* Home's selection and ring: the launcher's model (icon_grid_focus_frame).
 * Its `shown` mirrors focus_shown while home is the view. */
static IconGridFocus home_focus = { -1, false, -1 };
static TileSet  home_ts;
static int      home_vis[HOME_PAGE_MAX];
static int      home_vis_n;
static GridView home_view = GRID_VIEW_NORMAL;

/* Fills s (already tile_set_init-ed) with one tile per page of this board; the Control Panel
 * Settings page lists the same set. */
void cp_home_tiles(TileSet *s) {
    const char *names[HOME_PAGE_MAX];
    const char *icons[HOME_PAGE_MAX];
    int keep = -1;
    for (int i = 0; i < HOME_PAGE_COUNT; i++) {
        names[i] = home_pages[i]->name;
        icons[i] = home_pages[i]->icon;
        if (home_pages[i] == &cp_cpset_page) keep = i;
    }
    tile_set_add_table(s, names, icons, HOME_PAGE_COUNT, keep, "/opt/arca/icons");
}

static void rebuild_ui(AppState *state);

/* home_vis[] from the composed home_ts (visible tile v -> home_pages[] index). */
static void home_map_vis(void) {
    home_vis_n = 0;
    for (int v = 0, nv = tile_set_visible_count(&home_ts); v < nv && home_vis_n < HOME_PAGE_MAX; v++) {
        const Tile *t = &home_ts.t[tile_set_visible_at(&home_ts, v)];
        for (int p = 0; p < HOME_PAGE_COUNT; p++) {
            char stem[64];
            if (tile_set_stem_of(home_pages[p]->name, stem, sizeof stem) && !strcmp(stem, t->stem)) {
                home_vis[home_vis_n++] = p;
                break;
            }
        }
    }
}

/* Re-read the lists and the view; run whenever the home is shown again so a change made on the
 * Control Panel Settings page shows at once.  Re-lays out the grid when the view changed. */
static void home_recompose(AppState *state) {
    tile_set_free(&home_ts);
    tile_set_init(&home_ts, CP_TILES_LIST);
    cp_home_tiles(&home_ts);
    tile_set_compose(&home_ts);
    home_map_vis();
    GridView want = grid_view_load(CP_TILES_LIST);
    if (want != home_view) {
        home_view = want;
        state->home_page = 0;
        icon_grid_layout_view(&home_grid, g_fb, TOP_BAR_GRID_RESERVE, "control_panel home", home_view);
    }
    if (home_focus.sel >= home_vis_n) home_focus.sel = home_vis_n - 1;
    int pages = icon_grid_pages(&home_grid, home_vis_n);
    if (state->home_page >= pages) state->home_page = pages > 0 ? pages - 1 : 0;
}
static IconGridTouch home_touch;   /* the home grid's touch state */

/* The tile menu and move mode of the home grid, the launcher's model (grid_menu.h, tile_set.h):
 * a tile held GRID_HOLD_MS (finger or launch key) opens START / HIDE THIS / MOVE / TILES...; the
 * lists live in CP_TILES_DIR, made on the first write. */
static int       menu_tile = -1;   /* visible tile the menu was opened on */
static TileAct   menu_act[6];
static int       move_tile = -1;   /* move mode: the visible tile being moved, -1 when off */
static GridKey   home_launch_key;
static bool      menu_swallow;     /* the finger that held the tile is still down: it chooses nothing */
static bool      outside_down;     /* a touch went down outside a close_outside dialog */

static void home_menu_pick(Config *cfg, int choice) {
    (void)cfg;
    if (!g_state || choice < 0 || choice >= 6) return;
    switch (menu_act[choice]) {
    case TILE_ACT_START:
        icon_grid_focus_land(&home_grid, &home_focus, &g_state->home_page, menu_tile);
        set_view(g_state, home_pages[home_vis[menu_tile]]);
        break;
    case TILE_ACT_HIDE:
        arca_mkdirs(CP_TILES_DIR);
        if (tile_set_hide(&home_ts, tile_set_visible_at(&home_ts, menu_tile), true) != 0)
            fprintf(stderr, "control_panel: could not write %s\n", CP_TILES_LIST);
        home_recompose(g_state);
        break;
    case TILE_ACT_MOVE:
        move_tile = menu_tile;
        icon_grid_focus_land(&home_grid, &home_focus, &g_state->home_page, move_tile);
        home_focus.shown = true;
        break;
    case TILE_ACT_APPS:
        cp_goto_page(&cp_cpset_page);
        break;
    default: break;   /* SETTINGS, ADD TO HOME, REMOVE: not offered for a table tile */
    }
}

static bool home_open_menu(int v) {
    if (v < 0 || v >= home_vis_n) return false;
    static const struct { TileAct a; const char *label; uint32_t color; } labels[] = {
        { TILE_ACT_START, "START", RGB(40, 90, 160) }, { TILE_ACT_HIDE, "HIDE THIS", RGB(40, 90, 160) },
        { TILE_ACT_MOVE, "MOVE", RGB(40, 90, 160) },   { TILE_ACT_APPS, "TILES...", RGB(40, 90, 160) },
    };
    TileAct acts[6];
    int n = tile_set_menu(&home_ts, tile_set_visible_at(&home_ts, v), acts);
    const char *ls[6];
    uint32_t cs[6];
    int k = 0;
    for (int i = 0; i < n && k < 6; i++)
        for (size_t j = 0; j < sizeof labels / sizeof labels[0]; j++)
            if (labels[j].a == acts[i]) { menu_act[k] = acts[i]; ls[k] = labels[j].label; cs[k++] = labels[j].color; }
    if (k < 2) return false;
    menu_tile = v;
    cp_choice(home_pages[home_vis[v]]->name, "", k, ls, cs, 0, 0, home_menu_pick);
    confirm_dialog.close_outside = true;   /* the launcher's tile menu: no CANCEL, a tap outside closes it */
    return true;
}

static void home_end_move(void) {
    move_tile = -1;
    if (g_state) g_state->page_dirty = true;   /* repaint: the move frame goes */
    arca_mkdirs(CP_TILES_DIR);
    if (tile_set_save_order(&home_ts) != 0) fprintf(stderr, "control_panel: could not write the order list\n");
}

static void home_move_to(AppState *state, int to) {
    if (!tile_set_move_visible(&home_ts, move_tile, to)) return;
    home_map_vis();
    move_tile = to;
    icon_grid_focus_land(&home_grid, &home_focus, &state->home_page, to);
    home_focus.shown = true;
}

/* Move mode's keys: the arrows move the tile, Enter/A/B/Esc end it.  Returns true while it is on. */
static bool home_move_keys(AppState *state, int dir, bool end) {
    if (move_tile < 0) return false;
    if (dir == UI_DIR_LEFT)       home_move_to(state, grid_menu_move_to(move_tile, home_vis_n, -1));
    else if (dir == UI_DIR_RIGHT) home_move_to(state, grid_menu_move_to(move_tile, home_vis_n, 1));
    else if (dir == UI_DIR_UP)    home_move_to(state, grid_menu_move_to(move_tile, home_vis_n, -home_grid.cols));
    else if (dir == UI_DIR_DOWN)  home_move_to(state, grid_menu_move_to(move_tile, home_vis_n, home_grid.cols));
    if (end) home_end_move();
    return true;
}

static void home_load_icons(void) {
    for (int i = 0; i < HOME_PAGE_COUNT; i++) {
        const char *icon = home_pages[i]->icon;
        if (!icon) continue;
        char path[128];
        snprintf(path, sizeof(path), "/opt/arca/icons/%s.ppm", icon);
        home_icons[i] = icon_grid_load_icon(path);
    }
}

static int home_count_on_page(int page) {
    int n = home_vis_n - page * home_grid.per_page;
    return n > home_grid.per_page ? home_grid.per_page : n;
}

static void draw_home(Framebuffer *fb, AppState *state) {
    int pages = icon_grid_pages(&home_grid, home_vis_n);
    if (state->home_page >= pages) state->home_page = pages - 1;

    bar.title = "Control Panel";
    bar.title_color = COLOR_WHITE;
    bar.title_scale = 3;
    bar.title_cut = false;
    top_bar_draw(fb, &bar);

    int start = state->home_page * home_grid.per_page;
    int n = home_count_on_page(state->home_page);
    for (int i = 0; i < n; i++) {
        const CpPage *hp = home_pages[home_vis[start + i]];
        const char *label = hp == &cp_cpset_page ? "CP Settings" : hp->name;   /* the full name does not fit a tile */
        int x, y;
        icon_grid_tile_xy(&home_grid, i, &x, &y);
        icon_grid_draw_tile(fb, &home_grid, x, y, label, home_icons[home_vis[start + i]],
                            icon_grid_letter_color(label), false);
        if (start + i == move_tile) {   /* the tile being moved: a yellow frame, as in the launcher */
            int fx = x - 4, fy = y - 4, fw = home_grid.tile_w + 8, fh = home_grid.tile_h + 8;
            fb_draw_rect(fb, fx, fy, fw, 3, COLOR_YELLOW);
            fb_draw_rect(fb, fx, fy + fh - 3, fw, 3, COLOR_YELLOW);
            fb_draw_rect(fb, fx, fy, 3, fh, COLOR_YELLOW);
            fb_draw_rect(fb, fx + fw - 3, fy, 3, fh, COLOR_YELLOW);
        }
    }
    icon_grid_draw_paging(fb, &home_grid, state->home_page, pages);
}

/* A tap acts on RELEASE, and only on the target it was pressed on (the page-flip
 * bands act on the press, as in the launcher): icon_grid_touch() is the whole
 * gesture, so a release never reaches the page a press just opened. */
static void handle_home_input(AppState *state, const TouchState *ts, uint32_t now) {
    int r = icon_grid_touch(&home_touch, &home_grid, home_vis_n, &state->home_page, ts,
                            top_bar_grid_target(&bar.L, ts->x, ts->y));
    if (move_tile >= 0) {   /* move mode: a tap on another tile moves it there, on itself or a bar ends it */
        if (r == move_tile || r == ICON_GRID_NAV_BACK || ICON_GRID_IS_NAV_MARK(r)) home_end_move();
        else if (r >= 0 && r < home_vis_n) home_move_to(state, r);
        return;
    }
    if (r == -1 && home_touch.gest.tile >= 0 && home_touch.gest.tile < home_vis_n) {
        int held = icon_grid_touch_hold(&home_touch, ts, now, GRID_HOLD_MS);   /* a hold opens the tile menu */
        if (held >= 0 && home_open_menu(held)) menu_swallow = true;
    }
    if (r == ICON_GRID_NAV_BACK) { running = false; return; }
    if (ICON_GRID_IS_NAV_MARK(r)) {
        const CpPage *mp = mark_page(ICON_GRID_MARK_OF(r));
        if (mp) set_view(state, mp);
        return;
    }
    if (r < 0) return;
    /* Back from the page, home's selection is the tile that was used. */
    icon_grid_focus_land(&home_grid, &home_focus, &state->home_page, r);
    set_view(state, home_pages[home_vis[r]]);
}

/* ── Keyboard / pad focus ─────────────────────────────────────────────────
 * gamepad.c is the input layer (arrows/WASD, Enter, Space, Esc, Backspace,
 * and a pad's d-pad and buttons through the same map); common/ui_focus.c
 * picks the target.  As in the launcher, nothing is focused and no ring is
 * drawn until the first arrow — touch-only use never shows one — and a real
 * touch hides it again.  Enter/Space activate by a synthetic tap at the
 * focused rect's centre, through the same dispatch as a finger, so neither a
 * page nor the home grid nor the dialog carries keyboard code of its own.
 * Home's ring and selection are the launcher's model (icon_grid_focus_frame);
 * the dialog's focus is the ModalDialog's own, highlighted from the moment it
 * opens.  Esc/Backspace: CANCEL on the dialog, BACK on a page, and on home
 * leave — what BACK does on home.  A page with a sub-view open closes it first (page_back). */

#define FOCUS_MAX 48

static GamepadManager g_pad;
static InputState     g_pad_in;

GamepadManager *cp_gamepad(void) { return &g_pad; }

bool cp_priv(const char *const argv[], const void *in, size_t in_len, char *out, size_t out_cap) {
    PrivState s = priv_call(g_fb, g_touch, &g_pad, argv, in, in_len, out, out_cap);
    if (s != PRIV_OK && s != PRIV_CANCEL) cp_status(priv_state_text(s), false);
    return s == PRIV_OK;
}

/* Saves cfg; when a system key could not be written, says why on the status line (the helper's answer, or
 * "needs root" when the user file failed) and returns false.  The pages that persist a system key use this. */
bool cp_config_save(const Config *cfg) {
    if (config_save(cfg) == 0) return true;
    PrivState s = priv_ui_system_last();
    cp_status(s != PRIV_OK ? priv_state_text(s) : "SAVE FAILED (NEEDS ROOT)", false);
    return false;
}

/* Like cp_priv for a verb that streams through files: in_fd is its stdin and out_fd its stdout (-1 = none).
 * Posts nothing: the caller decides what a refusal means (the backup page carries on without the system
 * part).  Returns the state; priv_client_last_error() holds the helper's line. */
PrivState cp_priv_fds(const char *const argv[], int in_fd, int out_fd, const char *known_pw) {
    return priv_call_fds_pw(g_fb, g_touch, &g_pad, argv, in_fd, out_fd, known_pw);
}

/* Saves the touch calibration (curve, bezel, reach) through the helper, which owns /etc and keeps the previous
 * file as .bakN.  true = written. */
bool cp_save_calibration(TouchInput *touch) {
    char text[4096];
    int len = touch_format_calibration(touch, text, sizeof text);
    if (len < 0) return false;
    const char *const argv[] = { "calib-save", NULL };
    return cp_priv(argv, text, (size_t)len, NULL, 0);
}
static bool           focus_shown;       /* the ring is up */
static int            focus_idx = -1;    /* into this frame's focusables */
static UiRect         focus_rect;        /* where it was: re-pick, and the ring */
static TbHit          focus_bar;         /* the bar target focus_idx is (TB_NONE: not one) */
static const void    *focus_ctx;         /* the view focus_idx belongs to */
static int            focus_n;           /* how many focusables it had */
static int            focus_page_base;   /* index of a page's first focusable
                                          * (after BACK): focus_nudge's idx 0 */
static UiTap          focus_tap;
static Pointer        g_pointer;         /* the mouse arrow; a click is a touch */

Pointer *cp_pointer(void) { return &g_pointer; }

/* ── A page's scrolling list ──────────────────────────────────────────────
 * A page whose focusables() holds a ListView's rect as ONE entry (CpPage.list)
 * hands the arrows to that list while the ring is on it: the ListView owns its
 * cursor and scroll, as in Ludfin's browse screens, instead of a frame that
 * steps over the visible rows while the cursor never moves.  UP/DOWN reach the
 * list through cp_list_keys(); at the first/last row they stay ring moves so
 * the arrow still leaves (cp_list_nav.h).  Left/Right stay spatial. */
static InputState g_list_in;
static bool       g_list_keys;      /* g_list_in is this frame's list input */

const InputState *cp_list_keys(void) { return g_list_keys ? &g_list_in : NULL; }

/* The page's list, and whether the ring is on it now. */
static ListView *list_focused(const AppState *state) {
    if (!state->page || !state->page->list || !focus_shown ||
        state->confirm_action != CONFIRM_NONE || focus_ctx != state->page)
        return NULL;
    int li = -1;
    ListView *lv = state->page->list(&li);
    return lv && li >= 0 && focus_idx == focus_page_base + li ? lv : NULL;
}

/* How the list is drawn: lit with the yellow cursor edge while the ring is on
 * it; lit without the edge for a touch-only user (no ring shown); dimmed with
 * the ring on another widget.  Called again after focus_update moves the ring,
 * so the frame drawn next shows where it went. */
static void list_look(const AppState *state) {
    if (!state->page || !state->page->list) return;
    int li = -1;
    ListView *any = state->page->list(&li);
    if (!any) return;
    bool on = list_focused(state) != NULL;
    lv_focus_look(any, on || !focus_shown, on);
}

/* Once per frame, after the keys are read and BEFORE page->input(): when the
 * ring is on the list, give it the pad's keys and take UP/DOWN (and Enter,
 * Space, pad A/X) out of the panel's own key_dir/key_act, so neither also moves
 * the ring or fires a centre tap on the list.  Judged on the cursor now, before
 * input() moves it: see cp_list_nav.h. */
static void list_prepare(AppState *state, int *key_dir, bool *key_act) {
    g_list_keys = false;
    list_look(state);
    ListView *lv = list_focused(state);
    bool has_list = state->page && state->page->list;
    CpListIn mode = cp_list_input_mode(has_list, state->confirm_action != CONFIRM_NONE,
                                       focus_shown, lv != NULL);
    if (mode == CP_LIST_IN_WHEEL) {
        /* the ring is hidden (a click hid it): the wheel still scrolls the lit list, keys stay the panel's */
        memset(&g_list_in, 0, sizeof g_list_in);
        g_list_in.mouse_wheel = g_pad_in.mouse_wheel;
        g_list_keys = true;
        return;
    }
    if (mode != CP_LIST_IN_FULL || !lv) return;
    g_list_in = g_pad_in;
    if (*key_dir == UI_DIR_UP || *key_dir == UI_DIR_DOWN) {
        ButtonState *b = &g_list_in.buttons[*key_dir == UI_DIR_UP ? BTN_ID_UP : BTN_ID_DOWN];
        if (cp_list_leaves(lv->cursor, lv->count, *key_dir == UI_DIR_UP ? -1 : +1)) {
            b->pressed = b->held = false;        /* stays a ring move */
        } else {
            *key_dir = -1;                       /* the list takes it */
        }
    }
    *key_act = false;
    g_list_keys = true;
}

static char page_lock_ctx;   /* identity of "a locked page's modal" for focus_ctx */

/* The rects that take a tap in the current view, and the view's identity.
 * Home: the tiles of the shown page (n_tiles of them), BACK, the network
 * mark.  A page: BACK, the network mark (index 1, while net_live), the title
 * drop-down, the body. */
static int focus_collect(AppState *state, UiRect *out, const void **ctx,
                         int *n_tiles) {
    int n = 0;
    *n_tiles = 0;
    if (state->confirm_action != CONFIRM_NONE) {
        *ctx = &confirm_dialog;
        for (int i = 0; i < confirm_dialog.button_count; i++)
            n = focus_add_button(out, n, FOCUS_MAX, &confirm_dialog.buttons[i]);
    } else if (cp_page_is_locked(state->page)) {
        /* Under the page's modal only its own targets take a tap: no BACK, no marks. */
        *ctx = &page_lock_ctx;
        focus_page_base = 0;
        if (state->page->focusables)
            n = state->page->focusables(out, FOCUS_MAX);
    } else if (!state->page) {
        *ctx = &home_grid;
        int count = home_count_on_page(state->home_page);
        for (int i = 0; i < count && n < FOCUS_MAX; i++) {
            int x, y;
            icon_grid_tile_xy(&home_grid, i, &x, &y);
            out[n++] = (UiRect){ x, y, home_grid.tile_w, home_grid.tile_h };
        }
        *n_tiles = n;
        out[n++] = top_bar_ring_rect(&bar.L, TB_BACK);
        for (int mi = 0; mi < top_marks_n; mi++)
            if (mark_stop(mi)) out[n++] = top_bar_ring_rect(&bar.L, TB_MARK(mi));
    } else {
        *ctx = state->page;
        out[0] = top_bar_ring_rect(&bar.L, TB_BACK);
        n = 1;
        for (int mi = 0; mi < top_marks_n; mi++)
            if (mark_live(mi, state->page)) out[n++] = top_bar_ring_rect(&bar.L, TB_MARK(mi));
        UiRect head;
        if (page_header(state, &head)) out[n++] = head;   /* the title drop-down, after BACK */
        focus_page_base = n;
        if (state->page->focusables)
            n += state->page->focusables(out + n, FOCUS_MAX - n);
    }
    return n;
}

/* The body focus a page's bar pane hands back to (-1: none yet this view). */
static int page_body_from = -1;

/* A page's first focus: the body's top-left, or the bar's when it has no body. */
static int page_body_first(const UiRect *r, int n, int bar_n) {
    return n > bar_n ? bar_n + ui_focus_first(r + bar_n, n - bar_n)
                     : ui_focus_first(r, n);
}

static bool rect_eq(const UiRect *a, const UiRect *b) {
    return a->x == b->x && a->y == b->y && a->w == b->w && a->h == b->h;
}

/* After this frame's input: keep focus_idx valid for the current view, then
 * apply one arrow and/or one activation.  dir < 0 = no arrow.  real_press is
 * a real finger's press edge this frame, never the synthetic tap's. */
static void focus_update(AppState *state, int dir, bool activate, int pane, bool bar_back,
                         bool real_press, bool fresh) {
    UiRect r[FOCUS_MAX];
    const void *ctx;
    int n_tiles;
    int n = focus_collect(state, r, &ctx, &n_tiles);
    bool fire = false;
    bool new_view = ctx != focus_ctx;
    /* A page's modal borrows focus_idx for its own CANCEL: remember the page's
     * focus when the modal comes up and give it back when it goes, so the ring
     * is where it was (and not on BACK) after CANCEL. */
    static const void *lock_page;
    static int         lock_saved_idx;
    static bool        lock_saved_shown;
    static int         lock_saved_n;
    static UiRect      lock_saved_rect;
    if (new_view && ctx == &page_lock_ctx && focus_ctx == state->page) {
        lock_page = state->page; lock_saved_idx = focus_idx; lock_saved_shown = focus_shown;
        lock_saved_n = focus_n; lock_saved_rect = focus_rect;
    }
    /* Back on the page: the page may still be re-laying out for a few frames
     * (the buttons come back once its status is read), so wait for the saved
     * widget count before handing the focus back. */
    static int lock_wait;
    if (new_view && focus_ctx == &page_lock_ctx && ctx == state->page && lock_page == state->page) lock_wait = 60;
    focus_ctx = ctx;
    if (lock_wait > 0 && ctx == state->page && lock_page == state->page) {
        lock_wait--;
        new_view = false;
        if (n == lock_saved_n && lock_saved_idx < n) {
            lock_page = NULL; lock_wait = 0;
            focus_idx = lock_saved_idx;
            focus_shown = lock_saved_shown;
            focus_rect = lock_saved_rect;
            focus_n = n;
        } else {
            focus_idx = -1;
            focus_n = n;
        }
        if (lock_wait == 0) lock_page = NULL;
    }
    if (ctx == &home_grid) {
        /* The launcher's model: it keeps the selection across a visit to a
         * page (handle_home_input lands it on the tile used), re-anchors it
         * to a page flipped by touch, and says what Enter activates. */
        home_focus.shown = focus_shown;
        unsigned bar_stops = top_marks_stops(&bar) | ICON_GRID_BAR_BACK | ICON_GRID_BAR_NOPOWER;
        int act = icon_grid_focus_frame(&home_grid, home_vis_n,
                                        &state->home_page, &home_focus,
                                        real_press, dir, activate, bar_stops, pane, bar_back, fresh);
        focus_shown = home_focus.shown;
        n = focus_collect(state, r, &ctx, &n_tiles);   /* the page may move */
        int sel = home_focus.sel;
        focus_idx = sel == ICON_GRID_NAV_BACK ? n_tiles        /* back, then the marks */
                  : ICON_GRID_IS_NAV_MARK(sel) ? n_tiles + 1 + marks_before(ICON_GRID_MARK_OF(sel), NULL)
                  : sel >= 0 ? sel - state->home_page * home_grid.per_page : -1;
        fire = act != -1;
    } else if (ctx == &confirm_dialog) {
        /* The dialog's own focus, set to CANCEL by confirm_open() and drawn
         * by the dialog whether or not a key was pressed yet — so Enter acts
         * on it even with the ring hidden. */
        if (dir >= 0) modal_dialog_focus_step(&confirm_dialog, (UiDir)dir);
        focus_idx = confirm_dialog.focus;
        fire = activate;
    } else if (ctx == &page_lock_ctx) {
        /* A page's modal: its first target (CANCEL) is the one Enter presses,
         * ring shown or not, like the confirm dialog's focused button. */
        focus_idx = n > 0 ? 0 : -1;
        fire = activate && n > 0;
    } else {
        /* A page: the bar (BACK, the title drop-down) is r[0..bar_n), its own
         * pane like home's; arrows stay in the pane they are in. */
        int bar_n = focus_page_base;
        bool has_body = n > bar_n;
        if (new_view) {                     /* a new page: start it fresh */
            focus_idx = -1;
            page_body_from = -1;
            if (focus_shown)
                focus_idx = page_body_first(r, n, bar_n);
        } else if (focus_idx >= 0 &&
                   (focus_idx >= n || n != focus_n)) {
            /* The list grew or shrank (a device row came or went, a button
             * was disabled): the widget nearest where focus was.  Same count,
             * moved rects (a relayout) keep the index — the same widget,
             * somewhere else. */
            focus_idx = ui_focus_nearest(r, n, &focus_rect);
        }
        bool in_bar = focus_idx >= 0 && focus_idx < bar_n;
        int split = state->page->pane_split ? state->page->pane_split() : -1;
        static int pane_mem[3] = { -1, -1, -1 };
        if (new_view) pane_mem[0] = pane_mem[1] = pane_mem[2] = -1;
        if (pane != 0 && split >= 0 && focus_idx >= 0 && has_body) {
            /* two body panes: bar -> list -> controls -> bar (cp_pane.h) */
            int to = cp_pane_step(focus_idx, bar_n, bar_n + split, n, pane, pane_mem);
            if (!in_bar) page_body_from = focus_idx;
            focus_idx = to;
            if (to >= bar_n) page_body_from = to;
            focus_shown = true;
        } else if ((pane != 0 || (bar_back && in_bar)) && n > 0) {
            if (in_bar && has_body) {        /* bar -> where the body was left */
                focus_idx = page_body_from >= bar_n && page_body_from < n
                          ? page_body_from : page_body_first(r, n, bar_n);
            } else if (!in_bar && pane != 0) {   /* body -> BACK */
                if (focus_idx >= bar_n) page_body_from = focus_idx;
                focus_idx = 0;
            }
            focus_shown = true;
        } else if (dir >= 0 && n > 0) {
            if (!focus_shown || focus_idx < 0) {
                focus_shown = true;
                if (focus_idx < 0) focus_idx = page_body_first(r, n, bar_n);
            } else if (in_bar) {
                focus_idx = (dir == UI_DIR_DOWN && has_body)
                          ? (page_body_from >= bar_n && page_body_from < n
                             ? page_body_from : page_body_first(r, n, bar_n))
                          : ui_focus_move(r, bar_n, focus_idx, (UiDir)dir);
            } else if ((dir == UI_DIR_LEFT || dir == UI_DIR_RIGHT) &&
                       state->page->focus_nudge &&
                       focus_idx >= focus_page_base &&
                       state->page->focus_nudge(&state->cfg,
                                                focus_idx - focus_page_base,
                                                dir == UI_DIR_LEFT ? -1 : +1)) {
                /* The page stepped the focused widget (cp_page.h): the
                 * ring stays, the page repaints. */
                state->page_dirty = true;
            } else {
                focus_idx = bar_n + ui_focus_move(r + bar_n, n - bar_n,
                                                  focus_idx - bar_n, (UiDir)dir);
            }
        }
        fire = activate && focus_shown;
    }
    focus_n = n;
    if (focus_idx >= 0 && focus_idx < n) {
        focus_rect = r[focus_idx];
        /* Which of the bar's targets it is, for the ring: home's X and mark
         * follow the tiles, a page's BACK and mark lead. */
        bool on_page = state->page && ctx == state->page;
        focus_bar = (ctx == &home_grid && focus_idx == n_tiles) ? TB_BACK
                  : ctx == &home_grid ? mark_at(focus_idx, n_tiles + 1, NULL)
                  : (on_page && focus_idx == 0) ? TB_BACK
                  : on_page ? mark_at(focus_idx, 1, state->page)
                  : TB_NONE;
        if (fire)
            ui_tap_begin(&focus_tap, &focus_rect);
    } else {
        focus_idx = -1;
        focus_bar = TB_NONE;
    }
}

/* Esc/Backspace or a pad's B/Start/Select, read straight from the pad layer —
 * for the blocking full-screen tests, whose own loops never return to main()'s
 * poll.  cp_ui.h. */
CpKey cp_key_step(void) {
    /* These loops never reach main()'s gamepad_tick(), so tick here too: a
     * keyboard or pad plugged in during a test is otherwise never opened. */
    gamepad_tick(&g_pad, get_time_ms());
    gamepad_poll(&g_pad, &g_pad_in, 0, 0, false);
    if (cp_back_pressed(g_pad_in.buttons)) return CP_KEY_BACK;   /* Esc, Start, Select, pad B */
    if (g_pad_in.buttons[BTN_ID_RIGHT].pressed ||
        g_pad_in.buttons[BTN_ID_ACTION].pressed ||
        g_pad_in.buttons[BTN_ID_JUMP].pressed)
        return CP_KEY_NEXT;
    if (g_pad_in.buttons[BTN_ID_LEFT].pressed) return CP_KEY_PREV;
    return CP_KEY_NONE;
}

bool cp_key_back(void) { return cp_key_step() == CP_KEY_BACK; }

/* Throw away every key event that arrived while something else owned the
 * screen — a full-screen run reads the same evdev nodes (nothing here takes an
 * EVIOCGRAB, so every reader sees every event), and an Esc typed into the
 * keyboard tester must not come back out as BACK.  One poll reads each node
 * to EAGAIN and re-bases the edges; a key still held yields no press edge. */
static void focus_drain_keys(void) {
    InputState scratch;
    memset(&scratch, 0, sizeof(scratch));
    gamepad_poll(&g_pad, &scratch, 0, 0, false);
    memset(&g_pad_in, 0, sizeof(g_pad_in));
    focus_tap.phase = 0;
}

/* ── RESET DEFAULTS: the one implementation (cp_page.h), pressed on the
 * Information page ─────────────────────────────────────────────────────── */

/* Copies the config file to "<path>.bak-YYYYmmdd-HHMMSS" before anything is
 * reset.  Timestamped so a second reset cannot overwrite the real backup with
 * the defaults the first one produced, and opened O_EXCL — two resets inside
 * one second take the next "-N" suffix rather than truncating the first.
 * Returns 1 with the backup's path in out, 0 when there is no file to back up
 * (nothing can be lost), -1 on failure with the reason in out. */
static int config_backup(const Config *cfg, char *out, size_t len) {
    int in = open(cfg->filepath, O_RDONLY);
    if (in < 0) {
        if (errno == ENOENT) { out[0] = '\0'; return 0; }
        snprintf(out, len, "READ %s", strerror(errno));
        return -1;
    }
    char stamp[32];
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm);

    char path[sizeof(cfg->filepath) + 40];
    int fd = -1;
    for (int n = 0; n < 10 && fd < 0; n++) {
        if (n == 0) snprintf(path, sizeof(path), "%s.bak-%s", cfg->filepath, stamp);
        else        snprintf(path, sizeof(path), "%s.bak-%s-%d", cfg->filepath, stamp, n);
        fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd < 0 && errno != EEXIST) break;
    }
    if (fd < 0) {
        snprintf(out, len, "CREATE %s", strerror(errno));
        close(in);
        return -1;
    }

    /* Every byte, and fsync before success is claimed: a backup that exists
     * only in the page cache is not one if the unit loses power next. */
    char buf[1024];
    ssize_t r;
    int err = 0;
    while ((r = read(in, buf, sizeof(buf))) > 0) {
        for (ssize_t off = 0; off < r; ) {
            ssize_t w = write(fd, buf + off, (size_t)(r - off));
            if (w < 0) { if (errno == EINTR) continue; err = errno; break; }
            off += w;
        }
        if (err) break;
    }
    if (r < 0 && !err) err = errno;
    if (!err && fsync(fd) < 0) err = errno;
    if (close(fd) < 0 && !err) err = errno;
    close(in);
    if (err) {
        unlink(path);   /* a partial copy must not pass for the backup */
        snprintf(out, len, "WRITE %s", strerror(err));
        return -1;
    }
    snprintf(out, len, "%s", path);
    return 1;
}

static void status_post(const char *msg, bool ok, uint32_t hold_ms) {
    if (!g_state) return;
    snprintf(g_state->status_msg, sizeof(g_state->status_msg), "%s", msg);
    g_state->status_time_ms = get_time_ms();
    g_state->status_hold_ms = hold_ms;
    g_state->status_ok      = ok;
}

void cp_status(const char *msg, bool ok) {
    status_post(msg, ok, STATUS_PAGE_HOLD_MS);
}

void cp_status_keep(const char *msg, bool ok) {
    status_post(msg, ok, STATUS_HOLD_KEEP);
}

void cp_confirm(const char *title, const char *message, const char *ok_text,
                CpConfirmFn on_ok) {
    if (!g_state) return;
    confirm_open(g_state, CONFIRM_PAGE, title, message, ok_text, on_ok);
}

/* A notice: the confirmation dialog's box with one OK button.  The message is
 * word-wrapped here at 33 characters (the width of the box at scale 2), since
 * ModalDialog breaks lines only at '\n'; the dialog's own buffer holds 127. */
void cp_notice(const char *title, const char *message) {
    if (!g_state) return;
    char buf[128];
    size_t o = 0, line = 0;
    const char *p = message;
    while (*p && o < sizeof buf - 1) {
        const char *e = p;
        while (*e && *e != ' ') e++;
        size_t w = (size_t)(e - p);
        if (line && line + 1 + w > 33) { buf[o++] = '\n'; line = 0; }
        else if (line) { buf[o++] = ' '; line++; }
        for (size_t i = 0; i < w && o < sizeof buf - 1; i++) { buf[o++] = p[i]; line++; }
        p = e;
        while (*p == ' ') p++;
    }
    buf[o] = '\0';
    modal_dialog_init(&confirm_dialog, title, buf, 1);
    modal_dialog_set_button(&confirm_dialog, 0, "OK", RGB(60, 120, 60), COLOR_WHITE);
    modal_dialog_set_focus(&confirm_dialog, 0);
    modal_dialog_show(&confirm_dialog);
    confirm_on_ok = NULL;
    confirm_on_pick = NULL;
    g_state->confirm_action = CONFIRM_PAGE;
}

/* The same dialog with 2..4 buttons (a column from 3), none of them CANCEL:
 * Esc/B/BACK closes it with no call.  Focus starts on `focus`. */
void cp_choice(const char *title, const char *message, int n, const char *const labels[],
               const uint32_t colors[], int button_w, int focus, CpChoiceFn on_pick) {
    if (!g_state || n < 2 || n > MODAL_MAX_BUTTONS) return;
    modal_dialog_init(&confirm_dialog, title, message, n);
    for (int i = 0; i < n; i++)
        modal_dialog_set_button(&confirm_dialog, i, labels[i],
                                colors ? colors[i] : RGB(40, 90, 160), COLOR_WHITE);
    if (button_w > 0) confirm_dialog.button_width = button_w;
    modal_dialog_set_focus(&confirm_dialog, focus);
    modal_dialog_show(&confirm_dialog);
    confirm_on_ok = NULL;
    confirm_on_pick = on_pick;
    g_state->confirm_action = CONFIRM_PAGE;
}

/* Opens `page` from the page that is up; BACK from it comes back to that page
 * (page_back), not to the home grid.  Called from a dialog callback, never from
 * a page's input(). */
void cp_goto_page(const CpPage *page) {
    if (!g_state || !page) return;
    const CpPage *from = g_state->page;
    set_view(g_state, page);
    if (g_state->page == page) return_to = from;
}

int cp_reset_all_defaults(Config *cfg, char *msg, size_t len) {
    char where[200];   /* config_backup() writes a path of up to 168 bytes */
    int b = config_backup(cfg, where, sizeof(where));
    if (b < 0) {
        /* Nothing is reset: the operator is told, and the settings stay. */
        fprintf(stderr, "control_panel: RESET DEFAULTS refused, backup failed: %s\n", where);
        snprintf(msg, len, "RESET FAILED: BACKUP %s", where);
        return -1;
    }
    if (b > 0) printf("control_panel: RESET DEFAULTS, config backed up to %s\n", where);
    else       printf("control_panel: RESET DEFAULTS, no config file to back up\n");

    /* Every page reads its defaults back off the cleared Config (the Audio
     * page through config.c's helpers, which is what common/audio.c reads).
     * A page with no SAVE (LED, Display) must also show what hardware.c
     * drives, so its reset_defaults() removes its own keys from the file and
     * reloads the cache, so page, file and hardware all land on config.c's
     * default together. */
    config_clear(cfg);
    for (int i = 0; i < HOME_PAGE_COUNT; i++)
        if (home_pages[i]->reset_defaults)
            home_pages[i]->reset_defaults(cfg);
    cp_topbar_sync(cfg);               /* the bar follows the cleared switches at once */
    /* RESET writes the cleared file: the button is nowhere near a SAVE, and
     * the backup above is what makes the write safe.  Games then resolve every
     * key through config.c's defaults, the same values shown here. */
    config_save(cfg);
    if (b > 0) snprintf(msg, len, "BACKUP: %s", where);
    else       snprintf(msg, len, "DEFAULTS RESTORED - NO FILE TO BACK UP");
    return 0;
}

/* â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•
 * File helper (read_file_line, shared through cp_ui.h)
 * â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â• */

int read_file_line(const char *path, char *buf, size_t len) {
    FILE *fp = fopen(path, "r");
    if (!fp) { buf[0] = '\0'; return -1; }
    if (!fgets(buf, (int)len, fp)) { buf[0] = '\0'; fclose(fp); return -1; }
    fclose(fp);
    size_t n = strlen(buf);
    while (n > 0 && (buf[n-1] == '\n' || buf[n-1] == '\r')) buf[--n] = '\0';
    return 0;
}

/* â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•
 * Full-screen test helpers (draw_test_screen, check_touch, shared through
 * cp_ui.h for the pages' test routines)
 * â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â• */

/* The one bar every full-screen test shows: back arrow and the test's name.
 * Static, so a press on the arrow in one poll is still pending at its release
 * in a later one (the test redraws between them). */
static TopBar test_bar;
static bool   test_bar_ready;

void test_bar_draw(Framebuffer *fb, const char *title) {
    if (!test_bar_ready) { top_bar_init(&test_bar, true, false); test_bar_ready = true; }
    test_bar.title = title;
    test_bar.title_color = COLOR_WHITE;
    test_bar.title_scale = 3;
    test_bar.title_cut = false;
    top_bar_draw(fb, &test_bar);   /* also lays the bar out for test_bar_back_step */
}

bool test_bar_contains(int x, int y) {
    return test_bar_ready && y >= test_bar.L.top && y < test_bar.L.bottom;
}

bool test_bar_back_step(bool pressed, bool released, int x, int y) {
    if (!test_bar_ready) return false;
    return cp_back_arrow(&test_bar.press, &test_bar.L, pressed, released, x, y);
}

/* The one-line footer of a full-screen tester, centred at row y (small text, grey; no swap).  paged
 * = a tester with pages (tap or Right: next, Left: previous); otherwise only the way out is named.
 * The back arrow is named only when there is a touch device, as draw_test_screen does. */
void test_footer_draw(Framebuffer *fb, int y, bool paged) {
    bool t = cp_caps().touch;
    const char *s = paged
        ? (t ? "TAP OR RIGHT: NEXT   LEFT: PREVIOUS   BACK ARROW, ESC OR B: RETURN"
             : "RIGHT: NEXT   LEFT: PREVIOUS   ESC OR B: RETURN")
        : (t ? "BACK ARROW, ESC OR B: RETURN" : "ESC OR B: RETURN");
    text_draw_centered(fb, fb->width / 2, y, s, RGB(140,140,140), 1);
}

void draw_test_screen(Framebuffer *fb, const char *title,
                      const char *status, int progress) {
    fb_clear(fb, COLOR_BLACK);
    test_bar_draw(fb, title);
    if (status) text_draw_centered(fb, fb->width / 2, 150, status, COLOR_CYAN, 2);
    if (progress >= 0) {
        int bw = (fb->width < 600) ? ((int)fb->width - 40) : 600;
        int bh = 40, bx = (fb->width - bw) / 2, by = 220;
        fb_draw_rect(fb, bx, by, bw, bh, RGB(51,51,51));
        fb_draw_rect(fb, bx, by, (bw * progress) / 100, bh, COLOR_GREEN);
        char p[16]; snprintf(p, sizeof(p), "%d%%", progress);
        text_draw_centered(fb, fb->width / 2, by + 20, p, COLOR_WHITE, 2);
    }
    text_draw_centered(fb, fb->width / 2, fb->height - 80,
                       cp_caps().touch ? "BACK ARROW, ESC OR B TO RETURN" : "ESC OR B TO RETURN",
                       RGB(136,136,136), 2);
    fb_swap(fb);
}

bool check_touch(TouchInput *touch, int *x, int *y) {
    *x = *y = -1;
    if (touch_poll(touch) > 0) {
        TouchState ts = touch_get_state(touch);
        if (test_bar_back_step(ts.pressed, ts.released, ts.x, ts.y)) return true;
    }
    return cp_key_step() == CP_KEY_BACK;   /* Esc, pad B, Select, Start; Enter/A/arrows no longer leave */
}

static void rebuild_ui(AppState *state);

/* Put both config lines back to the compiled-in defaults. The raw range comes
 * from the hardware rather than from a fit, so this always yields a usable —
 * if imprecise — screen. Reachable from the Input page, so a wedged
 * calibration never requires SSH to undo. */
void cp_reset_touch_geometry(void) {
    TouchInput *touch = g_touch;
    if (!touch || !g_state) return;

    int hx0, hx1, hy0, hy1;
    touch_calib_hw_range(touch, &hx0, &hx1, &hy0, &hy1);
    touch_set_raw_range(touch, hx0, hx1, hy0, hy1);

    touch->calib.bezel_top    = FB_BEZEL_TOP_DEFAULT;
    touch->calib.bezel_bottom = FB_BEZEL_BOTTOM_DEFAULT;
    touch->calib.bezel_left   = FB_BEZEL_LEFT_DEFAULT;
    touch->calib.bezel_right  = FB_BEZEL_RIGHT_DEFAULT;

    bool ok = cp_save_calibration(touch);
    if (ok && g_fb) {
        fb_set_bezel(g_fb, FB_BEZEL_TOP_DEFAULT, FB_BEZEL_BOTTOM_DEFAULT,
                     FB_BEZEL_LEFT_DEFAULT, FB_BEZEL_RIGHT_DEFAULT);
        touch_set_screen_size(touch, (int)g_fb->width, (int)g_fb->height);
    }
    cp_status(ok ? "SCREEN GEOMETRY RESET" : "RESET FAILED", ok);
    rebuild_ui(g_state);   /* the bezel just changed the logical size */
}

/* ══════════════════════════════════════════════════════════════════════════
 * Touch diagnostic — hand the screen to /opt/games/touch_raw
 * ══════════════════════════════════════════════════════════════════════════ */

/* touch_raw is the only tool that shows the panel with NO calibration and NO
 * bezel, so a drawn pixel is a panel pixel. That is what makes it the independent
 * cross-check on the wizard: its SWEEP and INSET modes measure the digitiser's
 * reach by a completely different method from the interior fit, and on RW09 the
 * two agreed to the pixel (panel 30 / 450). It is not folded in here because
 * folding it in would mean control_panel carrying its own uncalibrated mode — and
 * because a separate binary cannot be broken by a bug in this one.
 *
 * Launched rather than linked, following app_launcher's pattern. The child owns
 * the framebuffer and the touch device while it runs; this process is blocked in
 * waitpid() and draws nothing.
 *
 * touch_raw's APPLY writes /etc/touch_calibration.conf, so on return the
 * in-memory calibration here may be stale. Reload everything rather than assume:
 * a wrong inset silently misplaces every button in the app. */
static void run_touch_diagnostic(Framebuffer *fb, TouchInput *touch) {
    if (access(TOUCH_DIAG_PATH, X_OK) != 0) {
        cp_status("TOUCH_RAW NOT INSTALLED", false);
        return;
    }

    fb_clear(fb, COLOR_BLACK);
    text_draw_centered(fb, (int)fb->width / 2, (int)fb->height / 2,
                       "STARTING TOUCH DIAGNOSTIC", COLOR_WHITE, 3);
    fb_swap(fb);

    pid_t pid = fork();
    if (pid < 0) {
        cp_status("FORK FAILED", false);
        return;
    }
    if (pid == 0) {
        execl(TOUCH_DIAG_PATH, "touch_raw", FB_DEVICE, TOUCH_DEVICE, (char *)NULL);
        perror("execl touch_raw");
        _exit(127);
    }

    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;   /* a signal must not orphan the child */

    /* The child may have rewritten the config, and it certainly left the
     * framebuffer with its own bezel and depth. Rebuild from the file. */
    fb_set_bpp(FB_DEVICE, 32);
    fb_load_bezel();
    fb_set_bezel(fb, screen_bezel_top, screen_bezel_bottom,
                     screen_bezel_left, screen_bezel_right);
    touch_load_calibration(touch, CALIB_FILE);
    touch_set_screen_size(touch, (int)fb->width, (int)fb->height);
    touch_drain_events(touch);

    bool ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
    cp_status(ok ? "DIAGNOSTIC DONE - GEOMETRY RELOADED"
                 : "DIAGNOSTIC EXITED WITH AN ERROR", ok);
}

/* â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•
 * Full-Screen Mode Handler
 * â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â• */

/* Lay out the page bar, every page and the home grid. Re-run whenever the
 * logical screen size changes, since all of them derive their geometry from
 * SCREEN_SAFE_*. */
static void rebuild_ui(AppState *state) {
    create_page_bar(state);
    /* Each prints its "control_panel: <page> stack …" receipt. */
    for (int i = 0; i < HOME_PAGE_COUNT; i++)
        home_pages[i]->layout();
    if (winadd_mode) cp_winadd_page.layout();
    if (winset_mode) cp_winset_page.layout();
    /* Prints the "control_panel home: safe …" receipt — see icon_grid_layout(). */
    icon_grid_layout_view(&home_grid, g_fb, TOP_BAR_GRID_RESERVE, "control_panel home", home_view);
}

void cp_run_touch_tool(Framebuffer *fb, TouchInput *touch, int mode) {
    if (mode == CP_TOUCH_DIAGNOSTIC)
        run_touch_diagnostic(fb, touch);
    else {
        TouchWizardResult r;
        touch_wizard_run(fb, touch, mode == CP_TOUCH_EDGES, &running, &r);
        if (r.msg[0])
            cp_status(r.msg, r.saved);
    }
    /* The logical screen may have resized under the UI - the page bar, every
     * page and the home grid are laid out from SCREEN_SAFE_*.  A page's
     * run_fullscreen() is followed by no rebuild of main()'s, so it is here. */
    rebuild_ui(g_state);
}

static void run_current_fullscreen_mode(Framebuffer *fb, TouchInput *touch,
                                        AppState *state) {
    state->page_fullscreen = false;
    if (state->page->run_fullscreen)
        state->page->run_fullscreen(fb, touch);
    /* Drain any lingering touch events (press/release) left in the input
     * buffer by the full-screen mode.  Without this, the stale release
     * (or held) event is picked up by the main-loop's touch_poll() and
     * immediately re-triggers the test/calibration that just exited.    */
    touch_drain_events(touch);
    focus_drain_keys();       /* and the keys: an Esc typed there is not BACK here */
    pointer_drain(&g_pointer); /* and the click that started the run (pointer.h) */
}

/* â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•
 * Main Loop
 * â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â•â• */

int main(int argc, char *argv[]) {
    /* ⚠️ FIRST, before any printf. Launched from the launcher, stdout is
     * /var/log/arca/app_stdout.log — a FILE, so glibc block-buffers 4 KB
     * and a receipt printed by a process that is then killed never arrives at
     * all.  Every page's layout receipt is exactly that shape.
     * ../CLAUDE.md → App lifecycle carries the measurement. */
    setvbuf(stdout, NULL, _IOLBF, 0);
    home_pages_select();

    /* Command-line page: `control_panel <page>` opens that page directly (a documented
     * user feature, native_apps/README.md; start the applet on a page over
     * SSH).  The launcher passes the two DEVICE PATHS (the manifest args= is empty,
     * which means fb,touch) and this app ignores them, so any argument starting
     * with / is skipped; a launch with no page argument is unchanged.  Parsed
     * before any device is touched, so a bad name costs nothing.  Names are the page table's own, case-insensitive. */
    const CpPage *start_page = NULL;
    const char *page_arg = NULL;
    for (int a = 1; a < argc; a++)
        if (!strcmp(argv[a], "--first-boot")) continue;   /* a flag without a value */
        else if (!strcmp(argv[a], "--wine-add")) a++;   /* the flag and its directory are no page name */
        else if (!strcmp(argv[a], "--game-settings")) a += 2;   /* the flag, the apps directory and the tile stem */
        else if (!strcmp(argv[a], "--game-settings")) a += 2;   /* the flag, the apps directory and the tile stem */
        else if (argv[a][0] != '/' && strcmp(argv[a], "--grid") != 0) { page_arg = argv[a]; break; }
    if (page_arg) {
        const char *names[HOME_PAGE_MAX];
        for (int i = 0; i < HOME_PAGE_COUNT; i++) names[i] = home_pages[i]->name;
        bool list = !strcmp(page_arg, "--help") || !strcmp(page_arg, "--list-pages");
        int idx = list ? -1 : cp_page_find(names, HOME_PAGE_COUNT, page_arg);
        if (idx >= 0) {
            start_page = home_pages[idx];
        } else {
            FILE *o = list ? stdout : stderr;
            if (!list) fprintf(o, "control_panel: unknown page '%s'\n", page_arg);
            fprintf(o, "usage: control_panel [<page>]   pages:");
            for (int i = 0; i < HOME_PAGE_COUNT; i++) {
                fputc(' ', o);
                for (const char *c = names[i]; *c; c++) fputc(tolower((unsigned char)*c), o);
            }
            fputc('\n', o);
            return list ? 0 : 2;
        }
    }

    /* `control_panel apps --grid DIR LIST`: the Apps page for that launcher grid, run as a child
     * of the launcher or Wine Cellar; BACK exits so the caller resumes (grid_menu.h). */
    const char *grid_dir, *grid_list;
    if (grid_args_parse(argc, argv, &grid_dir, &grid_list)) {
        grid_mode = true;
        cp_apps_set_grid(grid_dir, grid_list);
        start_page = &cp_apps_page;
    }

    /* `control_panel --wine-add LABDIR`: the Wine Cellar's Add program page; like --grid, leaving it exits. */
    for (int a = 1; a + 1 < argc; a++)
        if (!strcmp(argv[a], "--wine-add")) {
            grid_mode = true;
            winadd_mode = true;
            cp_winadd_set(argv[a + 1]);
            start_page = &cp_winadd_page;
            break;
        }

    /* `control_panel --game-settings APPSDIR STEM`: one Wine tile's settings page (a manifest `settings=` key); leaving it exits. */
    for (int a = 1; a + 2 < argc; a++)
        if (!strcmp(argv[a], "--game-settings")) {
            grid_mode = true;
            winset_mode = true;
            cp_winset_set(argv[a + 1], argv[a + 2]);
            start_page = &cp_winset_page;
            break;
        }

    /* `control_panel --first-boot`: the first-boot dialog (the Users page in its two-button form); leaving it exits. */
    for (int a = 1; a < argc; a++)
        if (!strcmp(argv[a], "--first-boot")) {
            grid_mode = true;
            cp_users_first_boot();
            start_page = &cp_users_page;
            break;
        }

    /* A grid page started from the Control Panel itself (Wine Cellar TILES...) must not meet its parent's lock. */
    int lock_fd = acquire_instance_lock(grid_mode ? "control_panel_grid" : "control_panel");
    if (lock_fd < 0) return 1;

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    uint32_t t_start = get_time_ms();
    hw_init();
    hw_set_backlight(100);

    /* Pin the depth rather than inherit it: /dev/fb0 keeps whatever ran last
     * (ScummVM and the VNC session leave 16bpp). See fb_set_bpp. */
    fb_set_bpp(FB_DEVICE, 32);

    Framebuffer fb;
    if (fb_init(&fb, FB_DEVICE) < 0) {
        fprintf(stderr, "control_panel: failed to init framebuffer\n");
        return 1;
    }
    g_fb = &fb;
    /* First frame before anything slow: the screen stays black until one is shown
     * (the page loads and icon reads below are slow on a card still doing
     * first-boot disk work).  fb->width/height are the logical (rotated) size. */
    fb_clear(&fb, COLOR_BG);
    text_draw_centered(&fb, fb.width / 2, fb.height / 2, "LOADING...", COLOR_WHITE, fb_ui_text(3));
    fb_swap(&fb);
    uint32_t t_fb = get_time_ms();

    TouchInput touch;
    if (touch_init(&touch, TOUCH_DEVICE) < 0) {
        fprintf(stderr, "no touch input, continuing from the gamepad and keyboard\n");
    }
    g_touch = &touch;
    home_pages_select();   /* again: the first pass ran before g_touch existed, so cp_caps().touch was false */

    /* Keyboard and pad: focus navigation (the focus block above).  Returns 0
     * with no device present; hot-plug is gamepad_tick()'s, every frame. */
    uint32_t t_touch = get_time_ms();
    gamepad_init(&g_pad);
    uint32_t t_pad = get_time_ms();

    AppState state;
    memset(&state, 0, sizeof(state));
    g_state = &state;
    config_init(&state.cfg);
    priv_ui_register_config(g_fb, g_touch, &g_pad);   /* a system key saved by a page asks for the admin password */
    priv_ui_session_cache(1);                         /* ...once per page visit: set_view() forgets it */
    config_load(&state.cfg);

    /* state.page is NULL: the home grid is the startup view. */
    for (int i = 0; i < HOME_PAGE_COUNT; i++)
        home_pages[i]->load(&state.cfg);

    uint32_t t_load = get_time_ms();
    top_bar_init(&bar, true, false);   /* back on every view; no power button */
    top_marks_attach(&bar);
    cp_topbar_sync(&state.cfg);
    top_marks_tick(&bar, get_time_ms());   /* the first reading */
    home_view = grid_view_load(CP_TILES_LIST);
    rebuild_ui(&state);
    home_recompose(&state);
    home_load_icons();   /* the home grid is the startup view */
    if (start_page) set_view(&state, start_page);   /* BACK then reaches the home grid */
    pointer_init(&g_pointer);   /* after touch_init: SCREEN_SAFE_* */
    printf("control_panel: startup ms: hw+fb %u, touch %u, pad %u, config+page loads %u, ui+icons %u, total %u\n",
           (unsigned)(t_fb - t_start), (unsigned)(t_touch - t_fb), (unsigned)(t_pad - t_touch),
           (unsigned)(t_load - t_pad), (unsigned)(get_time_ms() - t_load),
           (unsigned)(get_time_ms() - t_start));

    bool needs_redraw = true;  /* first frame always draws */
    bool pick_up = false;      /* a title drop-down's popup is open: it owns every input */
    bool pick_swallow = false; /* the finger that closed it stays unseen until it lifts */

    while (running) {
        uint32_t now = get_time_ms();

        /* Status message timeout — visual change, and exactly one repaint: the
         * clear is what makes the test false on every later iteration. */
        if (status_hold_expired(state.status_msg[0] != '\0',state.status_time_ms,
                                state.status_hold_ms, STATUS_HOLD_MS, now)) {
            state.status_msg[0] = '\0';
            state.status_hold_ms = 0;
            needs_redraw = true;
        }

        /* The bar's CPU chip and clock: re-read once a second.  The text alone is
         * patched in and its rectangle presented (top_bar_info_present); a pending
         * frame, the confirm dialog or an open drop-down over the bar draw it all. */
        if (top_bar_tick(&bar, now)) {
            if (!needs_redraw && !pick_up && !cp_page_is_locked(state.page) && state.confirm_action == CONFIRM_NONE &&
                !(state.page && state.page_fullscreen) &&
                top_bar_info_present(&fb, &bar, NULL)) {
                pointer_repaint(&g_pointer);   /* the patch may have covered it */
                pointer_paint(&g_pointer, &fb);
            } else {
                needs_redraw = true;
            }
        }

        /* The marks: each its own rectangle, as the info above. */
        unsigned mark_changed = top_marks_tick(&bar, now);
        for (int mi = 0; mi < top_marks_n; mi++) {
            if (!(mark_changed >> mi & 1u)) continue;
            if (!needs_redraw && !pick_up && !cp_page_is_locked(state.page) && state.confirm_action == CONFIRM_NONE &&
                !(state.page && state.page_fullscreen) &&
                top_bar_mark_present(&fb, &bar, mi, focus_shown && focus_bar == TB_MARK(mi))) {
                pointer_repaint(&g_pointer);
                pointer_paint(&g_pointer, &fb);
            } else {
                needs_redraw = true;
            }
        }

        if (state.page && state.page_fullscreen) {
            run_current_fullscreen_mode(&fb, &touch, &state);
            needs_redraw = true;  /* redraw after returning from fullscreen */
            continue;
        }

        /* --- Render only when visual state changed --- */
        if (needs_redraw) {
            fb_clear(&fb, COLOR_BG);
            if (state.page) {
                draw_page_bar(&fb, &state);
                state.page->draw(&fb);
                UiRect hd;
                TopPick *htp = page_header(&state, &hd);
                if (htp) tp_draw(&fb, htp);     /* the open drop-down, over the page */
                else if (state.page->field && state.page->field()) tp_draw(&fb, state.page->field());
            } else {
                draw_home(&fb, &state);
            }

            /* Draw confirmation dialog overlay on top of everything */
            if (state.confirm_action != CONFIRM_NONE) {
                modal_dialog_draw(&confirm_dialog, &fb);
            }
            /* The focus ring, last: focus_rect is the page's or home's.  Not
             * over the dialog, which highlights its focused button itself.
             * The bar's < and X draw their own ring; the rest take the tile ring. */
            if (focus_shown && focus_idx >= 0 &&
                state.confirm_action == CONFIRM_NONE && !pick_up && !cp_page_is_locked(state.page)) {
                if (focus_bar != TB_NONE)
                    top_bar_draw_focus(&fb, &bar.L, focus_bar);
                else if (!list_focused(&state))   /* a focused list draws its own edge */
                    icon_grid_draw_ring(&fb, focus_rect.x, focus_rect.y,
                                        focus_rect.w, focus_rect.h);
            }

            fb_swap(&fb);
            needs_redraw = false;
            pointer_invalidate(&g_pointer);   /* the frame lacks it */
            pointer_paint(&g_pointer, &fb);
        }

        /* --- Save visual state before input handling --- */
        const CpPage *prev_page      = state.page;
        char          prev_status0   = state.status_msg[0];
        /* A new message replacing one still shown keeps status_msg[0] non-zero,
         * so the time it was set is what says the text changed. */
        uint32_t      prev_status_t  = state.status_time_ms;
        int           prev_home_page = state.home_page;
        ConfirmAction prev_confirm   = state.confirm_action;
        bool          prev_shown     = focus_shown;
        int           prev_focus     = focus_idx;
        UiRect        prev_rect      = focus_rect;

        touch_poll(&touch);
        TouchState ts = touch_get_state(&touch);
        gamepad_poll(&g_pad, &g_pad_in, 0, 0, false);
        gamepad_tick(&g_pad, now);
        const ButtonState *kb = g_pad_in.buttons;
        int  key_dir = icon_grid_focus_dir(btn_step(&kb[BTN_ID_UP]),
                                           btn_step(&kb[BTN_ID_DOWN]),
                                           btn_step(&kb[BTN_ID_LEFT]),
                                           btn_step(&kb[BTN_ID_RIGHT]));
        bool key_fresh = icon_grid_focus_dir(kb[BTN_ID_UP].pressed, kb[BTN_ID_DOWN].pressed,
                                             kb[BTN_ID_LEFT].pressed, kb[BTN_ID_RIGHT].pressed) == key_dir;
        bool key_act  = kb[BTN_ID_ACTION].pressed || kb[BTN_ID_JUMP].pressed;
        bool key_back = cp_back_pressed(kb);   /* Esc, Start, Select, pad B */
        int  key_pane = kb[BTN_ID_NEXT].pressed ? 1 : kb[BTN_ID_PREV].pressed ? -1 : 0;
        /* The bar is a pane (LB/RB/Tab) on home and on a page; Back with the
         * ring in it returns to the grid / the page body instead of leaving. */
        bool in_bar = !state.page ? home_focus.sel < -1
                    : focus_ctx == state.page && focus_idx >= 0
                      && focus_idx < focus_page_base && focus_n > focus_page_base;
        bool bar_back = key_back && state.confirm_action == CONFIRM_NONE
                        && focus_shown && in_bar;
        if (bar_back) key_back = false;

        /* The mouse: motion moves the arrow, a left click becomes this
         * frame's touch at it, so the home grid, the pages and the dialog all
         * take it as a tap.  Only the real finger and the keys hide the arrow;
         * the click then counts as a real press below, hiding the ring. */
        pointer_update(&g_pointer, &g_pad_in, ts.pressed,
                       key_dir >= 0 || key_act || key_back, &ts);

        /* A real finger (or a mouse click) hides the ring (touch-only use
         * never shows one); a queued Enter/Space tap otherwise stands in for
         * the finger. */
        bool real_press = ts.pressed;
        if (real_press) focus_shown = false;
        {
            bool syn_touch = false;
            if (ui_tap_frame(&focus_tap, ts.pressed || ts.held, &ts.x, &ts.y,
                             &syn_touch, &ts.pressed, &ts.released))
                ts.held = false;
        }
        int tx = ts.x, ty = ts.y;
        bool touching = ts.pressed || ts.held;

        /* A title drop-down's popup (cp_page.h header hook) takes all input
         * while it is up: the keys that would leave the page, move the ring or
         * activate it are the popup's instead. */
        UiRect pick_head;
        TopPick *pick = state.confirm_action == CONFIRM_NONE ? page_header(&state, &pick_head) : NULL;
        if (!pick && state.confirm_action == CONFIRM_NONE && state.page && state.page->field) {
            pick = state.page->field();      /* an in-page drop-down: no header, the page opens it */
            memset(&pick_head, 0, sizeof pick_head);
        }
        pick_up = pick && pick->up;
        if (pick_up) { key_back = false; key_dir = -1; key_act = false; }
        if (pick_up) g_list_keys = false;      /* the popup has the keys */
        else         list_prepare(&state, &key_dir, &key_act);

        /* Home keys: in move mode the arrows move the tile and Enter/Esc end it; otherwise the
         * launch key acts on release and, held GRID_HOLD_MS on a tile, opens its menu. */
        if (!state.page && state.confirm_action == CONFIRM_NONE && !pick_up) {
            if (move_tile >= 0) {
                home_move_keys(&state, key_dir, key_act || key_back || kb[BTN_ID_CANCEL].pressed);
                key_dir = -1; key_act = false; key_back = false; key_pane = 0;
            } else {
                bool kheld = kb[BTN_ID_JUMP].held || kb[BTN_ID_ACTION].held;
                GridKeyEv kev = grid_key_step(&home_launch_key, key_act, kheld, now);
                key_act = kev == GRID_KEY_LAUNCH;
                if (kev == GRID_KEY_MENU && !(home_focus.shown && home_open_menu(home_focus.sel))) key_act = true;
            }
        }
        if (!(ts.pressed || ts.held)) pick_swallow = false;
        if (pick_swallow) { touching = false; tx = ty = 0; }

        /* Esc/Backspace: CANCEL on the dialog, BACK on a page, and on home
         * leave, as BACK does on home. */
        if (key_back && state.confirm_action != CONFIRM_NONE) {
            modal_dialog_hide(&confirm_dialog);
            confirm_on_ok = NULL;
            confirm_on_pick = NULL;
            state.confirm_action = CONFIRM_NONE;
        } else if (key_back && state.page) {
            page_back(&state);
        } else if (key_back) {
            running = false;
            continue;
        }

        /* When confirmation dialog is active, only handle dialog input */
        if (state.confirm_action != CONFIRM_NONE) {
            ModalDialogAction action =
                modal_dialog_update(&confirm_dialog, menu_swallow ? 0 : tx, menu_swallow ? 0 : ty, menu_swallow ? false : touching, now);
            if (!(ts.pressed || ts.held)) menu_swallow = false;
            /* close_outside (the tile menu): down outside and up outside closes it, as in the
             * launcher; the held finger that opened it never counts (menu_swallow). */
            if (!menu_swallow && ts.pressed)
                outside_down = modal_dialog_tapped_outside(&confirm_dialog, fb.width, fb.height, tx, ty);
            if (ts.released && outside_down) {
                outside_down = false;
                if (modal_dialog_tapped_outside(&confirm_dialog, fb.width, fb.height, ts.x, ts.y)) {
                    modal_dialog_hide(&confirm_dialog);
                    confirm_on_pick = NULL;
                    state.confirm_action = CONFIRM_NONE;
                    state.page_dirty = true;
                    action = MODAL_ACTION_NONE;
                }
            }
            if (confirm_on_pick && (int)action >= 0) {
                CpChoiceFn pick = confirm_on_pick;   /* cleared first: it may open the next question */
                confirm_on_pick = NULL;
                state.confirm_action = CONFIRM_NONE;
                pick(&state.cfg, (int)action);
                state.page_dirty = true;
            } else if (action == MODAL_ACTION_BTN0) {
                /* Cleared first: on_ok may itself open another question. */
                CpConfirmFn on_ok = confirm_on_ok;
                confirm_on_ok = NULL;
                state.confirm_action = CONFIRM_NONE;
                if (on_ok) on_ok(&state.cfg);
                state.page_dirty = true;
            } else if (action == MODAL_ACTION_BTN1) {
                confirm_on_ok = NULL;
                state.confirm_action = CONFIRM_NONE;
            }
        } else if (pick_up) {
            TpEvent ev = tp_input(pick, &ts, &g_pad_in, now);
            if ((ev == TP_PICKED || ev == TP_CLOSED) && (ts.pressed || ts.held))
                pick_swallow = true;
            state.page_dirty = true;
            pick_up = pick->up;
            if (!pick_up) {                 /* closed: let the page take a pick now */
                CpPageResult r = state.page->input(&state.cfg, 0, 0, false, now);
                if (r != CP_PAGE_IDLE) state.page_dirty = true;
            }
        } else if (!state.page) {
            handle_home_input(&state, &ts, now);
        } else {
            bool moved = handle_page_bar_input(&state, tx, ty, touching,
                                               ts.pressed && !pick_swallow,
                                               ts.released && !pick_swallow, now);
            /* The bar may just have changed the view; otherwise the page has the input.
             * A page's visual state is its own, so it says when it changed; a
             * queued full-screen run repaints too. */
            if (state.page && !moved) {
                if (pick && !pick_swallow) {
                    TpExt te = pick_ext();
                    if (tp_head_input(pick, pick_head, &te, &ts, &g_pad_in) == TP_OPENED) {
                        state.page_dirty = true;
                        pick_up = true;
                    }
                }
                CpPageResult r = state.page->input(&state.cfg, tx, ty,
                                                   touching, now);
                if (r == CP_PAGE_FULLSCREEN) state.page_fullscreen = true;
                if (r != CP_PAGE_IDLE)       state.page_dirty = true;
            }
        }

        /* Focus follows the state input() just left: a new view, a list that
         * moved, then this frame's arrow and Enter/Space. */
        focus_update(&state, key_dir, key_act, key_pane, bar_back, real_press, key_fresh);
        list_look(&state);

        /* --- Detect visual state changes after input ---
         * ⚠️ Only a change repaints: a static screen must cost nothing (the
         * dirty-flag rule, ../CLAUDE.md → Rendering).  A live view asks for its
         * own repaint on a timer — a CpPage by returning CP_PAGE_REDRAW — and
         * never by adding an always-true term here: one such term (set at
         * startup, never cleared) once repainted every iteration, ~40 % CPU
         * sitting on the static home grid.  The touch edges are the widgets'
         * pressed/released feedback, which lives in each Button, not in
         * AppState; button_take_dirty() is the rest of it — a button whose look
         * moved with no edge here (a slide-off while held, a release consumed
         * by a full-screen run).  It is not always-true: it reports a change
         * of visual_state, and settled buttons change nothing.  Read into a
         * local first so the || chain cannot short-circuit past the clear. */
        bool btn_look = button_take_dirty();
        if (ts.pressed || ts.released || btn_look    ||
            prev_page      != state.page            ||
            prev_status0   != state.status_msg[0]   ||
            prev_status_t  != state.status_time_ms  ||
            prev_home_page != state.home_page       ||
            prev_confirm   != state.confirm_action  ||
            prev_shown     != focus_shown           ||
            prev_focus     != focus_idx             ||
            !rect_eq(&prev_rect, &focus_rect)       ||
            state.page_dirty) {
            needs_redraw = true;
        }
        state.page_dirty = false;

        /* Adaptive sleep: faster polling when a redraw is pending, or while the
         * open page says it has something to service every frame — the Audio
         * page's bus, pumped from its input(), which FRAME_DELAY_IDLE_US would
         * starve.  busy() reports live state (cp_page.h), so a static page
         * still idles at the cheap rate. */
        bool page_busy = state.page && state.page->busy && state.page->busy();
        /* The arrow alone, with fb_swap_rect(), unless a repaint is due (it
         * paints the arrow itself): a still mouse draws nothing, a moving one
         * keeps the loop at the active rate. */
        bool ptr_moved = !needs_redraw && pointer_paint(&g_pointer, &fb);
        ptr_moved = ptr_moved || pointer_stick_active(&g_pointer);   /* a held stick runs at the active rate */
        fb_overtemp_poll(&fb);   /* an idle page presents nothing */
        usleep((needs_redraw || page_busy || focus_tap.phase || ptr_moved)
               ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US);
    }

    /* A page open at exit cleans up its own hardware (the Audio page's bus). */
    if (state.page && state.page->leave)
        state.page->leave();
    hw_leds_off();
    hw_reload_config();
    hw_set_backlight(100);
    top_marks_close(&bar);
    gamepad_close(&g_pad);
    touch_close(&touch);
    fb_close(&fb);
    return cp_exit_code;
}
