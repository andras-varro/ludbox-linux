/* top_bar.c — see top_bar.h. */
#include "top_bar.h"
#include "status_line.h"
#include "config.h"
#include "icon_grid.h"
#include "focus_ring.h"
#include <stdio.h>
#include <limits.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

_Static_assert(TB_MARKS_MAX == ICON_GRID_MARKS_MAX, "icon_grid.h mirrors the mark count");

#define TB_BG        RGB(40, 40, 58)
#define TB_RULE      RGB(60, 60, 80)
#define TB_INFO_FG   RGB(200, 200, 220)
#define TB_BACK_BG   RGB(35, 35, 50)
#define TB_TEXT_SCALE fb_ui_text(2)             /* message and info */
#define TB_CHAR_W    6              /* one glyph at scale 1, spacing included */

int top_bar_bottom(int visible_top, int safe_top) {
    int by_height = visible_top + TOP_BAR_MIN_H;
    int by_touch  = safe_top + TOP_BAR_MIN_TOUCH_H;
    return by_height > by_touch ? by_height : by_touch;
}

void top_bar_init(TopBar *t, bool has_back, bool has_power) {
    memset(t, 0, sizeof(*t));
    t->has_back = has_back;
    t->has_power = has_power;
    t->title_color = COLOR_WHITE;
    t->message_color = COLOR_ORANGE;
    t->right = t->right_buf;           /* empty until the first sample */
    t->cpu_pct = -1;
    button_init_full(&t->back, 0, 0, TOP_BAR_BTN_W, TOP_BAR_MIN_H, "<",
                     TB_BACK_BG, COLOR_WHITE, BTN_HIGHLIGHT_COLOR, fb_ui_text(3));
    button_init_full(&t->power, 0, 0, TOP_BAR_BTN_W, TOP_BAR_MIN_H, "",
                     BTN_EXIT_COLOR, COLOR_WHITE, BTN_HIGHLIGHT_COLOR, fb_ui_text(2));
}

static int clamp_i(int v, int lo, int hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static int marks_n(const TopBar *t) {
    return t->marks ? (t->n_marks < TB_MARKS_MAX ? t->n_marks : TB_MARKS_MAX) : 0;
}

/* The CPU chip: a square IC body in the load colour with the number in it, four metal legs
 * on each side and a pin-1 dot.  Fixed size, from the widest text ("99"), so the bar never
 * shifts.  The side is the wider of the text box's width and height (the width, at every
 * scale), so the chip is exactly as wide as the old rectangle; legs on top and bottom fit
 * the minimum bar height at every scale, tightest at 125 % (52 of 55 rows). */
#define TB_CPU_GREEN   RGB(70, 190, 90)
#define TB_CPU_YELLOW  RGB(235, 195, 50)
#define TB_CPU_RED     RGB(215, 60, 55)
#define TB_CPU_DARK    RGB(15, 15, 25)     /* the number on green and yellow */
#define TB_CPU_LEG     RGB(170, 170, 185)  /* metal, so the load colour stays on the body */
static int cpu_chip_pin(void) { return fb_ui_pc(3); }
static int cpu_chip_side(void) {
    int w = text_measure_width("99", TB_TEXT_SCALE) + 2 * fb_ui_pc(4);
    int h = text_measure_height(TB_TEXT_SCALE) + 2 * fb_ui_pc(3);
    return w > h ? w : h;
}
int top_bar_cpu_chip_w(void) { return cpu_chip_side() + 2 * cpu_chip_pin(); }

void top_bar_compute(TopBarLayout *L, const TopBar *t, const TbExtents *e) {
    memset(L, 0, sizeof(*L));
    L->left = e->vis_left;
    L->right = e->vis_right;
    L->top = e->top;
    L->bottom = e->bottom;
    L->h = e->bottom - e->top;
    L->msg_chars = -1;
    L->title_chars = -1;

    /* The pressable extent is consumed from both ends: back and message from
     * the left, power and info from the right.  What is left is the title's. */
    int lo = e->safe_left, hi = e->safe_right;
    if (t->has_back) {
        L->back.x = lo;
        L->back.w = TOP_BAR_BTN_W;
        lo += TOP_BAR_BTN_W;
    }
    int n_marks = marks_n(t);
    for (int i = 0; i < n_marks; i++) {   /* left marks, in table order, left to right */
        const TbMark *m = &t->marks[i];
        if (m->right || !m->shown(t)) continue;
        L->mark[i].x = lo;
        L->mark[i].w = m->width();
        lo += L->mark[i].w;
        if (m->page) L->tap |= 1u << i;
    }
    if (t->has_power) {
        hi -= TOP_BAR_BTN_W;
        L->power.x = hi;
        L->power.w = TOP_BAR_BTN_W;
    }
    if (t->right && t->right[0]) {
        int w = text_measure_width(t->right, TB_TEXT_SCALE);
        L->info.w = w;
        L->info.x = hi - TOP_BAR_PAD - w;
        if (L->info.x < lo) L->info.x = lo;
        hi = L->info.x;
    }
    for (int i = 0; i < n_marks; i++) {   /* right marks, left of the clock, the first nearest it */
        const TbMark *m = &t->marks[i];
        if (!m->right || !m->shown(t)) continue;
        TbSpan *s = &L->mark[i];
        s->w = m->width();
        s->x = hi - TOP_BAR_PAD - s->w;
        if (s->x < lo) s->x = lo;
        hi = s->x;
        if (m->page) L->tap |= 1u << i;
    }
    if (t->message && t->message[0]) {
        int w = text_measure_width(t->message, TB_TEXT_SCALE) + 2 * TOP_BAR_PAD;
        if (lo + w > hi) {               /* no room: cut, never overlap the info */
            w = hi - lo > 0 ? hi - lo : 0;
            int text_room = w - 2 * TOP_BAR_PAD;
            L->msg_chars = text_room > 0 ? text_room / (TB_CHAR_W * TB_TEXT_SCALE) : 0;
        }
        L->msg.x = lo;
        L->msg.w = w;
        lo += w;
    }

    if (t->title && t->title[0]) {
        int free_lo = lo + TOP_BAR_PAD, free_hi = hi - TOP_BAR_PAD - t->title_extra;
        int room = free_hi - free_lo;
        int smin = fb_ui_text(1), smax = clamp_i(fb_ui_text(t->title_scale ? t->title_scale : 3), smin, fb_ui_text(3));
        int w = 0, scale = 0, chars = -1;
        for (int s = smax; s >= smin && !scale; s--) {
            int tw = text_measure_width(t->title, s);
            if (tw <= room) { scale = s; w = tw; }
        }
        if (!scale && t->title_cut) {
            int keep = room / (TB_CHAR_W * smin) - 2;       /* the ".." takes two */
            if (keep >= 3) { scale = smin; chars = keep; w = (keep + 2) * TB_CHAR_W * smin; }
        }
        if (scale) {
            L->title_scale = scale;
            L->title_chars = chars;
            L->title_w = w;
            /* On the screen's centre when that clears the neighbours, else as
             * near it as the room allows. */
            int cx = (e->vis_left + e->vis_right) / 2;
            L->title_x = clamp_i(cx - w / 2, free_lo, free_hi - w);
        }
    }
}

static bool span_has(TbSpan s, int x) {
    return s.w > 0 && x >= s.x && x < s.x + s.w;
}

TbHit top_bar_hit(const TopBarLayout *L, int x, int y) {
    if (y < L->top || y >= L->bottom) return TB_NONE;
    if (span_has(L->power, x)) return TB_POWER;
    if (span_has(L->back, x)) return TB_BACK;
    if (span_has(L->msg, x))  return TB_MSG;
    for (int i = 0; i < TB_MARKS_MAX; i++)
        if ((L->tap >> i & 1u) && span_has(L->mark[i], x)) return TB_MARK(i);
    return TB_NONE;
}

UiRect top_bar_ring_rect(const TopBarLayout *L, TbHit which) {
    TbSpan s = { 0, 0 };
    if (which == TB_BACK) s = L->back;
    else if (which == TB_POWER) s = L->power;
    else if (which == TB_MSG) s = L->msg;
    else if (which >= TB_MARK0 && which < TB_MARK(TB_MARKS_MAX)) s = L->mark[which - TB_MARK0];
    UiRect r = { s.x + TOP_BAR_RING_INSET, L->top + TOP_BAR_RING_INSET,
                 s.w - 2 * TOP_BAR_RING_INSET, L->h - 2 * TOP_BAR_RING_INSET };
    if (s.w <= 0) { r.x = r.y = r.w = r.h = 0; }
    return r;
}

UiRect top_bar_button_draw_rect(const TopBarLayout *L, TbHit which) {
    TbSpan s = { 0, 0 };
    if (which == TB_BACK) s = L->back;
    else if (which == TB_POWER) s = L->power;
    UiRect r = { 0, 0, 0, 0 };
    if (s.w > 2 * TOP_BAR_BTN_INSET && L->h > 2 * TOP_BAR_BTN_INSET) {
        r.x = s.x + TOP_BAR_BTN_INSET;
        r.y = L->top + TOP_BAR_BTN_INSET;
        r.w = s.w - 2 * TOP_BAR_BTN_INSET;
        r.h = L->h - 2 * TOP_BAR_BTN_INSET;
    }
    return r;
}

/* Draw `b` (whose geometry is the full hit target) inside `r`: a copy, so the
 * Button the caller hit-tests keeps its whole rectangle. */
static void draw_inset_button(Framebuffer *fb, const Button *b, UiRect r, bool power) {
    if (r.w <= 0) return;
    Button v = *b;
    v.x = r.x; v.y = r.y; v.width = r.w; v.height = r.h;
    if (power) { v.draw_icon = icon_draw_power; button_draw(fb, &v); }
    else button_draw(fb, &v);
}

static void place_button(Button *b, TbSpan s, const TopBarLayout *L, bool present) {
    b->x = s.x;
    b->y = L->top;
    b->width = s.w;
    b->height = L->h;
    b->disabled = !present;          /* an absent button takes no tap and no focus */
}

void top_bar_layout(TopBar *t) {
    TbExtents e;
    e.vis_left = SCREEN_VISIBLE_LEFT;   e.vis_right = SCREEN_VISIBLE_RIGHT;
    e.safe_left = SCREEN_SAFE_LEFT;     e.safe_right = SCREEN_SAFE_RIGHT;
    e.top = SCREEN_VISIBLE_TOP;         e.bottom = TOP_BAR_BOTTOM;
    top_bar_compute(&t->L, t, &e);
    place_button(&t->back, t->L.back, &t->L, t->has_back);
    place_button(&t->power, t->L.power, &t->L, t->has_power);
}

/* src's first `chars` characters then "..", into out; chars < 0 = all of it. */
static const char *cut_text(char *out, size_t n, const char *src, int chars) {
    if (chars < 0) return src;
    size_t keep = (size_t)chars;
    if (keep > n - 3) keep = n - 3;
    memcpy(out, src, keep);
    out[keep] = '.';
    out[keep + 1] = '.';
    out[keep + 2] = '\0';
    return out;
}

#define TB_NET_ON     COLOR_WHITE
#define TB_NET_SEEK   RGB(150, 180, 230)
#define TB_NET_DIM    RGB(80, 80, 105)
#define TB_NET_CROSS  RGB(230, 60, 60)

/* The Wi-Fi fan: a 90-degree wedge, apex (ax, ay) at the bottom, in four bands
 * (dot, three arcs), 2x2 supersampled in quarter pixels. */
static void draw_fan(Framebuffer *fb, int ax, int ay, int R, int lit, uint32_t on) {
    static const uint8_t alpha[5] = { 0, 64, 128, 191, 255 };
    int q = 4 * R, lo[4], hi[4];
    lo[0] = 0;
    hi[0] = q / 4;
    for (int k = 1; k < 4; k++) {
        lo[k] = k * q / 4 + q / 10;
        hi[k] = (k + 1) * q / 4;
    }
    int half = R * 3 / 4 + 1;
    for (int y = ay - R; y < ay; y++) {
        for (int x = ax - half; x < ax + half; x++) {
            int cover = 0, band = -1;
            for (int s = 0; s < 4; s++) {
                int dx = 4 * (x - ax) + (s & 1 ? 3 : 1);
                int dy = 4 * ay - (4 * y + (s & 2 ? 3 : 1));
                if (dy <= 0 || dx > dy || -dx > dy) {
                    continue;
                }
                int r2 = dx * dx + dy * dy;
                for (int k = 0; k < 4; k++) {
                    if (r2 >= lo[k] * lo[k] && r2 <= hi[k] * hi[k]) {
                        cover++;
                        band = k;
                        break;
                    }
                }
            }
            if (cover) {
                fb_draw_pixel_alpha(fb, x, y, band < lit ? on : TB_NET_DIM, alpha[cover]);
            }
        }
    }
}

/* The wired glyph, a network tree on a 24-unit grid at (ox, oy). */
static void draw_wired(Framebuffer *fb, int ox, int oy, uint32_t c) {
    static const int8_t box[][4] = {
        { 8, 2, 16, 9 }, { 11, 9, 13, 12 }, { 5, 12, 19, 14 }, { 5, 14, 7, 16 },
        { 17, 14, 19, 16 }, { 2, 16, 10, 22 }, { 14, 16, 22, 22 },
    };
    for (size_t i = 0; i < sizeof(box) / sizeof(box[0]); i++) {
        int x0 = ox + fb_ui_pc(box[i][0]), y0 = oy + fb_ui_pc(box[i][1]);
        fb_fill_rect(fb, x0, y0, ox + fb_ui_pc(box[i][2]) - x0, oy + fb_ui_pc(box[i][3]) - y0, c);
    }
}

/* A red cross centred on (cx, cy), kept clear of the glyph under it by a bar-coloured rim. */
static void draw_cross(Framebuffer *fb, int cx, int cy, int h) {
    int th = fb_ui_pc(2);
    fb_draw_thick_line(fb, cx - h, cy - h, cx + h, cy + h, th + 2, TB_BG);
    fb_draw_thick_line(fb, cx - h, cy + h, cx + h, cy - h, th + 2, TB_BG);
    fb_draw_thick_line(fb, cx - h, cy - h, cx + h, cy + h, th, TB_NET_CROSS);
    fb_draw_thick_line(fb, cx - h, cy + h, cx + h, cy - h, th, TB_NET_CROSS);
}

void top_bar_draw_net(Framebuffer *fb, const TopBar *t, TbSpan s, int top, int h) {
    if (s.w <= 0) {
        return;
    }
    int cx = s.x + s.w / 2, R = fb_ui_pc(24);
    int cross_x = cx + R * 5 / 8, cross_y = top + (h + R) / 2 - R / 4, cross_h = R / 5;
    switch (t->net) {
    case TB_NET_WIRED_ON:
    case TB_NET_WIRED_OFF:
        draw_wired(fb, cx - fb_ui_pc(12), top + (h - R) / 2,
                   t->net == TB_NET_WIRED_ON ? TB_NET_ON : TB_NET_DIM);
        break;
    case TB_NET_WIFI_ON:
        draw_fan(fb, cx, top + (h + R) / 2, R, t->net_lit, TB_NET_ON);
        break;
    case TB_NET_WIFI_SEARCH:
        draw_fan(fb, cx, top + (h + R) / 2, R, t->net_lit, TB_NET_SEEK);
        break;
    case TB_NET_WIFI_OFF:
        draw_fan(fb, cx, top + (h + R) / 2, R, 0, TB_NET_DIM);
        break;
    case TB_NET_NONE:
        break;
    }
    if (t->net == TB_NET_WIRED_OFF || t->net == TB_NET_WIFI_OFF) {
        draw_cross(fb, cross_x, cross_y, cross_h);
    }
}

#define TB_BT_LIT  RGB(90, 150, 255)

/* The Bluetooth rune: a vertical stem with a bowtie of two chevrons.  Dim when the
 * adapter is off, white when on, blue while a link is up. */
void top_bar_draw_bt(Framebuffer *fb, const TopBar *t, TbSpan s, int top, int h) {
    if (s.w <= 0) {
        return;
    }
    uint32_t c = t->bt == TB_BT_CONNECTED ? TB_BT_LIT : t->bt == TB_BT_ON ? TB_NET_ON : TB_NET_DIM;
    int cx = s.x + s.w / 2, cy = top + h / 2;
    int H = fb_ui_pc(11), w = H / 2, th = fb_ui_pc(2);
    fb_draw_thick_line(fb, cx, cy - H, cx, cy + H, th, c);
    fb_draw_thick_line(fb, cx, cy - H, cx + w, cy - H / 2, th, c);
    fb_draw_thick_line(fb, cx + w, cy - H / 2, cx - w, cy + H / 2, th, c);
    fb_draw_thick_line(fb, cx, cy + H, cx + w, cy + H / 2, th, c);
    fb_draw_thick_line(fb, cx + w, cy + H / 2, cx - w, cy - H / 2, th, c);
}

/* The chip, in the colour of the smoothed load, with the live number in it. */
void top_bar_draw_cpu(Framebuffer *fb, const TopBar *t, TbSpan s, int top, int h) {
    if (s.w <= 0) {
        return;
    }
    CpuBand band = t->cpu_seeded ? cpu_mark_band(t->cpu_s256) : CPU_BAND_GREEN;
    uint32_t fill = band == CPU_BAND_RED ? TB_CPU_RED : band == CPU_BAND_YELLOW ? TB_CPU_YELLOW : TB_CPU_GREEN;
    uint32_t ink = band == CPU_BAND_RED ? COLOR_WHITE : TB_CPU_DARK;
    int pin = cpu_chip_pin(), side = cpu_chip_side();
    int pt = fb_ui_pc(2) < 2 ? 2 : fb_ui_pc(2);                 /* leg thickness */
    int x0 = s.x + pin, y0 = top + (h - side) / 2;
    for (int k = 1; k <= 4; k++) {
        int o = side * k / 5 - pt / 2;
        fb_fill_rect(fb, x0 - pin, y0 + o, pin, pt, TB_CPU_LEG);   /* left and right */
        fb_fill_rect(fb, x0 + side, y0 + o, pin, pt, TB_CPU_LEG);
        fb_fill_rect(fb, x0 + o, y0 - pin, pt, pin, TB_CPU_LEG);   /* top and bottom */
        fb_fill_rect(fb, x0 + o, y0 + side, pt, pin, TB_CPU_LEG);
    }
    int c = fb_ui_pc(1) < 1 ? 1 : fb_ui_pc(1);                  /* the package's cut corners */
    fb_fill_rect(fb, x0 + c, y0, side - 2 * c, side, fill);
    fb_fill_rect(fb, x0, y0 + c, c, side - 2 * c, fill);
    fb_fill_rect(fb, x0 + side - c, y0 + c, c, side - 2 * c, fill);
    int d = fb_ui_pc(3) < 2 ? 2 : fb_ui_pc(3);                  /* pin-1 dot, clear of the number */
    fb_fill_rect(fb, x0 + d, y0 + d, d, d, ink);
    char txt[8];
    cpu_mark_text(txt, sizeof txt, t->cpu_pct);
    text_draw_centered(fb, x0 + side / 2, y0 + side / 2, txt, ink, TB_TEXT_SCALE);
}

/* Every mark with a span, in table order; right_only: only the right marks (the info repaint). */
static void draw_marks(Framebuffer *fb, const TopBar *t, const TopBarLayout *L, bool right_only) {
    for (int i = 0; i < marks_n(t); i++)
        if (L->mark[i].w > 0 && (!right_only || t->marks[i].right))
            t->marks[i].draw(fb, t, L->mark[i], L->top, L->h);
}

void top_bar_draw(Framebuffer *fb, TopBar *t) {
    top_bar_layout(t);
    const TopBarLayout *L = &t->L;
    int cy = L->top + L->h / 2;       /* the whole bar's middle, not the pressable part's */

    fb_fill_rect(fb, L->left, L->top, L->right - L->left, L->h, TB_BG);
    fb_fill_rect(fb, L->left, L->bottom, L->right - L->left, 1, TB_RULE);

    if (L->msg.w > 0 && L->msg_chars != 0) {
        char buf[64];
        const char *m = t->message;
        if (L->msg_chars >= 0) {           /* cut without the dots: it is a tap target's label */
            size_t keep = (size_t)L->msg_chars;
            if (keep > sizeof(buf) - 1) keep = sizeof(buf) - 1;
            memcpy(buf, m, keep);
            buf[keep] = '\0';
            m = buf;
        }
        fb_draw_text(fb, L->msg.x + TOP_BAR_PAD, cy - text_measure_height(TB_TEXT_SCALE) / 2,
                     m, t->message_color, TB_TEXT_SCALE);
    }
    if (L->title_scale) {
        char buf[96];
        text_draw_centered(fb, L->title_x + L->title_w / 2, cy,
                           cut_text(buf, sizeof(buf), t->title, L->title_chars),
                           t->title_color, L->title_scale);
    }
    if (L->info.w > 0)
        fb_draw_text(fb, L->info.x, cy - text_measure_height(TB_TEXT_SCALE) / 2,
                     t->right, TB_INFO_FG, TB_TEXT_SCALE);
    draw_marks(fb, t, L, false);

    if (t->has_back) draw_inset_button(fb, &t->back, top_bar_button_draw_rect(L, TB_BACK), false);
    if (t->has_power) draw_inset_button(fb, &t->power, top_bar_button_draw_rect(L, TB_POWER), true);
    t->drawn = *L;
}

void top_bar_receipt(const TopBar *t, const char *tag) {
    int pressable = t->L.bottom - SCREEN_SAFE_TOP;
    printf("%s: bar rows %d..%d (%d tall), %d pressable below safe top %d  %s\n",
           tag, t->L.top, t->L.bottom, t->L.h, pressable, SCREEN_SAFE_TOP,
           pressable >= TOP_BAR_MIN_TOUCH_H ? "ok" : "⚠ TOO FEW PRESSABLE ROWS");
}

/* ── The right-hand text ──────────────────────────────────────────────────── */

bool top_bar_info_due(TopBar *t, uint32_t now_ms) {
    if (t->info_next_ms && (int32_t)(now_ms - t->info_next_ms) < 0) return false;
    t->info_next_ms = now_ms + 1000;
    if (t->info_next_ms == 0) t->info_next_ms = 1;
    return true;
}

void top_bar_info_invalidate(TopBar *t) {
    t->info_next_ms = 0;
}

/* The chip's load: /proc is read only while the switch is on.  True when the number
 * or the colour band changed. */
static bool cpu_sample(TopBar *t) {
    if (!t->cpu_on) {
        memset(&t->cpu_prev, 0, sizeof(t->cpu_prev));
        t->cpu_seeded = false;
        t->cpu_pct = -1;
        t->cpu_s256 = 0;
        return false;
    }
    char stat_buf[2048] = "", up_buf[64] = "";
    FILE *f = fopen("/proc/stat", "r");
    if (f) { size_t n = fread(stat_buf, 1, sizeof(stat_buf) - 1, f); stat_buf[n] = '\0'; fclose(f); }
    f = fopen("/proc/uptime", "r");
    if (f) { size_t n = fread(up_buf, 1, sizeof(up_buf) - 1, f); up_buf[n] = '\0'; fclose(f); }
    CpuSnap cur = status_cpu_snap(stat_buf, up_buf);
    int pct = status_cpu_percent(&t->cpu_prev, &cur, (unsigned)sysconf(_SC_CLK_TCK));
    if (cur.valid) t->cpu_prev = cur;

    int before_pct = t->cpu_pct;
    CpuBand before = t->cpu_seeded ? cpu_mark_band(t->cpu_s256) : CPU_BAND_GREEN;
    if (pct >= 0) {
        t->cpu_s256 = cpu_mark_smooth(t->cpu_s256, pct, t->cpu_seeded);
        t->cpu_seeded = true;
    }
    t->cpu_pct = pct > CPU_MARK_CAP ? CPU_MARK_CAP : pct;
    CpuBand after = t->cpu_seeded ? cpu_mark_band(t->cpu_s256) : CPU_BAND_GREEN;
    return t->cpu_pct != before_pct || after != before;
}

bool top_bar_info_sample(TopBar *t) {
    bool chip_changed = cpu_sample(t);

    time_t now = time(NULL);
    struct tm tm;
    int hour = -1, min = -1;
    /* tzset() first: this process may outlive a zone change made by another one
     * (the Control Panel rewrites /etc/localtime), and glibc's localtime_r() reads
     * the zone only on its first call.  With TZ unset, tzset() is one stat() of
     * /etc/localtime and re-reads the file only if it changed. */
    tzset();
    if (localtime_r(&now, &tm)) { hour = tm.tm_hour; min = tm.tm_min; }
    /* Live, once a second like the CPU figure: a change on the System page shows
     * in every bar that is already up, with no plumbing between the two. */
    Config cfg;
    config_init(&cfg);
    config_load(&cfg);
    bool h24 = config_clock_24h(&cfg);
    char right[sizeof(t->right_buf)];
    status_clock_text(right, sizeof(right), hour, min, h24);

    bool changed = chip_changed || strcmp(right, t->right_buf) != 0;
    memcpy(t->right_buf, right, sizeof(right));
    t->right = t->right_buf;
    return changed;
}

static bool span_same(TbSpan a, TbSpan b) { return a.x == b.x && a.w == b.w; }

/* Every section but the info and the right marks (repainted with it) sits where it was drawn. */
static bool layout_same(const TopBar *t, const TopBarLayout *a, const TopBarLayout *b) {
    for (int i = 0; i < marks_n(t); i++)
        if (!t->marks[i].right && !span_same(a->mark[i], b->mark[i])) return false;
    return a->left == b->left && a->right == b->right && a->top == b->top && a->bottom == b->bottom &&
           span_same(a->back, b->back) && span_same(a->power, b->power) &&
           span_same(a->msg, b->msg) && a->msg_chars == b->msg_chars && a->title_scale == b->title_scale &&
           a->title_x == b->title_x && a->title_w == b->title_w && a->title_chars == b->title_chars;
}

bool top_bar_info_redraw(Framebuffer *fb, TopBar *t, UiRect *r) {
    /* what is on the panel, not t->L: a hit-test top_bar_layout() between the sample and here
     * has already laid the new text out, and the old span would be lost */
    const TopBarLayout old = t->drawn;
    if (old.h <= 0) return false;                   /* never drawn: nothing to patch */
    top_bar_layout(t);
    const TopBarLayout *L = &t->L;
    if (!layout_same(t, &old, L))
        return false;                               /* the new width moved another section */
    /* the info text and the right marks, old and new, so a shorter text or a moved chip leaves none behind */
    int x0 = INT_MAX, x1 = 0, n = marks_n(t);
    TbSpan spans[2 + 2 * TB_MARKS_MAX];
    int ns = 0;
    spans[ns++] = L->info;
    spans[ns++] = old.info;
    for (int i = 0; i < n; i++)
        if (t->marks[i].right) { spans[ns++] = L->mark[i]; spans[ns++] = old.mark[i]; }
    for (int i = 0; i < ns; i++) {
        if (spans[i].w <= 0) continue;
        if (spans[i].x < x0) x0 = spans[i].x;
        if (spans[i].x + spans[i].w > x1) x1 = spans[i].x + spans[i].w;
    }
    if (x1 <= x0) return false;
    if (L->title_scale && x0 < L->title_x + L->title_w + t->title_extra) return false;
    if (L->msg.w > 0 && x0 < L->msg.x + L->msg.w) return false;
    for (int i = 0; i < n; i++)
        if (!t->marks[i].right && L->mark[i].w > 0 && x0 < L->mark[i].x + L->mark[i].w) return false;

    fb_fill_rect(fb, x0, L->top, x1 - x0, L->h, TB_BG);
    if (L->info.w > 0)
        fb_draw_text(fb, L->info.x, L->top + L->h / 2 - text_measure_height(TB_TEXT_SCALE) / 2,
                     t->right, TB_INFO_FG, TB_TEXT_SCALE);
    draw_marks(fb, t, L, true);
    r->x = x0; r->y = L->top; r->w = x1 - x0; r->h = L->h;
    t->drawn = *L;
    return true;
}

bool top_bar_info_present(Framebuffer *fb, TopBar *t, UiRect *r) {
    UiRect local;
    if (!r) r = &local;
    if (!top_bar_info_redraw(fb, t, r)) return false;
    fb_swap_rect(fb, r->x, r->y, r->w, r->h);
    return true;
}

/* t->drawn stays: the info on the panel may be older than t->L's. */
bool top_bar_mark_present(Framebuffer *fb, TopBar *t, int i, bool ring) {
    const TopBarLayout old = t->drawn;
    if (old.h <= 0 || i < 0 || i >= marks_n(t)) {
        return false;
    }
    top_bar_layout(t);
    const TopBarLayout *L = &t->L;
    TbSpan s = L->mark[i];
    if (!layout_same(t, &old, L) || s.w <= 0) {
        return false;
    }
    fb_fill_rect(fb, s.x, L->top, s.w, L->h, TB_BG);
    t->marks[i].draw(fb, t, s, L->top, L->h);
    if (ring) {
        top_bar_draw_focus(fb, L, TB_MARK(i));
    }
    fb_swap_rect(fb, s.x, L->top, s.w, L->h);
    return true;
}

void top_bar_draw_focus(Framebuffer *fb, const TopBarLayout *L, TbHit which) {
    if (which == TB_NONE) return;
    UiRect r = top_bar_ring_rect(L, which);
    if (r.w <= 0) return;
    /* inset mode: the ring lies inside r, clear of the screen edge */
    ui_focus_ring(fb, r.x - FOCUS_RING_GAP, r.y - FOCUS_RING_GAP, r.w + 2 * FOCUS_RING_GAP,
                  r.h + 2 * FOCUS_RING_GAP, TOP_BAR_RING_RADIUS, false);
}

/* ── Touch, tick and zones, once for every app ─────────────────────────────── */

TbHit top_bar_press_step(TbHit *press, const TopBarLayout *L, bool pressed, bool released, int x, int y) {
    if (pressed) *press = top_bar_hit(L, x, y);
    if (!released) return TB_NONE;
    TbHit r = (*press != TB_NONE && top_bar_hit(L, x, y) == *press) ? *press : TB_NONE;
    *press = TB_NONE;
    return r;
}

TbHit top_bar_touch(TopBar *t, const TouchState *ts) {
    return top_bar_press_step(&t->press, &t->L, ts->pressed, ts->released, ts->x, ts->y);
}

bool top_bar_tick(TopBar *t, uint32_t now_ms) {
    return top_bar_info_due(t, now_ms) && top_bar_info_sample(t);
}

bool top_bar_zone_add(UiZone *z, const TopBar *t, TbHit which, int id) {
    int mi = (int)which - TB_MARK0;
    bool has = which == TB_BACK ? t->has_back : which == TB_POWER ? t->has_power
             : which == TB_MSG ? t->message != NULL
             : mi >= 0 && mi < marks_n(t) ? t->marks[mi].shown(t) : false;
    if (!has || z->n >= UZ_BUTTONS) return false;
    z->r[z->n] = top_bar_ring_rect(&t->L, which);
    z->id[z->n] = id;
    z->n++;
    return true;
}

void top_bar_zone_add_bar(UiZone *z, const TopBar *t) {
    top_bar_zone_add(z, t, TB_BACK, 0);
    top_bar_zone_add(z, t, TB_POWER, 1);
}

int top_bar_grid_target(const TopBarLayout *L, int x, int y) {
    TbHit h = top_bar_hit(L, x, y);
    return h == TB_POWER ? ICON_GRID_NAV_POWER : h == TB_BACK ? ICON_GRID_NAV_BACK : h == TB_MSG ? ICON_GRID_NAV_MSG
         : h >= TB_MARK0 ? ICON_GRID_NAV_MARK((int)h - (int)TB_MARK0) : -1;
}
