/*
 * App Launcher for Arca
 *
 * Visual grid launcher that scans the .app manifest files in /opt/arca/apps
 * and displays them as icon tiles.  Acts as the system shell — respawned
 * by the init script when an app exits.
 *
 * Manifest format (key=value text, one per line):
 *   name=Snake
 *   exec=/opt/games/snake
 *   icon=/opt/arca/icons/snake.ppm   (optional — PPM P6 format)
 *   args=fb,touch                           (optional — default: fb,touch)
 *   requires=touch                          (optional — hide the app on a unit without a touchscreen)
 *
 * Recognized args values:
 *   fb,touch  — pass framebuffer and touch device paths (default)
 *   fb        — pass framebuffer device path only
 *   touch     — pass touch device path only
 *   none      — launch with no arguments
 *
 * Grid: dynamic layout — 3×2 in landscape, 2×3 in portrait, with pagination.
 *
 * The grid's power button (top right) does not exit: the init script would only
 * respawn us.  It opens the Shutdown / Reboot / Cancel dialog, which is the
 * device's one home for powering down or restarting.
 */

#include "common/framebuffer.h"
#include "common/touch_input.h"
#include "common/common.h"
#include "common/icon_grid.h"
#include "common/logger.h"
#include "common/gamepad.h"
#include "common/pointer.h"
#include "common/hardware.h"
#include "common/config.h"
#include "common/status_line.h"
#include "common/update_trial.h"
#include "common/top_bar.h"
#include "common/top_marks.h"
#include "common/product.h"
#include "common/customization.h"
#include "common/board.h"
#include "common/hidden_apps.h"
#include "common/cpu_hold.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <signal.h>
#include <errno.h>
#include <time.h>

/* ── Limits ─────────────────────────────────────────────────────────────── */

#define MAX_APPS        64
#define APPS_DIR        "/opt/arca/apps"

/* Folder mode (`--folder DIR TITLE`): the same home over another manifest
 * directory, started as a child of the home.  Leaving it (the power button, Back, Start)
 * exits back to the home instead of opening the power dialog.  A tile held
 * LONG_PRESS_MS (finger, mouse button, or the launch key, which in a folder acts
 * on release) opens the hide dialog: HIDE adds the tile's stem to the
 * folder's own hidden-apps list, DIR/hidden_apps.list (hidden_apps.h), and
 * SHOW ALL deletes that list.  A pinned tile (manifest pinned=yes) and the
 * last tile shown have no HIDE, so a tile is always left to hold. */
static const char *apps_dir = APPS_DIR;
static const char *folder_title;   /* NULL on the home */
static char folder_list[512];      /* DIR/hidden_apps.list */
static bool folder_hidden_any;     /* that list names a tile */
#define LONG_PRESS_MS 600

static volatile sig_atomic_t quit_flag = 0;

/* Post-launch cooldown: ignore ALL input (gamepad, touch, mouse) for this
 * many milliseconds after returning from a child process.  This prevents
 * auto-relaunch caused by stale/repeat key events, resistive touch noise,
 * or race conditions in the drain loop.  500 ms is long enough for any
 * held key to stop generating repeats, but short enough to feel instant. */
#define LAUNCH_COOLDOWN_MS 500

/* ── Grid geometry: common/icon_grid.c, shared with control_panel's home screen ──
 * The grid starts under the top bar (common/top_bar.h): the message on the left
 * (the tap target), the title, CPU and clock, and the power button.  The bar is
 * flush with the top edge and reserves TOP_BAR_GRID_RESERVE under the touch
 * inset, so its buttons stay pressable on any unit. */
/* The title is the product name (common/product.h), asked at draw time. */
static IconGrid grid;

/* ── The MUSIC / EFFECTS toggles are NOT here ────────────────────────────────
 * They were, as a band between the last tile row and the page dots, and they
 * moved to control_panel's Audio page under the `AUDIO ENABLED` master they are
 * subordinate to.  Two reasons, in order: a games menu carrying settings widgets
 * is a games menu doing a settings tab's job, and this screen was then the only
 * games-side WRITER of two keys every game reads — so the launcher had to
 * re-read the file before each write to avoid reverting whatever control_panel
 * had set in the meantime.  One writer removes both problems.
 *
 * ⚠️ **Do not put them back here, and do not put them in a game's pause modal
 * either.** `MODAL_MAX_BUTTONS` is 4 and brick_breaker already uses all four;
 * `ModalDialog` has no widget slot; and a toggle that takes effect mid-run needs
 * a live setter for `Audio.music_on` (read once by `audio_init()`), a bed
 * stop/resume in the middle of a run, and seven writers of one key.
 */

/* ── The power dialog behind the power button ──────────────────────────────────────
 * Three stacked ModalDialog buttons.  No message line: with three buttons the
 * stack starts at the height ModalDialog draws a message, so one would collide. */
/* PWR_KEEP is the fourth button, present only while an update is on trial. */
enum { PWR_SHUTDOWN = 0, PWR_REBOOT = 1, PWR_CANCEL = 2, PWR_KEEP = 3 };
static ModalDialog power_dialog;
static ModalDialog notice_dialog;   /* one OK button: the revert notice, and a failed Keep */
/* The boot-loader question at Keep: only while `arca-update status` says
 * bootloader=pending.  CANCEL (or Back) aborts the whole Keep. */
enum { BL_REPLACE = 0, BL_NOT_NOW = 1, BL_CANCEL = 2 };
static ModalDialog bl_dialog;
static bool reboot_after_notice;   /* Keep succeeded with a warning: reboot when it is answered */
static int  power_press = -1;    /* dialog button the current touch went down on */
/* The folder's hide dialog: HIDE, SHOW ALL and CANCEL, each present
 * only when it applies, so the action of a button is looked up. */
enum { HD_HIDE, HD_SHOW, HD_CANCEL };
static ModalDialog hide_dialog;
static int  hide_action[MODAL_MAX_BUTTONS];
static int  hide_tile = -1;    /* the tile it was opened on */
static int  hide_press = -1;   /* dialog button the current touch went down on */
/* Returned by handle_touch() and handle_gamepad_input() for "open the page that
 * fixes the shown message"; -2 is the power button, so this is -3. */
#define TOUCH_MESSAGE   (-3)

/* ── Colours ────────────────────────────────────────────────────────────── */

#define BG_COLOR        RGB(25, 25, 35)

/* ── Argument-passing modes ─────────────────────────────────────────────── */

typedef enum {
    ARG_NONE     = 0,
    ARG_FB       = 1,
    ARG_TOUCH    = 2,
    ARG_FB_TOUCH = 3
} ArgMode;

/* ── App entry ──────────────────────────────────────────────────────────── */

typedef struct {
    char      name[64];
    char      stem[64];         /* the manifest file name without ".app", "" when too long */
    char      exec_path[256];
    char      icon_path[256];
    ArgMode   args;
    bool      needs_touch;      /* manifest requires=touch: unusable without a touchscreen */
    bool      pinned;           /* manifest pinned=yes: before the other tiles, never hidden */
    bool      cpu_max;          /* manifest cpu=max: hold the CPU at its top clock while the app runs */
    uint32_t *icon_pixels;     /* Loaded & scaled to ICON_GRID_ICON_SIZE², or NULL */
    uint32_t  icon_color;       /* Auto-assigned colour for letter tile   */
} AppEntry;

/* ── Launcher state ─────────────────────────────────────────────────────── */

typedef struct {
    AppEntry    apps[MAX_APPS];
    int         app_count;
    int         current_page;
    int         total_pages;
    IconGridFocus focus;            /* the keyboard/pad selection and its ring,
                                       the model shared with control_panel */
    Framebuffer fb;
    TouchInput  touch;
    GamepadManager gamepad;
    InputState  input;
    Pointer     pointer;            /* the mouse arrow; a click is a touch */
    uint32_t    last_launch_return_ms;  /* Timestamp of last child-exit for cooldown */
    Logger      logger;
    bool        needs_redraw;       /* Dirty flag — skip rendering when false */
    /* The top bar (top_bar.h): the message on the left, the CPU chip and clock on the
     * right, re-read once a second by status_refresh(). */
    TopBar      bar;
    StatusCtx   status_ctx;
    const StatusMsg *msg;           /* the message shown, NULL = none */
    char        title[CUSTOM_TITLE_MAX + 1];  /* the title bar text: a copy, re-read after each app returns */
} Launcher;

/* Prints the layout receipts ("launcher: safe …", "launcher: bar …") — see
 * icon_grid_layout() and top_bar_receipt(). */
static void compute_grid_layout(Launcher *l) {
    top_bar_layout(&l->bar);
    top_bar_receipt(&l->bar, "launcher");
    icon_grid_layout(&grid, &l->fb, TOP_BAR_GRID_RESERVE, "launcher");
}

/* Re-read the bar's inputs if a second has passed.  Returns true when what
 * it draws changed (the right-hand text, or the message). */
static bool status_refresh(Launcher *l, uint32_t now_ms, bool *info_only) {
    if (info_only) *info_only = false;
    if (!top_bar_info_due(&l->bar, now_ms)) return false;
    bool text_changed = top_bar_info_sample(&l->bar);

    /* The Pi touch panel is a straight line over its own range: nothing to calibrate. */
    l->status_ctx.calibrated = (access("/etc/touch_calibration.conf", F_OK) == 0) ||
                               board_profile() == BOARD_RPI4;
    l->status_ctx.no_touch = !touch_present(&l->touch);
    l->status_ctx.trial = update_trial_banner_wanted(update_trial_read());
    const StatusMsg *msg = status_msg_pick(&l->status_ctx);

    bool changed = text_changed || msg != l->msg;
    if (info_only) *info_only = text_changed && msg == l->msg;   /* the CPU chip / clock alone: a rectangle repaint will do */
    l->msg = msg;
    l->bar.message = msg ? msg->text : NULL;
    top_bar_layout(&l->bar);       /* the message moves the title's room */
    return changed;
}

static void status_init(Launcher *l) {
    status_refresh(l, get_time_ms(), NULL);
}

/* Open the page that fixes the shown message. */
static void launch_message(Launcher *l, const char *fb_dev, const char *touch_dev);

/* ════════════════════════════════════════════════════════════════════════ */
/*  Manifest parsing                                                       */
/* ════════════════════════════════════════════════════════════════════════ */

static void trim_trailing(char *s) {
    int len = (int)strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' ||
                       s[len - 1] == ' '  || s[len - 1] == '\t'))
        s[--len] = '\0';
}

static ArgMode parse_args(const char *s) {
    if (!s || !*s)                return ARG_FB_TOUCH;
    if (strcmp(s, "none") == 0)   return ARG_NONE;
    ArgMode m = ARG_NONE;
    if (strstr(s, "fb"))    m |= ARG_FB;
    if (strstr(s, "touch")) m |= ARG_TOUCH;
    return m ? m : ARG_FB_TOUCH;
}

/* An app that needs a touchscreen has no place on a unit without one. */
static bool app_usable(const AppEntry *app, bool has_touch) {
    return has_touch || !app->needs_touch;
}

static int load_manifest(const char *path, AppEntry *app) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;

    memset(app, 0, sizeof(*app));
    app->args = ARG_FB_TOUCH;

    char line[512];
    while (fgets(line, sizeof(line), f)) {
        trim_trailing(line);
        if (line[0] == '#' || line[0] == '\0') continue;

        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *key = line;
        const char *val = eq + 1;

        if (strcmp(key, "name") == 0)
            strncpy(app->name, val, sizeof(app->name) - 1);
        else if (strcmp(key, "exec") == 0)
            strncpy(app->exec_path, val, sizeof(app->exec_path) - 1);
        else if (strcmp(key, "icon") == 0)
            strncpy(app->icon_path, val, sizeof(app->icon_path) - 1);
        else if (strcmp(key, "args") == 0)
            app->args = parse_args(val);
        else if (strcmp(key, "requires") == 0)
            app->needs_touch = (strstr(val, "touch") != NULL);
        else if (strcmp(key, "pinned") == 0)
            app->pinned = (strcmp(val, "yes") == 0);
        else if (strcmp(key, "cpu") == 0)
            app->cpu_max = (strcmp(val, "max") == 0);
    }
    fclose(f);

    /* Must have both name and exec */
    if (!app->name[0] || !app->exec_path[0]) return -1;

    /* Verify executable exists and is runnable */
    struct stat st;
    if (stat(app->exec_path, &st) != 0 || !(st.st_mode & S_IXUSR)) return -1;

    app->icon_color = icon_grid_letter_color(app->name);
    return 0;
}

static void load_icon(AppEntry *app) {
    app->icon_pixels = icon_grid_load_icon(app->icon_path);
}

/* ════════════════════════════════════════════════════════════════════════ */
/*  App scanning                                                           */
/* ════════════════════════════════════════════════════════════════════════ */

static void free_icons(Launcher *l) {
    for (int i = 0; i < l->app_count; i++) {
        free(l->apps[i].icon_pixels);
        l->apps[i].icon_pixels = NULL;
    }
}

static bool app_before(const AppEntry *a, const AppEntry *b) {
    if (a->pinned != b->pinned) {
        return a->pinned;
    }
    return strcasecmp(a->name, b->name) < 0;
}

static int scan_apps(Launcher *l) {
    free_icons(l);
    l->app_count = 0;

    DIR *dir = opendir(apps_dir);
    if (!dir) {
        LOG_WARN(&l->logger, "Cannot open %s", apps_dir);
        l->total_pages = 1;
        return 0;
    }

    /* The hidden-apps list (hidden_apps.h): on the home, manifests the user
     * switched off on the Control Panel's Apps page; in a folder, the tiles
     * hidden with a long press (folder_list).  Read here, on every scan, so a
     * change made in a child shows when it exits (launch_app rescans) with no
     * restart. */
    char *hidden = hidden_apps_load(folder_title ? folder_list : HIDDEN_APPS_PATH);
    folder_hidden_any = false;
    int over = 0;

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        const char *name = ent->d_name;
        int len = (int)strlen(name);
        if (len < 5 || strcmp(name + len - 4, ".app") != 0) continue;

        char stem[64];
        if (!hidden_apps_stem(name, stem, sizeof stem)) {
            stem[0] = '\0';
        } else if (hidden_apps_hides(hidden, stem)) {
            LOG_INFO(&l->logger, "Hidden (hidden-apps list): %s", stem);
            folder_hidden_any = folder_title != NULL;
            continue;
        }
        if (l->app_count == MAX_APPS) {
            over++;
            continue;
        }

        char path[512];
        snprintf(path, sizeof(path), "%s/%s", apps_dir, name);

        AppEntry app;
        if (load_manifest(path, &app) == 0) {
            if (!app_usable(&app, touch_present(&l->touch))) {
                LOG_INFO(&l->logger, "Hidden (needs touch): %s", app.name);
                continue;
            }
            load_icon(&app);
            snprintf(app.stem, sizeof app.stem, "%s", stem);
            l->apps[l->app_count++] = app;
            LOG_INFO(&l->logger, "Loaded: %-16s -> %s", app.name, app.exec_path);
        } else {
            LOG_WARN(&l->logger, "Skipped: %s", path);
        }
    }
    closedir(dir);
    free(hidden);
    if (over > 0) {
        LOG_WARN(&l->logger, "%d manifest(s) in %s over the %d-tile cap not shown", over, apps_dir, MAX_APPS);
    }

    /* Pinned tiles first, then by display name */
    for (int i = 0; i < l->app_count - 1; i++)
        for (int j = i + 1; j < l->app_count; j++)
            if (app_before(&l->apps[j], &l->apps[i])) {
                AppEntry tmp = l->apps[i];
                l->apps[i]  = l->apps[j];
                l->apps[j]  = tmp;
            }

    l->total_pages = icon_grid_pages(&grid, l->app_count);
    if (l->current_page >= l->total_pages) l->current_page = l->total_pages - 1;

    return l->app_count;
}

/* ════════════════════════════════════════════════════════════════════════ */
/*  Drawing                                                                */
/* ════════════════════════════════════════════════════════════════════════ */

/* Never the highlighted tile look: focus is the ring alone, as on the
 * Control Panel home. */
static void draw_tile(Framebuffer *fb, const AppEntry *app, int tx, int ty) {
    icon_grid_draw_tile(fb, &grid, tx, ty, app->name, app->icon_pixels,
                        app->icon_color, false);
}

/* The title bar text: a folder's own title; on the home the operator's
 * launcher_title (customization.h), else the product name.  Read at start and
 * again whenever an app returns, so a change made in the Control Panel shows
 * without restarting the launcher.  The bar holds l->title, a copy that only
 * this function writes. */
static void refresh_title(Launcher *l) {
    snprintf(l->title, sizeof(l->title), "%s",
             folder_title ? folder_title : customization_launcher_title());
    l->bar.title = l->title;
    l->needs_redraw = true;
}

static void draw_launcher(Launcher *l) {
    fb_clear(&l->fb, BG_COLOR);

    /* The top bar, flush with the top edge however large the touch inset is:
     * message left (the tap target), the title, CPU and clock, and the power button.
     * The keyboard rings on the message and on the power button are drawn inside
     * their targets, so the top edge of the screen does not clip them. */
    l->bar.title = l->title;
    top_bar_draw(&l->fb, &l->bar);

    /* Tiles for current page */
    int start = l->current_page * grid.per_page;
    int count = l->app_count - start;
    if (count > grid.per_page) count = grid.per_page;

    for (int i = 0; i < count; i++) {
        int tx, ty;
        icon_grid_tile_xy(&grid, i, &tx, &ty);
        int abs_idx = start + i;
        draw_tile(&l->fb, &l->apps[abs_idx], tx, ty);
        if (l->focus.shown && abs_idx == l->focus.sel)
            icon_grid_draw_selection(&l->fb, &grid, tx, ty);
    }

    /* Empty-state message */
    if (l->app_count == 0 && folder_title) {
        text_draw_centered(&l->fb, l->fb.width / 2, 220,
                           "This folder is empty", RGB(150, 150, 150), 3);
    } else if (l->app_count == 0) {
        text_draw_centered(&l->fb, l->fb.width / 2, 220,
                           "No apps installed", RGB(150, 150, 150), 3);
        text_draw_centered(&l->fb, l->fb.width / 2, 260,
                           "Deploy apps with build-and-deploy.sh",
                           RGB(100, 100, 100), 2);
    }

    /* Page arrows and dots */
    icon_grid_draw_paging(&l->fb, &grid, l->current_page, l->total_pages);

    /* Focus on the bar: the network mark, the message or the power button; the bar draws its own ring. */
    if (l->focus.shown) {
        if (ICON_GRID_IS_NAV_MARK(l->focus.sel)) top_bar_draw_focus(&l->fb, &l->bar.L, TB_MARK(ICON_GRID_MARK_OF(l->focus.sel)));
        else if (l->focus.sel == ICON_GRID_NAV_MSG)  top_bar_draw_focus(&l->fb, &l->bar.L, TB_MSG);
        else if (l->focus.sel == ICON_GRID_NAV_POWER) top_bar_draw_focus(&l->fb, &l->bar.L, TB_POWER);
        else if (l->focus.sel == ICON_GRID_NAV_BACK)  top_bar_draw_focus(&l->fb, &l->bar.L, TB_BACK);
    }

    /* The dialog highlights its focused button itself, always. */
    modal_dialog_draw(&power_dialog, &l->fb);
    modal_dialog_draw(&hide_dialog, &l->fb);
    modal_dialog_draw(&bl_dialog, &l->fb);
    modal_dialog_draw(&notice_dialog, &l->fb);

    fb_swap(&l->fb);
}

/* ════════════════════════════════════════════════════════════════════════ */
/*  Touch handling                                                         */
/* ════════════════════════════════════════════════════════════════════════ */

/* A tile acts on RELEASE, and only over the tile it went down on, as on the
 * Control Panel home; the whole gesture is icon_grid_touch().
 *  Returns:  >= 0   app index to launch
 *            -1     nothing (a page flip included)
 *            -2     the power button, released over it
 *            TOUCH_MESSAGE  the bar's message, released over it
 *            ICON_GRID_NAV_MARK(i)  a top-bar mark, released over it */
static IconGridTouch home_touch;
static int handle_touch(Launcher *l, const TouchState *ts) {
    return icon_grid_touch(&home_touch, &grid, l->app_count, &l->current_page, ts,
                           top_bar_grid_target(&l->bar.L, ts->x, ts->y));
}

/* ════════════════════════════════════════════════════════════════════════ */
/*  Gamepad / keyboard navigation                                          */
/* ════════════════════════════════════════════════════════════════════════ */

/* Three buttons, or four while an update is on trial.  Keep is LAST so the
 * three that always exist keep their indices (and so their actions), and the
 * stacked column reads SHUT DOWN, REBOOT, CANCEL, KEEP UPDATE.  ("Keep update and
 * reboot" is 22 glyphs, 264 px at text scale 2, in a 200 px button: it would
 * overrun, so the label is the shorter one.) */
static void power_dialog_setup(bool keep) {
    modal_dialog_init(&power_dialog, "SHUT DOWN OR REBOOT?", NULL, keep ? 4 : 3);
    modal_dialog_set_button(&power_dialog, PWR_SHUTDOWN, "SHUT DOWN", BTN_COLOR_DANGER, COLOR_WHITE);
    modal_dialog_set_button(&power_dialog, PWR_REBOOT,   "REBOOT",    BTN_COLOR_WARNING, COLOR_WHITE);
    modal_dialog_set_button(&power_dialog, PWR_CANCEL,   "CANCEL",    RGB(100, 100, 100), COLOR_WHITE);
    if (keep)
        modal_dialog_set_button(&power_dialog, PWR_KEEP, "KEEP UPDATE", BTN_COLOR_PRIMARY, COLOR_WHITE);
}

/* The one-button notice: the revert notice at start-up, a failed Keep. */
static bool notice_is_revert;   /* delete the revert-notice file when this one is answered */
static void show_notice(const char *text) {
    char wrapped[128];
    snprintf(wrapped, sizeof wrapped, "%s", text);
    update_trial_wrap(wrapped, 32);   /* ~400 px of text at scale 2 (12 px a glyph) */
    modal_dialog_init(&notice_dialog, "UPDATE", wrapped, 1);
    modal_dialog_set_button(&notice_dialog, 0, "OK", RGB(100, 100, 100), COLOR_WHITE);
    modal_dialog_set_focus(&notice_dialog, 0);
    modal_dialog_show(&notice_dialog);
}

static void open_power_dialog(void) {
    power_dialog_setup(update_trial_keep_wanted(update_trial_read()));
    modal_dialog_set_focus(&power_dialog, PWR_CANCEL);   /* the safe default */
    power_press = -1;
    modal_dialog_show(&power_dialog);
}

/* Leaving the home is the power dialog; leaving a folder returns to the home. */
static void leave_home(void) {
    if (folder_title) {
        quit_flag = 1;
    } else {
        open_power_dialog();
    }
}

static bool tile_hideable(const Launcher *l, int idx) {
    return l->app_count > 1 && l->apps[idx].stem[0] && !l->apps[idx].pinned;
}

/* The long press on tile idx has something to offer: HIDE, or SHOW ALL. */
static bool hide_offers(const Launcher *l, int idx) {
    return idx >= 0 && idx < l->app_count && (tile_hideable(l, idx) || folder_hidden_any);
}

/* The hide dialog on tile idx, focus on CANCEL; false when it would offer
 * nothing (a pinned tile or the last tile shown, and nothing hidden). */
static bool open_hide_dialog(Launcher *l, int idx) {
    if (!hide_offers(l, idx)) {
        return false;
    }
    bool can_hide = tile_hideable(l, idx);
    int n = (can_hide ? 1 : 0) + (folder_hidden_any ? 1 : 0) + 1;
    char msg[48];
    snprintf(msg, sizeof msg, "%.40s", l->apps[idx].name);
    modal_dialog_init(&hide_dialog, can_hide ? "HIDE TILE?" : "SHOW HIDDEN TILES?",
                      can_hide ? msg : NULL, n);
    int b = 0;
    if (can_hide) {
        hide_action[b] = HD_HIDE;
        modal_dialog_set_button(&hide_dialog, b++, "HIDE", BTN_COLOR_INFO, COLOR_WHITE);
    }
    if (folder_hidden_any) {
        hide_action[b] = HD_SHOW;
        modal_dialog_set_button(&hide_dialog, b++, "SHOW ALL", BTN_COLOR_PRIMARY, COLOR_WHITE);
    }
    hide_action[b] = HD_CANCEL;
    modal_dialog_set_button(&hide_dialog, b, "CANCEL", RGB(100, 100, 100), COLOR_WHITE);
    modal_dialog_set_focus(&hide_dialog, b);
    hide_tile = idx;
    hide_press = -1;
    modal_dialog_show(&hide_dialog);
    return true;
}

/* The ring and the selection are icon_grid_focus_frame()'s, the model the
 * Control Panel home uses too; touch_press is this frame's real press.
 *  Returns:  >= 0  app index to launch
 *            -1    nothing (navigation only, or no input)
 *            TOUCH_MESSAGE, ICON_GRID_NAV_MARK(i)  as a tap on that bar stop
 */
static bool     key_armed;   /* in a folder: a launch key is down, toward LONG_PRESS_MS */
static uint32_t key_ms;

static int handle_gamepad_input(Launcher *l, bool touch_press, uint32_t now) {
    InputState *inp = &l->input;
    const ButtonState *b = inp->buttons;

    /* The bar (message, X) is a pane: LB/RB/Tab/Shift+Tab switch to it and
     * back, and B/Esc/Select on it return to the grid.  On the grid BACK
     * (Select / Backspace) and PAUSE (Start / Escape) mean "leave" in every
     * app; here leaving is leave_home(), as the power button is. */
    bool leave = b[BTN_ID_BACK].pressed || b[BTN_ID_PAUSE].pressed;
    bool in_bar = l->focus.shown && l->focus.sel < -1;
    bool bar_back = in_bar && (leave || b[BTN_ID_CANCEL].pressed);
    if (leave && !bar_back) {
        leave_home();
        return -1;
    }

    int dir = icon_grid_focus_dir(btn_step(&b[BTN_ID_UP]), btn_step(&b[BTN_ID_DOWN]),
                                  btn_step(&b[BTN_ID_LEFT]), btn_step(&b[BTN_ID_RIGHT]));
    /* A held arrow repeats: only a fresh press wraps or crosses from the bar. */
    bool fresh = icon_grid_focus_dir(b[BTN_ID_UP].pressed, b[BTN_ID_DOWN].pressed,
                                     b[BTN_ID_LEFT].pressed, b[BTN_ID_RIGHT].pressed) == dir;
    bool enter = b[BTN_ID_JUMP].pressed || b[BTN_ID_ACTION].pressed;
    int pane = b[BTN_ID_NEXT].pressed ? 1 : b[BTN_ID_PREV].pressed ? -1 : 0;

    /* In a folder the launch key acts on release; held LONG_PRESS_MS on a tile
     * it opens the hide dialog, anywhere else it acts then. */
    if (folder_title) {
        bool kheld = b[BTN_ID_JUMP].held || b[BTN_ID_ACTION].held;
        if (enter) {
            key_armed = true;
            key_ms = now;
            enter = false;
        } else if (key_armed && !kheld) {
            key_armed = false;
            enter = true;
        } else if (key_armed && now - key_ms >= LONG_PRESS_MS) {
            key_armed = false;
            if (l->focus.shown && l->focus.sel >= 0 && l->focus.sel < l->app_count &&
                open_hide_dialog(l, l->focus.sel)) {
                return -1;
            }
            enter = true;
        }
    }

    /* The bar stops that are showing are passed in each frame. */
    unsigned bar = (l->msg ? ICON_GRID_BAR_MSG : 0u) | top_marks_stops(&l->bar) |
                   (folder_title ? ICON_GRID_BAR_BACK | ICON_GRID_BAR_NOPOWER : 0u);
    int act = icon_grid_focus_frame(&grid, l->app_count, &l->current_page,
                                    &l->focus, touch_press, dir, enter,
                                    bar, pane, bar_back, fresh);
    if (act == ICON_GRID_NAV_MSG || ICON_GRID_IS_NAV_MARK(act)) {   /* as a tap on it */
        return act;
    }
    if (act == ICON_GRID_NAV_POWER || act == ICON_GRID_NAV_BACK) {   /* as a tap on it: power at home, back in a folder */
        leave_home();
        return -1;
    }
    return act >= 0 && act < l->app_count ? act : -1;
}

/* ════════════════════════════════════════════════════════════════════════ */
/*  App launching                                                          */
/* ════════════════════════════════════════════════════════════════════════ */

/* `page`, when non-NULL, is passed as the last argument (control_panel opens
 * that page).  `app` may point into l->apps: it is not used after the final
 * re-scan, which is the last thing this function does. */
static void launch_app(Launcher *l, const AppEntry *app, const char *page,
                       const char *fb_dev, const char *touch_dev)
{
    LOG_INFO(&l->logger, "Launching: %s (%s)", app->name, app->exec_path);

    /* Fade out launcher before switching to app */
    fb_fade_out(&l->fb);

    /* Release framebuffer, touch, and gamepad so child gets exclusive access */
    gamepad_close(&l->gamepad);
    touch_close(&l->touch);
    fb_close(&l->fb);

    if (app->cpu_max) cpu_hold_max();   /* released after waitpid, whatever the exit */
    pid_t pid = fork();
    if (pid == 0) {
        /* ── Child process ────────────────────────────────────────── */
        /* argv[0] is the executable path, NOT app->name.  Passing the manifest's
         * display name made /proc/<pid>/cmdline read "VNC Client" while the
         * binary was /opt/vnc_client/vnc_client — which cost a session to
         * diagnose, because busybox `ps w` shows only processes with a TTY and
         * the cmdline is then the only thing left to walk.  (`comm` was always
         * right: the kernel takes it from the file being executed.)  Nothing
         * reads argv[0] except the usage text of three CLI tools. */
        const char *av[5];
        int n = 0;
        av[n++] = app->exec_path;
        switch (app->args) {
        case ARG_NONE:
            break;
        case ARG_FB:
            av[n++] = fb_dev;
            break;
        case ARG_TOUCH:
            av[n++] = touch_dev;
            break;
        case ARG_FB_TOUCH:
        default:
            av[n++] = fb_dev;
            av[n++] = touch_dev;
            break;
        }
        if (page) av[n++] = page;
        av[n] = NULL;
        execv(app->exec_path, (char *const *)av);
        perror("execl failed");
        _exit(1);
    } else if (pid > 0) {
        /* ── Parent: wait for app to finish (EINTR-safe) ──────────── */
        int status;
        pid_t ret;
        do {
            ret = waitpid(pid, &status, 0);
        } while (ret == -1 && errno == EINTR);

        if (ret > 0) {
            if (WIFEXITED(status))
                LOG_INFO(&l->logger, "%s exited (code %d)", app->name, WEXITSTATUS(status));
            else if (WIFSIGNALED(status))
                LOG_WARN(&l->logger, "%s killed by signal %d", app->name, WTERMSIG(status));
            else
                LOG_WARN(&l->logger, "%s exited (raw status %d)", app->name, status);
        } else {
            LOG_WARN(&l->logger, "waitpid failed: %s", strerror(errno));
        }
    } else {
        perror("fork failed");
    }

    cpu_hold_release();                  /* no-op unless this launch held it */

    /* Re-acquire framebuffer (restore 32bpp in case child left 16bpp) */
    refresh_title(l);                    /* the app may have been the Control Panel */
    fb_set_bpp(fb_dev, 32);
    if (fb_init(&l->fb, fb_dev) != 0)
        LOG_ERROR(&l->logger, "Failed to re-initialise framebuffer");

    /* Recompute grid layout (screen dimensions may differ after child) */
    compute_grid_layout(l);

    /* Re-acquire touch */
    touch_init(&l->touch, touch_dev);   /* no touchscreen is a supported unit */
    touch_set_screen_size(&l->touch, l->fb.width, l->fb.height);
    touch_drain_events(&l->touch);       /* Discard stale events from child */

    /* Re-init gamepad after child exits */
    gamepad_init(&l->gamepad);

    /* Wait-for-release drain: prevent auto-relaunch from held Enter/A.
     *
     * gamepad_init() has just cleared the manager, including the latched key
     * levels.  If the launch button (Enter or A) is still physically held,
     * evdev key-repeat events keep arriving, and the first REAL poll would see
     * a fresh press edge and immediately relaunch the app.  So poll until the
     * launch buttons read released (or a 2-second safety timeout expires).
     *
     * Since B2, held is a pure output of gamepad_poll() computed from state
     * inside the manager, so the InputState used here is arbitrary — it does
     * not have to be the same one the main loop uses. */
    {
        InputState drain;
        memset(&drain, 0, sizeof(drain));
        int safety = 0;
        do {
            gamepad_poll(&l->gamepad, &drain, 0, 0, false);
            usleep(16000);  /* ~60 fps */
            safety++;
        } while ((drain.buttons[BTN_ID_JUMP].held ||
                  drain.buttons[BTN_ID_ACTION].held) && safety < 120);
    }
    /* Zero the main input state so no stale held flags carry over, and drop
     * the click that launched the child (pointer.h, pointer_drain). */
    memset(&l->input, 0, sizeof(l->input));
    pointer_drain(&l->pointer);

    /* Record return time — main loop will ignore ALL input for
     * LAUNCH_COOLDOWN_MS after this, as defense-in-depth against
     * stale events from any source (keyboard, touch, mouse). */
    l->last_launch_return_ms = get_time_ms();

    /* The child may have fixed what the bar names (calibration), and the clock
     * has moved: read it all again on the next frame. */
    top_bar_info_invalidate(&l->bar);

    /* Re-scan manifests in case new apps were deployed while app ran */
    LOG_INFO(&l->logger, "Re-scanning apps...");
    scan_apps(l);
}

static void launch_message(Launcher *l, const char *fb_dev, const char *touch_dev) {
    if (!l->msg) return;
    if (l->msg->exec[0] == '\0') {   /* the sentinel: Keep lives in the power dialog */
        open_power_dialog();
        return;
    }
    AppEntry app;
    memset(&app, 0, sizeof(app));
    snprintf(app.name, sizeof(app.name), "%s", l->msg->text);
    snprintf(app.exec_path, sizeof(app.exec_path), "%s", l->msg->exec);
    app.args = ARG_FB_TOUCH;
    struct stat st;
    if (stat(app.exec_path, &st) != 0 || !(st.st_mode & S_IXUSR)) {
        LOG_WARN(&l->logger, "Message action not runnable: %s", app.exec_path);
        return;
    }
    launch_app(l, &app, l->msg->page, fb_dev, touch_dev);
    l->needs_redraw = true;
}

/* A mark's tap: the Control Panel page its table entry names (net: Wi-Fi or Network by link). */
static void launch_mark(Launcher *l, int i, const char *fb_dev, const char *touch_dev) {
    if (i < 0 || i >= top_marks_n || !top_marks[i].page) return;
    const char *page = top_marks[i].page(&l->bar);
    AppEntry app;
    memset(&app, 0, sizeof(app));
    snprintf(app.name, sizeof(app.name), "%s", page);
    snprintf(app.exec_path, sizeof(app.exec_path), "%s", "/opt/games/control_panel");
    app.args = ARG_FB_TOUCH;
    struct stat st;
    if (stat(app.exec_path, &st) != 0 || !(st.st_mode & S_IXUSR)) {
        LOG_WARN(&l->logger, "Mark action not runnable: %s", app.exec_path);
        return;
    }
    launch_app(l, &app, page, fb_dev, touch_dev);
    l->needs_redraw = true;
}

/* ════════════════════════════════════════════════════════════════════════ */
/*  Shutdown / reboot                                                      */
/* ════════════════════════════════════════════════════════════════════════ */

/* The one home of the shutdown screen's words.
 *
 * ⚠️ Nothing this process draws can say "safe now": it is killed before the
 * disks are. So the kernel's own end state is the signal, and it differs by
 * kernel (both measured): the vendor kernel HALTS with the panel bright WHITE and
 * the backlight on; our 4.14.52 image powers the board off, panel DARK. */
static const char *const shutdown_hint[] = {
    "WHEN THE SCREEN TURNS WHITE OR DARK,",
    "IT IS SAFE TO UNPLUG.",
};

static void draw_power_screen(Framebuffer *fb, int action, bool failed) {
    int cx = SCREEN_VISIBLE_LEFT + SCREEN_VISIBLE_WIDTH / 2;
    int cy = SCREEN_VISIBLE_TOP + SCREEN_VISIBLE_HEIGHT / 2;
    fb_clear(fb, COLOR_BLACK);
    text_draw_centered(fb, cx, cy - 50,
                       action == PWR_SHUTDOWN ? "SHUTTING DOWN..." : "REBOOTING...",
                       COLOR_YELLOW, 4);
    if (action == PWR_SHUTDOWN)
        for (int i = 0; i < (int)(sizeof(shutdown_hint) / sizeof(shutdown_hint[0])); i++)
            text_draw_centered(fb, cx, cy + 10 + i * 28, shutdown_hint[i], COLOR_WHITE, 2);
    if (failed)
        text_draw_centered(fb, cx, cy + 90, "COMMAND FAILED", COLOR_RED, 2);
    fb_swap(fb);
}

static void execute_power_action(Launcher *l, int action) {
    LOG_INFO(&l->logger, "%s requested", action == PWR_SHUTDOWN ? "Shutdown" : "Reboot");
    hw_leds_off();
    draw_power_screen(&l->fb, action, false);

    sync();
    /* poweroff, not `shutdown -h now`: BusyBox on our own root has no shutdown
     * applet (measured), and the vendor's sysvinit has poweroff too. */
    int rc = (action == PWR_SHUTDOWN) ? system("poweroff") : system("reboot");
    if (rc == 0) {
        /* Wait to be killed, never exit: the respawn wrapper would start a fresh
         * launcher whose grid replaces this screen for the rest of the shutdown.
         * A SIGTERM only sets quit_flag, which nothing reads from here. */
        for (;;) pause();
    }

    /* Say so rather than sit on a lying "SHUTTING DOWN..." — then back to the grid. */
    LOG_ERROR(&l->logger, "power command failed (rc=%d)", rc);
    draw_power_screen(&l->fb, action, true);
    sleep(5);
    touch_drain_events(&l->touch);
    pointer_drain(&l->pointer);
    l->last_launch_return_ms = get_time_ms();   /* the post-launch input cooldown */
}

/* Run Keep with the dialog's answer; see update_keep_outcome() for the exit codes. */
static void run_keep(Launcher *l, bool pending, UpdateBlChoice choice) {
    const char *cmd = update_keep_command(pending, choice);
    if (!cmd) return;   /* cancelled: nothing kept */
    int rc = system(cmd);
    int code = (rc != -1 && WIFEXITED(rc)) ? WEXITSTATUS(rc) : -1;
    UpdateKeepAction act = update_keep_outcome(code);
    if (act == KEEP_REBOOT) {
        execute_power_action(l, PWR_REBOOT);
    } else if (act == KEEP_REBOOT_WARN) {
        LOG_WARN(&l->logger, "update kept, boot loader write failed (rc=%d)", rc);
        reboot_after_notice = true;
        show_notice("The update is kept, but the boot loader could not be written. The unit will restart with the old boot loader.");
    } else {
        LOG_ERROR(&l->logger, "arca-update keep failed (rc=%d)", rc);
        show_notice("Could not keep the update.");
    }
}

/* KEEP UPDATE: ask about the boot loader first when the update carries one. */
static void start_keep(Launcher *l) {
    char st[512];
    size_t n = 0;
    st[0] = '\0';
    FILE *f = popen("/usr/sbin/arca-update status 2>/dev/null", "r");
    if (f) {
        n = fread(st, 1, sizeof st - 1, f);
        st[n] = '\0';
        pclose(f);
    }
    if (!update_keep_bootloader_pending(st)) {
        run_keep(l, false, BLC_NO);
        return;
    }
    modal_dialog_init(&bl_dialog, "BOOT LOADER",
                      "This update also replaces the boot loader. Enables kernel updates with automatic fallback. If it fails, re-flash the SD card.",
                      3);
    update_trial_wrap(bl_dialog.message, 32);
    bl_dialog.button_width = 270;
    modal_dialog_set_button(&bl_dialog, BL_REPLACE, "REPLACE BOOT LOADER", BTN_COLOR_DANGER, COLOR_WHITE);
    modal_dialog_set_button(&bl_dialog, BL_NOT_NOW, "NOT NOW", BTN_COLOR_PRIMARY, COLOR_WHITE);
    modal_dialog_set_button(&bl_dialog, BL_CANCEL, "CANCEL", RGB(100, 100, 100), COLOR_WHITE);
    modal_dialog_set_focus(&bl_dialog, BL_NOT_NOW);   /* the safe default */
    modal_dialog_show(&bl_dialog);
}

static void choose_power(Launcher *l, int idx) {
    modal_dialog_hide(&power_dialog);
    power_press = -1;
    if (idx == PWR_SHUTDOWN || idx == PWR_REBOOT)
        execute_power_action(l, idx);
    else if (idx == PWR_KEEP) {
        start_keep(l);
    }
}

static int dialog_button_at(ModalDialog *d, int x, int y) {
    for (int i = 0; i < d->button_count; i++)
        if (button_is_touched(&d->buttons[i], x, y)) return i;
    return -1;
}

/* While the dialog is up it takes ALL input. A touch acts on RELEASE, and only
 * on the button it went down on, so a finger can slide off SHUT DOWN to abort.
 * A mouse click arrives here as a touch (pointer_update).  The focused button
 * is the dialog's own (modal_dialog_focus_step), drawn highlighted always. */
static void handle_power_dialog(Launcher *l, const TouchState *ts) {
    InputState *inp = &l->input;

    if (ts->pressed) power_press = dialog_button_at(&power_dialog, ts->x, ts->y);
    /* No else: a quick tap delivers press and release in the same poll. */
    if (ts->released && power_press >= 0) {
        int p = power_press;
        power_press = -1;
        if (dialog_button_at(&power_dialog, ts->x, ts->y) == p) { choose_power(l, p); return; }
    }

    const ButtonState *b = inp->buttons;
    int dir = icon_grid_focus_dir(btn_step(&b[BTN_ID_UP]), btn_step(&b[BTN_ID_DOWN]),
                                  btn_step(&b[BTN_ID_LEFT]), btn_step(&b[BTN_ID_RIGHT]));
    if (dir >= 0) modal_dialog_focus_step(&power_dialog, (UiDir)dir);
    if (b[BTN_ID_BACK].pressed || b[BTN_ID_PAUSE].pressed || b[BTN_ID_CANCEL].pressed)
        choose_power(l, PWR_CANCEL);
    else if (b[BTN_ID_JUMP].pressed || b[BTN_ID_ACTION].pressed)
        choose_power(l, power_dialog.focus);
}

/* HIDE adds the tile's stem to folder_list, SHOW ALL deletes the list;
 * either rescans.  A shorter list re-anchors the ring itself (IconGridFocus). */
static void choose_hide(Launcher *l, int btn) {
    modal_dialog_hide(&hide_dialog);
    hide_press = -1;
    int act = (btn >= 0 && btn < hide_dialog.button_count) ? hide_action[btn] : HD_CANCEL;
    if (act == HD_CANCEL) {
        return;
    }
    int rc = -1;
    if (act == HD_HIDE) {
        const char *stem = l->apps[hide_tile].stem;
        char *list = hidden_apps_load(folder_list);
        char *next = list ? hidden_apps_with(list, stem, true) : NULL;
        rc = next ? hidden_apps_save(folder_list, next) : -1;
        free(next);
        free(list);
        LOG_INFO(&l->logger, "Hid tile: %s", stem);
    } else {
        rc = hidden_apps_save(folder_list, "");
        LOG_INFO(&l->logger, "Showed all hidden tiles");
    }
    if (rc != 0) {
        LOG_ERROR(&l->logger, "could not write %s", folder_list);
    }
    scan_apps(l);
    l->needs_redraw = true;
}

/* The power dialog's rules: a touch acts on release over the button it went
 * down on, so the finger of the long press that opened it chooses nothing. */
static void handle_hide_dialog(Launcher *l, const TouchState *ts) {
    if (ts->pressed) {
        hide_press = dialog_button_at(&hide_dialog, ts->x, ts->y);
    }
    if (ts->released && hide_press >= 0) {
        int p = hide_press;
        hide_press = -1;
        if (dialog_button_at(&hide_dialog, ts->x, ts->y) == p) {
            choose_hide(l, p);
            return;
        }
    }

    const ButtonState *b = l->input.buttons;
    int dir = icon_grid_focus_dir(btn_step(&b[BTN_ID_UP]), btn_step(&b[BTN_ID_DOWN]),
                                  btn_step(&b[BTN_ID_LEFT]), btn_step(&b[BTN_ID_RIGHT]));
    if (dir >= 0) {
        modal_dialog_focus_step(&hide_dialog, (UiDir)dir);
    }
    if (b[BTN_ID_BACK].pressed || b[BTN_ID_PAUSE].pressed || b[BTN_ID_CANCEL].pressed) {
        choose_hide(l, -1);
    } else if (b[BTN_ID_JUMP].pressed || b[BTN_ID_ACTION].pressed) {
        choose_hide(l, hide_dialog.focus);
    }
}

/* ════════════════════════════════════════════════════════════════════════ */
/*  Main                                                                   */
/* ════════════════════════════════════════════════════════════════════════ */

/* Graceful SIGTERM handling for clean shutdown from init script */
static void on_sigterm(int sig) { (void)sig; quit_flag = 1; }

int main(int argc, char *argv[]) {
    /* ⚠️ **stdout is a FILE at boot, so it is block-buffered and the receipt below
     * does not arrive.** `/etc/init.d/arca-app` redirects us into
     * /var/log/arca/app_stdout.log; glibc then buffers 4 KB and the
     * compute_grid_layout() receipt — the one thing that has to be read BEFORE a
     * screenshot is trusted — sits in that buffer until the app exits or the
     * buffer fills.  Measured 2026-08-22 on `.188`: the log ended mid-word in
     * "Touch-safe area: lo" with the receipt nowhere in it.  `common/logger.c`
     * line-buffers its OWN file and so was never affected, which is what makes
     * this look like a missing printf rather than a buffering one. */
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc <= 3) cpu_hold_reset();    /* not a folder launcher: its parent may be holding the clock for us */

    const char *fb_dev    = "/dev/fb0";
    const char *touch_dev = "/dev/input/touchscreen0";
    if (argc > 1) fb_dev    = argv[1];
    if (argc > 2) touch_dev = argv[2];
    if (argc > 3) {
        if (argc != 6 || strcmp(argv[3], "--folder") != 0 || argv[4][0] != '/' || !argv[5][0]) {
            fprintf(stderr, "usage: app_launcher [FB [TOUCH [--folder DIR TITLE]]]\n");
            return 2;
        }
        apps_dir = argv[4];
        folder_title = argv[5];
        if ((size_t)snprintf(folder_list, sizeof folder_list, "%s/hidden_apps.list", apps_dir) >=
            sizeof folder_list) {
            fprintf(stderr, "app_launcher: folder path too long: %s\n", apps_dir);
            return 2;
        }
    }

    printf("%s App Launcher\n", product_name());
    printf("=======================\n");

    /* Singleton guard — exit immediately if another instance is running.  A
     * folder runs under the home, so it holds a lock of its own. */
    const char *instance = folder_title ? "app_folder" : "app_launcher";
    int lock_fd = acquire_instance_lock(instance);
    if (lock_fd < 0) {
        fprintf(stderr, "%s: another instance is already running\n", instance);
        return 1;
    }

    signal(SIGTERM, on_sigterm);
    signal(SIGINT,  on_sigterm);

    Launcher launcher;
    memset(&launcher, 0, sizeof(launcher));

    /* Initialize logger */
    logger_init(&launcher.logger, instance, LOG_LEVEL_INFO, true);

    /* Turn off LEDs — they stay yellow after boot from the firmware */
    hw_leds_off();
    LOG_INFO(&launcher.logger, "LEDs turned off");

    /* Apply the saved backlight level before the first frame. The kernel
     * brings the panel up at its own default (100%) and until now only
     * fb_fade_out(), run when an app is launched, applied the setting.
     * hw_set_backlight() scales by the configured level. */
    hw_set_backlight(100);

    /* Ensure 32bpp — a previous process (e.g. ScummVM) may have left 16bpp */
    fb_set_bpp(fb_dev, 32);

    /* Framebuffer */
    if (fb_init(&launcher.fb, fb_dev) != 0) {
        LOG_ERROR(&launcher.logger, "Failed to initialise framebuffer");
        logger_close(&launcher.logger);
        return 1;
    }

    /* Touch */
    if (touch_init(&launcher.touch, touch_dev) != 0) {
        LOG_WARN(&launcher.logger, "No touch input: running from the gamepad and keyboard");
    }
    touch_set_screen_size(&launcher.touch,
                          launcher.fb.width, launcher.fb.height);

    /* Gamepad / keyboard / mouse */
    gamepad_init(&launcher.gamepad);
    memset(&launcher.input, 0, sizeof(launcher.input));
    launcher.last_launch_return_ms = 0;
    icon_grid_focus_init(&launcher.focus);  /* no ring until a key is pressed */
    /* The home has the power button; a folder is one level down, so it has a back arrow instead.
     * Both leave through leave_home(). */
    top_bar_init(&launcher.bar, folder_title != NULL, folder_title == NULL);
    top_marks_attach(&launcher.bar);
    {
        Config cfg;                       /* the marks' switches, read once; a change restarts us via the CP */
        config_init(&cfg);
        config_load(&cfg);
        top_marks_sync(&launcher.bar, &cfg);   /* a hidden mark opens nothing and the bar never reads /proc/stat for it */
    }
    top_marks_tick(&launcher.bar, get_time_ms());   /* the first reading */
    refresh_title(&launcher);
    launcher.needs_redraw = true;  /* Force initial frame draw */

    /* Compute grid layout based on screen dimensions */
    compute_grid_layout(&launcher);
    pointer_init(&launcher.pointer);   /* after touch_init: SCREEN_SAFE_* */

    status_init(&launcher);   /* first reading: the bar is right on the first frame */

    power_dialog_setup(false);

    /* A rollback leaves one sentence for us: show it once, then delete it.  The
     * flag keeps it to once per process even if the unlink fails. */
    {
        static bool notice_done;
        char notice[128];
        if (!notice_done && !folder_title) {   /* the home shows it */
            notice_done = true;
            if (update_trial_read_notice(notice, sizeof notice)) {
                /* Deleted only when answered: a launcher killed by a rollback's
                 * reboot before anyone saw it leaves it for the next start. */
                show_notice(notice);
                notice_is_revert = true;
            }
        }
    }

    /* Scan for installed apps */
    int count = scan_apps(&launcher);
    LOG_INFO(&launcher.logger, "Found %d app(s), %d page(s)", count, launcher.total_pages);

    /* ── Main loop — polling-based, with dirty-flag rendering ───── */
    while (!quit_flag) {
        /* Save visual state for dirty detection */
        IconGridFocus old_sel = launcher.focus;
        int old_page     = launcher.current_page;
        int old_count    = launcher.app_count;
        bool old_dialog  = modal_dialog_is_active(&power_dialog);
        int  old_focus   = power_dialog.focus;
        bool old_notice  = modal_dialog_is_active(&notice_dialog);
        bool old_bl      = modal_dialog_is_active(&bl_dialog);
        int  old_bl_focus = bl_dialog.focus;
        bool old_hide  = modal_dialog_is_active(&hide_dialog);
        int  old_hd_focus = hide_dialog.focus;

        /* Poll touch (non-blocking) */
        touch_poll(&launcher.touch);
        TouchState ts = touch_get_state(&launcher.touch);

        /* Poll gamepad / keyboard / mouse */
        gamepad_poll(&launcher.gamepad, &launcher.input,
                     ts.x, ts.y, ts.pressed);

        /* Hot-plug check: rescans only when /dev/input changed or a device
         * went away.  The re-init after a child exits resets its baseline. */
        uint32_t now = get_time_ms();
        gamepad_tick(&launcher.gamepad, now);

        /* ── Post-launch cooldown ──────────────────────────────────────
         * After returning from a child process, ignore ALL input for
         * LAUNCH_COOLDOWN_MS.  This is the primary defense against
         * auto-relaunch caused by:
         *   (a) Keyboard repeat events slipping through the drain loop
         *   (b) Resistive touchscreen noise generating a false press
         *   (c) Mouse button bounce after returning from child
         * The drain loop in launch_app() is kept as additional safety. */
        if (launcher.last_launch_return_ms &&
            (now - launcher.last_launch_return_ms) < LAUNCH_COOLDOWN_MS) {
            /* Still in cooldown — draw once if needed, skip input */
            if (launcher.needs_redraw) {
                draw_launcher(&launcher);
                launcher.needs_redraw = false;
                pointer_invalidate(&launcher.pointer);
                pointer_paint(&launcher.pointer, &launcher.fb);
            }
            usleep(FRAME_DELAY_ACTIVE_US);
            continue;
        }

        /* The mouse: motion moves the arrow, a left click becomes this
         * frame's touch at it — so everything below, the dialog included,
         * takes it as a tap and a click hides the ring as a finger does.
         * Only the real finger and the nav keys hide the arrow. */
        {
            const ButtonState *kb = launcher.input.buttons;
            bool nav = kb[BTN_ID_UP].pressed   || kb[BTN_ID_DOWN].pressed  ||
                       kb[BTN_ID_LEFT].pressed || kb[BTN_ID_RIGHT].pressed ||
                       kb[BTN_ID_JUMP].pressed || kb[BTN_ID_ACTION].pressed ||
                       kb[BTN_ID_BACK].pressed || kb[BTN_ID_PAUSE].pressed;
            pointer_update(&launcher.pointer, &launcher.input, ts.pressed,
                           nav, &ts);
        }

        if (modal_dialog_is_active(&notice_dialog)) {
            /* The one-shot notice takes all input; any answer closes it. */
            ModalDialogAction na = modal_dialog_input(&notice_dialog, &launcher.input, 0);
            if (na == MODAL_ACTION_NONE)
                modal_dialog_update(&notice_dialog, ts.x, ts.y, ts.pressed, now);
            if (!modal_dialog_is_active(&notice_dialog) && notice_is_revert) {
                notice_is_revert = false;
                if (!update_trial_remove_notice())
                    LOG_WARN(&launcher.logger, "could not delete the revert notice");
            if (!modal_dialog_is_active(&notice_dialog) && reboot_after_notice) {
                reboot_after_notice = false;
                execute_power_action(&launcher, PWR_REBOOT);
            }
            }
        } else if (modal_dialog_is_active(&bl_dialog)) {
            /* Takes all input; Back / CANCEL aborts the Keep. */
            ModalDialogAction ba = modal_dialog_input(&bl_dialog, &launcher.input, BL_CANCEL);
            if (ba == MODAL_ACTION_NONE)
                ba = modal_dialog_update(&bl_dialog, ts.x, ts.y, ts.pressed, now);
            if (ba != MODAL_ACTION_NONE)
                run_keep(&launcher, true, (int)ba == BL_REPLACE ? BLC_YES : (int)ba == BL_NOT_NOW ? BLC_NO : BLC_CANCEL);
        } else if (modal_dialog_is_active(&power_dialog)) {
            /* Closing it (or a failed command's screen) repaints via old_dialog. */
            handle_power_dialog(&launcher, &ts);
        } else if (modal_dialog_is_active(&hide_dialog)) {
            handle_hide_dialog(&launcher, &ts);
        } else {
            /* Touch first: a page it flips this frame is the page the focus
             * model then re-anchors the selection onto.  A mouse click is in
             * ts already (pointer_update above). */
            if (ts.pressed)
                LOG_DEBUG(&launcher.logger, "Touch: (%d, %d)", ts.x, ts.y);
            int result = handle_touch(&launcher, &ts);
            /* In a folder a tile held LONG_PRESS_MS opens the hide dialog
             * when it has something to offer; else the hold stays a tap. */
            if (result == -1 && folder_title && hide_offers(&launcher, home_touch.gest.tile)) {
                int held = icon_grid_touch_hold(&home_touch, &ts, now, LONG_PRESS_MS);
                if (held >= 0) {
                    open_hide_dialog(&launcher, held);
                }
            }
            if (result == ICON_GRID_NAV_POWER || result == ICON_GRID_NAV_BACK) {
                leave_home();                    /* with no finger on the panel */
            } else if (result >= 0) {
                /* Back from the child, the selection is the tile that was used. */
                icon_grid_focus_land(&grid, &launcher.focus,
                                     &launcher.current_page, result);
                launch_app(&launcher, &launcher.apps[result], NULL, fb_dev, touch_dev);
                launcher.needs_redraw = true;  /* State changed after launch return */
            } else if (result == TOUCH_MESSAGE) {
                launch_message(&launcher, fb_dev, touch_dev);
            } else if (ICON_GRID_IS_NAV_MARK(result)) {
                launch_mark(&launcher, ICON_GRID_MARK_OF(result), fb_dev, touch_dev);
            }

            /* Handle gamepad / keyboard navigation, not under a dialog the hold just opened */
            int gp_result = modal_dialog_is_active(&hide_dialog)
                          ? -1 : handle_gamepad_input(&launcher, ts.pressed, now);
            if (gp_result >= 0) {
                launch_app(&launcher, &launcher.apps[gp_result], NULL, fb_dev, touch_dev);
                launcher.needs_redraw = true;  /* State changed after launch return */
            } else if (gp_result == TOUCH_MESSAGE) {
                launch_message(&launcher, fb_dev, touch_dev);
            } else if (ICON_GRID_IS_NAV_MARK(gp_result)) {
                launch_mark(&launcher, ICON_GRID_MARK_OF(gp_result), fb_dev, touch_dev);
            }
        }

        /* The bar: once a second.  The CPU chip / clock alone is patched into
         * the drawing buffer and its rectangle presented (top_bar_info_present);
         * a changed message, a pending frame or the power dialog over the bar
         * draw the whole frame.  The pointer is put back over the rectangle below. */
        bool info_only = false;
        if (status_refresh(&launcher, get_time_ms(), &info_only)) {
            if (info_only && !launcher.needs_redraw && !modal_dialog_is_active(&power_dialog) &&
                !modal_dialog_is_active(&hide_dialog) &&
                top_bar_info_present(&launcher.fb, &launcher.bar, NULL))
                pointer_repaint(&launcher.pointer);
            else
                launcher.needs_redraw = true;
        }

        /* The marks: each its own rectangle, as the info above. */
        unsigned mark_changed = top_marks_tick(&launcher.bar, get_time_ms());
        for (int mi = 0; mi < top_marks_n; mi++) {
            if (!(mark_changed >> mi & 1u)) continue;
            bool ring = launcher.focus.shown && launcher.focus.sel == ICON_GRID_NAV_MARK(mi);
            if (!launcher.needs_redraw && !modal_dialog_is_active(&power_dialog) &&
                !modal_dialog_is_active(&notice_dialog) &&
                top_bar_mark_present(&launcher.fb, &launcher.bar, mi, ring)) {
                pointer_repaint(&launcher.pointer);
            } else {
                launcher.needs_redraw = true;
            }
        }

        /* Detect any visual state changes from input handling */
        if (modal_dialog_is_active(&bl_dialog) != old_bl || bl_dialog.focus != old_bl_focus ||
            modal_dialog_is_active(&notice_dialog) != old_notice ||
            modal_dialog_is_active(&power_dialog) != old_dialog ||
            power_dialog.focus != old_focus ||
            modal_dialog_is_active(&hide_dialog) != old_hide ||
            hide_dialog.focus != old_hd_focus ||
            launcher.focus.sel   != old_sel.sel   ||
            launcher.focus.shown != old_sel.shown ||
            launcher.current_page != old_page     ||
            launcher.app_count    != old_count) {
            launcher.needs_redraw = true;
        }

        /* Conditional rendering — only redraw when UI state has changed */
        bool drew_frame = false;
        if (launcher.needs_redraw) {
            draw_launcher(&launcher);
            launcher.needs_redraw = false;
            drew_frame = true;
            pointer_invalidate(&launcher.pointer);   /* the frame lacks it */
        }
        /* The arrow alone, with fb_swap_rect(): a still mouse draws nothing,
         * a moving one keeps the loop at the active rate. */
        if (pointer_stick_active(&launcher.pointer)) drew_frame = true;   /* a held stick runs at the active rate */
        if (pointer_paint(&launcher.pointer, &launcher.fb))
            drew_frame = true;
        fb_overtemp_poll(&launcher.fb);   /* an idle screen presents nothing */

        /* Adaptive sleep — longer idle sleep reduces CPU usage significantly.
         * ~30 fps when actively redrawing; ~10 fps polling when idle. */
        if (drew_frame) {
            usleep(FRAME_DELAY_ACTIVE_US);
        } else {
            usleep(FRAME_DELAY_IDLE_US);
        }
    }

    /* Cleanup */
    LOG_INFO(&launcher.logger, "Shutting down launcher");
    logger_close(&launcher.logger);
    free_icons(&launcher);
    top_marks_close(&launcher.bar);
    /* The home's exit is a shutdown or a restart, so it blanks the panel. A folder's exit hands the
     * screen back to the home launcher that started it, which draws next: blanking here would show
     * a black screen between the two. */
    if (!folder_title) {
        fb_clear(&launcher.fb, COLOR_BLACK);
        fb_swap(&launcher.fb);
    }
    gamepad_close(&launcher.gamepad);
    touch_close(&launcher.touch);
    fb_close(&launcher.fb);
    return 0;
}
