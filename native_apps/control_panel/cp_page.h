/* cp_page.h — the one interface a control_panel page implements.
 *
 * A page is a compiled-in applet: one module, one const CpPage, one row in
 * control_panel.c's home grid naming it.  control_panel.c holds no per-page
 * code — it opens a page from its tile, draws its title bar (BACK and the
 * page's name), and dispatches layout, draw, input and full-screen runs
 * through this struct.  The page owns its state, its widgets and its layout,
 * in the content rectangle cp_ui.h defines, drawn with cp_ui.h's helpers.
 *
 * Adding a page: a new .c exposing a const CpPage, its extern below, a row in
 * home_pages[], and the file on control_panel's line in build-and-deploy.sh.
 */
#ifndef CP_PAGE_H
#define CP_PAGE_H

#include "../common/framebuffer.h"
#include "../common/touch_input.h"
#include "../common/config.h"
#include "../common/ui_focus.h"
#include "../common/gamepad.h"
#include "../common/pointer.h"
#include "../common/top_pick.h"
#include "../common/list_view.h"
#include "../common/tile_set.h"
#include "../common/priv_ui.h"
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef enum {
    CP_PAGE_IDLE,        /* nothing visible changed */
    CP_PAGE_REDRAW,      /* something visible changed: repaint the page */
    CP_PAGE_FULLSCREEN   /* input() queued a full-screen run: call run_fullscreen */
} CpPageResult;

typedef struct CpPage {
    const char *name;   /* home tile label AND page title — one name */
    const char *icon;   /* basename under /opt/arca/icons/, no .ppm; NULL = letter tile */

    /* Once at startup, from the control panel's loaded Config. */
    void (*load)(const Config *cfg);

    /* Lay out from CONTENT_* / SCREEN_SAFE_* and print the page's
     * "control_panel: <page> stack ..." receipt.  Called from rebuild_ui(),
     * i.e. again whenever the logical screen changes. */
    void (*layout)(void);

    void (*enter)(void);                      /* optional (NULL) */
    void (*leave)(void);                      /* optional (NULL) */

    void (*draw)(Framebuffer *fb);

    /* cfg is the control panel's in-memory Config; a page that writes keys
     * keeps it in step, so a later whole-file save elsewhere cannot put back a
     * value the page replaced. */
    CpPageResult (*input)(Config *cfg, int tx, int ty, bool touching, uint32_t now);

    /* Optional.  Blocking, full-screen: runs whatever input() queued and cleans
     * up its own hardware.  The caller only drains touch and repaints after. */
    void (*run_fullscreen)(Framebuffer *fb, TouchInput *touch);

    /* Optional.  cp_reset_all_defaults() (below) calls it on every page,
     * AFTER config_clear(cfg). */
    void (*reset_defaults)(Config *cfg);

    /* CP_NEED_* (cp_caps.h): capabilities the page needs; the home grid omits it
     * when one is absent.  0 = always shown. */
    unsigned needs;

    /* Optional.  Asked once per main-loop iteration while the page is open:
     * true while it holds something input() must service at the active frame
     * rate (an open audio stream, which FRAME_DELAY_IDLE_US would starve), and
     * the loop then sleeps FRAME_DELAY_ACTIVE_US.  It reports live state —
     * never a constant true, which would spin a static page at full rate. */
    bool (*busy)(void);

    /* Optional.  Keyboard/pad focus: writes the rects of the widgets that take
     * a tap RIGHT NOW (enabled and drawn — an overlay's buttons only while it
     * is up) into out, at most max, and returns the count.  Asked fresh each
     * frame after input(), computed from the same values the page's hit-test
     * uses (button_rect / toggle_hit_rect), never from a cached copy.
     * Activation is a synthetic tap at the rect's centre through input(), so a
     * page needs no other keyboard code.  NULL = nothing to focus. */
    int (*focusables)(UiRect *out, int max);

    /* Optional.  Keyboard/pad LEFT/RIGHT on a widget that steps rather than
     * being stepped past (a Cycler): asked BEFORE the ring moves, only while
     * the ring is shown on one of the page's focusables.  idx is that
     * widget's index in the list focusables() wrote THIS frame (the panel's
     * own BACK is not counted); dir is -1 for LEFT, +1 for RIGHT — a
     * cycler_step() dir.  Return true when the page consumed it (stepped the
     * widget, kept cfg in step as input() does): the ring stays and the page
     * is repainted.  false = the ring moves as usual.  UP/DOWN never come
     * here.  NULL = arrows only ever move the ring. */
    bool (*focus_nudge)(Config *cfg, int idx, int dir);

    /* Optional.  For a page whose focusables() contain a ListView's rect
     * (lv.rect) as ONE entry: returns that list and writes into *idx the
     * entry's index in focusables()'s output this frame (the panel's own BACK
     * is not counted).  While the ring is on that entry the list owns the
     * arrows: UP/DOWN move its cursor and scroll it, and the page reads them
     * through cp_list_keys() in lv_input().  UP on the first row and DOWN on
     * the last still move the ring, so the arrow leaves the list.  Enter acts
     * as lv_input's LV_EV_ACTIVATE, never as a synthetic centre tap.  The
     * panel sets the list's active/ring_hidden look.  NULL = no scrolling
     * list.  Return NULL while the list is not among the focusables. */
    ListView *(*list)(int *idx);

    /* Optional.  Where the page's second body pane starts (an index into focusables()'s output; -1 or
     * NULL: one body pane).  Tab / RB then cycle bar, the widgets before it, the widgets from it on (cp_pane.h). */
    int (*pane_split)(void);

    /* Optional.  The page's title is a drop-down (common/top_pick.h): returns
     * its TopPick and writes the title to show into *title (the current
     * choice) — also setting the pick's sel to that choice, which the popup
     * opens on.  The panel then draws the title with the arrow, makes the
     * header a pad focus target, routes the header tap / Shift and the popup's
     * input, and draws the popup over the page.  The page reads the pick with
     * tp_take() in input().  The panel closes the popup when the page is left
     * (leave()).  NULL = a plain title. */
    TopPick *(*header)(const char **title);

    /* Optional.  The page holds an in-page drop-down (top_pick.h, a field anchor): returns its TopPick, or NULL.  The
     * page opens it from input() (tp_field_open); while it is up the panel routes ALL input to it, draws it over the
     * page and calls input() once with no touch when it closes, so the page reads the pick with tp_take().  The
     * panel closes nothing: the page does, in leave().  NULL = none. */
    TopPick *(*field)(void);

    /* Optional.  The page holds a sub-view (a second screen or an overlay with
     * its own CANCEL/DONE): the ONE hook the title bar's BACK, Esc and the
     * pad's B ask before leaving the page.  If a sub-view is open, close it
     * exactly as its own CANCEL (or DONE, when that only keeps what is already
     * edited) would, one level up, and return true; the panel repaints and
     * stays on the page.  Return false when the page is at its own top: the
     * panel then goes home.  NULL = the page has no sub-view. */
    bool (*back)(void);

    /* Optional.  True while the page holds a modal the user cannot walk away
     * from (a download that must be cancelled, not abandoned).  While it
     * returns true the panel does not leave the page by any route: the title
     * bar (BACK and the marks) takes no input and no ring, Esc/Start/Select/B
     * call back() instead of going home (when back is NULL they do nothing),
     * and the pad's ring and Enter reach only the page's focusables().  The
     * page draws its own modal in draw(); the panel draws the bar before the
     * page, so the modal's dimming overlay covers it.  Asked every frame:
     * cheap, live state, never a constant true.  NULL = never locked. */
    bool (*locked)(void);
} CpPage;

extern const CpPage cp_led_page;       /* led_page.c */
extern const CpPage cp_monitor_page;   /* monitor_page.c */
extern const CpPage cp_log_page;       /* log_page.c */
extern const CpPage cp_info_page;      /* info_page.c */
extern const CpPage cp_network_page;   /* network_page.c */
extern const CpPage cp_ssh_page;       /* ssh_page.c */
extern const CpPage cp_users_page;     /* users_page.c */
extern const CpPage cp_profiles_page;  /* profiles_page.c */
extern const CpPage cp_usb_page;       /* usb_page.c */
extern const CpPage cp_input_page;     /* input_page.c */
extern const CpPage cp_audio_page;     /* audio_page.c */
extern const CpPage cp_display_page;   /* display_page.c */
extern const CpPage cp_bluetooth_page; /* bluetooth_page.c */
extern const CpPage cp_system_page;    /* system_page.c */
extern const CpPage cp_backup_page;    /* backup_page.c */
extern const CpPage cp_wifi_page;      /* wifi_page.c */
void cp_apps_set_grid(const char *dir, const char *list);   /* apps_page.c: the grid it edits */
void cp_winadd_set(const char *dir);   /* winadd_page.c: the lab directory for --wine-add */
void cp_users_first_boot(void);        /* users_page.c: show the first-boot dialog instead of the Users page (--first-boot) */
void cp_winset_set(const char *apps_dir, const char *tile);   /* winset_page.c: the apps dir and tile stem for --game-settings */
void cp_quit(void);                    /* control_panel.c: leave the process (the caller resumes) */
void cp_quit_code(int code);           /* control_panel.c: leave the process with this exit status (winset_page.c START) */
extern const CpPage cp_apps_page;      /* apps_page.c */
extern const CpPage cp_cpset_page;     /* apps_page.c: CONTROL PANEL SETTINGS, the Apps page on the Control Panel home tiles */

/* The Control Panel home tiles (the CpPage table in control_panel.c) and where their lists live; the
 * directory is created on the first save (hidden_apps / grid_view saves do not create it). */
/* The Control Panel home tiles' lists: the launcher directory of the user's home, a folder of their own (the home grid keeps its lists beside it). */
#define CP_TILES_DIR  arca_plauncher_path("cp_tiles")
#define CP_TILES_LIST arca_plauncher_path("cp_tiles/hidden_apps.list")
/* Implemented in control_panel.c: fills s (already tile_set_init-ed with CP_TILES_LIST) with
 * tile_set_add_table over the board's home pages, keep = the cp_cpset_page tile. */
void cp_home_tiles(TileSet *s);
extern const CpPage cp_update_page;    /* update_page.c */
extern const CpPage cp_customization_page; /* customization_page.c */
extern const CpPage cp_mirror_page;    /* mirror_page.c */
extern const CpPage cp_winlab_page;    /* winlab_page.c */
extern const CpPage cp_winadd_page;    /* winadd_page.c: opened by --wine-add only, not in home_pages[] */
extern const CpPage cp_winset_page;    /* winset_page.c: opened by --game-settings only, not in home_pages[] */

/* False only when the updater says this board cannot run the Windows-programs
 * component (board=unsupported); an old or silent updater counts as true, the
 * page then says it is not available.  Asked once, the answer kept: the board
 * does not change while the panel runs.  Implemented in winlab_page.c. */
bool cp_winlab_supported(void);

/* The unit's first up, non-loopback, non-link-local IPv4 address in dotted
 * form: true, or false with out empty.  The one reader, in ssh_page.c, for the
 * pages that show where to reach the unit. */
bool cp_local_ipv4(char *out, size_t cap);

/* The Audio page's OUT setting, for another page that offers a shortcut to it
 * (the Bluetooth page's USE FOR AUDIO).  One writer: cp_audio_set_output()
 * goes through audio_page.c's own persist, so the Audio page's on-screen
 * choice, the in-memory Config and the file stay one value.  choice is an
 * AudioOutChoice (common/audio_out.h); cp_audio_output() is the SAVED one.
 * bt_addr is the preferred headset (config audio_bt_addr), in force under
 * BLUETOOTH and AUTO and kept across OUT changes; a malformed or empty address
 * is saved as "" (unpinned).  cp_audio_bt_addr() is the SAVED pin. */
int         cp_audio_output(void);
const char *cp_audio_bt_addr(void);
void        cp_audio_set_output(Config *cfg, int choice, const char *bt_addr);

/* Implemented in control_panel.c, for pages. */

/* The panel's one GamepadManager (common/gamepad.h): opened at startup,
 * polled and rescanned by the main loop.  For a page that reads or changes
 * the player slots (the Input page's PLAYERS rows); a page never inits,
 * polls or closes it. */
GamepadManager *cp_gamepad(void);

/* The panel's one mouse arrow (common/pointer.h), for a full-screen test that
 * runs its own loop and so must keep the arrow drawn and fed itself. */
Pointer *cp_pointer(void);

/* The pad's keys for the page's ListView this frame, or NULL while the ring is
 * not on the list (CpPage.list).  A page passes it straight to lv_input(); NULL
 * means a touch-only frame.  JUMP is folded into ACTION and an UP/DOWN that
 * leaves the list at its first/last row is withheld (cp_list_nav.h). */
const InputState *cp_list_keys(void);

/* Posts msg on the page's status line — it takes the title bar's place for a
 * few seconds, green when ok, orange when not.  The panel repaints for it and
 * once more when it expires; the page need not return CP_PAGE_REDRAW for it. */
void cp_status(const char *msg, bool ok);

/* config_save() for a page that persists a system key (wifi, screen mirror, display): false, with the reason on the
 * status line, when it could not be written.  The admin password is asked for once per page visit. */
bool cp_config_save(const Config *cfg);

/* Like cp_status(), but for a RESULT the operator must not miss: it stays in
 * the title bar until the page posts another message, the bar is tapped (not
 * on BACK), or the page is left (BACK or another view clears every message). */
void cp_status_keep(const char *msg, bool ok);

/* Runs one privileged-helper verb (words in argv, NULL-terminated; stdin data and stdout capture optional),
 * asking for the admin password on the keyboard when it is needed.  On any failure it posts the reason with
 * cp_status() (nothing for a cancel) and returns false; true = exit 0. */
bool cp_priv(const char *const argv[], const void *in, size_t in_len, char *out, size_t out_cap);

/* Streaming form of cp_priv, see control_panel.c: in_fd / out_fd are the verb's stdin / stdout, nothing is posted.
 * known_pw: a password frame the page already verified (NULL = none), tried before any prompt. */
PrivState cp_priv_fds(const char *const argv[], int in_fd, int out_fd, const char *known_pw);

/* Saves the touch calibration through the helper (calib-save), which keeps the previous file as .bakN. */
bool cp_save_calibration(TouchInput *touch);

/* Asks before doing something: the panel's one confirmation dialog, ok_text
 * and CANCEL side by side, drawn
 * over the whole screen.  While it is up it takes all input — the title bar's
 * BACK and the page's input() included.  OK calls on_ok with the panel's
 * Config and repaints the page; CANCEL does nothing.  Returns at once: call it
 * from input() and return CP_PAGE_IDLE, the dialog appearing repaints.
 * Common's ModalDialog fixes the box at 420x200 px, which fits the 421 px
 * portrait width; title is scale 3 (at most 22 characters to fit), message
 * scale 2 (at most 33 a line), and a '\n' in message starts a second line. */
typedef void (*CpConfirmFn)(Config *cfg);
void cp_confirm(const char *title, const char *message, const char *ok_text,
                CpConfirmFn on_ok);

/* Asks a question with 2..4 answers: the same dialog, one button per label
 * (side by side for two, a column for three or four; `button_w` px wide in a
 * column, 0 = 200), colours from `colors` (NULL = blue), the ring starting on
 * `focus`.  A press calls on_pick(cfg, index); Esc, B or the bar's BACK closes it
 * with no call.  Returns at once, like cp_confirm(). */
typedef void (*CpChoiceFn)(Config *cfg, int choice);
void cp_choice(const char *title, const char *message, int n, const char *const labels[],
               const uint32_t colors[], int button_w, int focus, CpChoiceFn on_pick);

/* Opens another page from a dialog callback (never from input()); BACK from
 * it returns to the page that asked, not to the home grid.  Any other way of
 * leaving it (the title drop-down, a home tile) forgets the return. */
void cp_goto_page(const CpPage *page);

/* Tells the user something and waits for OK: the confirmation dialog's box with
 * a single OK button (no CANCEL), same input rules.  message is word-wrapped at
 * 33 characters and holds at most 127. */
void cp_notice(const char *title, const char *message);

/* The touch geometry tools, for a page's run_fullscreen().  CALIBRATE is the
 * full wizard (interior fit, reach, edges), EDGES its screen-edge steps alone,
 * DIAGNOSTIC hands the screen to /opt/games/touch_raw until it exits.  The
 * wizard is landscape-only: in portrait it says so for 3 s and changes
 * nothing.  Blocking.  Afterwards calibration and bezel are whatever the
 * device now holds, the outcome is posted with cp_status(), and every page is
 * laid out again (its layout() runs) because the logical screen may have
 * changed size. */
enum { CP_TOUCH_CALIBRATE, CP_TOUCH_EDGES, CP_TOUCH_DIAGNOSTIC };
void cp_run_touch_tool(Framebuffer *fb, TouchInput *touch, int mode);

/* Puts /etc/touch_calibration.conf back to the hardware range and the default
 * edges (after a backup beside it), applies that, posts the outcome with
 * cp_status() — saving needs root — and lays every page out again.  For a
 * cp_confirm() on_ok. */
void cp_reset_touch_geometry(void);

/* The global RESET DEFAULTS, pressed on the Information page.  First copies
 * the config file to a timestamped "<path>.bak-YYYYmmdd-HHMMSS" beside it; if
 * that copy fails nothing is reset and -1 comes back.  Otherwise it clears
 * cfg, calls every page's reset_defaults (the Display page's re-applies the
 * backlight), saves the cleared file and returns 0.  Either way msg (len bytes) gets
 * the line to show: "BACKUP: <path>", a note when there was no file to copy
 * (nothing to lose, so it resets), or "RESET FAILED: BACKUP <reason>".
 * /etc/touch_calibration.conf is not touched. */
int cp_reset_all_defaults(Config *cfg, char *msg, size_t len);

#endif
