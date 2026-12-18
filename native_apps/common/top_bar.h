/*
 * top_bar — the one bar across the top of the launcher and the Control Panel.
 *
 * Six sections, left to right, each optional but the info:
 *   [back]  [net]  [bt]  [message]  [      title      ]  [CPU chip]  [clock]  [power button]
 * The message is a tap target (the launcher's NOT CALIBRATED, which opens the
 * page that fixes it), and so are the network and Bluetooth marks; the CPU chip and the clock are
 * display only.  Games do not carry it: they are immersive.
 *
 * ⚠️ The bar starts at SCREEN_VISIBLE_TOP and DELIBERATELY reaches into the band
 * the digitizer cannot press.  Its buttons are full-bar-height hit targets, so
 * a finger on the touchable part of the bar counts, and text is centred in the
 * WHOLE bar so it never looks pushed down.  What keeps that honest on any unit
 * is top_bar_bottom(): the bar is tall enough that at least
 * TOP_BAR_MIN_TOUCH_H rows of it are pressable however large the per-unit
 * touch inset is.  Everything here is derived from SCREEN_VISIBLE_* and
 * SCREEN_SAFE_*, so it is right only after fb_init() AND touch_init(), and a
 * layout taken from it must be re-run after any fb_set_bezel().
 *
 * The geometry (top_bar_bottom, top_bar_compute, top_bar_hit) is pure and has a
 * host test; the drawing and the /proc reads are the callers' loop.
 */
#ifndef TOP_BAR_H
#define TOP_BAR_H

#include "framebuffer.h"
#include "common.h"
#include "ui_zone.h"
#include "icon_grid.h"
#include "control_panel/cpu_load.h"
#include <stdbool.h>
#include <stdint.h>

/* The bar is at least this tall, and at least this much of it is below
 * SCREEN_SAFE_TOP.  40 is the height of the buttons it replaces (BACK and the
 * power button were 40) and the repo's minimum comfortable touch target; 44 is the
 * old page bar.  Together they mean the Control Panel's content never starts
 * lower than it did under that bar, at any inset. */
#define TOP_BAR_MIN_H        fb_ui_pc(44)
#define TOP_BAR_MIN_TOUCH_H  fb_ui_pc(40)
#define TOP_BAR_BTN_W        fb_ui_pc(55)     /* back and power button: the width they always had */
#define TOP_BAR_PAD          fb_ui_pc(8)      /* inside a text target, and between sections */
#define TOP_BAR_RING_INSET   3      /* focus ring sits inside the target, clear of the screen edge */
#define TOP_BAR_RING_RADIUS  4      /* the bar's targets are near-square-cornered; the tile radius makes an oval */
/* back and power button are DRAWN this far inside their (full-bar-height, bezel-reaching)
 * hit target on every side, so they sit in the bar with a margin instead of
 * filling it edge to edge.  The hit target and the Button's geometry are unchanged;
 * larger than TOP_BAR_RING_INSET so the focus ring still encloses the drawn button. */
#define TOP_BAR_BTN_INSET    fb_ui_pc(6)
#define TOP_BAR_NET_W        fb_ui_pc(48)     /* the network mark's hit target */
#define TOP_BAR_BT_W         fb_ui_pc(40)     /* the Bluetooth mark's hit target */
#define TOP_BAR_AUDIO_W      fb_ui_pc(40)     /* the speaker mark's hit target */

/* The row the bar ends on (exclusive: the 1 px rule is drawn ON it).  The larger
 * of "44 px tall" and "TOP_BAR_MIN_TOUCH_H rows below the touchable edge". */
int top_bar_bottom(int visible_top, int safe_top);

#define TOP_BAR_BOTTOM       top_bar_bottom(SCREEN_VISIBLE_TOP, SCREEN_SAFE_TOP)
/* What an icon grid reserves under SCREEN_SAFE_TOP (icon_grid_layout's
 * top_reserve): the bar's touchable part, its rule, and a gap to the tiles. */
#define TOP_BAR_GRID_GAP     fb_ui_pc(8)
#define TOP_BAR_GRID_RESERVE (TOP_BAR_BOTTOM - SCREEN_SAFE_TOP + TOP_BAR_GRID_GAP)

/* A mark is TB_MARK(i), i its index in TopBar.marks; the launcher and CP table (top_marks.h)
 * keeps the old names on its first three. */
typedef enum { TB_NONE = 0, TB_BACK, TB_MSG, TB_POWER, TB_MARK0, TB_NET = TB_MARK0, TB_BT, TB_CPU, TB_AUDIO } TbHit;
#define TB_MARKS_MAX 6
#define TB_MARK(i)   ((TbHit)(TB_MARK0 + (i)))
typedef struct { int x, w; } TbSpan;            /* w == 0: not there */

/* The network mark: a wired glyph or the Wi-Fi fan (TopBar.net_lit of its four
 * parts lit); _OFF draws it dim with a cross.  NONE: no mark. */
typedef enum {
    TB_NET_NONE = 0, TB_NET_WIRED_OFF, TB_NET_WIRED_ON,
    TB_NET_WIFI_OFF, TB_NET_WIFI_SEARCH, TB_NET_WIFI_ON
} TbNet;

/* The Bluetooth mark: the rune dim (adapter off), plain (on) or lit (a link up).  NONE: no mark. */
typedef enum { TB_BT_NONE = 0, TB_BT_OFF, TB_BT_ON, TB_BT_CONNECTED } TbBt;

/* The speaker mark (audio_mark.h): NONE = no mark; NOHW grey; MUTE a red cross; W1..W3 the level's waves. */
typedef enum { TB_AUDIO_NONE = 0, TB_AUDIO_NOHW, TB_AUDIO_MUTE, TB_AUDIO_W1, TB_AUDIO_W2, TB_AUDIO_W3 } TbAudio;

/* Where each section sits.  Rows are common: top .. bottom for every target. */
typedef struct {
    int    left, right;       /* what the bar fills: the visible width */
    int    top, bottom, h;    /* h = bottom - top; the rule is row `bottom` */
    TbSpan back, power;        /* hit targets, flush with the touchable edges */
    TbSpan mark[TB_MARKS_MAX];  /* TopBar.marks[i]: where it is drawn; w 0 = hidden or none */
    unsigned tap;             /* bit i: mark i is a hit target (its table entry has a page) */
    TbSpan msg;               /* hit target; its text starts at x + TOP_BAR_PAD */
    int    msg_chars;         /* characters of the message drawn; -1 = all */
    TbSpan info;              /* the right-hand text (the clock); display only */
    int    title_x, title_w;  /* the drawn text; title_scale 0 = not drawn */
    int    title_scale;
    int    title_chars;       /* characters kept before "..", -1 = all */
} TopBarLayout;

/* The screen the layout is taken against (SCREEN_* macros in production). */
typedef struct {
    int vis_left, vis_right;      /* the bar's fill */
    int safe_left, safe_right;    /* the pressable horizontal extent */
    int top, bottom;
} TbExtents;

/* One mark of the bar.  top_bar.c reads the first four (lays out, hit-tests, draws, gives
 * a focus stop to every mark whose shown() is true); the rest are top_marks.c's.
 * Left marks follow back, in table order; right marks sit left of the clock, the first
 * nearest it, and are repainted with it (top_bar_info_redraw). */
struct TopBar;
typedef struct TbMark {
    bool  right;
    int  (*width)(void);                           /* the hit target's width */
    bool (*shown)(const struct TopBar *t);
    void (*draw)(Framebuffer *fb, const struct TopBar *t, TbSpan s, int top, int h);
    const char *key;  bool def;                    /* its show/hide switch (config) and default */
    void (*open)(struct TopBar *t);                /* switch on: start sampling */
    bool (*tick)(struct TopBar *t, uint32_t now);  /* true: its TopBar state changed; NULL = rides the info */
    void (*close)(struct TopBar *t);               /* switch off: stop, hide */
    const char *(*page)(const struct TopBar *t);   /* Control Panel page a tap or Enter opens; the function NULL = display only: no hit target, no focus stop */
} TbMark;
/* The glyph drawers the table uses (pixels as before the table). */
void top_bar_draw_net(Framebuffer *fb, const struct TopBar *t, TbSpan s, int top, int h);
void top_bar_draw_bt(Framebuffer *fb, const struct TopBar *t, TbSpan s, int top, int h);
void top_bar_draw_cpu(Framebuffer *fb, const struct TopBar *t, TbSpan s, int top, int h);
int  top_bar_cpu_chip_w(void);

typedef struct TopBar {
    /* content: the caller sets these whenever they change */
    const TbMark *marks;          /* NULL = no marks (every app but the launcher and CP) */
    int           n_marks;
    const char *title;            /* centred; NULL = none */
    uint32_t    title_color;
    int         title_scale;      /* largest scale tried (3, 2 or 1); 0 = 3 */
    bool        title_cut;        /* may be cut with ".." (a status line); else dropped */
    int         title_extra;      /* pixels kept free after the title (a drop-down arrow, common/top_pick.h); 0 = none */
    const char *message;          /* tap target, left of the title; NULL = none */
    uint32_t    message_color;
    const char *right;            /* display only; set by top_bar_info_sample */
    bool        has_back, has_power;
    TbNet       net;              /* TB_NET_NONE = no mark */
    int         net_lit;          /* Wi-Fi parts lit, 1..4 */
    TbBt        bt;               /* TB_BT_NONE = no mark */
    TbAudio     audio;            /* TB_AUDIO_NONE = no mark */
    bool        audio_bt;         /* the waves are blue: the output is a Bluetooth sink */
    bool        cpu_on;          /* the topbar_cpu switch: draw the chip and read /proc/stat; off by default */
    int         cpu_pct;          /* the chip's number: live percent, -1 = no sample (set by top_bar_info_sample) */
    int         cpu_s256;         /* the smoothed percent x 256, which picks the chip's colour */
    bool        cpu_seeded;

    /* derived */
    TopBarLayout L;
    TopBarLayout drawn;           /* the layout of the last top_bar_draw / info repaint: what is on the panel, which a later top_bar_layout() (hit-testing) must not overwrite */
    Button       back, power;      /* geometry follows L; drive with button_update */
    char         right_buf[24];
    CpuSnap      cpu_prev;
    uint32_t     info_next_ms;
    TbHit        press;           /* the target a finger went down on (top_bar_touch) */
} TopBar;

/* Zero the bar; back/power as asked.  Buttons get their look here. */
void top_bar_init(TopBar *t, bool has_back, bool has_power);

/* Pure: lay the sections out against `e`.  A title that cannot fit at its
 * largest scale tries smaller ones, then is cut with ".." and, with no room for
 * even three characters, is not drawn. */
void top_bar_compute(TopBarLayout *L, const TopBar *t, const TbExtents *e);

/* top_bar_compute() against the live screen; also moves back/power. */
void top_bar_layout(TopBar *t);

/* What a point lands on.  Any row top..bottom-1, including the part above
 * SCREEN_SAFE_TOP that no finger can reach. */
TbHit top_bar_hit(const TopBarLayout *L, int x, int y);

/* Paint the bar (lays out first).  The focus ring is top_bar_draw_focus(). */
void top_bar_draw(Framebuffer *fb, TopBar *t);

/* The ring rect for a target, inset so the ring stays inside the screen. */
UiRect top_bar_ring_rect(const TopBarLayout *L, TbHit which);

/* The keyboard-focus ring on one target (TB_BACK, TB_NET, TB_BT, TB_MSG or TB_POWER) in the
 * bar's own corner radius; nothing for TB_NONE or a target the bar lacks.
 * The one drawer: callers pick the target, never the look. */
void top_bar_draw_focus(Framebuffer *fb, const TopBarLayout *L, TbHit which);

/* The rectangle a back/power button is drawn in: its hit target inset by
 * TOP_BAR_BTN_INSET on every side (pure; `which` is TB_BACK or TB_POWER, else
 * all zero).  top_bar_hit() still answers for the whole target. */
UiRect top_bar_button_draw_rect(const TopBarLayout *L, TbHit which);

/* Print one receipt line saying how much of the bar is pressable. */
void top_bar_receipt(const TopBar *t, const char *tag);

/* The right-hand text, the clock "14:05" (or "2:05 PM", per config_clock_24h(), re-read each sample), and the CPU chip beside it.  top_bar_info_due() is true once a
 * second (and on the first call); top_bar_info_sample() then reads the clock (and /proc, only with cpu_on) and
 * says whether the text or the chip changed — redraw only on true. */
bool top_bar_info_due(TopBar *t, uint32_t now_ms);
bool top_bar_info_sample(TopBar *t);
/* After top_bar_info_sample() said the text changed, on a bar that is already drawn:
 * repaint only the old and new text span into the drawing buffer and return true with
 * *r the rectangle to present (fb_swap_rect), so the back buffer stays the whole frame
 * and the next fb_swap() shows no old text.  False, nothing drawn, when the change
 * moves another section (title, message, buttons) or the bar was never drawn: draw the
 * whole frame instead.  The caller must know nothing covers the bar (a dialog, a popup). */
bool top_bar_info_redraw(Framebuffer *fb, TopBar *t, UiRect *r);
/* top_bar_info_redraw() then fb_swap_rect() of that rectangle: the whole "only the text changed" step.
 * True = done (the rectangle is in *r when r is not NULL; an app that paints a mouse pointer must
 * pointer_invalidate + pointer_paint afterwards).  False = nothing was drawn: draw the full frame.
 * The caller decides first that nothing covers the bar (a dialog, a popup, a drop-down). */
bool top_bar_info_present(Framebuffer *fb, TopBar *t, UiRect *r);
/* top_bar_info_present() for mark i (TopBar.marks), after its state changed;
 * `ring`: its focus ring is up.  False, nothing drawn: draw the full frame. */
bool top_bar_mark_present(Framebuffer *fb, TopBar *t, int i, bool ring);

/* ── What every app with this bar repeats ────────────────────────────────────
 * Touch: a press and its release on the SAME target act.  top_bar_press_step()
 * is the pure rule (press = where the finger went down, kept in *press); it
 * returns the target to act on at a release over the one pressed (TB_BACK,
 * TB_NET, TB_MSG or TB_POWER), else TB_NONE, and clears.  A quick tap delivers press and
 * release in one call and works.  top_bar_touch() keeps *press in TopBar.press
 * and uses the live layout; call it once per frame with that frame's TouchState. */
TbHit top_bar_press_step(TbHit *press, const TopBarLayout *L, bool pressed, bool released, int x, int y);
TbHit top_bar_touch(TopBar *t, const TouchState *ts);
/* The once-a-second info refresh: top_bar_info_due() then top_bar_info_sample();
 * true when the right-hand text changed (redraw, or top_bar_info_present). */
bool top_bar_tick(TopBar *t, uint32_t now_ms);
/* Add a target as a button of a ui_zone, by its ring rect, under the caller's `id`.
 * False, nothing added, for a target the bar lacks (no back/power/message/mark) or a full zone. */
bool top_bar_zone_add(UiZone *z, const TopBar *t, TbHit which, int id);
/* The bar's back (id 0) and power button (id 1), as the screens with both use them. */
void top_bar_zone_add_bar(UiZone *z, const TopBar *t);
/* The point's target in the icon grid's terms: ICON_GRID_NAV_BACK, _POWER, _MSG, ICON_GRID_NAV_MARK(i), or -1 (icon_grid_touch). */
int  top_bar_grid_target(const TopBarLayout *L, int x, int y);
/* Make the next top_bar_info_due() true (after a child process returned). */
void top_bar_info_invalidate(TopBar *t);

#endif
