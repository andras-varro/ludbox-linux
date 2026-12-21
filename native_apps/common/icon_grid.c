/*
 * icon_grid — see icon_grid.h. Extracted from app_launcher.c unchanged in what it
 * draws, so the launcher renders the same pixels it did before the move.
 */
#include "icon_grid.h"
#include "common.h"
#include "focus_ring.h"
#include "list_view.h"      /* lv_drag_deadzone(): the one dead-zone value, shared with the lists */
#include "ppm.h"
#include "utf8.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LABEL_SCALE     2
#define LABEL_PAD       4       /* per side, between a label and its tile's edge */
#define DOTS_H          30
#define TILE_RADIUS     ICON_GRID_RING_RADIUS
#define PAGE_EDGE_BAND  50

#define TILE_BG         RGB(45, 45, 60)
#define TILE_BORDER     RGB(70, 70, 90)
#define TILE_HL_BG      RGB(65, 65, 85)
#define LABEL_COLOR     RGB(220, 220, 220)
#define DOT_ACTIVE      RGB(200, 200, 220)
#define DOT_INACTIVE    RGB(80, 80, 100)
#define CHEVRON_COLOR   RGB(150, 150, 170)

static const uint32_t LETTER_COLORS[] = {
    0xFF2980B9,  /* Blue        */
    0xFF27AE60,  /* Green       */
    0xFFC0392B,  /* Red         */
    0xFF8E44AD,  /* Purple      */
    0xFFF39C12,  /* Orange      */
    0xFF16A085,  /* Teal        */
    0xFFD35400,  /* Dark Orange */
    0xFF34495E,  /* Dark Slate  */
};
#define NUM_LETTER_COLORS (sizeof(LETTER_COLORS) / sizeof(LETTER_COLORS[0]))

void icon_grid_layout(IconGrid *g, const Framebuffer *fb, int top_reserve,
                      const char *tag) {
    icon_grid_layout_view(g, fb, top_reserve, tag, GRID_VIEW_NORMAL);
}

/* The RECEIPT.  A layout that puts a row past the bottom of the touchable rect looks perfect in a framebuffer
 * screenshot and is simply dead to a finger, so the derivation prints itself and says whether it fits.  Printed
 * once, from the FINAL numbers: a caller that adjusts the layout afterwards prints after its adjustment. */
static void layout_receipt(const IconGrid *g, const char *tag) {
    bool fits = (g->top + g->content_h) <= SCREEN_SAFE_BOTTOM;
    printf("%s: safe %dx%d at (%d,%d)  tiles %dx%d %dx%d  grid_top %d "
           "grid_h %d %s\n",
           tag, SCREEN_SAFE_WIDTH, SCREEN_SAFE_HEIGHT, SCREEN_SAFE_LEFT, SCREEN_SAFE_TOP,
           g->cols, g->rows, g->tile_w, g->tile_h, g->top,
           g->content_h, fits ? "fits" : "⚠ PAST SAFE BOTTOM");
}

static void layout_dims(IconGrid *g, const Framebuffer *fb, int top_reserve, GridView view) {
    int avail_h = SCREEN_SAFE_HEIGHT - top_reserve - DOTS_H;
    GridViewDims d = grid_view_dims(view, fb->portrait_mode, SCREEN_SAFE_WIDTH, avail_h);
    g->view = view;
    g->cols = d.cols;
    g->rows = d.rows;
    g->per_page = g->cols * g->rows;
    g->tile_w = d.tile_w;
    g->tile_h = d.tile_h;
    g->gap_x = d.gap_x;
    g->gap_y = d.gap_y;
    g->icon_px = d.icon;

    /* Centre the grid within the safe area */
    g->content_w = g->cols * g->tile_w + (g->cols - 1) * g->gap_x;
    g->content_h = g->rows * g->tile_h + (g->rows - 1) * g->gap_y;

    g->left = SCREEN_SAFE_LEFT + (SCREEN_SAFE_WIDTH - g->content_w) / 2;
    g->top  = SCREEN_SAFE_TOP + top_reserve + (avail_h - g->content_h) / 2;
    g->area_top = SCREEN_SAFE_TOP + top_reserve;
    g->area_h = avail_h;
}

void icon_grid_layout_view(IconGrid *g, const Framebuffer *fb, int top_reserve,
                           const char *tag, GridView view) {
    layout_dims(g, fb, top_reserve, view);
    layout_receipt(g, tag);
}

void icon_grid_center_used(IconGrid *g, int count) {
    int used_cols = count < g->cols ? count : g->cols;
    int used_rows = (count + g->cols - 1) / g->cols;
    if (used_cols < 1) used_cols = 1;
    if (used_rows < 1) used_rows = 1;
    if (used_rows > g->rows) used_rows = g->rows;
    int w = used_cols * g->tile_w + (used_cols - 1) * g->gap_x;
    int h = used_rows * g->tile_h + (used_rows - 1) * g->gap_y;
    g->left = SCREEN_SAFE_LEFT + (SCREEN_SAFE_WIDTH - w) / 2;
    g->top  = g->area_top + (g->area_h - h) / 2;
}

void icon_grid_layout_block(IconGrid *g, const Framebuffer *fb, int top_reserve,
                            const char *tag, GridView view, int cols, int rows, int count) {
    layout_dims(g, fb, top_reserve, view);
    if (view != GRID_VIEW_NORMAL) {   /* a list or small view keeps its own dims */
        icon_grid_center_used(g, count);
        layout_receipt(g, tag);
        return;
    }
    int fit_w = (SCREEN_SAFE_WIDTH - 40 - (cols - 1) * g->gap_x) / cols;
    if (g->tile_w > fit_w) g->tile_w = fit_w;
    g->cols = cols;
    g->rows = rows;
    g->per_page = cols * rows;
    if (rows * g->tile_h + (rows - 1) * g->gap_y > g->area_h) g->gap_y = 6;
    g->content_w = cols * g->tile_w + (cols - 1) * g->gap_x;
    g->content_h = rows * g->tile_h + (rows - 1) * g->gap_y;
    icon_grid_center_used(g, count);
    layout_receipt(g, tag);
}

int icon_grid_pages(const IconGrid *g, int count) {
    int pages = (count + g->per_page - 1) / g->per_page;
    return pages < 1 ? 1 : pages;
}

void icon_grid_tile_xy(const IconGrid *g, int idx_on_page, int *x, int *y) {
    int col = idx_on_page % g->cols;
    int row = idx_on_page / g->cols;
    *x = g->left + col * (g->tile_w + g->gap_x);
    *y = g->top  + row * (g->tile_h + g->gap_y);
}

static void draw_letter_icon(Framebuffer *fb, int x, int y, int px,
                             char letter, uint32_t color) {
    fb_fill_rect(fb, x, y, px, px, color);
    fb_draw_rect(fb, x, y, px, px, COLOR_WHITE);

    char s[2] = { letter, '\0' };
    text_draw_centered(fb, x + px / 2, y + px / 2, s, COLOR_WHITE,
                       px >= ICON_GRID_ICON_SIZE ? 7 : px >= 48 ? 4 : 3);
}

/* The 96x96 pixels at `px` on a side: drawn as they are at 96, otherwise averaged
 * over the source block each pixel covers (box filter), at draw time, so no second asset. */
static void draw_ppm_icon(Framebuffer *fb, int x, int y, int px, const uint32_t *pixels) {
    const int S = ICON_GRID_ICON_SIZE;
    if (px >= S) {
        for (int py = 0; py < S; py++)
            for (int qx = 0; qx < S; qx++)
                fb_draw_pixel(fb, x + qx, y + py, pixels[py * S + qx]);
        return;
    }
    for (int py = 0; py < px; py++) {
        int y0 = py * S / px, y1 = (py + 1) * S / px;
        for (int qx = 0; qx < px; qx++) {
            int x0 = qx * S / px, x1 = (qx + 1) * S / px;
            unsigned a = 0, r = 0, gg = 0, b = 0, n = 0;
            for (int sy = y0; sy < y1; sy++)
                for (int sx = x0; sx < x1; sx++) {
                    uint32_t c = pixels[sy * S + sx];
                    a += c >> 24; r += (c >> 16) & 0xFF; gg += (c >> 8) & 0xFF; b += c & 0xFF; n++;
                }
            if (!n) continue;
            fb_draw_pixel(fb, x + qx, y + py,
                          ((a / n) << 24) | ((r / n) << 16) | ((gg / n) << 8) | (b / n));
        }
    }
}

void icon_grid_draw_tile(Framebuffer *fb, const IconGrid *g, int tx, int ty,
                         const char *label, const uint32_t *icon,
                         uint32_t letter_color, bool highlight) {
    fb_fill_rounded_rect(fb, tx, ty, g->tile_w, g->tile_h, TILE_RADIUS,
                         highlight ? TILE_HL_BG : TILE_BG);
    fb_draw_rounded_rect(fb, tx, ty, g->tile_w, g->tile_h, TILE_RADIUS, TILE_BORDER);

    int px = g->icon_px > 0 ? g->icon_px : ICON_GRID_ICON_SIZE;
    char letter = label[0];
    if (letter >= 'a' && letter <= 'z') letter -= 32;

    if (g->view == GRID_VIEW_LIST) {
        /* A row: icon at the left, the name beside it, left-aligned */
        int icon_x = tx + 10, icon_y = ty + (g->tile_h - px) / 2;
        if (icon) draw_ppm_icon(fb, icon_x, icon_y, px, icon);
        else draw_letter_icon(fb, icon_x, icon_y, px, letter, letter_color);
        int name_x = icon_x + px + 14;
        char fit[128];
        icon_grid_fit_label(fit, sizeof fit, label, g->tile_w - (name_x - tx) + LABEL_PAD);
        fb_draw_text(fb, name_x, ty + (g->tile_h - 7 * LABEL_SCALE) / 2, fit, LABEL_COLOR, LABEL_SCALE);
        return;
    }

    /* Icon — centred horizontally, 8 px from top of tile */
    int icon_x = tx + (g->tile_w - px) / 2;
    int icon_y = ty + (g->view == GRID_VIEW_SMALL ? 6 : 8);
    if (icon) draw_ppm_icon(fb, icon_x, icon_y, px, icon);
    else draw_letter_icon(fb, icon_x, icon_y, px, letter, letter_color);

    /* Label — centred below icon */
    char fit[128];
    if (g->view == GRID_VIEW_SMALL) {
        /* two lines, so a name like "Control Panel" reads in full */
        char l2[128];
        icon_grid_wrap_label(fit, l2, sizeof fit, label, g->tile_w);
        int ly = icon_y + px + 8;   /* clear of the icon, and both lines inside the 94 px tile */
        text_draw_centered(fb, tx + g->tile_w / 2, ly, fit, LABEL_COLOR, LABEL_SCALE);
        if (l2[0]) text_draw_centered(fb, tx + g->tile_w / 2, ly + 7 * LABEL_SCALE + 2, l2, LABEL_COLOR, LABEL_SCALE);
        return;
    }
    icon_grid_fit_label(fit, sizeof fit, label, g->tile_w);
    int label_y = icon_y + px + (px >= ICON_GRID_ICON_SIZE ? 10 : 6);
    text_draw_centered(fb, tx + g->tile_w / 2, label_y, fit, LABEL_COLOR, LABEL_SCALE);
}

void icon_grid_fit_label(char *dst, size_t size, const char *label, int tile_w) {
    if (size == 0) {
        return;
    }
    int max_w = tile_w - 2 * LABEL_PAD;
    size_t keep = strlen(label);
    bool cut = false;
    if (text_measure_width(label, LABEL_SCALE) > max_w) {
        int room = (max_w - text_measure_width("...", LABEL_SCALE)) / text_measure_width("M", LABEL_SCALE);
        keep = utf8_prefix_bytes(label, room > 0 ? (size_t)room : 0);
        cut = true;
    }
    if (keep + (cut ? 3 : 0) > size - 1) {
        keep = utf8_cut_boundary(label, size > 4 ? size - 4 : 0);
        cut = true;
    }
    while (cut && keep > 0 && label[keep - 1] == ' ') {
        keep--;
    }
    memcpy(dst, label, keep);
    snprintf(dst + keep, size - keep, "%s", cut ? "..." : "");
}

void icon_grid_wrap_label(char *line1, char *line2, size_t size, const char *label, int tile_w) {
    if (size == 0) {
        return;
    }
    line2[0] = '\0';
    int max_w = tile_w - 4;        /* the SMALL tile spends only 2 px per side on padding */
    size_t len = strlen(label);
    if (text_measure_width(label, LABEL_SCALE) <= max_w && len < size) {
        memcpy(line1, label, len + 1);
        return;
    }
    /* the longest whole-code-point prefix that fits, preferably ending before a space */
    size_t best = 0, brk = 0;
    for (size_t i = 1; i <= len; i++) {
        if (utf8_cut_boundary(label, i) != i) continue;
        char tmp[128];
        size_t n = i < sizeof tmp - 1 ? i : sizeof tmp - 1;
        memcpy(tmp, label, n);
        tmp[n] = '\0';
        if (text_measure_width(tmp, LABEL_SCALE) > max_w) break;
        best = i;
        if (label[i] == ' ') brk = i;
    }
    size_t cut = brk ? brk : (best ? best : 1);
    if (cut >= size) cut = utf8_cut_boundary(label, size - 1);
    memcpy(line1, label, cut);
    line1[cut] = '\0';
    const char *rest = label + cut;
    while (*rest == ' ') rest++;
    icon_grid_fit_label(line2, size, rest, tile_w + 2 * LABEL_PAD - 4);
}

void icon_grid_draw_ring(Framebuffer *fb, int x, int y, int w, int h) {
    icon_grid_draw_ring_r(fb, x, y, w, h, TILE_RADIUS);
}

void icon_grid_draw_ring_r(Framebuffer *fb, int x, int y, int w, int h, int radius) {
    ui_focus_ring(fb, x, y, w, h, radius, true);
}

void icon_grid_draw_selection(Framebuffer *fb, const IconGrid *g, int tx, int ty) {
    icon_grid_draw_ring(fb, tx, ty, g->tile_w, g->tile_h);
}

void icon_grid_draw_paging(Framebuffer *fb, const IconGrid *g, int page, int pages) {
    /* Chevrons are decoration only — icon_grid_page_hit() hit-tests the page-flip
     * bands against SCREEN_SAFE_*. They sit in the visible band beside the grid. */
    int ay = g->top + g->content_h / 2 - 10;
    if (page > 0)
        fb_draw_text(fb, SCREEN_VISIBLE_LEFT + 10, ay, "<", CHEVRON_COLOR, 3);
    if (page < pages - 1)
        fb_draw_text(fb, SCREEN_VISIBLE_RIGHT - 20, ay, ">", CHEVRON_COLOR, 3);

    if (pages <= 1) return;

    int dot_r   = 5;
    int dot_gap = 20;
    int total_w = pages * dot_r * 2 + (pages - 1) * (dot_gap - dot_r * 2);
    int sx = fb->width / 2 - total_w / 2;
    int y  = SCREEN_VISIBLE_BOTTOM - 15;
    for (int i = 0; i < pages; i++)
        fb_fill_circle(fb, sx + i * dot_gap, y, dot_r,
                       (i == page) ? DOT_ACTIVE : DOT_INACTIVE);
}

int icon_grid_hit(const IconGrid *g, int count_on_page, int x, int y) {
    for (int i = 0; i < count_on_page; i++) {
        int tx, ty;
        icon_grid_tile_xy(g, i, &tx, &ty);
        if (x >= tx && x < tx + g->tile_w && y >= ty && y < ty + g->tile_h)
            return i;
    }
    return -1;
}

int icon_grid_page_hit(int x, int page, int pages) {
    if (x < SCREEN_SAFE_LEFT + PAGE_EDGE_BAND && page > 0) return -1;
    if (x > SCREEN_SAFE_RIGHT - PAGE_EDGE_BAND && page < pages - 1) return 1;
    return 0;
}

int icon_grid_gesture_deadzone(void) { return lv_drag_deadzone(); }

void icon_grid_gesture_press(IconGridGesture *s, int tile, int x, int y) {
    s->armed = true;
    s->swipe = false;
    s->tile = tile;
    s->x0 = x;
    s->y0 = y;
}

void icon_grid_gesture_move(IconGridGesture *s, int x, int y) {
    if (!s->armed || s->swipe) return;     /* a swipe stays one if the finger returns */
    int dx = x - s->x0, dy = y - s->y0;
    int z = icon_grid_gesture_deadzone();
    if (dx > z || dx < -z || dy > z || dy < -z) s->swipe = true;
}

int icon_grid_gesture_release(IconGridGesture *s, const IconGrid *g, int tile_now,
                              int x, int y, int page, int pages, int *flip) {
    *flip = 0;
    if (!s->armed) return ICON_GRID_G_NONE;
    icon_grid_gesture_move(s, x, y);
    s->armed = false;
    if (!s->swipe)
        return (s->tile >= 0 && tile_now == s->tile) ? s->tile : ICON_GRID_G_NONE;
    int dx = x - s->x0, dy = y - s->y0;
    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    if (adx < g->tile_w / 3 || adx <= ady) return ICON_GRID_G_NONE;  /* vertical or short: cancel */
    int dir = dx < 0 ? 1 : -1;
    int np = page + dir;
    if (np < 0 || np > pages - 1) return ICON_GRID_G_NONE;
    *flip = dir;
    return ICON_GRID_G_FLIP;
}

uint32_t *icon_grid_load_icon(const char *path) {
    if (!path || !path[0]) return NULL;

    int w, h;
    uint32_t *raw = ppm_load(path, &w, &h);
    if (!raw) return NULL;
    if (w == ICON_GRID_ICON_SIZE && h == ICON_GRID_ICON_SIZE) return raw;

    uint32_t *scaled = ppm_scale(raw, w, h, ICON_GRID_ICON_SIZE, ICON_GRID_ICON_SIZE);
    free(raw);
    return scaled;
}

uint32_t icon_grid_letter_color(const char *label) {
    unsigned h = 0;
    for (const char *p = label; *p; p++)
        h = h * 31 + (unsigned char)*p;
    return LETTER_COLORS[h % NUM_LETTER_COLORS];
}

int icon_grid_nav(const IconGrid *g, int count, int cur, UiDir d, bool fresh) {
    if (cur < 0) return cur;
    switch (d) {
    case UI_DIR_RIGHT: return cur + 1 < count       ? cur + 1       : fresh ? 0         : cur;
    case UI_DIR_LEFT:  return cur > 0               ? cur - 1       : fresh ? count - 1 : cur;
    case UI_DIR_DOWN:  return cur + g->cols < count ? cur + g->cols : cur;
    default:           return cur - g->cols >= 0    ? cur - g->cols : cur;
    }
}

/* The bar's stops in `bar`, left to right: back, the marks in index order,
 * message, power (unless NOPOWER).  Returns how many (stops[] holds MARKS_MAX + 3). */
static int bar_stops(unsigned bar, int *stops) {
    int n = 0;
    if (bar & ICON_GRID_BAR_BACK) {
        stops[n++] = ICON_GRID_NAV_BACK;
    }
    for (int i = 0; i < ICON_GRID_MARKS_MAX; i++) {
        if (bar & ICON_GRID_BAR_MARK(i)) {
            stops[n++] = ICON_GRID_NAV_MARK(i);
        }
    }
    if (bar & ICON_GRID_BAR_MSG) {
        stops[n++] = ICON_GRID_NAV_MSG;
    }
    if (!(bar & ICON_GRID_BAR_NOPOWER)) {
        stops[n++] = ICON_GRID_NAV_POWER;
    }
    return n;
}

/* A stop's place in the bar, left to right (all stops, shown or not). */
static int stop_rank(int stop) {
    return stop == ICON_GRID_NAV_BACK ? 0
         : stop == ICON_GRID_NAV_MSG  ? 1 + ICON_GRID_MARKS_MAX
         : stop == ICON_GRID_NAV_POWER ? 2 + ICON_GRID_MARKS_MAX
         : 1 + ICON_GRID_MARK_OF(stop);
}

int icon_grid_bar_resolve(int stop, unsigned bar) {
    int stops[ICON_GRID_MARKS_MAX + 3];
    int n = bar_stops(bar, stops);
    if (n == 0) {
        return stop;
    }
    int best = 0, bd = 1000, r = stop_rank(stop);
    for (int i = 0; i < n; i++) {
        int d = stop_rank(stops[i]) - r;
        if (d == 0) {
            return stop;
        }
        int ad = d < 0 ? -d : d;
        if (ad < bd || (ad == bd && d > 0)) {       /* the nearer; a tie goes right */
            bd = ad;
            best = i;
        }
    }
    return stops[best];
}

/* Where the bar is entered with no better idea: the power button, else its first stop (back). */
static int bar_default(unsigned bar) {
    int stops[ICON_GRID_MARKS_MAX + 3];
    int n = bar_stops(bar, stops);
    return n == 0 || stops[n - 1] == ICON_GRID_NAV_POWER ? ICON_GRID_NAV_POWER : stops[0];
}

/* The tile the bar hands back to: the one Up/pane-switch left from when it is on
 * `page`, else the page's first; the bar's default stop when the grid is empty. */
static int grid_return(const IconGrid *g, int count, int page, int from, unsigned bar) {
    int base = page * g->per_page;
    if (count <= 0) return bar_default(bar);
    if (from >= base && from < base + g->per_page && from < count) return from;
    return base < count ? base : count - 1;
}

/* The bar is a pane of its own (icon_grid_focus_frame switches to it): arrows
 * inside the grid never leave it, Up from the top row stays.  The bar stops,
 * left to right: back, the marks in index order, message, power. */
int icon_grid_nav_bar(const IconGrid *g, int count, int page, int cur,
                      int *from, UiDir d, unsigned bar, bool fresh) {
    if (cur < -1) {
        int stops[ICON_GRID_MARKS_MAX + 3], at = 0;
        int n = bar_stops(bar, stops);
        if (n == 0) {
            return cur;
        }
        cur = icon_grid_bar_resolve(cur, bar);       /* a stop that went: the nearest */
        while (at < n - 1 && stops[at] != cur) {
            at++;
        }
        if (d == UI_DIR_LEFT) {
            return at > 0 ? stops[at - 1] : cur;
        }
        if (d == UI_DIR_RIGHT) {
            return at < n - 1 ? stops[at + 1] : cur;
        }
        return d == UI_DIR_DOWN && fresh ? grid_return(g, count, page, *from, bar) : cur;
    }
    int base = page * g->per_page;
    if (d == UI_DIR_UP && cur >= base && cur < base + g->cols) return cur;
    return icon_grid_nav(g, count, cur, d, fresh);
}

/* ── Home-grid focus model (icon_grid.h) ──────────────────────────────────── */

void icon_grid_focus_init(IconGridFocus *f) {
    f->sel = -1;
    f->shown = false;
    f->bar_from = -1;
}

int icon_grid_focus_dir(bool up, bool down, bool left, bool right) {
    return up ? UI_DIR_UP : down ? UI_DIR_DOWN : left ? UI_DIR_LEFT
         : right ? UI_DIR_RIGHT : -1;
}

/* The shown page's tile in the selection's slot, clamped to what the page
 * holds; the bar's default stop when there are no tiles. */
static int focus_anchor(const IconGrid *g, int count, int page, int slot, unsigned bar) {
    if (count <= 0) return bar_default(bar);
    int base = page * g->per_page;
    int idx = base + (slot > 0 ? slot : 0);
    return idx < count ? idx : count - 1;
}

int icon_grid_focus_frame(const IconGrid *g, int count, int *page,
                          IconGridFocus *f, bool touch_press, int dir,
                          bool enter, unsigned bar, int pane, bool back,
                          bool fresh) {
    int pages = icon_grid_pages(g, count);
    if (*page >= pages) *page = pages - 1;
    if (*page < 0) *page = 0;

    if (touch_press) f->shown = false;

    /* A bar stop went while selected: the nearest one left, ring state kept. */
    if (f->sel < -1) f->sel = icon_grid_bar_resolve(f->sel, bar);

    /* The page invariant: a list that shrank, then a page flipped under the
     * selection. */
    if (f->sel >= count) f->sel = count > 0 ? count - 1 : -1;
    if (f->sel >= 0 && f->sel / g->per_page != *page)
        f->sel = focus_anchor(g, count, *page, f->sel % g->per_page, bar);

    bool seen = f->shown;

    /* Pane switch (LB/RB, Tab): grid <-> bar, the ring shown at once; Back on the
     * bar returns to the grid.  Either is the frame's one key, so no arrow. */
    bool in_bar = f->sel < -1;
    if (pane != 0 || (back && in_bar && f->shown)) {
        if (in_bar) {
            f->sel = grid_return(g, count, *page, f->bar_from, bar);
            if (f->sel >= 0) *page = f->sel / g->per_page;
        } else if (pane != 0) {
            if (f->sel >= 0) f->bar_from = f->sel;
            f->sel = bar_default(bar);
        }
        f->shown = true;
        return -1;
    }

    if (dir >= 0 || enter) {
        if (!f->shown) {
            f->shown = true;
            if (f->sel == -1) f->sel = focus_anchor(g, count, *page, 0, bar);
        } else if (dir >= 0) {
            if (f->sel == -1) f->sel = focus_anchor(g, count, *page, 0, bar);
            int next = icon_grid_nav_bar(g, count, *page, f->sel,
                                          &f->bar_from, (UiDir)dir, bar, fresh);
            if (next < count) {           /* Down from the bar with no tiles stays */
                f->sel = next;
                if (next >= 0) *page = next / g->per_page;
            }
        }
    }

    if (enter && seen && dir < 0 && f->sel != -1) return f->sel;
    return -1;
}

void icon_grid_focus_land(const IconGrid *g, IconGridFocus *f, int *page,
                          int idx) {
    f->sel = idx;
    if (idx >= 0) *page = idx / g->per_page;
}

int icon_grid_touch(IconGridTouch *s, const IconGrid *g, int count, int *page,
                    const TouchState *ts, int bar_target) {
    int pages = icon_grid_pages(g, count);
    int start = *page * g->per_page;
    int on = count - start;
    if (on > g->per_page) on = g->per_page;
    if (on < 0) on = 0;
    int ti = icon_grid_hit(g, on, ts->x, ts->y);
    int tile = ti >= 0 ? start + ti : -1;
    if (ts->pressed) {
        s->bar = bar_target < -1 ? bar_target : 0;
        s->gest.armed = false;
        if (!s->bar) {
            int flip = tile >= 0 ? 0 : icon_grid_page_hit(ts->x, *page, pages);
            if (flip) *page += flip;                       /* an edge band acts on the press */
            else icon_grid_gesture_press(&s->gest, tile, ts->x, ts->y);   /* a swipe may start in a gap */
        }
    }
    /* A swipe is latched while the finger is down; no else: a quick tap has press and release in one poll. */
    if (ts->held || ts->released) icon_grid_gesture_move(&s->gest, ts->x, ts->y);
    if (!ts->released) return -1;
    if (s->bar) {
        int b = s->bar;
        s->bar = 0;
        return bar_target == b ? b : -1;
    }
    int flip = 0;
    int r = icon_grid_gesture_release(&s->gest, g, tile, ts->x, ts->y, *page, pages, &flip);
    if (r == ICON_GRID_G_FLIP) *page += flip;
    return r >= 0 ? r : -1;
}

int icon_grid_touch_hold(IconGridTouch *s, const TouchState *ts, uint32_t now, uint32_t hold_ms) {
    if (ts->pressed) {
        s->down_ms = now;
    }
    if (ts->released || !ts->held || !s->gest.armed || s->gest.swipe || s->gest.tile < 0 ||
        now - s->down_ms < hold_ms) {
        return -1;
    }
    s->gest.armed = false;   /* the release opens nothing */
    return s->gest.tile;
}

/* ── Dragging the tile being moved (MOVE mode) ──────────────────────────────── */
void icon_grid_drag_press(IconGridDrag *d, int x, int y, int tx, int ty) {
    memset(d, 0, sizeof *d);
    d->armed = true;
    d->x0 = d->x = x;
    d->y0 = d->y = y;
    d->off_x = x - tx;
    d->off_y = y - ty;
}

bool icon_grid_drag_move(IconGridDrag *d, int x, int y) {
    if (!d->armed) return false;
    d->x = x;
    d->y = y;
    if (!d->active) {
        int z = icon_grid_gesture_deadzone();
        int dx = x - d->x0, dy = y - d->y0;
        if (dx > z || dx < -z || dy > z || dy < -z) d->active = true;   /* once up, it stays up */
    }
    return d->active;
}

void icon_grid_drag_pos(const IconGridDrag *d, int *tx, int *ty) {
    *tx = d->x - d->off_x;
    *ty = d->y - d->off_y;
}

int icon_grid_drag_slot(const IconGrid *g, int count, int page, int x, int y) {
    int start = page * g->per_page;
    int on = count - start;
    if (on > g->per_page) on = g->per_page;
    if (on <= 0) return -1;
    int ti = icon_grid_hit(g, on, x, y);
    return ti >= 0 ? start + ti : -1;
}

int icon_grid_drag_edge(IconGridDrag *d, int page, int pages, uint32_t now) {
    int band = (d->armed && d->active) ? icon_grid_page_hit(d->x, page, pages) : 0;
    if (band != d->edge) {            /* entered, left or changed band: the dwell starts here */
        d->edge = band;
        d->edge_ms = now;
        return 0;
    }
    if (!band || now - d->edge_ms < ICON_GRID_DRAG_DWELL_MS) return 0;
    d->edge_ms = now;                 /* one flip per dwell */
    return band;
}

int icon_grid_drag_release(IconGridDrag *d, const IconGrid *g, int count, int page, int x, int y) {
    if (!d->armed) return ICON_GRID_DRAG_NONE;
    icon_grid_drag_move(d, x, y);
    bool was_active = d->active;
    d->armed = d->active = false;
    d->edge = 0;
    if (!was_active) return ICON_GRID_DRAG_TAP;
    int s = icon_grid_drag_slot(g, count, page, x, y);
    return s >= 0 ? s : ICON_GRID_DRAG_NONE;
}
