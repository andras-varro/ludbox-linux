/*
 * tile_grid — a grid of image tiles with a caption (posters, thumbnails), shared by
 * Ludkino's poster grid and the Pictures library.  Same split as list_view: the
 * caller owns the DATA (TgSource: a count, a per-cell fill, an image per cell, and
 * whether more items will come); the widget owns the VIEW (scroll offset, cursor,
 * the touch gesture, the fling).
 *
 * Two modes, picked by the APP at tg_init (not a user setting):
 *   TG_SCROLL  continuous: the content follows the finger by PIXELS and, released
 *              fast, keeps rolling and slows down (list_view's fling constants and
 *              velocity, scaled from rows to pixels).
 *   TG_PAGED   whole pages: a mostly horizontal swipe longer than a third of a tile
 *              flips (left = next), like icon_grid; arrows cross pages.
 *
 * Touch rule (the lists' and icon_grid's): a press is a tap until the finger leaves
 * lv_drag_deadzone(); a swipe NEVER activates.  A tap selects the tile it went down
 * on (TG_EV_TAP); a second tap on the selected tile is TG_EV_ACTIVATE.  A press held
 * still LV_PICK_MS reports TG_EV_LONGPRESS once, and its release is no tap.  A press
 * that stops a fling is no tap either.
 *
 * Keys (only while tg->active): arrows move the cursor (reading order for Left /
 * Right, +-cols for Up / Down) on the press AND the central repeat (btn_step); a
 * repeat stops at an edge.  Only a fresh press at an edge leaves it: Up from the top
 * row, Left from the first item and Right / Down past the last are TG_EV_EDGE with
 * tg->edge set (the app moves focus to its top bar, or ignores it).  PgUp / PgDn
 * move a screenful, Home / End to the ends, ACTION activates, the wheel scrolls a
 * row per detent (a page in TG_PAGED).
 *
 * Everything above the "Drawing" line is pure (no framebuffer beyond fb_ui_pc via
 * lv_drag_deadzone), so tests/tile_grid_test.c drives it.  Hit-test inside a rect in
 * SCREEN_SAFE_*: the caller passes that rect, the widget never adds bezel arithmetic.
 */
#ifndef TILE_GRID_H
#define TILE_GRID_H

#include <stdbool.h>
#include <stdint.h>
#include "list_view.h"   /* LvIcon, LvSample, fling constants, lv_drag_deadzone */

typedef enum { TG_SCROLL, TG_PAGED } TgMode;

#define TG_CELL_MARKED 0x1   /* green frame (a multi-select mark) */
#define TG_CELL_DIM    0x2   /* greyed caption */

typedef struct {
    const char *caption;   /* first line under the image, cut with "..."; NULL = none */
    const char *sub;       /* second line (a year), dim; NULL = none */
    const char *badge;     /* drawn over the image's bottom-left corner (a resume mark); NULL = none */
    unsigned    flags;     /* TG_CELL_* */
} TgCell;

typedef struct {
    int  (*count)(void *ctx);                    /* items known now */
    void (*cell)(void *ctx, int i, TgCell *out); /* out zeroed first; may be NULL */
    /* NULL = not ready (a placeholder box is drawn).  Called only for cells being
     * drawn, so it is also where the app requests the image (lazy art). */
    const LvIcon *(*image)(void *ctx, int i);
    /* More items exist, loaded or on their way (a fetch in flight counts): a fling parks at the
     * loaded end only while this is true.  NOT "ask now": NEED_MORE repeats, the app dedupes. */
    bool (*has_more)(void *ctx);                 /* may be NULL */
    void  *ctx;
} TgSource;

typedef enum {
    TG_EV_NONE,
    TG_EV_CHANGED,     /* scroll or cursor moved: redraw */
    TG_EV_TAP,         /* a tap selected tg->cursor */
    TG_EV_ACTIVATE,    /* second tap on the selected tile, or ACTION: open tg->cursor */
    TG_EV_LONGPRESS,   /* tg->cursor was held */
    TG_EV_EDGE,        /* a fresh arrow press at an edge; tg->edge says which */
    TG_EV_NEED_MORE    /* nothing else happened and has_more with the reach in the last two rows (repeats each frame: dedupe) */
} TgEvent;

typedef struct {
    TgSource src;
    TgMode   mode;
    UiRect   rect;          /* the grid area (inside SCREEN_SAFE_*); tiles are clipped to it */
    int      cols, cell_w, cell_h, image_h, gap;
    int      left;          /* x of column 0 (the block is centred in rect) */
    int      text_scale;
    bool     active;        /* keys act; touch always does */
    bool     ring_hidden;   /* last input was touch: no focus ring */
    bool     jump_activates; /* opt-in (default off): pad A (BTN_ID_JUMP) opens the cursor tile like ACTION */
    int      off;           /* scroll offset in px from the content top */
    int      cursor;        /* -1 when empty */
    bool     cursor_dragged;  /* a drag carried the cursor: the next tap on it is not a second tap */
    UiDir    edge;          /* valid with TG_EV_EDGE */
    int      count;         /* as of the last tg_sync */
    /* touch */
    bool     down, dragging, swallow_tap, long_fired;
    int      down_x, down_y, anchor_y, anchor_off, down_idx;
    uint32_t down_ms;
    LvSample samples[LV_SAMPLES];
    int      nsamples;
    int      fling_v;       /* milli-rows/s (list_view units), 0 = none */
    int      fling_acc;     /* milli-px carried between frames */
    uint32_t fling_last;
    bool     fling_parked;  /* hit the loaded end with more to come: v is kept, decay paused */
    uint32_t fling_park_ms; /* when it parked */
    int      fling_park_count;  /* count at that moment: growth resumes the roll */
} TileGrid;

/* ── Pure model ─────────────────────────────────────────────────────────── */
/* cell_w x cell_h tiles (image_h of it the image, the rest captions), `gap` px apart. */
void tg_init(TileGrid *tg, TgSource src, TgMode mode, UiRect rect, int cols,
             int cell_w, int cell_h, int image_h, int gap);
/* Re-read the count; clamps cursor and offset (never scrolls to the cursor). */
void tg_sync(TileGrid *tg);
/* Cursor 0, offset 0, gesture and fling dropped; re-reads the count. */
void tg_reset(TileGrid *tg);
int  tg_pitch_y(const TileGrid *tg);            /* cell_h + gap */
int  tg_vis_rows(const TileGrid *tg);           /* whole rows that fit in rect.h (>= 1) */
int  tg_max_off(const TileGrid *tg);
/* The first row any part of which shows, as an item index (what to save for a
 * return); and its inverse, which also sets the cursor (clamped) and stops a fling. */
int  tg_top_index(const TileGrid *tg);
void tg_set_view(TileGrid *tg, int top_index, int cursor);
/* Cursor to idx, scrolled (or paged) into full view. */
void tg_move_to(TileGrid *tg, int idx);
/* Item under screen (x, y), or -1 (a gap, past the end, outside the rect). */
int  tg_hit(const TileGrid *tg, int x, int y);
/* Index range with any part visible; false when empty. */
bool tg_visible_range(const TileGrid *tg, int *first, int *last);
/* max(last visible, cursor): the NEED_MORE trigger reads this. */
int  tg_reach(const TileGrid *tg);
bool tg_wants_more(const TileGrid *tg);
/* One frame. ts and in may be NULL. now_ms is get_time_ms(). */
TgEvent tg_input(TileGrid *tg, const TouchState *ts, const InputState *in, uint32_t now_ms);
/* A finger is down or a fling runs: run the loop at its active frame rate. */
bool tg_needs_frames(const TileGrid *tg);

/* ── Drawing ────────────────────────────────────────────────────────────── */
/* Background of rect, the visible tiles clipped to rect, the focus ring on the
 * cursor (active, ring shown, tile fully visible), a scroll bar, or `empty_msg`
 * centred when there are no items.  Call tg_sync first. */
void tg_draw(Framebuffer *fb, TileGrid *tg, const char *empty_msg);

#endif /* TILE_GRID_H */
