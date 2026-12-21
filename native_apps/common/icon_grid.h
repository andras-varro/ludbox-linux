/*
 * icon_grid — the paged grid of icon tiles, shared by app_launcher and control_panel.
 *
 * One implementation of the layout, the tile, the page dots/chevrons and the hit-test,
 * so the launcher and any settings home screen cannot drift apart. The caller owns
 * its item list and its selection; this module only knows how many items a page
 * holds and where tile N of a page sits.
 *
 * Paging, not scrolling: 3x2 tiles per page in landscape, 2x3 in portrait. A tap in
 * the 50 px band inside either SCREEN_SAFE_* edge flips the page.
 *
 * Layout must be (re)computed after fb_init() AND touch_init() — the tiles are
 * hit-tested, so they live in SCREEN_SAFE_*, which is only right once the touch
 * inset is published — and again after any fb_set_bezel() or bpp change.
 */
#ifndef ICON_GRID_H
#define ICON_GRID_H

#include "framebuffer.h"
#include "ui_focus.h"
#include "touch_input.h"
#include "grid_view.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ICON_GRID_ICON_SIZE 96      /* icons are drawn at exactly this size */
#define ICON_GRID_RING_RADIUS 12    /* a tile's corner radius, and its focus ring's */

typedef struct {
    int cols, rows, per_page;
    int tile_w, tile_h;
    int content_w, content_h;       /* the tile block, gaps included */
    int left, top;                  /* its top-left corner */
    int gap_x, gap_y;               /* between tiles (the view's) */
    int icon_px;                    /* the icon edge the view draws: 96, 48 or 36 */
    GridView view;                  /* normal, small icons or list (grid_view.h) */
    int area_top, area_h;           /* the band the block is placed in (under the reserve, above the dots) */
} IconGrid;

/* Derive the grid from the screen's current orientation and safe rectangle.
 * `top_reserve` is the band under SCREEN_SAFE_TOP kept for the top bar
 * (top_bar.h: TOP_BAR_GRID_RESERVE); the page dots take a fixed band at the
 * bottom. Prints one receipt line prefixed with `tag` saying whether the last
 * row lands inside the touchable rectangle. */
void icon_grid_layout(IconGrid *g, const Framebuffer *fb, int top_reserve,
                      const char *tag);

/* The same for a view (grid_view.h): small icons pack more tiles on a page, a list is one
 * column of rows.  icon_grid_layout() is this with GRID_VIEW_NORMAL. */
void icon_grid_layout_view(IconGrid *g, const Framebuffer *fb, int top_reserve,
                           const char *tag, GridView view);

/* For GRID_VIEW_NORMAL: a fixed `cols` x `rows` block for a screen that shows its few items on
 * one page (the profile picker): the tile is narrowed (never widened) so `cols` fit across the
 * safe width, the row gap shrinks when `rows` would not fit the band, then the block is centred
 * for `count` items by icon_grid_center_used().  Any other view keeps its own dimensions (cols and
 * rows are ignored) and is only centred.  The home grids do not call this. */
void icon_grid_layout_block(IconGrid *g, const Framebuffer *fb, int top_reserve,
                            const char *tag, GridView view, int cols, int rows, int count);

/* Re-centre the tiles actually used by `count` items (page 0): only the columns holding a
 * tile count horizontally, only the rows holding one vertically, within the band the layout
 * was made for.  A full grid is unchanged (the layout already centres it). */
void icon_grid_center_used(IconGrid *g, int count);

/* Pages needed for `count` items (at least 1). */
int  icon_grid_pages(const IconGrid *g, int count);

/* Top-left of tile `idx_on_page`. */
void icon_grid_tile_xy(const IconGrid *g, int idx_on_page, int *x, int *y);

/* One tile: the 96x96 `icon` if non-NULL, otherwise a `letter_color` square
 * carrying the label's first letter; the label centred underneath, cut to the
 * tile by icon_grid_fit_label(). */
void icon_grid_draw_tile(Framebuffer *fb, const IconGrid *g, int tx, int ty,
                         const char *label, const uint32_t *icon,
                         uint32_t letter_color, bool highlight);

/* The label a tile `tile_w` pixels wide draws: `label` when it fits, otherwise
 * as many whole code points as fit, without trailing spaces, followed by "...".
 * Written to `dst`, NUL-terminated within `size` bytes; nothing when size is 0. */
void icon_grid_fit_label(char *dst, size_t size, const char *label, int tile_w);

/* The SMALL view's label: `line1` holds `label` when it fits one line, otherwise the
 * longest prefix that fits (cut at a space when there is one); `line2` holds the rest,
 * cut with "..." by icon_grid_fit_label(), or "" when `line1` holds it all.  Both are
 * NUL-terminated within `size` bytes (each at least `size`); nothing when size is 0. */
void icon_grid_wrap_label(char *line1, char *line2, size_t size, const char *label, int tile_w);

/* The keyboard/gamepad selection ring around a tile. */
void icon_grid_draw_selection(Framebuffer *fb, const IconGrid *g, int tx, int ty);
/* The same ring around any rect — the one selection look, for keyboard focus
 * on widgets that are not tiles (control_panel's pages). */
void icon_grid_draw_ring(Framebuffer *fb, int x, int y, int w, int h);
/* The same ring with the target's own corner radius (capped at half its
 * height), so a square-cornered button gets a square-cornered ring. */
void icon_grid_draw_ring_r(Framebuffer *fb, int x, int y, int w, int h, int radius);

/* Page dots (nothing when there is one page) and the edge chevrons. */
void icon_grid_draw_paging(Framebuffer *fb, const IconGrid *g, int page, int pages);

/* Index on the page of the tile under (x,y), or -1. `count_on_page` is how many
 * tiles the page actually shows. */
int  icon_grid_hit(const IconGrid *g, int count_on_page, int x, int y);

/* -1 = flip to the previous page, +1 = next, 0 = not a page-flip tap. */
int  icon_grid_page_hit(int x, int page, int pages);

/* ── The touch gesture on a home grid ────────────────────────────────────────
 * ONE rule for the launcher and the Control Panel home, pure (no framebuffer
 * state beyond fb_ui_pc): a press arms it; once the finger has moved past the
 * dead zone it is a swipe and never activates a tile on release.  Without a
 * swipe a release acts on the tile it went down on and aborts over another (a
 * finger can slide off to cancel).  A swipe flips the page when it is mostly
 * horizontal and longer than a third of a tile; left = next, right = previous,
 * clamped at the ends like the edge bands (no wrap).  Kept here, not on
 * list_view's LvDrag, because the launcher does not link list_view.o. */
typedef struct {
    bool armed;     /* a press began on the grid */
    bool swipe;     /* the finger has left the dead zone since */
    int  tile;      /* absolute index pressed, -1 = none */
    int  x0, y0;    /* where it began */
} IconGridGesture;

#define ICON_GRID_G_NONE  (-1)   /* nothing to do */
#define ICON_GRID_G_FLIP  (-2)   /* *flip is -1 or +1 */

/* The dead zone in px: max(LV_DRAG_DEADZONE, its scaled value). */
int  icon_grid_gesture_deadzone(void);
void icon_grid_gesture_press(IconGridGesture *s, int tile, int x, int y);
/* Feed every frame the finger is down, and the release point too. */
void icon_grid_gesture_move(IconGridGesture *s, int x, int y);
/* The release at (x,y) over `tile_now` (absolute, -1 none), on `page` of
 * `pages`.  Disarms.  Returns the absolute tile to activate (>= 0),
 * ICON_GRID_G_FLIP with *flip set, or ICON_GRID_G_NONE. */
int  icon_grid_gesture_release(IconGridGesture *s, const IconGrid *g, int tile_now,
                               int x, int y, int page, int pages, int *flip);

/* ── The whole touch handling of a home grid ─────────────────────────────────
 * The launcher and the Control Panel home call this once per frame with that
 * frame's TouchState, instead of each wiring the press/swipe/release rules.
 * `count` = items, `*page` = the page shown (moved by an edge-band press or a
 * swipe), `bar_target` = what the point is on in the top bar: top_bar_grid_target()
 * (an ICON_GRID_NAV_* bar target, or -1).  A press on the bar arms that
 * target alone; the release acts only over it.  Zero-initialise the state.
 * Returns the ABSOLUTE tile to open (>= 0), the bar target (ICON_GRID_NAV_BACK, _POWER,
 * _MSG, _MARK(i)) released over, else -1 (nothing, or the page flipped). */
typedef struct {
    IconGridGesture gest;
    int             bar;    /* the bar target pressed (ICON_GRID_NAV_*), 0 = none */
    uint32_t        down_ms;    /* when the finger went down (icon_grid_touch_hold) */
} IconGridTouch;
int icon_grid_touch(IconGridTouch *s, const IconGrid *g, int count, int *page,
                    const TouchState *ts, int bar_target);

/* A long press: call right after icon_grid_touch() with the same TouchState and
 * the frame time.  A finger (or mouse button) held for `hold_ms` on a tile
 * without leaving the dead zone returns that ABSOLUTE tile once, and its
 * release then opens nothing; else -1. */
int icon_grid_touch_hold(IconGridTouch *s, const TouchState *ts, uint32_t now, uint32_t hold_ms);

/* ── Dragging the tile being moved (MOVE mode) ───────────────────────────────
 * ONE rule for the launcher and Wine Cellar, pure like the gesture above: a press
 * on the framed tile arms it; once the finger or mouse has left the dead zone the
 * tile is picked up and follows the point (grab offset kept); held in the
 * page-flip band at either screen edge for ICON_GRID_DRAG_DWELL_MS it asks for
 * the neighbouring page, once per dwell; the release over a tile is the slot to
 * drop on, over nothing (a gap, the bar, the margin) there is none and the order
 * stays.  A release before pick-up is a plain tap on the tile. */
#define ICON_GRID_DRAG_DWELL_MS 600
typedef struct {
    bool armed;         /* a press began on the moved tile */
    bool active;        /* picked up: the tile follows the point */
    int  x0, y0;        /* the press */
    int  x, y;          /* the point now */
    int  off_x, off_y;  /* press minus the tile's top-left */
    int  edge;          /* the band the point is in: -1 left, +1 right, 0 none */
    uint32_t edge_ms;   /* when it entered the band */
} IconGridDrag;

/* The press at (x,y) on the tile whose top-left is (tx,ty). */
void icon_grid_drag_press(IconGridDrag *d, int x, int y, int tx, int ty);
/* Every frame the button is down.  True while the tile is picked up. */
bool icon_grid_drag_move(IconGridDrag *d, int x, int y);
/* Top-left the dragged tile is drawn at. */
void icon_grid_drag_pos(const IconGridDrag *d, int *tx, int *ty);
/* Absolute index of the tile under (x,y) on `page`, -1 over none. */
int  icon_grid_drag_slot(const IconGrid *g, int count, int page, int x, int y);
/* Edge dwell: -1 or +1 when the point has stayed in that edge band for the dwell
 * (once per dwell: the timer starts again), else 0; no page beyond the ends. */
int  icon_grid_drag_edge(IconGridDrag *d, int page, int pages, uint32_t now);
/* The release at (x,y).  Disarms.  Returns the slot to drop on (>= 0), or
 * ICON_GRID_DRAG_TAP (no pick-up happened: a tap), or ICON_GRID_DRAG_NONE. */
#define ICON_GRID_DRAG_NONE (-1)
#define ICON_GRID_DRAG_TAP  (-2)
int  icon_grid_drag_release(IconGridDrag *d, const IconGrid *g, int count, int page, int x, int y);

/* Keyboard/pad movement over ABSOLUTE item indices, the launcher's model:
 * Left/Right step -1/+1 in reading order (off the end of a row onto the next,
 * off the end of a page onto the next page, wrapping last <-> first); Up/Down
 * step -/+cols and do nothing past an edge.  The page is the caller's to
 * follow (idx / per_page).  cur < 0 = nothing selected: returned unchanged —
 * where the first key lands is the caller's choice. */
int  icon_grid_nav(const IconGrid *g, int count, int cur, UiDir d, bool fresh);

/* As icon_grid_nav, plus the top bar (top_bar.h) as a pane of its own.  Its stops,
 * left to right: the back arrow (ICON_GRID_BAR_BACK in `bar`), each top-bar mark i whose
 * ICON_GRID_BAR_MARK(i) is in `bar`, the
 * message (ICON_GRID_BAR_MSG), the power button (always, unless ICON_GRID_BAR_NOPOWER).  Arrows on a tile never reach the bar (Up from the
 * top row stays); the pane switch is icon_grid_focus_frame's.  In the bar
 * Left/Right step between stops (stay at the ends), Down returns to *from when it
 * is on `page`, else the page's first tile.  A stop not in `bar` falls to the nearest one left. */
#define ICON_GRID_NAV_POWER (-2)
#define ICON_GRID_NAV_MSG  (-3)
/* Top-bar mark i (TopBar.marks, top_bar.h): its stop and its bit in `bar`.  Marks come
 * first, in index order, then the message, then the power button. */
#define ICON_GRID_MARKS_MAX      6                 /* = TB_MARKS_MAX */
#define ICON_GRID_NAV_MARK(i)    (-4 - (i))
#define ICON_GRID_BAR_MARK(i)    (2u << (i))
#define ICON_GRID_IS_NAV_MARK(s) ((s) <= ICON_GRID_NAV_MARK(0) && (s) > ICON_GRID_NAV_MARK(ICON_GRID_MARKS_MAX))
#define ICON_GRID_MARK_OF(s)     (-4 - (s))        /* the inverse: the mark index of a NAV_MARK stop */
#define ICON_GRID_NAV_NET  ICON_GRID_NAV_MARK(0)
#define ICON_GRID_NAV_BT   ICON_GRID_NAV_MARK(1)
#define ICON_GRID_BAR_MSG  1u
#define ICON_GRID_NAV_BACK  (-4 - ICON_GRID_MARKS_MAX)   /* the bar's back arrow: its leftmost stop */
#define ICON_GRID_BAR_BACK  (2u << ICON_GRID_MARKS_MAX)  /* back arrow present */
#define ICON_GRID_BAR_NOPOWER (4u << ICON_GRID_MARKS_MAX) /* no power button (the bar has back instead) */
#define ICON_GRID_BAR_NET  ICON_GRID_BAR_MARK(0)
#define ICON_GRID_BAR_BT   ICON_GRID_BAR_MARK(1)
/* The stop a selection on `stop` moves to when `bar` lacks it: the nearest stop left, a tie going right; `stop` itself when it is there. */
int  icon_grid_bar_resolve(int stop, unsigned bar);
int  icon_grid_nav_bar(const IconGrid *g, int count, int page, int cur,
                        int *from, UiDir d, unsigned bar, bool fresh);

/* ── The home-grid focus model ───────────────────────────────────────────────
 * The keyboard/pad selection on a paged grid, ONE model for the launcher and
 * the Control Panel home.  Pure: the caller polls, draws and dispatches; this
 * only decides.  Rules, once per frame, in icon_grid_focus_frame():
 *   - a real touch press hides the ring and keeps the selection;
 *   - the selection is always on the shown page: a page flipped by touch (or
 *     a list that shrank) re-anchors it there, same slot clamped, so Enter can
 *     never act on a tile that is not on screen;
 *   - with the ring hidden, the first arrow (or Enter) reveals it and does
 *     nothing else; later arrows move it with icon_grid_nav_bar(), the page
 *     following the selection;
 *   - one direction per frame — pick it with icon_grid_focus_dir().
 * Returning to home after a tile was used: icon_grid_focus_land(). */
typedef struct {
    int  sel;        /* absolute item index, ICON_GRID_NAV_POWER/_MSG/_MARK(i), or -1 = none yet */
    bool shown;      /* the ring is drawn */
    int  bar_from;  /* the tile Up left for the bar (icon_grid_nav_bar) */
} IconGridFocus;

void icon_grid_focus_init(IconGridFocus *f);

/* The one direction this frame from four press edges, Up > Down > Left >
 * Right; -1 when none.  An int, not a UiDir, so "none" is representable. */
int  icon_grid_focus_dir(bool up, bool down, bool left, bool right);

/* One frame.  *page is the page shown (already flipped by this frame's touch,
 * if any) and is moved when the selection leaves it or the list shrank under
 * it.  touch_press is a REAL finger's press edge — never a synthetic tap.
 * dir is icon_grid_focus_dir()'s.  bar: the bar stops showing this frame (see
 * icon_grid_nav_bar); a selection on a stop that has gone falls to the nearest stop (icon_grid_bar_resolve),
 * ring state kept.  Returns what Enter activates — an absolute index,
 * ICON_GRID_NAV_BACK, _POWER, _MSG or _MARK(i) — and -1 for nothing; Enter
 * acts only on a ring that was already showing at the start of the frame.
 * pane: non-zero (LB/RB or Tab/Shift+Tab pressed) switches grid <-> bar, the
 * ring shown at once and nothing else done that frame; back: Back pressed, which
 * on the bar returns to the grid and is ignored elsewhere (the caller keeps
 * its own meaning for it on the grid, so ask whether sel < -1 first). */
int  icon_grid_focus_frame(const IconGrid *g, int count, int *page,
                           IconGridFocus *f, bool touch_press, int dir,
                           bool enter, unsigned bar, int pane, bool back,
                           bool fresh);

/* Item idx was used (tapped or Entered): select it and show its page.  The
 * ring keeps its state — hidden after a tap, shown after Enter — so coming
 * back to home puts the ring, when it is up, on the tile that was used. */
void icon_grid_focus_land(const IconGrid *g, IconGridFocus *f, int *page,
                          int idx);

/* Load a PPM icon, scaled to ICON_GRID_ICON_SIZE. NULL if it is missing or
 * unreadable (the tile then falls back to the letter). Free with free(). */
uint32_t *icon_grid_load_icon(const char *path);

/* A stable colour for a letter-tile, derived from the label. */
uint32_t icon_grid_letter_color(const char *label);

#endif
