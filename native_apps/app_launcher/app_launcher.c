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
#include "common/priv_client.h"
#include "common/tile_remove.h"
#include "common/top_bar.h"
#include "common/top_marks.h"
#include "common/product.h"
#include "common/customization.h"
#include "common/board.h"
#include "common/hidden_apps.h"
#include "common/grid_view.h"
#include "common/app_manifest.h"
#include "common/grid_menu.h"
#include "common/profile_pick.h"
#include "common/pin_gate.h"
#include "common/idle_lock.h"
#include "control_panel/profiles_logic.h"
#include "common/cpu_hold.h"
#include "common/arca_priv_path.h"
#include "priv_argv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>
#include <dirent.h>
#include "../common/tile_set.h"
#include "../common/shortcut.h"
#include <sys/stat.h>
#include <sys/wait.h>
#include <signal.h>
#include <errno.h>
#include <time.h>
#include "../common/priv_client.h"

/* ── Limits ─────────────────────────────────────────────────────────────── */

#define MAX_APPS        64
#define APPS_DIR        "/opt/arca/apps"

/* Folder mode (`--folder DIR TITLE`): the same home over another manifest
 * directory, started as a child of the home.  Leaving it (the power button, Back, Start)
 * exits back to the home instead of opening the power dialog.  Home and folder run one
 * code path: a tile held LONG_PRESS_MS (finger, mouse button, or the launch key, which
 * acts on release) opens the tile menu (common/grid_menu.h), and the hidden-apps list
 * (hidden_apps.h) is grid_list: HIDDEN_APPS_PATH on the home, DIR/hidden_apps.list in a
 * folder.  TILES... runs the Control Panel's Apps page for that grid; GAME SETTINGS... runs the
 * manifest's settings= command (format: DEVELOPING.md, plug-in file formats). */
static const char *apps_dir = APPS_DIR;
static const char *folder_title;   /* NULL on the home */
static char grid_list[512];   /* this grid's hidden-apps list: the home's is set in main */
static GridView grid_view_now = GRID_VIEW_NORMAL;   /* this grid's view (grid_view.h), re-read by every scan_apps() */
#define LONG_PRESS_MS GRID_HOLD_MS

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
 * either.** `MODAL_MAX_BUTTONS` is 6 and the tile menu and brick_breaker use four or more;
 * `ModalDialog` has no widget slot; and a toggle that takes effect mid-run needs
 * a live setter for `Audio.music_on` (read once by `audio_init()`), a bed
 * stop/resume in the middle of a run, and seven writers of one key.
 */

/* ── The power dialog behind the power button ──────────────────────────────────────
 * Three stacked ModalDialog buttons.  No message line: with three buttons the
 * stack starts at the height ModalDialog draws a message, so one would collide. */
/* PWR_KEEP is the fourth button, present only while an update is on trial. */
enum { PWR_SHUTDOWN = 0, PWR_REBOOT = 1, PWR_CANCEL = 2, PWR_KEEP = 3 };
static int pwr_switch_idx = -1;   /* the SWITCH PROFILE button, after KEEP when present; -1 with fewer than two profiles */
static ProfileRegistry g_reg;      /* the profile registry, read once at start (profiles.h); g_reg_ok: it exists and loaded */
static bool g_reg_ok;
static int g_lock_fd = -1;         /* the instance lock, closed before a re-exec so the new image can take it */
static char **g_argv;
static ModalDialog power_dialog;
static ModalDialog notice_dialog;   /* one OK button: the revert notice, and a failed Keep */
static ModalDialog broken_dialog;   /* YES / NO: "the shortcut can't start its program, remove it?" (a user pin, tile_set_start_check) */
static char broken_stem[64];       /* the stem it asks about */
/* The boot-loader question at Keep: only while `arca-update status` says
 * bootloader=pending.  CANCEL (or Back) aborts the whole Keep. */
enum { BL_REPLACE = 0, BL_NOT_NOW = 1, BL_CANCEL = 2 };
static ModalDialog bl_dialog;
static bool reboot_after_notice;   /* Keep succeeded with a warning: reboot when it is answered */
static int  power_press = -1;    /* dialog button the current touch went down on */
/* The tile menu: START, HIDE THIS, MOVE, GAME SETTINGS... and TILES..., each present
 * only when it applies, so the action of a button is looked up. */
enum { HD_START, HD_HIDE, HD_APPS, HD_CANCEL, HD_MOVE, HD_SETTINGS, HD_ADDHOME, HD_REMOVE };   /* HD_CANCEL: no button; a tap outside, B or Esc */
static int  move_tile = -1;    /* move mode: the tile being moved, -1 when off */
static ModalDialog hide_dialog;
static int  hide_action[MODAL_MAX_BUTTONS];
static int  hide_tile = -1;    /* the tile it was opened on */
static int  hide_press = -1;   /* dialog button the current touch went down on */
/* Returned by handle_touch() and handle_gamepad_input() for "open the page that
 * fixes the shown message"; -2 is the power button, so this is -3. */
#define TOUCH_MESSAGE   (-3)

/* ── Colours ────────────────────────────────────────────────────────────── */

#define BG_COLOR        RGB(25, 25, 35)

/* ── App entry ──────────────────────────────────────────────────────────── */

typedef struct {
    AppManifest m;              /* common/app_manifest.h, the reader the Apps page uses too */
    char      stem[64];         /* the manifest file name without ".app", "" when too long */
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
    char        title[CUSTOM_TITLE_MAX + PROFILE_NAME_MAX + 4];  /* the title bar text (+ " - " and the profile name): a copy, re-read after each app returns */
} Launcher;

/* Prints the layout receipts ("launcher: safe …", "launcher: bar …") — see
 * icon_grid_layout() and top_bar_receipt(). */
static void compute_grid_layout(Launcher *l) {
    top_bar_layout(&l->bar);
    top_bar_receipt(&l->bar, "launcher");
    icon_grid_layout_view(&grid, &l->fb, TOP_BAR_GRID_RESERVE, "launcher", grid_view_now);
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
static Launcher *g_lock_home;   /* home_lock(): the launcher armed for the picker lock, NULL disarmed */
static void recheck_profile(Launcher *l);

/* ════════════════════════════════════════════════════════════════════════ */
/*  Manifest parsing                                                       */
/* ════════════════════════════════════════════════════════════════════════ */


/* An app that needs a touchscreen has no place on a unit without one.  tile_set_scan applies the same
 * rule; this copy stays because launcher_requires_test.c pins it. */
__attribute__((unused)) static bool app_usable(const AppManifest *m, bool has_touch) {
    return has_touch || !m->needs_touch;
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

/* The grid's tiles (common/tile_set.h owns the rules: hide, fallback, order).  apps[] is the
 * visible tiles in order, each with its icon; scanned on every call so a change made by a child
 * shows when it exits. */
static TileSet tiles;
/* True when the active profile is a restricted one: its grid is the allowed list plus its own pins, and every launch goes
 * through profile_access_denied() again.  A folder (the Wine Cellar) never loads the registry for the picker, so it reads
 * it here: otherwise a privileged tile inside it would start for a restricted profile. */
static bool restricted_active(void) {
    ProfileRegistry folder_reg;
    const ProfileRegistry *r = &g_reg;
    if (!g_reg_ok) {
        if (!folder_title || profiles_load(&folder_reg) != 0) return false;
        r = &folder_reg;
    }
    const Profile *ap = profiles_find(r, arca_profile_id());
    return ap && ap->kind == PROFILE_RESTRICTED;
}


static int scan_apps(Launcher *l) {
    /* The view (NORMAL / SMALL / LIST) is the Apps page's to change, so it is re-read with the list. */
    GridView want = grid_view_load(grid_list);
    if (want != grid_view_now) {
        grid_view_now = want;
        compute_grid_layout(l);
        l->current_page = 0;
    }
    free_icons(l);
    l->app_count = 0;

    tile_set_free(&tiles);
    tile_set_init(&tiles, grid_list);
    if (access(apps_dir, R_OK) != 0) {
        LOG_WARN(&l->logger, "Cannot open %s", apps_dir);
        l->total_pages = 1;
        return 0;
    }
    if (folder_title) {
        int refused = 0;
        tile_set_scan_folder(&tiles, apps_dir, touch_present(&l->touch), &refused);
        if (refused > 0) LOG_WARN(&l->logger, "%d manifest(s) in %s do not name the helper or a fixed wrapper: not shown", refused, apps_dir);
    } else tile_set_scan_merged(&tiles, apps_dir, arca_plauncher_path("apps"), touch_present(&l->touch));
    if (!folder_title && restricted_active()) {
        static char allowed[PROFILE_ALLOWED_MAX][PROFILE_STEM_MAX];
        int na = profiles_allowed_load(arca_profile_id(), allowed, PROFILE_ALLOWED_MAX);
        tile_set_restrict(&tiles, allowed, na < 0 ? 0 : na);   /* an unreadable list shows nothing */
    }
    tile_set_compose(&tiles);
    if (tiles.over > 0)
        LOG_WARN(&l->logger, "%d manifest(s) in %s over the %d-tile cap not shown", tiles.over, apps_dir, TILE_SET_MAX);

    for (int i = 0; i < tiles.n && l->app_count < MAX_APPS; i++) {
        if (!tile_set_visible(&tiles, i)) continue;
        AppEntry app;
        memset(&app, 0, sizeof app);
        app.m = tiles.t[i].m;
        snprintf(app.stem, sizeof app.stem, "%s", tiles.t[i].stem);
        app.icon_pixels = icon_grid_load_icon(app.m.icon_path);
        app.icon_color = icon_grid_letter_color(app.m.name);
        l->apps[l->app_count++] = app;
        LOG_INFO(&l->logger, "Loaded: %-16s -> %s", app.m.name, app.m.exec_path);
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
    icon_grid_draw_tile(fb, &grid, tx, ty, app->m.name, app->icon_pixels,
                        app->icon_color, false);
}

static void reexec_launcher(Launcher *l);

/* The title bar text: a folder's own title; on the home the operator's
 * launcher_title (customization.h), else the product name.  Read at start and
 * again whenever an app returns, so a change made in the Control Panel shows
 * without restarting the launcher.  The bar holds l->title, a copy that only
 * this function writes. */
static void refresh_title(Launcher *l) {
    if (!folder_title && !g_reg_ok) {
        /* Started with no profiles: the first ADD in the Control Panel created the registry behind this launcher's
         * back.  Start over so the normal start path activates the profile or shows the picker. */
        ProfileRegistry fresh;
        if (profiles_load(&fresh) == 0 && profile_pick_restart_needed(g_reg_ok, &fresh)) reexec_launcher(l);
    }
    /* A rename in the Control Panel happened in another process: take the registry again (a failed read keeps the
     * old one) so the name below is the current one. */
    if (!folder_title && g_reg_ok) {
        ProfileRegistry fresh;
        if (profiles_load(&fresh) == 0) g_reg = fresh;
    }
    snprintf(l->title, sizeof(l->title), "%s",
             folder_title ? folder_title : customization_launcher_title());
    /* With two or more profiles the active one's name sits beside the title. */
    if (!folder_title && g_reg_ok && g_reg.count >= 2) {
        const Profile *ap = profiles_find(&g_reg, arca_profile_id());
        if (ap) {
            size_t n = strlen(l->title);
            snprintf(l->title + n, sizeof l->title - n, " - %s", ap->name);
        }
    }
    l->bar.title = l->title;
    l->needs_redraw = true;
}

/* The drag of the moved tile (icon_grid_drag_*): while it is picked up, draw_launcher()
 * leaves the tile out, keeps a copy of the frame without it (drag_bg) and paints it at
 * the point; each motion afterwards puts back only the rectangle the tile left, paints
 * it again and presents the two rectangles, not the grid. */
static IconGridDrag drag;
static uint8_t *drag_bg;          /* the frame without the dragged tile, back-buffer layout */
static size_t   drag_bg_size;
static bool     drag_moved;       /* the point moved since the overlay was painted */
static int      drag_ox, drag_oy; /* where the overlay was last painted */

static void drag_tile_pos(const Launcher *l, int *tx, int *ty) {
    icon_grid_drag_pos(&drag, tx, ty);
    int mx = (int)l->fb.width - grid.tile_w - 4, my = (int)l->fb.height - grid.tile_h - 4;
    if (*tx > mx) *tx = mx;
    if (*ty > my) *ty = my;
    if (*tx < 4) *tx = 4;
    if (*ty < 4) *ty = 4;
}

static void drag_paint_overlay(Launcher *l) {
    drag_tile_pos(l, &drag_ox, &drag_oy);
    draw_tile(&l->fb, &l->apps[move_tile], drag_ox, drag_oy);
    int fx = drag_ox - 4, fy = drag_oy - 4, fw = grid.tile_w + 8, fh = grid.tile_h + 8;
    fb_draw_rect(&l->fb, fx, fy, fw, 3, COLOR_YELLOW);
    fb_draw_rect(&l->fb, fx, fy + fh - 3, fw, 3, COLOR_YELLOW);
    fb_draw_rect(&l->fb, fx, fy, 3, fh, COLOR_YELLOW);
    fb_draw_rect(&l->fb, fx + fw - 3, fy, 3, fh, COLOR_YELLOW);
    drag_moved = false;
}

/* Called by draw_launcher() with the grid drawn, before the frame is presented. */
static void drag_keep_frame(Launcher *l) {
    size_t n = l->fb.back_buffer_size;
    if (!l->fb.back_buffer || !n) return;
    if (drag_bg_size != n) {
        free(drag_bg);
        drag_bg = malloc(n);
        drag_bg_size = drag_bg ? n : 0;
    }
    if (drag_bg) memcpy(drag_bg, l->fb.back_buffer, n);
    drag_paint_overlay(l);
}

/* A motion: restore what the tile covered from the copy, paint it anew, present both. */
static void drag_follow(Launcher *l) {
    if (!drag_bg) { l->needs_redraw = true; return; }
    int ox = drag_ox, oy = drag_oy;
    int bpp = (int)l->fb.bytes_per_pixel, w = grid.tile_w + 8, h = grid.tile_h + 8;
    int rx = ox - 4, ry = oy - 4;
    if (rx < 0) rx = 0;
    if (ry < 0) ry = 0;
    if (rx + w > (int)l->fb.width) w = (int)l->fb.width - rx;
    if (ry + h > (int)l->fb.height) h = (int)l->fb.height - ry;
    for (int y = ry; y < ry + h; y++) {
        size_t off = ((size_t)y * l->fb.width + (size_t)rx) * (size_t)bpp;
        memcpy((uint8_t *)l->fb.back_buffer + off, drag_bg + off, (size_t)w * (size_t)bpp);
    }
    drag_paint_overlay(l);
    int ux = rx < drag_ox - 4 ? rx : drag_ox - 4, uy = ry < drag_oy - 4 ? ry : drag_oy - 4;
    int ex = rx + w > drag_ox + grid.tile_w + 4 ? rx + w : drag_ox + grid.tile_w + 4;
    int ey = ry + h > drag_oy + grid.tile_h + 4 ? ry + h : drag_oy + grid.tile_h + 4;
    fb_swap_rect(&l->fb, ux, uy, ex - ux, ey - uy);
    pointer_repaint(&l->pointer);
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
        if (drag.active && abs_idx == move_tile) continue;   /* it is under the finger: drag_keep_frame() */
        draw_tile(&l->fb, &l->apps[abs_idx], tx, ty);
        if (l->focus.shown && abs_idx == l->focus.sel)
            icon_grid_draw_selection(&l->fb, &grid, tx, ty);
        if (abs_idx == move_tile) {   /* the tile being moved: a yellow frame, 3 px, over the ring */
            int fx = tx - 4, fy = ty - 4, fw = grid.tile_w + 8, fh = grid.tile_h + 8;
            fb_draw_rect(&l->fb, fx, fy, fw, 3, COLOR_YELLOW);
            fb_draw_rect(&l->fb, fx, fy + fh - 3, fw, 3, COLOR_YELLOW);
            fb_draw_rect(&l->fb, fx, fy, 3, fh, COLOR_YELLOW);
            fb_draw_rect(&l->fb, fx + fw - 3, fy, 3, fh, COLOR_YELLOW);
        }
    }

    /* Empty-state message */
    if (l->app_count == 0 && folder_title) {
        text_draw_centered(&l->fb, l->fb.width / 2, 220,
                           "This folder is empty", RGB(150, 150, 150), 3);
    } else if (l->app_count == 0 && restricted_active()) {
        text_draw_centered(&l->fb, l->fb.width / 2, 220,
                           "No apps here yet", RGB(150, 150, 150), 3);
        text_draw_centered(&l->fb, l->fb.width / 2, 260,
                           "Ask a parent to choose apps", RGB(100, 100, 100), 2);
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
    modal_dialog_draw(&broken_dialog, &l->fb);

    if (drag.active && move_tile >= 0 && move_tile < l->app_count) drag_keep_frame(l);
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
    int n = keep ? 4 : 3;
    pwr_switch_idx = profile_pick_switch_offered(g_reg_ok ? &g_reg : NULL) ? n++ : -1;
    modal_dialog_init(&power_dialog, "SHUT DOWN OR REBOOT?", NULL, n);
    modal_dialog_set_button(&power_dialog, PWR_SHUTDOWN, "SHUT DOWN", BTN_COLOR_DANGER, COLOR_WHITE);
    modal_dialog_set_button(&power_dialog, PWR_REBOOT,   "REBOOT",    BTN_COLOR_WARNING, COLOR_WHITE);
    modal_dialog_set_button(&power_dialog, PWR_CANCEL,   "CANCEL",    RGB(100, 100, 100), COLOR_WHITE);
    if (keep)
        modal_dialog_set_button(&power_dialog, PWR_KEEP, "KEEP UPDATE", BTN_COLOR_PRIMARY, COLOR_WHITE);
    if (pwr_switch_idx >= 0)
        modal_dialog_set_button(&power_dialog, pwr_switch_idx, "SWITCH PROFILE", BTN_COLOR_PRIMARY, COLOR_WHITE);
}

/* The one-button notice: the revert notice at start-up, a failed Keep. */
static bool notice_is_revert;   /* delete the revert-notice file when this one is answered */
static void show_notice_titled(const char *title, const char *text) {
    char wrapped[128];
    snprintf(wrapped, sizeof wrapped, "%s", text);
    update_trial_wrap(wrapped, 32);   /* ~400 px of text at scale 2 (12 px a glyph) */
    modal_dialog_init(&notice_dialog, title, wrapped, 1);
    modal_dialog_set_button(&notice_dialog, 0, "OK", RGB(100, 100, 100), COLOR_WHITE);
    modal_dialog_set_focus(&notice_dialog, 0);
    modal_dialog_show(&notice_dialog);
}

static void show_notice(const char *text) { show_notice_titled("UPDATE", text); }

/* A tile whose program cannot start (tile_set_start_check): a pin of the user's own directory asks YES / NO to remove
 * the shortcut; a shipped tile only says so.  Nothing is deleted before YES. */
static void show_broken_tile(const AppManifest *app, const char *stem, TileStart ts) {
    if (ts == TILE_START_NOTICE) {
        show_notice_titled("SHORTCUT", "The shortcut can't start its program.");
        return;
    }
    char title[24];
    snprintf(title, sizeof title, "%.20s", app->name);
    snprintf(broken_stem, sizeof broken_stem, "%s", stem);
    modal_dialog_init(&broken_dialog, title, "The shortcut can't start\nits program.\nRemove the shortcut?", 2);
    modal_dialog_set_button(&broken_dialog, 0, "YES", BTN_COLOR_WARNING, COLOR_BLACK);
    modal_dialog_set_button(&broken_dialog, 1, "NO", RGB(100, 100, 100), COLOR_WHITE);
    modal_dialog_set_focus(&broken_dialog, 1);   /* the safe default */
    modal_dialog_show(&broken_dialog);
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

/* The tile menu, one for the home and every folder: START, HIDE (grid_menu.h says when),
 * MOVE, GAME SETTINGS... (the manifest has settings=) and TILES...; no CANCEL: a tap outside closes it. */
/* The tile menu on tile idx, focus on START; false when idx is no tile. */
static bool open_hide_dialog(Launcher *l, int idx) {
    if (idx < 0 || idx >= l->app_count) {
        return false;
    }
    char title[24];   /* the app's name is the title; the dialog's title row fits about 20 characters */
    snprintf(title, sizeof title, "%.20s", l->apps[idx].m.name);
    TileAct acts[6];
    int n = tile_set_menu(&tiles, tile_set_visible_at(&tiles, idx), acts);
    modal_dialog_init(&hide_dialog, title, tile_set_remove_hint(&tiles, tile_set_visible_at(&tiles, idx)), n);
    int b = 0;
    for (int k = 0; k < n; k++, b++) {
        switch (acts[k]) {
        case TILE_ACT_START:
            hide_action[b] = HD_START;
            modal_dialog_set_button(&hide_dialog, b, "START", BTN_COLOR_PRIMARY, COLOR_WHITE);
            break;
        case TILE_ACT_HIDE:
            hide_action[b] = HD_HIDE;
            modal_dialog_set_button(&hide_dialog, b, "HIDE THIS", BTN_COLOR_INFO, COLOR_WHITE);
            break;
        case TILE_ACT_MOVE:
            hide_action[b] = HD_MOVE;
            modal_dialog_set_button(&hide_dialog, b, "MOVE", BTN_COLOR_INFO, COLOR_WHITE);
            break;
        case TILE_ACT_ADDHOME:
            hide_action[b] = HD_ADDHOME;
            modal_dialog_set_button(&hide_dialog, b, "ADD TO HOME", BTN_COLOR_INFO, COLOR_WHITE);
            break;
        case TILE_ACT_REMOVE:
            hide_action[b] = HD_REMOVE;
            modal_dialog_set_button(&hide_dialog, b, "REMOVE", BTN_COLOR_WARNING, COLOR_BLACK);
            break;
        case TILE_ACT_APPS:
            hide_action[b] = HD_APPS;
            modal_dialog_set_button(&hide_dialog, b, "TILES...", BTN_COLOR_INFO, COLOR_WHITE);
            break;
        case TILE_ACT_SETTINGS:
            hide_action[b] = HD_SETTINGS;
            modal_dialog_set_button(&hide_dialog, b, "GAME SETTINGS...", BTN_COLOR_INFO, COLOR_WHITE);
            break;
        }
    }
    modal_dialog_set_focus(&hide_dialog, 0);
    hide_dialog.close_outside = true;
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
static GridKey launch_key;   /* the launch key toward GRID_HOLD_MS (grid_menu.h) */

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

    /* The launch key acts on release (grid_key_step); held GRID_HOLD_MS on a tile it opens
     * the tile menu, held anywhere else it acts then.  Home and folder alike. */
    {
        bool kheld = b[BTN_ID_JUMP].held || b[BTN_ID_ACTION].held;
        GridKeyEv ev = grid_key_step(&launch_key, enter, kheld, now);
        enter = ev == GRID_KEY_LAUNCH;
        if (ev == GRID_KEY_MENU) {
            if (l->focus.shown && open_hide_dialog(l, l->focus.sel)) {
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

static void launch_app(Launcher *l, const AppManifest *app, const char *stem, const char *const *extra,
                       const char *fb_dev, const char *touch_dev);

static int g_child_status = -1;   /* the raw waitpid status of the last launch_app child, -1 when none ran */

/* The tile's settings=<command> [args] screen: run as the tile's exec is, then `[args] <apps dir> <stem>`.
 * Returns the raw status of that run (launcher_settings_start() reads it), -1 when it did not run. */
static int run_settings(Launcher *l, const AppManifest *tile, const char *stem, const char *fb_dev, const char *touch_dev)
{
    AppManifest sm = *tile;
    char cmd[sizeof sm.settings];
    snprintf(cmd, sizeof cmd, "%s", sm.settings);
    char *words[3] = { NULL, NULL, NULL };
    int nw = 0;
    for (char *p = strtok(cmd, " \t"); p && nw < 3; p = strtok(NULL, " \t")) words[nw++] = p;
    struct stat st;
    if (nw == 0 || stat(words[0], &st) != 0 || !(st.st_mode & S_IXUSR)) {
        LOG_WARN(&l->logger, "settings command not runnable for %s: %s", stem, sm.settings);
        return -1;
    }
    snprintf(sm.exec_path, sizeof sm.exec_path, "%s", words[0]);
    snprintf(sm.name, sizeof sm.name, "%.40s settings", tile->name);
    sm.cpu_max = false;
    sm.privileged = false;   /* the settings screen runs as the launcher does; the helper carries no arguments */
    const char *extra[6];
    int ne = 0;
    for (int w = 1; w < nw; w++) extra[ne++] = words[w];
    extra[ne++] = apps_dir;
    extra[ne++] = stem;
    extra[ne] = NULL;
    g_child_status = -1;
    launch_app(l, &sm, NULL, extra, fb_dev, touch_dev);
    return g_child_status;
}

/* `extra`, a NULL-terminated list or NULL, is passed as the last arguments (control_panel opens
 * that page).  `app` may point into l->apps: it is not used after the final
 * re-scan, which is the last thing this function does. */
/* `stem` is the manifest stem (NULL when the call has none): the key of a privileged app in the helper table. */
static void launch_app(Launcher *l, const AppManifest *app, const char *stem, const char *const *extra,
                       const char *fb_dev, const char *touch_dev)
{
    g_lock_home = NULL;   /* the home loop re-arms the picker lock */
    /* A tile whose program cannot start (the exec is gone, or its target): ask, do not fork a launch that fails. */
    if (stem && !extra) {
        int ti = tile_set_find(&tiles, stem);
        TileStart ts = tile_set_start_check(app, ti >= 0 && tiles.t[ti].user);
        if (ts != TILE_START_OK) {
            LOG_WARN(&l->logger, "Cannot start %s (%s)", app->name, app->exec_path);
            show_broken_tile(app, stem, ts);
            return;
        }
    }
    /* A Wine Cellar shortcut on the home grid names the game's own tile (target=.../<stem>.app): the
     * helper starts that stem, not the shortcut's. */
    char tstem[64];
    if (app->privileged && app->shortcut && app->target[0]) {
        const char *b = strrchr(app->target, '/');
        b = b ? b + 1 : app->target;
        size_t bl = strlen(b);
        if (bl > 4 && strcmp(b + bl - 4, ".app") == 0 && bl - 4 < sizeof tstem) {
            memcpy(tstem, b, bl - 4);
            tstem[bl - 4] = '\0';
            stem = tstem;
        }
    }
    /* The second check of the restricted deny list (the tile set already left these out): whatever path got here. */
    if (restricted_active() && profile_access_denied(stem, app)) {
        LOG_WARN(&l->logger, "Refused for a restricted profile: %s (%s)", app->name, app->exec_path);
        return;
    }
    /* The Install tile asks for its game settings first; they are the whole install session's. */
    AppManifest self;
    char sbuf[64];
    if (stem && !extra && launcher_settings_first(stem, app->privileged, app->settings)) {
        self = *app;
        app = &self;                       /* the settings run re-scans, which can move l->apps */
        snprintf(sbuf, sizeof sbuf, "%s", stem);
        stem = sbuf;                       /* the stem may point into l->apps too */
        /* START on the page runs the install; the back arrow cancels (the settings run left the launcher ready). */
        int rs = run_settings(l, &self, stem, fb_dev, touch_dev);
        if (rs != -1 && !launcher_settings_start(rs)) return;
    }
    LOG_INFO(&l->logger, "Launching: %s (%s)", app->name, app->exec_path);

    /* Fade out launcher before switching to app */
    fb_fade_out(&l->fb);

    /* Release framebuffer, touch, and gamepad so child gets exclusive access */
    gamepad_close(&l->gamepad);
    touch_close(&l->touch);
    fb_close(&l->fb);

    if (app->cpu_max) cpu_hold_max();   /* released after waitpid, whatever the exit */
    pointer_flush(&l->pointer);         /* the child starts where our arrow is */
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
        const char *av[3 + 8];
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
        for (; extra && *extra && n < 3 + 7; extra++) av[n++] = *extra;
        av[n] = NULL;
        /* A privileged app is a Wine Cellar tile and goes through the setuid helper's wine-launch verb,
         * also when the launcher runs as root (a unit whose boot loop still starts it as root): its exec=
         * only names the helper, which takes the one stem word and starts the lab's own entry script, so
         * the framebuffer and touch devices built above do not travel. */
        const char *pv[4];
        if (app->privileged && launcher_priv_argv(stem, pv, 4) > 0) {
            execv(ARCA_PRIV_PATH, (char *const *)pv);
            perror("execv arca_priv failed");
            _exit(1);
        }
        if (app->privileged) {   /* never fall through to exec=: a folder's manifest is another account's */
            fprintf(stderr, "app_launcher: no helper stem for %s\n", app->name);
            _exit(1);
        }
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
        g_child_status = ret > 0 ? status : -1;

        if (ret > 0) {
            if (WIFEXITED(status))
            {
                LOG_INFO(&l->logger, "%s exited (code %d)", app->name, WEXITSTATUS(status));
                /* 75 from a Wine Cellar tile: a Control Panel job (bottle or program copy) holds the lab; win.sh refused the start. */
                if (app->privileged && WEXITSTATUS(status) == 75)
                    show_notice_titled("WINE CELLAR", "A bottle or program copy is still running. Try again when it has finished.");
            }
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
    recheck_profile(l);                  /* the app may have switched profile */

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
    pointer_resync(&l->pointer);   /* the child may have moved it */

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
    AppManifest app;
    memset(&app, 0, sizeof(app));
    snprintf(app.name, sizeof(app.name), "%s", l->msg->text);
    snprintf(app.exec_path, sizeof(app.exec_path), "%s", l->msg->exec);
    app.args = ARG_FB_TOUCH;
    struct stat st;
    if (stat(app.exec_path, &st) != 0 || !(st.st_mode & S_IXUSR)) {
        LOG_WARN(&l->logger, "Message action not runnable: %s", app.exec_path);
        return;
    }
    const char *const extra[] = { l->msg->page, NULL };   /* a NULL page ends the list at once */
    launch_app(l, &app, NULL, extra, fb_dev, touch_dev);
    l->needs_redraw = true;
}

/* A mark's tap: the Control Panel page its table entry names (net: Wi-Fi or Network by link). */
static void launch_mark(Launcher *l, int i, const char *fb_dev, const char *touch_dev) {
    if (i < 0 || i >= top_marks_n || !top_marks[i].page) return;
    const char *page = top_marks[i].page(&l->bar);
    AppManifest app;
    memset(&app, 0, sizeof(app));
    snprintf(app.name, sizeof(app.name), "%s", page);
    snprintf(app.exec_path, sizeof(app.exec_path), "%s", "/opt/games/control_panel");
    app.args = ARG_FB_TOUCH;
    struct stat st;
    if (stat(app.exec_path, &st) != 0 || !(st.st_mode & S_IXUSR)) {
        LOG_WARN(&l->logger, "Mark action not runnable: %s", app.exec_path);
        return;
    }
    const char *const extra[] = { page, NULL };
    app.privileged = false;   /* the Control Panel runs as the user; its root steps go through helper verbs */
    launch_app(l, &app, "control_panel", extra, fb_dev, touch_dev);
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

/* Run argv (argv[0] a name, path the file) with no shell and wait, returning a
 * wait status like system() does: -1 when it could not be started. */
static int run_argv_wait(const char *path, const char *const *argv) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execv(path, (char *const *)argv);
        _exit(127);
    }
    int status;
    pid_t ret;
    do {
        ret = waitpid(pid, &status, 0);
    } while (ret == -1 && errno == EINTR);
    return ret > 0 ? status : -1;
}

static void execute_power_action(Launcher *l, int action) {
    LOG_INFO(&l->logger, "%s requested", action == PWR_SHUTDOWN ? "Shutdown" : "Reboot");
    hw_leds_off();
    draw_power_screen(&l->fb, action, false);

    sync();
    /* poweroff, not `shutdown -h now`: BusyBox on our own root has no shutdown
     * applet (measured), and the vendor's sysvinit has poweroff too. */
    int rc;
    if (geteuid() == 0) {
        rc = (action == PWR_SHUTDOWN) ? system("poweroff") : system("reboot");
    } else {   /* not root: the helper does it, same exit status */
        const char *pv[] = { "arca_priv", "power", action == PWR_SHUTDOWN ? "off" : "reboot", NULL };
        rc = run_argv_wait(ARCA_PRIV_PATH, pv);
    }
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

/* The revert notice is a root-owned file under /opt/arca/update-trial: the helper removes it. */
static bool ack_revert_notice(void) {
    const char *const av[] = { "update", "notice-ack", NULL };
    return priv_run(av, NULL, 0, NULL, NULL, 0) == 0;
}

/* Run Keep with the dialog's answer; see update_keep_outcome() for the exit codes. */
static void run_keep(Launcher *l, bool pending, UpdateBlChoice choice) {
    const char *cmd = update_keep_command(pending, choice);
    if (!cmd) return;   /* cancelled: nothing kept */
    int rc;
    if (geteuid() == 0) {
        rc = system(cmd);
    } else {   /* not root: the helper runs arca-update keep, exit code passed through */
        const char *pv[6];
        if (update_keep_priv_argv(pending, choice, pv) < 0) return;
        rc = run_argv_wait(ARCA_PRIV_PATH, pv);
    }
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
    /* A constant command either way; not root: through the helper. */
    FILE *f = popen(geteuid() == 0 ? "/usr/sbin/arca-update status 2>/dev/null"
                                   : ARCA_PRIV_PATH " update status 2>/dev/null", "r");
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

/* ── Profiles: the picker, and the launcher's restart into a profile ─────────────────────────────
 * The active profile is $ARCA_PROFILE (inherited by every app the launcher starts) and, for a respawn, the tmpfs
 * runtime file (arca_user.h).  A process never changes profile: choosing or switching writes both and re-execs the
 * launcher, so every cached per-person path is recomputed.  The instance lock is an flock on an open file
 * description that exec would keep, which would refuse the new image: it is closed first. */
static void reexec_launcher(Launcher *l) {
    if (l) {
        logger_close(&l->logger);
        gamepad_close(&l->gamepad);
        touch_close(&l->touch);
        fb_close(&l->fb);
    }
    if (g_lock_fd >= 0) close(g_lock_fd);
    execv("/proc/self/exe", g_argv);
    perror("app_launcher: re-exec failed");
    _exit(1);   /* the respawn loop starts a fresh launcher; the runtime file carries the choice */
}

static void activate_profile(const char *id) {
    if (profile_runtime_write(ARCA_PROFILE_RUNTIME_FILE, id) != 0)
        fprintf(stderr, "app_launcher: could not write %s\n", ARCA_PROFILE_RUNTIME_FILE);
    setenv("ARCA_PROFILE", id, 1);
}

/* The profile's own PIN, asked before it is activated: true when it has none or the PIN (or the admin password) was
 * accepted.  Cancel, a locked PIN and a failure all refuse: nothing activates without it. */
static bool profile_pin_passed(Launcher *l, const Profile *p) {
    ProfileConf c;
    if (profiles_conf_load(p->id, &c) != 0 || !c.pin[0]) return true;
    bool ok = pin_gate_ask(&l->fb, &l->touch, &l->gamepad, p->name, PIN_WHO_PROFILE, p->id) == PIN_GATE_OK;
    pointer_drain(&l->pointer);   /* the dialog read the button's release: our pointer must not keep it held */
    return ok;
}

/* A lone profile with a PIN: the picker has nothing to choose, so ask for the PIN on a plain screen, again after a
 * cancel or a lock, until it is right.  Activates and re-execs on success; returns only when asked to quit. */
static void run_lone_prompt(Launcher *l, const Profile *p) {
    bool prev_pressed = true;
    bool ask = true;
    while (!quit_flag) {
        if (ask) {
            ask = false;
            if (profile_pin_passed(l, p)) {
                LOG_INFO(&l->logger, "Profile unlocked: %s", p->id);
                activate_profile(p->id);
                reexec_launcher(l);
            }
            fb_clear(&l->fb, BG_COLOR);
            text_draw_centered(&l->fb, l->fb.width / 2, l->fb.height / 2 - 30, p->name, COLOR_WHITE, 3);
            text_draw_centered(&l->fb, l->fb.width / 2, l->fb.height / 2 + 20, "TAP TO ENTER THE PIN", COLOR_WHITE, 2);
            fb_swap(&l->fb);
            pointer_invalidate(&l->pointer);   /* the full frame lacks the arrow */
            prev_pressed = true;   /* the finger of the last tap must lift first */
        }
        touch_poll(&l->touch);
        TouchState ts = touch_get_state(&l->touch);
        gamepad_poll(&l->gamepad, &l->input, ts.x, ts.y, ts.pressed);
        gamepad_tick(&l->gamepad, get_time_ms());
        const ButtonState *b = l->input.buttons;
        /* A mouse click is a touch here too (pointer_update writes it into ts): a click asks for the PIN. */
        pointer_update(&l->pointer, &l->input, ts.pressed, b[BTN_ID_JUMP].pressed || b[BTN_ID_ACTION].pressed, &ts);
        if ((ts.pressed && !prev_pressed) || b[BTN_ID_JUMP].pressed || b[BTN_ID_ACTION].pressed) ask = true;
        prev_pressed = ts.pressed;
        pointer_paint(&l->pointer, &l->fb);
        usleep(FRAME_DELAY_ACTIVE_US);
    }
}

static void switch_profile(Launcher *l) {
    if (!profile_switch_allowed(&l->fb, &l->touch, &l->gamepad,
                                g_reg_ok ? profiles_find(&g_reg, arca_profile_id()) : NULL)) return;
    LOG_INFO(&l->logger, "Switching profile");
    profile_runtime_write(ARCA_PROFILE_RUNTIME_FILE, NULL);
    unsetenv("ARCA_PROFILE");
    reexec_launcher(l);
}

/* The picker's title, in one place, and the band under the screen top it occupies. */
static const char PICKER_TITLE[] = "WHO'S HERE?";
#define PICKER_TITLE_RESERVE 54
/* The picker's grid view; GRID_VIEW_LIST here makes it a list, nothing else in the picker changes. */
#define PICKER_VIEW GRID_VIEW_NORMAL

/* The picker's tile block (a fixed PROFILE_PICK_COLS x PROFILE_PICK_ROWS of the home grid's tile, centred for the
 * profiles present) and its touch state: the same widget and gesture the home grid uses. */
static IconGrid pgrid;
static IconGridTouch picker_touch;

/* Blocks until a tile is chosen, then activates it and re-execs (does not return); returns -1
 * only when asked to quit.  B and Esc do nothing here: there is nowhere to go back to. */
static int run_picker(Launcher *l) {
    int count = g_reg.count;
    icon_grid_layout_block(&pgrid, &l->fb, PICKER_TITLE_RESERVE, "picker", PICKER_VIEW, PROFILE_PICK_COLS, PROFILE_PICK_ROWS, count);
    int page0 = 0;
    uint32_t *icons[PROFILES_MAX] = { NULL };
    for (int i = 0; i < count; i++) {
        char p[64];
        snprintf(p, sizeof p, "/opt/arca/icons/profile_%02d.ppm", g_reg.p[i].avatar);
        icons[i] = icon_grid_load_icon(p);
    }
    ProfilePickFocus pf = { 0, 0 };
    bool prev_pressed = true;   /* a finger still down from the tap that brought us here must lift first */
    bool redraw = true;
    while (!quit_flag) {
        touch_poll(&l->touch);
        TouchState ts = touch_get_state(&l->touch);
        gamepad_poll(&l->gamepad, &l->input, ts.x, ts.y, ts.pressed);
        gamepad_tick(&l->gamepad, get_time_ms());
        {
            const ButtonState *kb = l->input.buttons;
            bool nav = kb[BTN_ID_UP].pressed || kb[BTN_ID_DOWN].pressed || kb[BTN_ID_LEFT].pressed ||
                       kb[BTN_ID_RIGHT].pressed || kb[BTN_ID_ACTION].pressed || kb[BTN_ID_JUMP].pressed;
            pointer_update(&l->pointer, &l->input, ts.pressed, nav, &ts);
        }
        int chosen = -1;
        /* a tap: the home grid's gesture (a swipe or sliding off the tile cancels) */
        if (ts.pressed && !prev_pressed && pf.shown) { pf.shown = 0; redraw = true; }
        {
            int hit = icon_grid_touch(&picker_touch, &pgrid, count, &page0, &ts, -1);
            if (hit >= 0 && hit < count) chosen = hit;
        }
        prev_pressed = ts.pressed;

        const ButtonState *b = l->input.buttons;
        int dir = icon_grid_focus_dir(btn_step(&b[BTN_ID_UP]), btn_step(&b[BTN_ID_DOWN]),
                                      btn_step(&b[BTN_ID_LEFT]), btn_step(&b[BTN_ID_RIGHT]));
        ProfilePickFocus old = pf;
        if (dir >= 0) {
            if (!pf.shown) { pf.shown = 1; if (pf.sel < 0 || pf.sel >= count) pf.sel = 0; }   /* the first key only shows the ring */
            else pf.sel = icon_grid_nav(&pgrid, count, pf.sel, (UiDir)dir,
                                        icon_grid_focus_dir(b[BTN_ID_UP].pressed, b[BTN_ID_DOWN].pressed,
                                                            b[BTN_ID_LEFT].pressed, b[BTN_ID_RIGHT].pressed) >= 0);
        }
        if (b[BTN_ID_JUMP].pressed || b[BTN_ID_ACTION].pressed) {
            int e = profile_pick_enter(&pf, count);
            if (e >= 0) chosen = e;
            else if (!pf.shown) { pf.shown = 1; }
        }
        if (pf.sel != old.sel || pf.shown != old.shown) redraw = true;

        if (chosen >= 0 && !profile_pin_passed(l, &g_reg.p[chosen])) {
            chosen = -1;            /* cancelled, locked or failed: back to the picker, nothing activates */
            prev_pressed = true;    /* the finger of the PIN screen's last tap must lift first */
            redraw = true;
        }
        if (chosen >= 0) {
            LOG_INFO(&l->logger, "Profile chosen: %s", g_reg.p[chosen].id);
            for (int i = 0; i < count; i++) free(icons[i]);
            activate_profile(g_reg.p[chosen].id);
            reexec_launcher(l);
        }
        if (redraw) {
            fb_clear(&l->fb, BG_COLOR);
            text_draw_centered(&l->fb, l->fb.width / 2, 30, PICKER_TITLE, COLOR_WHITE, 3);
            for (int i = 0; i < count; i++) {
                int x, y;
                icon_grid_tile_xy(&pgrid, i, &x, &y);
                icon_grid_draw_tile(&l->fb, &pgrid, x, y, g_reg.p[i].name, icons[i],
                                    icon_grid_letter_color(g_reg.p[i].name), false);
                if (pf.shown && pf.sel == i) icon_grid_draw_selection(&l->fb, &pgrid, x, y);
            }
            fb_swap(&l->fb);
            pointer_invalidate(&l->pointer);
            redraw = false;
        }
        pointer_paint(&l->pointer, &l->fb);
        usleep(FRAME_DELAY_ACTIVE_US);
    }
    for (int i = 0; i < count; i++) free(icons[i]);
    return -1;
}

/* The idle lock on the home screen (framebuffer.h fb_set_lock_handler) is the picker, or the lock screen for a restricted
 * profile (lock_decide.h): the launcher never shows the
 * apps' lock screen over itself.  Armed only while the home loop runs; any other screen just takes the wake. */

static void home_lock(Framebuffer *fb, long long dark_ms) {
    if (g_lock_home && !quit_flag && idle_lock_due(dark_ms)) {
        Launcher *l = g_lock_home;
        g_lock_home = NULL;
        /* A restricted profile gets the lock screen, never the picker: the picker would let the child pick any
         * profile without the parent gate.  SWITCH PROFILE there asks the parent and ends this process; the
         * respawn starts the launcher into the picker. */
        if (idle_lock_home_view() == LOCK_VIEW_SCREEN)
            idle_lock_run(fb, dark_ms);
        else
            run_picker(l);        /* re-execs on a choice; returns only when asked to quit */
        l->needs_redraw = true;
    }
}

/* An app's SWITCH PROFILE (idle_lock.c) cleared the runtime file; this process's $ARCA_PROFILE still names the old
 * profile.  The home restarts into the picker, a folder ends so the home sees it. */
static void recheck_profile(Launcher *l) {
    const char *cur = arca_profile_id();
    if (!cur) return;
    char line[16] = "";
    FILE *rf = fopen(ARCA_PROFILE_RUNTIME_FILE, "r");
    if (rf) { if (!fgets(line, sizeof line, rf)) line[0] = '\0'; fclose(rf); }
    const char *rid = arca_profile_pick(NULL, line);
    if (rid && strcmp(rid, cur) == 0) return;
    LOG_INFO(&l->logger, "Active profile cleared while an app ran");
    if (folder_title) { quit_flag = 1; return; }
    unsetenv("ARCA_PROFILE");
    reexec_launcher(l);
}

static void choose_power(Launcher *l, int idx) {
    modal_dialog_hide(&power_dialog);
    power_press = -1;
    if (idx == PWR_SHUTDOWN || idx == PWR_REBOOT)
        execute_power_action(l, idx);
    else if (idx >= 0 && idx == pwr_switch_idx) {
        switch_profile(l);
    } else if (idx == PWR_KEEP) {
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

/* START launches the tile, HIDE THIS adds its stem to grid_list, TILES... runs the
 * Control Panel's Apps page for this grid as a child; the last two rescan.  A shorter list
 * re-anchors the ring itself (IconGridFocus). */
static void choose_hide(Launcher *l, int btn, const char *fb_dev, const char *touch_dev) {
    modal_dialog_hide(&hide_dialog);
    hide_press = -1;
    int act = (btn >= 0 && btn < hide_dialog.button_count) ? hide_action[btn] : HD_CANCEL;
    if (act == HD_CANCEL) {
        return;
    }
    if (act == HD_MOVE) {
        move_tile = hide_tile;
        icon_grid_focus_land(&grid, &l->focus, &l->current_page, move_tile);
        l->focus.shown = true;
    } else if (act == HD_START) {
        icon_grid_focus_land(&grid, &l->focus, &l->current_page, hide_tile);
        launch_app(l, &l->apps[hide_tile].m, l->apps[hide_tile].stem, NULL, fb_dev, touch_dev);
    } else if (act == HD_SETTINGS) {
        /* Back to the grid after, unless the page's START asked for the tile: the run re-scans, so keep copies. */
        AppManifest tm = l->apps[hide_tile].m;
        char tstem[64];
        snprintf(tstem, sizeof tstem, "%s", l->apps[hide_tile].stem);
        if (launcher_settings_start(run_settings(l, &tm, tstem, fb_dev, touch_dev)))
            launch_app(l, &tm, tstem, NULL, fb_dev, touch_dev);
    } else if (act == HD_ADDHOME) {
        /* The Wine Cellar game's tile becomes a tile of the home grid (shortcut.h); the home rescans below. */
        int si = tile_set_visible_at(&tiles, hide_tile);
        char sstem[64];
        if (si < 0 || shortcut_write_wine(arca_plauncher_path("apps"), &tiles.t[si].m, tiles.dir, tiles.t[si].stem, sstem, sizeof sstem) != 0)
            LOG_ERROR(&l->logger, "could not add %s to the home grid", l->apps[hide_tile].m.name);
        else
            LOG_INFO(&l->logger, "Added to home: %s (%s)", l->apps[hide_tile].m.name, sstem);
    } else if (act == HD_REMOVE) {
        int si = tile_set_visible_at(&tiles, hide_tile);
        if (tile_set_remove_priv(&tiles, si) != 0) LOG_ERROR(&l->logger, "could not remove shortcut %s", l->apps[hide_tile].stem);
        else LOG_INFO(&l->logger, "Removed shortcut: %s", l->apps[hide_tile].stem);
        scan_apps(l);
    } else if (act == HD_APPS) {
        AppManifest cp;
        memset(&cp, 0, sizeof cp);
        snprintf(cp.name, sizeof cp.name, "%s", "Apps");
        snprintf(cp.exec_path, sizeof cp.exec_path, "%s", "/opt/games/control_panel");
        cp.args = ARG_FB_TOUCH;
        struct stat st;
        if (stat(cp.exec_path, &st) != 0 || !(st.st_mode & S_IXUSR)) {
            LOG_WARN(&l->logger, "Apps page not runnable: %s", cp.exec_path);
        } else {
            const char *const extra[] = { "apps", "--grid", apps_dir, grid_list, NULL };
            cp.privileged = false;   /* as for a mark: the Control Panel runs as the user */
            launch_app(l, &cp, "control_panel", extra, fb_dev, touch_dev);
        }
    } else {
        int si = tile_set_visible_at(&tiles, hide_tile);
        LOG_INFO(&l->logger, "Hid tile: %s", l->apps[hide_tile].stem);
        if (tile_set_hide(&tiles, si, true) != 0) {
            LOG_ERROR(&l->logger, "could not write %s", grid_list);
        }
        scan_apps(l);
    }
    l->needs_redraw = true;
}

/* The power dialog's rules: a touch acts on release over the button it went
 * down on, so the finger of the long press that opened it chooses nothing. */
static void handle_hide_dialog(Launcher *l, const TouchState *ts, const char *fb_dev, const char *touch_dev) {
    if (ts->pressed) {
        hide_press = dialog_button_at(&hide_dialog, ts->x, ts->y);
        if (hide_press < 0 && modal_dialog_tapped_outside(&hide_dialog, l->fb.width, l->fb.height, ts->x, ts->y))
            hide_press = -2;   /* went down outside: closes on release outside too (the long press's own finger never counts) */
    }
    if (ts->released && hide_press == -2) {
        hide_press = -1;
        if (modal_dialog_tapped_outside(&hide_dialog, l->fb.width, l->fb.height, ts->x, ts->y)) {
            choose_hide(l, -1, fb_dev, touch_dev);
            return;
        }
    }
    if (ts->released && hide_press >= 0) {
        int p = hide_press;
        hide_press = -1;
        if (dialog_button_at(&hide_dialog, ts->x, ts->y) == p) {
            choose_hide(l, p, fb_dev, touch_dev);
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
        choose_hide(l, -1, fb_dev, touch_dev);
    } else if (b[BTN_ID_JUMP].pressed || b[BTN_ID_ACTION].pressed) {
        choose_hide(l, hide_dialog.focus, fb_dev, touch_dev);
    }
}

/* Move mode (MOVE in the tile menu): the arrows (or pad D-pad) move the tile one place in
 * reading order, a row up or down; a tap on another tile moves it there; Enter, the pad's A, a
 * tap on the moved tile, Esc or B end it and write the whole order (app_order_*, temp + rename). */
static void end_move_mode(Launcher *l) {
    move_tile = -1;
    drag.armed = drag.active = false;
    if (tile_set_save_order(&tiles) != 0)
        LOG_ERROR(&l->logger, "could not write the order list beside %s", grid_list);
    l->needs_redraw = true;
}

static void move_tile_to(Launcher *l, int to) {
    if (!tile_set_move_visible(&tiles, move_tile, to)) return;
    app_order_move(l->apps, (size_t)l->app_count, sizeof l->apps[0], (size_t)move_tile, (size_t)to);
    move_tile = to;
    icon_grid_focus_land(&grid, &l->focus, &l->current_page, to);
    l->focus.shown = true;
    l->needs_redraw = true;
}

/* The drag of the framed tile (icon_grid_drag_*): a press on it arms the drag, a move past the
 * dead zone picks it up, holding it at a screen edge flips the page, the release drops it on the
 * tile under it, or changes nothing.  Returns true when it took this frame's touch. */
static bool handle_move_drag(Launcher *l, const TouchState *ts, uint32_t now) {
    if (ts->pressed) {
        drag.armed = drag.active = false;
        if (icon_grid_drag_slot(&grid, l->app_count, l->current_page, ts->x, ts->y) == move_tile) {
            int tx, ty;
            icon_grid_tile_xy(&grid, move_tile - l->current_page * grid.per_page, &tx, &ty);
            icon_grid_drag_press(&drag, ts->x, ts->y, tx, ty);
        }
    }
    if (!drag.armed) return false;
    bool was_active = drag.active;
    if (ts->released) {
        int r = icon_grid_drag_release(&drag, &grid, l->app_count, l->current_page, ts->x, ts->y);
        if (r == ICON_GRID_DRAG_TAP) {
            end_move_mode(l);
        } else {
            if (r >= 0 && r != move_tile) move_tile_to(l, r);
            icon_grid_focus_land(&grid, &l->focus, &l->current_page, move_tile);   /* back to its page */
            l->needs_redraw = true;
        }
        return true;
    }
    if (!ts->held) return true;
    icon_grid_drag_move(&drag, ts->x, ts->y);
    if (!drag.active) return true;
    if (!was_active) l->needs_redraw = true;   /* the tile leaves its slot */
    int flip = icon_grid_drag_edge(&drag, l->current_page, icon_grid_pages(&grid, l->app_count), now);
    if (flip) {
        l->current_page += flip;
        l->needs_redraw = true;
    } else {
        int tx, ty;
        drag_tile_pos(l, &tx, &ty);
        if (tx != drag_ox || ty != drag_oy) drag_moved = true;
    }
    return true;
}

static void handle_move_mode(Launcher *l, const TouchState *ts, uint32_t now) {
    if (handle_move_drag(l, ts, now)) return;
    int r = icon_grid_touch(&home_touch, &grid, l->app_count, &l->current_page, ts,
                            top_bar_grid_target(&l->bar.L, ts->x, ts->y));
    if (r == move_tile) {
        end_move_mode(l);
        return;
    }
    if (r >= 0 && r < l->app_count) move_tile_to(l, r);

    const ButtonState *b = l->input.buttons;
    int dir = icon_grid_focus_dir(btn_step(&b[BTN_ID_UP]), btn_step(&b[BTN_ID_DOWN]),
                                  btn_step(&b[BTN_ID_LEFT]), btn_step(&b[BTN_ID_RIGHT]));
    if (dir == UI_DIR_LEFT)       move_tile_to(l, grid_menu_move_to(move_tile, l->app_count, -1));
    else if (dir == UI_DIR_RIGHT) move_tile_to(l, grid_menu_move_to(move_tile, l->app_count, 1));
    else if (dir == UI_DIR_UP)    move_tile_to(l, grid_menu_move_to(move_tile, l->app_count, -grid.cols));
    else if (dir == UI_DIR_DOWN)  move_tile_to(l, grid_menu_move_to(move_tile, l->app_count, grid.cols));

    if (b[BTN_ID_JUMP].pressed || b[BTN_ID_ACTION].pressed || b[BTN_ID_BACK].pressed ||
        b[BTN_ID_PAUSE].pressed || b[BTN_ID_CANCEL].pressed)
        end_move_mode(l);
}

/* ════════════════════════════════════════════════════════════════════════ */
/*  Main                                                                   */
/* ════════════════════════════════════════════════════════════════════════ */

/* Graceful SIGTERM handling for clean shutdown from init script */
static void on_sigterm(int sig) { (void)sig; quit_flag = 1; }

/* A fresh image has no administrator chosen yet: the helper says so (users-status), and the Control Panel's first-boot
 * page asks.  Without the helper, or when it answers anything else, nothing is shown. */
static void first_boot_check(Launcher *l, const char *fb_dev, const char *touch_dev) {
    char out[160] = "";
    const char *const av[] = { "users-status", NULL };
    if (priv_run(av, NULL, 0, NULL, out, sizeof out) != 0 || !strstr(out, "firstboot=yes")) return;
    AppManifest app;
    memset(&app, 0, sizeof app);
    snprintf(app.name, sizeof app.name, "%s", "Users");
    snprintf(app.exec_path, sizeof app.exec_path, "%s", "/opt/games/control_panel");
    app.args = ARG_FB_TOUCH;
    struct stat st;
    if (stat(app.exec_path, &st) != 0 || !(st.st_mode & S_IXUSR)) return;
    const char *const extra[] = { "--first-boot", NULL };   /* the two-button dialog, not the whole Users page */
    launch_app(l, &app, "control_panel", extra, fb_dev, touch_dev);
    l->needs_redraw = true;
}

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
    snprintf(grid_list, sizeof grid_list, "%s", hidden_apps_default_path());   /* the home's list; a folder replaces it below */
    if (argc > 3) {
        if (argc != 6 || strcmp(argv[3], "--folder") != 0 || argv[4][0] != '/' || !argv[5][0]) {
            fprintf(stderr, "usage: app_launcher [FB [TOUCH [--folder DIR TITLE]]]\n");
            return 2;
        }
        apps_dir = argv[4];
        folder_title = argv[5];
        if ((size_t)snprintf(grid_list, sizeof grid_list, "%s/hidden_apps.list", apps_dir) >=
            sizeof grid_list) {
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

    g_lock_fd = lock_fd;
    g_argv = argv;

    /* Profiles (the home only; a folder inherits the home's choice through the environment).  With one profile it is
     * activated without a screen; with two or more and no valid active one the picker runs once the screen is up. */
    bool want_picker = false;
    const Profile *lone_ask = NULL;   /* the lone profile that has a PIN: asked for it before it is activated */
    if (!folder_title && profiles_load(&g_reg) == 0) {
        g_reg_ok = true;
        char rline[16] = "";
        FILE *rf = fopen(ARCA_PROFILE_RUNTIME_FILE, "r");
        if (rf) { if (!fgets(rline, sizeof rline, rf)) rline[0] = '\0'; fclose(rf); }
        const char *auto_id = NULL;
        ProfilePickMode pm = profile_pick_decide(&g_reg, getenv("ARCA_PROFILE"), rline, &auto_id);
        if (pm == PROFILE_PICK_AUTO) {
            ProfileConf lc;
            if (profiles_conf_load(auto_id, &lc) == 0 && profile_pick_auto_asks(pm, lc.pin)) {
                lone_ask = profiles_find(&g_reg, auto_id);   /* asked once the screen is up */
                pm = PROFILE_PICK_NONE;
            }
        }
        if (pm == PROFILE_PICK_AUTO) {
            activate_profile(auto_id);
            reexec_launcher(NULL);
        }
        want_picker = pm == PROFILE_PICK_SHOW;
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

    if (!folder_title) fb_set_lock_handler(home_lock);   /* a folder shows the apps' lock screen */
    power_dialog_setup(false);
    if (want_picker) run_picker(&launcher);   /* re-execs on a choice; returns only when asked to quit */
    if (lone_ask && !quit_flag) run_lone_prompt(&launcher, lone_ask);
    if (!quit_flag) first_boot_check(&launcher, fb_dev, touch_dev);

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
        if (!folder_title) g_lock_home = &launcher;   /* the home screen: a lock shows the picker */
        /* Save visual state for dirty detection */
        IconGridFocus old_sel = launcher.focus;
        int old_page     = launcher.current_page;
        int old_count    = launcher.app_count;
        bool old_dialog  = modal_dialog_is_active(&power_dialog);
        int  old_focus   = power_dialog.focus;
        bool old_notice  = modal_dialog_is_active(&notice_dialog);
        bool old_broken  = modal_dialog_is_active(&broken_dialog);
        int  old_broken_focus = broken_dialog.focus;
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
                if (!ack_revert_notice())
                    LOG_WARN(&launcher.logger, "could not delete the revert notice");
            if (!modal_dialog_is_active(&notice_dialog) && reboot_after_notice) {
                reboot_after_notice = false;
                execute_power_action(&launcher, PWR_REBOOT);
            }
            }
        } else if (modal_dialog_is_active(&broken_dialog)) {
            /* YES removes the pin (its manifest, and the icon it owns); NO, Back or Esc keeps it. */
            ModalDialogAction ra = modal_dialog_input(&broken_dialog, &launcher.input, 1);
            if (ra == MODAL_ACTION_NONE)
                ra = modal_dialog_update(&broken_dialog, ts.x, ts.y, ts.pressed, now);
            if (ra != MODAL_ACTION_NONE) {
                if ((int)ra == 0) {
                    int ti = tile_set_find(&tiles, broken_stem);
                    if (tile_set_remove_user(&tiles, ti) != 0) LOG_ERROR(&launcher.logger, "could not remove shortcut %s", broken_stem);
                    else LOG_INFO(&launcher.logger, "Removed shortcut: %s", broken_stem);
                    scan_apps(&launcher);
                }
                launcher.needs_redraw = true;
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
            handle_hide_dialog(&launcher, &ts, fb_dev, touch_dev);
        } else if (move_tile >= 0) {
            handle_move_mode(&launcher, &ts, now);
        } else {
            /* Touch first: a page it flips this frame is the page the focus
             * model then re-anchors the selection onto.  A mouse click is in
             * ts already (pointer_update above). */
            if (ts.pressed)
                LOG_DEBUG(&launcher.logger, "Touch: (%d, %d)", ts.x, ts.y);
            int result = handle_touch(&launcher, &ts);
            /* A tile held LONG_PRESS_MS opens the tile menu
             * (home and folder alike); a hold not over a tile stays a tap. */
            if (result == -1 && home_touch.gest.tile >= 0 && home_touch.gest.tile < launcher.app_count) {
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
                launch_app(&launcher, &launcher.apps[result].m, launcher.apps[result].stem, NULL, fb_dev, touch_dev);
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
                launch_app(&launcher, &launcher.apps[gp_result].m, launcher.apps[gp_result].stem, NULL, fb_dev, touch_dev);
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

        /* A KMS display whose modes or display settings changed: the same buffer
         * goes onto the connector, mode and rect they now name. */
        if (fb_kms_poll(&launcher.fb)) {
            LOG_INFO(&launcher.logger, "Display changed: applying the display settings");
            if (fb_kms_apply(&launcher.fb) == 0) {
                launcher.needs_redraw = true;
            }
        }

        /* Detect any visual state changes from input handling */
        if (modal_dialog_is_active(&bl_dialog) != old_bl || bl_dialog.focus != old_bl_focus ||
            modal_dialog_is_active(&notice_dialog) != old_notice ||
            modal_dialog_is_active(&broken_dialog) != old_broken || broken_dialog.focus != old_broken_focus ||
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
        } else if (drag.active && drag_moved && move_tile >= 0) {
            drag_follow(&launcher);   /* only the tile's old and new rectangles */
            drew_frame = true;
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
