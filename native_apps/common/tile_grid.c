/*
 * tile_grid — see tile_grid.h.  The model and the gesture are pure; tg_draw is the
 * only part that touches the framebuffer.  Fling: list_view's velocity
 * (lv_fling_velocity, milli-rows/s over the row pitch) and its decay and stop
 * constants, advanced in pixels instead of whole rows.
 */
#include "tile_grid.h"
#include "common.h"
#include "focus_ring.h"
#include <stdlib.h>
#include <string.h>

#define TG_BG       0x00101418u
#define TG_TILE     0x00262C36u
#define TG_EDGE     0x003A4250u
#define TG_DIM      0x00909090u
#define TG_MARK     0x0040C060u
#define TG_BAR      0x00505A68u
#define TG_THUMB    0x00A0A8B8u
#define TG_BADGE    0x00FFD040u
#define TG_PARK_MS  1500            /* how long a fling waits at the loaded end for more items */

/* ── Arithmetic ─────────────────────────────────────────────────────────── */

int tg_pitch_y(const TileGrid *tg) { return tg->cell_h + tg->gap; }
static int pitch_x(const TileGrid *tg) { return tg->cell_w + tg->gap; }

int tg_vis_rows(const TileGrid *tg)
{
    int p = tg_pitch_y(tg);
    int v = p > 0 ? (tg->rect.h + tg->gap) / p : 1;
    return v < 1 ? 1 : v;
}

static int rows_total(const TileGrid *tg)
{
    return tg->cols > 0 ? (tg->count + tg->cols - 1) / tg->cols : 0;
}

static int page_h(const TileGrid *tg) { return tg_vis_rows(tg) * tg_pitch_y(tg); }

int tg_max_off(const TileGrid *tg)
{
    int rows = rows_total(tg);
    if (rows <= 0) return 0;
    if (tg->mode == TG_PAGED) return ((rows - 1) / tg_vis_rows(tg)) * page_h(tg);
    int m = rows * tg_pitch_y(tg) - tg->gap - tg->rect.h;
    return m > 0 ? m : 0;
}

static int clamp_off(const TileGrid *tg, int off)
{
    int m = tg_max_off(tg);
    if (off > m) off = m;
    if (off < 0) off = 0;
    if (tg->mode == TG_PAGED) { int ph = page_h(tg); off = ph > 0 ? (off / ph) * ph : 0; }
    return off;
}

int tg_hit(const TileGrid *tg, int x, int y)
{
    if (x < tg->rect.x || x >= tg->rect.x + tg->rect.w || y < tg->rect.y || y >= tg->rect.y + tg->rect.h) return -1;
    int cx = x - tg->left, cy = y - tg->rect.y + tg->off;
    if (cx < 0 || cy < 0 || pitch_x(tg) <= 0 || tg_pitch_y(tg) <= 0) return -1;
    int col = cx / pitch_x(tg), row = cy / tg_pitch_y(tg);
    if (col >= tg->cols || cx - col * pitch_x(tg) >= tg->cell_w || cy - row * tg_pitch_y(tg) >= tg->cell_h) return -1;
    int i = row * tg->cols + col;
    return i < tg->count ? i : -1;
}

bool tg_visible_range(const TileGrid *tg, int *first, int *last)
{
    if (tg->count <= 0 || tg_pitch_y(tg) <= 0) return false;
    int r0 = tg->off / tg_pitch_y(tg);
    int r1 = (tg->off + tg->rect.h - 1) / tg_pitch_y(tg);
    int f = r0 * tg->cols, l = (r1 + 1) * tg->cols - 1;
    if (l >= tg->count) l = tg->count - 1;
    if (f > l) return false;
    if (first) *first = f;
    if (last) *last = l;
    return true;
}

int tg_top_index(const TileGrid *tg)
{
    int p = tg_pitch_y(tg);
    return p > 0 ? (tg->off / p) * tg->cols : 0;
}

int tg_reach(const TileGrid *tg)
{
    int f, l = -1;
    if (!tg_visible_range(tg, &f, &l)) l = -1;
    return tg->cursor > l ? tg->cursor : l;
}

bool tg_wants_more(const TileGrid *tg)
{
    if (!tg->src.has_more || !tg->src.has_more(tg->src.ctx)) return false;
    if (tg->fling_parked) return true;
    int reach = tg_reach(tg);
    if (tg->fling_v > 0) {                                    /* look ahead: where the roll would end (travel ~ v x decay) */
        long long rows = (long long)tg->fling_v * LV_FLING_DECAY_MS / 1000000;
        long long ahead = reach + rows * tg->cols;
        if (ahead >= tg->count - 2 * tg->cols) return true;
    }
    return reach >= tg->count - 2 * tg->cols;
}

/* ── View state ─────────────────────────────────────────────────────────── */

static void fling_stop(TileGrid *tg) { tg->fling_v = 0; tg->fling_acc = 0; tg->fling_parked = false; }

void tg_init(TileGrid *tg, TgSource src, TgMode mode, UiRect rect, int cols,
             int cell_w, int cell_h, int image_h, int gap)
{
    memset(tg, 0, sizeof(*tg));
    tg->src = src;
    tg->mode = mode;
    tg->rect = rect;
    tg->cols = cols > 0 ? cols : 1;
    tg->cell_w = cell_w;
    tg->cell_h = cell_h;
    tg->image_h = image_h > 0 && image_h <= cell_h ? image_h : cell_h;
    tg->gap = gap;
    int block = tg->cols * cell_w + (tg->cols - 1) * gap;
    tg->left = rect.x + (rect.w - LV_BAR_W - block) / 2;
    if (tg->left < rect.x) tg->left = rect.x;
    tg->text_scale = 1;
    tg->active = true;
    tg->ring_hidden = true;
    tg->cursor = -1;
    tg_sync(tg);
}

void tg_sync(TileGrid *tg)
{
    tg->count = tg->src.count ? tg->src.count(tg->src.ctx) : 0;
    if (tg->count < 0) tg->count = 0;
    if (tg->count == 0) tg->cursor = -1;
    else if (tg->cursor < 0) tg->cursor = 0;
    else if (tg->cursor >= tg->count) tg->cursor = tg->count - 1;
    tg->off = clamp_off(tg, tg->off);
}

void tg_reset(TileGrid *tg)
{
    tg->off = 0;
    tg->cursor = -1;
    tg->down = tg->dragging = tg->swallow_tap = tg->long_fired = false;
    tg->cursor_dragged = false;
    fling_stop(tg);
    tg_sync(tg);
}

static void scroll_to_cursor(TileGrid *tg)
{
    if (tg->cursor < 0) return;
    int row = tg->cursor / tg->cols, p = tg_pitch_y(tg);
    if (tg->mode == TG_PAGED) {
        int v = tg_vis_rows(tg);
        tg->off = clamp_off(tg, (row / v) * page_h(tg));
        return;
    }
    int top = row * p, bot = top + tg->cell_h;
    if (top < tg->off) tg->off = top;
    else if (bot > tg->off + tg->rect.h) tg->off = bot - tg->rect.h;
    tg->off = clamp_off(tg, tg->off);
}

void tg_move_to(TileGrid *tg, int idx)
{
    fling_stop(tg);
    if (tg->count <= 0) { tg->cursor = -1; return; }
    if (idx < 0) idx = 0;
    if (idx >= tg->count) idx = tg->count - 1;
    tg->cursor = idx;
    tg->cursor_dragged = false;
    scroll_to_cursor(tg);
}

void tg_set_view(TileGrid *tg, int top_index, int cursor)
{
    fling_stop(tg);
    tg_sync(tg);
    tg->off = clamp_off(tg, (top_index / tg->cols) * tg_pitch_y(tg));
    if (tg->count > 0) tg->cursor = cursor < 0 ? 0 : cursor >= tg->count ? tg->count - 1 : cursor;
}

/* After a drag or fling the cursor comes into the fully visible rows (same column),
 * so the next arrow starts on screen. */
static void carry_cursor(TileGrid *tg)
{
    if (tg->cursor < 0) return;
    int p = tg_pitch_y(tg);
    int first = (tg->off + p - 1) / p;                       /* first row whose top shows */
    int last = (tg->off + tg->rect.h - tg->cell_h) / p;      /* last row whose bottom shows */
    if (last < first) last = first;
    int row = tg->cursor / tg->cols, col = tg->cursor % tg->cols;
    int nr = row < first ? first : row > last ? last : row;
    if (nr == row) return;
    int c = nr * tg->cols + col;
    if (c >= tg->count) c = tg->count - 1;
    tg->cursor = c;
    tg->cursor_dragged = true;
}

static TgEvent fling_step(TileGrid *tg, uint32_t now_ms)
{
    if (tg->fling_v == 0) return TG_EV_NONE;
    if (tg->fling_parked) {                                   /* waiting at the loaded end for the next page */
        tg->fling_last = now_ms;
        bool more = tg->src.has_more && tg->src.has_more(tg->src.ctx);
        if (tg->count > tg->fling_park_count) tg->fling_parked = false;          /* it came: roll on */
        else if (!more || now_ms - tg->fling_park_ms >= TG_PARK_MS) fling_stop(tg);
        return TG_EV_NONE;
    }
    uint32_t dt = now_ms - tg->fling_last;
    tg->fling_last = now_ms;
    if (dt > 100) dt = 100;                                   /* a stalled frame must not jump */
    /* milli-rows this step, then milli-px: v <= LV_FLING_MAX keeps both in int range */
    tg->fling_acc += ((tg->fling_v * (int)dt) / 1000) * tg_pitch_y(tg);
    int px = tg->fling_acc / 1000;
    tg->fling_acc -= px * 1000;
    tg->fling_v -= (tg->fling_v * (int)dt) / LV_FLING_DECAY_MS;
    TgEvent ev = TG_EV_NONE;
    if (px != 0) {
        int before = tg->off;
        tg->off = clamp_off(tg, tg->off + px);
        if (tg->off != before) ev = TG_EV_CHANGED;
        carry_cursor(tg);
        if (tg->off != before + px) {                         /* hit an end */
            if (px > 0 && tg->src.has_more && tg->src.has_more(tg->src.ctx)) {
                tg->fling_parked = true;                      /* more is coming: wait for it, keep v */
                tg->fling_park_ms = now_ms;
                tg->fling_park_count = tg->count;
                tg->fling_acc = 0;
            } else fling_stop(tg);
        }
    }
    if (tg->fling_v < LV_FLING_STOP && tg->fling_v > -LV_FLING_STOP) fling_stop(tg);
    return ev;
}

/* ── Touch ──────────────────────────────────────────────────────────────── */

static TgEvent touch_frame(TileGrid *tg, const TouchState *ts, uint32_t now_ms)
{
    TgEvent ev = TG_EV_NONE;
    bool inside = ts->x >= tg->rect.x && ts->x < tg->rect.x + tg->rect.w &&
                  ts->y >= tg->rect.y && ts->y < tg->rect.y + tg->rect.h;
    if (ts->pressed && inside) {
        tg->swallow_tap = tg->fling_v != 0;                   /* a press that stops a fling is no tap */
        fling_stop(tg);
        tg->down = true;
        tg->dragging = tg->long_fired = false;
        tg->down_x = ts->x; tg->down_y = ts->y;
        tg->down_ms = now_ms;
        tg->down_idx = tg_hit(tg, ts->x, ts->y);
        tg->nsamples = 0;
        tg->ring_hidden = true;
    }
    if (!tg->down) return ev;
    if (ts->held || ts->pressed || ts->released) {
        if (tg->nsamples == LV_SAMPLES) {
            memmove(tg->samples, tg->samples + 1, sizeof(tg->samples[0]) * (LV_SAMPLES - 1));
            tg->nsamples--;
        }
        tg->samples[tg->nsamples].ms = now_ms;
        tg->samples[tg->nsamples++].y = ts->y;
    }
    if (ts->held || ts->pressed || ts->released) {
        int dx = ts->x - tg->down_x, dy = ts->y - tg->down_y;
        int dz = lv_drag_deadzone();
        if (!tg->dragging && !tg->long_fired && (abs(dx) > dz || abs(dy) > dz)) {
            tg->dragging = true;
            tg->anchor_y = ts->y;                             /* the dead zone itself is not scrolled */
            tg->anchor_off = tg->off;
        }
        if (tg->dragging && tg->mode == TG_SCROLL) {
            int before = tg->off;
            tg->off = clamp_off(tg, tg->anchor_off - (ts->y - tg->anchor_y));
            if (tg->off != before) { ev = TG_EV_CHANGED; carry_cursor(tg); }
        }
        if (!tg->dragging && !tg->long_fired && !ts->released && tg->down_idx >= 0 &&
            lv_pick_due(true, false, tg->down_ms, now_ms)) {
            tg->long_fired = true;
            tg->cursor = tg->down_idx;
            tg->cursor_dragged = false;
            ev = TG_EV_LONGPRESS;
        }
    }
    if (ts->released) {
        if (tg->dragging && tg->mode == TG_SCROLL) {
            tg->fling_v = lv_fling_velocity(tg->samples, tg->nsamples, tg_pitch_y(tg));
            tg->fling_acc = 0;
            tg->fling_last = now_ms;
        } else if (tg->dragging) {                            /* TG_PAGED: icon_grid's flip rule */
            int dx = ts->x - tg->down_x, dy = ts->y - tg->down_y;
            if (abs(dx) > abs(dy) && abs(dx) > tg->cell_w / 3) {
                int before = tg->off;
                tg->off = clamp_off(tg, tg->off + (dx < 0 ? page_h(tg) : -page_h(tg)));
                if (tg->off != before) { ev = TG_EV_CHANGED; carry_cursor(tg); }
            }
        } else if (!tg->swallow_tap && !tg->long_fired && tg->down_idx >= 0) {
            bool again = tg->down_idx == tg->cursor && !tg->cursor_dragged;
            tg->cursor = tg->down_idx;
            tg->cursor_dragged = false;
            tg->ring_hidden = false;                          /* the next tap opens this tile, so show it */
            ev = again ? TG_EV_ACTIVATE : TG_EV_TAP;
        }
        tg->down = tg->dragging = false;
    } else if (!ts->held && !ts->pressed) {
        tg->down = tg->dragging = false;                      /* the release was missed */
    }
    return ev;
}

/* ── Keys ───────────────────────────────────────────────────────────────── */

static TgEvent edge(TileGrid *tg, UiDir d) { tg->edge = d; return TG_EV_EDGE; }

static TgEvent key_dir(TileGrid *tg, UiDir d, bool fresh)
{
    int n = tg->count, c = tg->cursor, cols = tg->cols, to = c;
    if (n <= 0 || c < 0) return TG_EV_NONE;
    switch (d) {
    case UI_DIR_LEFT:  if (c == 0) return fresh ? edge(tg, d) : TG_EV_NONE; to = c - 1; break;
    case UI_DIR_RIGHT: if (c >= n - 1) return fresh ? edge(tg, d) : TG_EV_NONE; to = c + 1; break;
    case UI_DIR_UP:    if (c < cols) return fresh ? edge(tg, d) : TG_EV_NONE; to = c - cols; break;
    case UI_DIR_DOWN:
        if (c / cols >= (n - 1) / cols) return fresh ? edge(tg, d) : TG_EV_NONE;
        to = c + cols < n ? c + cols : n - 1;                 /* onto a short last row */
        break;
    }
    tg_move_to(tg, to);
    return TG_EV_CHANGED;
}

static TgEvent key_page(TileGrid *tg, int dir)
{
    if (tg->count <= 0) return TG_EV_NONE;
    int before_off = tg->off, before_cur = tg->cursor;
    int step = tg_vis_rows(tg);
    fling_stop(tg);
    tg->off = clamp_off(tg, tg->off + dir * step * tg_pitch_y(tg));
    int c = tg->cursor + dir * step * tg->cols;
    if (c < 0) c = tg->cursor % tg->cols;
    if (c >= tg->count) c = tg->count - 1;
    tg->cursor = c;
    tg->cursor_dragged = false;
    scroll_to_cursor(tg);
    return (tg->off != before_off || tg->cursor != before_cur) ? TG_EV_CHANGED : TG_EV_NONE;
}

static TgEvent key_frame(TileGrid *tg, const InputState *in)
{
    TgEvent ev = TG_EV_NONE;
    if ((in->buttons[BTN_ID_ACTION].pressed || (tg->jump_activates && in->buttons[BTN_ID_JUMP].pressed)) && tg->cursor >= 0) { tg->ring_hidden = false; return TG_EV_ACTIVATE; }
    static const struct { int btn; UiDir d; } dirs[] = {
        { BTN_ID_UP, UI_DIR_UP }, { BTN_ID_DOWN, UI_DIR_DOWN },
        { BTN_ID_LEFT, UI_DIR_LEFT }, { BTN_ID_RIGHT, UI_DIR_RIGHT },
    };
    for (unsigned i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        const ButtonState *b = &in->buttons[dirs[i].btn];
        if (!btn_step(b)) continue;                           /* the press and gamepad.c's repeat pulses */
        if (tg->ring_hidden) { tg->ring_hidden = false; scroll_to_cursor(tg); return TG_EV_CHANGED; }   /* first key shows the ring */
        TgEvent e = key_dir(tg, dirs[i].d, b->pressed);
        if (e == TG_EV_EDGE) return e;
        if (e != TG_EV_NONE) ev = e;
        break;                                                /* one direction per frame */
    }
    const ButtonState *pu = &in->buttons[BTN_ID_PGUP], *pd = &in->buttons[BTN_ID_PGDN];
    if (btn_step(pu) && key_page(tg, -1) == TG_EV_CHANGED) ev = TG_EV_CHANGED;
    if (btn_step(pd) && key_page(tg, +1) == TG_EV_CHANGED) ev = TG_EV_CHANGED;
    if (in->buttons[BTN_ID_HOME].pressed && tg->count > 0) { tg_move_to(tg, 0); ev = TG_EV_CHANGED; }
    if (in->buttons[BTN_ID_END].pressed && tg->count > 0) { tg_move_to(tg, tg->count - 1); ev = TG_EV_CHANGED; }
    return ev;
}

static TgEvent wheel(TileGrid *tg, int detents)
{
    if (detents == 0 || tg->count <= 0) return TG_EV_NONE;
    fling_stop(tg);
    int before = tg->off;
    int step = tg->mode == TG_PAGED ? page_h(tg) : tg_pitch_y(tg);
    tg->off = clamp_off(tg, tg->off - detents * step);       /* wheel up (positive) shows earlier rows */
    carry_cursor(tg);
    return tg->off != before ? TG_EV_CHANGED : TG_EV_NONE;
}

TgEvent tg_input(TileGrid *tg, const TouchState *ts, const InputState *in, uint32_t now_ms)
{
    TgEvent ev = TG_EV_NONE;
    if (ts) ev = touch_frame(tg, ts, now_ms);
    if (tg->fling_v != 0 && fling_step(tg, now_ms) == TG_EV_CHANGED && ev == TG_EV_NONE) ev = TG_EV_CHANGED;
    if (in) {
        if (wheel(tg, in->mouse_wheel) == TG_EV_CHANGED && ev == TG_EV_NONE) ev = TG_EV_CHANGED;
        if (tg->active && ev == TG_EV_NONE) ev = key_frame(tg, in);
    }
    if (ev == TG_EV_NONE && tg_wants_more(tg)) ev = TG_EV_NEED_MORE;
    return ev;
}

bool tg_needs_frames(const TileGrid *tg) { return tg->down || tg->fling_v != 0; }

/* ── Drawing ────────────────────────────────────────────────────────────── */

/* A fill clipped to the vertical band [y0, y1). */
static void fill_clip(Framebuffer *fb, int x, int y, int w, int h, int y0, int y1, uint32_t c)
{
    if (y < y0) { h -= y0 - y; y = y0; }
    if (y + h > y1) h = y1 - y;
    if (h > 0 && w > 0) fb_fill_rect(fb, x, y, w, h, c);
}

static void frame_clip(Framebuffer *fb, int x, int y, int w, int h, int t, int y0, int y1, uint32_t c)
{
    fill_clip(fb, x, y, w, t, y0, y1, c);
    fill_clip(fb, x, y + h - t, w, t, y0, y1, c);
    fill_clip(fb, x, y, t, h, y0, y1, c);
    fill_clip(fb, x + w - t, y, t, h, y0, y1, c);
}

/* The image scaled to fit (aspect kept) and centred in the box, clipped to [y0, y1). */
static void blit_fit(Framebuffer *fb, const LvIcon *ic, int bx, int by, int bw, int bh, int y0, int y1)
{
    int dw = bw, dh = (int)((long long)ic->h * bw / ic->w);
    if (dh > bh) { dh = bh; dw = (int)((long long)ic->w * bh / ic->h); }
    if (dw < 1 || dh < 1) return;
    int dx = bx + (bw - dw) / 2, dy = by + (bh - dh) / 2;
    if (dy >= y0 && dy + dh <= y1) {
        fb_blit_sprite_scaled(fb, ic->pixels, ic->w, 0, 0, ic->w, ic->h, dx, dy, dw, dh, 0xFFFFFFFF);
        return;
    }
    int a = dy < y0 ? y0 : dy, b = dy + dh > y1 ? y1 : dy + dh;
    for (int y = a; y < b; y++) {                             /* row by row: nearest source row */
        int sy = (y - dy) * ic->h / dh;
        fb_blit_sprite_scaled(fb, ic->pixels, ic->w, 0, sy, ic->w, 1, dx, y, dw, 1, 0xFFFFFFFF);
    }
}

static void draw_tile(Framebuffer *fb, TileGrid *tg, int i, int x, int y, int y0, int y1)
{
    TgCell c;
    memset(&c, 0, sizeof(c));
    if (tg->src.cell) tg->src.cell(tg->src.ctx, i, &c);
    int ih = tg->image_h;
    const LvIcon *ic = tg->src.image ? tg->src.image(tg->src.ctx, i) : NULL;
    if (ic && ic->pixels && ic->w > 0 && ic->h > 0) blit_fit(fb, ic, x, y, tg->cell_w, ih, y0, y1);
    else {
        fill_clip(fb, x, y, tg->cell_w, ih, y0, y1, TG_TILE);
        frame_clip(fb, x, y, tg->cell_w, ih, 1, y0, y1, TG_EDGE);
    }
    if (c.flags & TG_CELL_MARKED) frame_clip(fb, x, y, tg->cell_w, ih, fb_ui_pc(4) > 2 ? fb_ui_pc(4) : 2, y0, y1, TG_MARK);
    int s = tg->text_scale, th = text_measure_height(s), pad = fb_ui_pc(4);
    if (c.badge && y + ih - th - pad >= y0 && y + ih <= y1)
        fb_draw_text(fb, x + pad, y + ih - th - pad, c.badge, TG_BADGE, s);
    int ty = y + ih + pad;
    char cut[96];
    if (c.caption && c.caption[0] && ty >= y0 && ty + th <= y1) {
        lv_fit(cut, sizeof cut, c.caption, tg->cell_w, s);
        fb_draw_text(fb, x, ty, cut, (c.flags & TG_CELL_DIM) ? TG_DIM : COLOR_WHITE, s);
    }
    ty += th + pad / 2;
    if (c.sub && c.sub[0] && ty >= y0 && ty + th <= y1) {
        lv_fit(cut, sizeof cut, c.sub, tg->cell_w, s);
        fb_draw_text(fb, x, ty, cut, TG_DIM, s);
    }
}

void tg_draw(Framebuffer *fb, TileGrid *tg, const char *empty_msg)
{
    UiRect r = tg->rect;
    fb_fill_rect(fb, r.x, r.y, r.w, r.h, TG_BG);
    if (tg->count <= 0) {
        if (empty_msg && empty_msg[0]) {
            int s = fb_ui_text(2);
            fb_draw_text(fb, r.x + (r.w - text_measure_width(empty_msg, s)) / 2,
                         r.y + (r.h - text_measure_height(s)) / 2, empty_msg, TG_DIM, s);
        }
        return;
    }
    int f, l, y0 = r.y, y1 = r.y + r.h, p = tg_pitch_y(tg);
    if (!tg_visible_range(tg, &f, &l)) return;
    int ring_i = -1, ring_x = 0, ring_y = 0;
    for (int i = f; i <= l; i++) {
        int row = i / tg->cols, col = i % tg->cols;
        int x = tg->left + col * pitch_x(tg), y = r.y + row * p - tg->off;
        if (y >= y1 || y + tg->cell_h <= y0) continue;
        draw_tile(fb, tg, i, x, y, y0, y1);
        if (i == tg->cursor && tg->active && !tg->ring_hidden && y >= y0 && y + tg->image_h <= y1) {
            ring_i = i; ring_x = x; ring_y = y;
        }
    }
    if (ring_i >= 0) ui_focus_ring(fb, ring_x, ring_y, tg->cell_w, tg->image_h, 0, false);
    int content = rows_total(tg) * p - tg->gap;
    if (content > r.h && tg->mode == TG_SCROLL) {
        int bx = r.x + r.w - LV_BAR_W, len = (int)((long long)r.h * r.h / content);
        if (len < fb_ui_pc(16)) len = fb_ui_pc(16);
        int m = tg_max_off(tg), off = m > 0 ? (int)((long long)(r.h - len) * tg->off / m) : 0;
        fb_fill_rect(fb, bx, r.y, LV_BAR_W, r.h, TG_BAR);
        fb_fill_rect(fb, bx, r.y + off, LV_BAR_W, len, TG_THUMB);
    } else if (tg->mode == TG_PAGED) {
        int pages = tg_max_off(tg) / page_h(tg) + 1, cur = tg->off / page_h(tg);
        int d = fb_ui_pc(8) > 4 ? fb_ui_pc(8) : 4, sx = r.x + (r.w - pages * d * 2) / 2;
        for (int k = 0; pages > 1 && k < pages; k++)
            fb_fill_rect(fb, sx + k * d * 2, y1 - d - 2, d, d, k == cur ? TG_THUMB : TG_BAR);
    }
}
