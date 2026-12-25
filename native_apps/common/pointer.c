/*
 * pointer — see pointer.h.
 */
#include "pointer.h"
#include "common.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>

/* ── The model (pure) ───────────────────────────────────────────────────── */

static int clamp_axis(int v, int lo, int hi_excl) {
    if (v >= hi_excl) v = hi_excl - 1;
    if (v < lo) v = lo;              /* last: an empty range pins to lo */
    return v;
}

/* Square root by Newton: this file is linked by hosts without -lm. */
static float ptr_sqrt(float v) {
    if (v <= 0.0f) return 0.0f;
    float x = v > 1.0f ? v : 1.0f;
    for (int i = 0; i < 24; i++) x = 0.5f * (x + v / x);
    return x;
}

void pointer_stick_velocity(int sx, int sy, float *vx, float *vy) {
    *vx = *vy = 0.0f;
    float mag = ptr_sqrt((float)sx * (float)sx + (float)sy * (float)sy);
    if (mag <= (float)POINTER_STICK_DEAD) return;
    if (mag > 1000.0f) mag = 1000.0f;
    float t = (mag - POINTER_STICK_DEAD) / (1000.0f - POINTER_STICK_DEAD);
    // Edge to edge in the same time at any surface size: native mode is wider.
    float speed = (float)POINTER_STICK_MAX_SPEED * (float)fb_ui_scale_pct() / 100.0f * t * t;
    float full = ptr_sqrt((float)sx * (float)sx + (float)sy * (float)sy);
    *vx = speed * (float)sx / full;
    *vy = speed * (float)sy / full;
}

void pointer_model_init(PointerModel *m, PointerBounds b) {
    m->x = b.left + (b.right - b.left) / 2;
    m->y = b.top  + (b.bottom - b.top) / 2;
    m->x = clamp_axis(m->x, b.left, b.right);
    m->y = clamp_axis(m->y, b.top, b.bottom);
    m->shown = false;
    m->fx = m->fy = 0.0f;
    m->down  = false;
}

PointerTouch pointer_model_step(PointerModel *m, const PointerInput *in,
                                PointerBounds b) {
    PointerTouch t = { false, false, false };

    /* An absolute pointer replaces the position.  Its delta is measured from
     * gamepad.c's cursor, not from this one, so it is not added. */
    int bx = in->abs ? in->ax : m->x, by = in->abs ? in->ay : m->y;
    int dx = in->abs ? 0 : in->dx, dy = in->abs ? 0 : in->dy;

    /* The right stick: velocity times elapsed time, whole pixels now, the
     * remainder kept so a slow push still arrives.  Back inside the dead zone
     * the remainder is dropped, so a tap of the stick cannot creep later. */
    {
        float vx, vy;
        pointer_stick_velocity(in->sx, in->sy, &vx, &vy);
        if (vx == 0.0f && vy == 0.0f) {
            m->fx = m->fy = 0.0f;
        } else {
            int dt = in->dt_ms < 0 ? 0 : in->dt_ms;
            m->fx += vx * (float)dt * 0.001f;
            m->fy += vy * (float)dt * 0.001f;
            int wx = (int)m->fx, wy = (int)m->fy;       /* toward zero */
            m->fx -= (float)wx;
            m->fy -= (float)wy;
            dx += wx;
            dy += wy;
        }
    }

    /* Re-clamp every frame: the bounds are the live SCREEN_SAFE_*, which a
     * bezel change or a calibration moves under us. */
    m->x = clamp_axis(bx + dx, b.left, b.right);
    m->y = clamp_axis(by + dy, b.top, b.bottom);
    if (dx || dy || in->abs) m->shown = true;

    if (in->touch_press) {
        /* A real finger wins: it hides the pointer, and a click it lands on
         * (or interrupts) is dropped, release included. */
        m->down = false;
    } else {
        if (in->left_pressed) {
            t.pressed = true;
            m->down   = true;
            m->shown  = true;        /* a click is mouse use too */
        }
        if (m->down && in->left_released) {
            t.released = true;
            m->down    = false;
        }
        t.held = m->down && in->left_held;
    }

    if (in->touch_press || in->nav_key) m->shown = false;
    return t;
}

bool pointer_route_touch(const PointerModel *m, PointerTouch t, TouchState *ts) {
    if (!t.pressed && !t.released && !t.held) return false;
    if (ts->pressed || ts->held || ts->released) return false;
    ts->x        = m->x;
    ts->y        = m->y;
    ts->pressed  = t.pressed;
    ts->released = t.released;
    ts->held     = t.held;
    return true;
}


/* ── The shared position (pointer.h) ────────────────────────────────────── */

static int norm_axis(int v, int lo, int hi_excl) {
    int span = hi_excl - lo - 1;
    if (span <= 0) return 0;
    if (v < lo) v = lo;
    if (v > lo + span) v = lo + span;
    return (int)(((int64_t)(v - lo) * POINTER_NORM_MAX + span / 2) / span);
}

static int denorm_axis(int n, int lo, int hi_excl) {
    int span = hi_excl - lo - 1;
    if (span <= 0) return lo;
    return clamp_axis(lo + (int)(((int64_t)n * span + POINTER_NORM_MAX / 2) / POINTER_NORM_MAX), lo, hi_excl);
}

int pointer_pos_encode(int x, int y, PointerBounds b, char *buf, size_t len) {
    int n = snprintf(buf, len, "arca-pointer 1 %d %d\n",
                     norm_axis(x, b.left, b.right), norm_axis(y, b.top, b.bottom));
    return (n > 0 && (size_t)n < len) ? n : 0;
}

bool pointer_pos_decode(const char *text, PointerBounds b, int *x, int *y) {
    if (!text) return false;
    int ver = 0, nx = -1, ny = -1, used = 0;
    if (sscanf(text, "arca-pointer %d %d %d%n", &ver, &nx, &ny, &used) != 3 || ver != 1) return false;
    if (text[used] != '\n' && text[used] != '\0') return false;
    if (nx < 0 || nx > POINTER_NORM_MAX || ny < 0 || ny > POINTER_NORM_MAX) return false;
    *x = denorm_axis(nx, b.left, b.right);
    *y = denorm_axis(ny, b.top, b.bottom);
    return true;
}

static const char *pos_path(const char *path) {
    if (path) return path;
    const char *e = getenv("ARCA_POINTER_FILE");
    return (e && *e) ? e : ARCA_POINTER_FILE;
}

bool pointer_pos_save(const char *path, int x, int y, PointerBounds b) {
    char buf[64];
    int n = pointer_pos_encode(x, y, b, buf, sizeof buf);
    if (!n) return false;
    path = pos_path(path);
    /* Without O_CREAT first: a sticky /tmp refuses O_CREAT on another user's file. */
    int fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC);
    if (fd < 0 && errno == ENOENT) {
        fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
        if (fd >= 0) (void)fchmod(fd, 0666);          /* umask would have trimmed the create */
    }
    if (fd < 0) return false;
    bool ok = write(fd, buf, (size_t)n) == (ssize_t)n;
    close(fd);
    return ok;
}

bool pointer_pos_load(const char *path, PointerBounds b, int *x, int *y) {
    int fd = open(pos_path(path), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    char buf[64];
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return false;
    buf[n] = '\0';
    return pointer_pos_decode(buf, b, x, y);
}
/* ── The on-screen pointer ──────────────────────────────────────────────── */

/* Integer arrow scale: the native-mode UI scale rounded, 1 at the boot mode. */
static int ptr_scale(void) {
    int s = (fb_ui_scale_pct() + 50) / 100;
    return s < 1 ? 1 : (s > POINTER_SCALE_MAX ? POINTER_SCALE_MAX : s);
}

/* 'X' outline, '.' fill, ' ' transparent; the tip (0,0) is the hotspot. */
static const char *const ARROW[POINTER_SPRITE_H] = {
    "X           ",
    "XX          ",
    "X.X         ",
    "X..X        ",
    "X...X       ",
    "X....X      ",
    "X.....X     ",
    "X......X    ",
    "X.......X   ",
    "X........X  ",
    "X.........X ",
    "X......XXXXX",
    "X...X..X    ",
    "X..XX..X    ",
    "X.X  X..X   ",
    "XX   X..X   ",
    "X     X..X  ",
    "      X..X  ",
    "       XX   ",
};

static PointerBounds safe_bounds(void) {
    PointerBounds b = { SCREEN_SAFE_LEFT, SCREEN_SAFE_TOP,
                        SCREEN_SAFE_RIGHT, SCREEN_SAFE_BOTTOM };
    return b;
}

/* The exit hook cannot read the caller's Pointer (it may be a local of main,
 * gone by the time atexit runs), so pointer_update keeps a copy here. */
static int  g_unsaved;
static int  g_last_x, g_last_y;

static void pointer_exit_save(void) {
    if (g_unsaved) pointer_pos_save(NULL, g_last_x, g_last_y, safe_bounds());
    g_unsaved = 0;
}

void pointer_flush(Pointer *p) {
    if (p->m.x != p->saved_x || p->m.y != p->saved_y) {
        pointer_pos_save(NULL, p->m.x, p->m.y, safe_bounds());
        p->saved_x = p->m.x;
        p->saved_y = p->m.y;
        p->moved_ms = 0;
    }
    g_unsaved = 0;
}

void pointer_init(Pointer *p) {
    static int hooked;
    if (!hooked) { hooked = 1; atexit(pointer_exit_save); }
    memset(p, 0, sizeof(*p));
    pointer_model_init(&p->m, safe_bounds());
    int lx, ly;
    if (pointer_pos_load(NULL, safe_bounds(), &lx, &ly)) { p->m.x = lx; p->m.y = ly; }
    p->saved_x = p->m.x;
    p->saved_y = p->m.y;
    p->prev_x = p->m.x;
    p->prev_y = p->m.y;
}

static uint32_t mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u) | 1u;
}

void pointer_update(Pointer *p, const InputState *in, bool touch_press,
                    bool nav_key, TouchState *ts) {
    PointerInput pi = { 0 };
    pi.dx            = in->mouse_dx;
    pi.dy            = in->mouse_dy;
    pi.abs           = in->mouse_abs;
    pi.ax            = in->mouse_x;
    pi.ay            = in->mouse_y;
    const ButtonState *rc = &in->buttons[BTN_ID_STICK_CLICK];   /* R3 = left button */
    pi.left_pressed  = in->mouse_left_pressed  != 0 || rc->pressed;
    pi.left_released = in->mouse_left_released != 0 || rc->released;
    pi.left_held     = in->mouse_left_held     != 0 || rc->held;
    pi.sx = in->axis_rx;
    pi.sy = in->axis_ry;
    uint32_t now = mono_ms();
    uint32_t dt  = p->last_ms ? now - p->last_ms : 0;   /* wraps safely */
    p->last_ms   = now;
    pi.dt_ms     = dt > 50 ? 50 : (int)dt;     /* a long gap is not a jump */
    float vx, vy;
    pointer_stick_velocity(pi.sx, pi.sy, &vx, &vy);
    p->stick_active = vx != 0.0f || vy != 0.0f;
    pi.touch_press   = touch_press;
    pi.nav_key       = nav_key;
    PointerTouch t = pointer_model_step(&p->m, &pi, safe_bounds());
    pointer_route_touch(&p->m, t, ts);
    const int px = p->prev_x, py = p->prev_y;
    p->prev_x = p->m.x;
    p->prev_y = p->m.y;
    /* Share the position once the mouse has settled (no exit hook needed). */
    if (p->m.x != p->saved_x || p->m.y != p->saved_y) {
        bool moved = p->m.x != px || p->m.y != py;
        if (moved || !p->moved_ms) p->moved_ms = now;
        else if (now - p->moved_ms >= POINTER_SAVE_SETTLE_MS) {
            pointer_pos_save(NULL, p->m.x, p->m.y, safe_bounds());
            p->saved_x = p->m.x;
            p->saved_y = p->m.y;
            p->moved_ms = 0;
        }
    }
    g_unsaved = p->m.x != p->saved_x || p->m.y != p->saved_y;
    g_last_x  = p->m.x;
    g_last_y  = p->m.y;
}

bool pointer_stick_active(const Pointer *p) {
    return p->stick_active;
}

void pointer_drain(Pointer *p) {
    p->m.down = false;
}

bool pointer_resync(Pointer *p) {
    int x, y;
    if (!pointer_pos_load(NULL, safe_bounds(), &x, &y)) return false;
    p->m.x = p->saved_x = p->prev_x = x;
    p->m.y = p->saved_y = p->prev_y = y;
    p->moved_ms = 0;
    p->on_screen = false;      /* the frame the child left has no arrow */
    return true;
}

void pointer_invalidate(Pointer *p) {
    p->on_screen = false;
}

void pointer_repaint(Pointer *p) {
    p->repaint = true;
}

/* The arrow's rectangle at (x,y), clipped to the surface.  False if empty. */
static bool clip_rect(const Framebuffer *fb, int x, int y, int *w, int *h) {
    const int s = ptr_scale();
    *w = POINTER_SPRITE_W * s;
    *h = POINTER_SPRITE_H * s;
    if (x + *w > (int)fb->width)  *w = (int)fb->width  - x;
    if (y + *h > (int)fb->height) *h = (int)fb->height - y;
    return x >= 0 && y >= 0 && *w > 0 && *h > 0;
}

/* Copy the arrow's rectangle between the back buffer and p->under. */
static void under_copy(Pointer *p, Framebuffer *fb, int x, int y, int w, int h,
                       bool save) {
    const size_t bpp = fb->bytes_per_pixel;
    uint8_t *back = (uint8_t *)fb->back_buffer;
    for (int r = 0; r < h; r++) {
        uint8_t *row = back + ((size_t)(y + r) * fb->width + (size_t)x) * bpp;
        uint8_t *sav = p->under + (size_t)r * POINTER_UNDER_W * bpp;
        if (save) memcpy(sav, row, (size_t)w * bpp);
        else      memcpy(row, sav, (size_t)w * bpp);
    }
}

bool pointer_paint(Pointer *p, Framebuffer *fb) {
    if (!fb->double_buffering || !fb->back_buffer || fb->bytes_per_pixel > 4)
        return false;
    const bool want = p->m.shown;
    if (!want && !p->on_screen) return false;
    if (want && p->on_screen && !p->repaint && p->sx == p->m.x && p->sy == p->m.y)
        return false;

    int nw = 0, nh = 0;
    const bool draw = want && clip_rect(fb, p->m.x, p->m.y, &nw, &nh);
    if (!draw && !p->on_screen) return false;   /* off the surface: nothing */
    if (draw) {
        under_copy(p, fb, p->m.x, p->m.y, nw, nh, true);
        const int sc = ptr_scale();
        for (int r = 0; r < nh; r++)
            for (int c = 0; c < nw; c++) {
                char k = ARROW[r / sc][c / sc];
                if (k == 'X')
                    fb_draw_pixel(fb, p->m.x + c, p->m.y + r, COLOR_BLACK);
                else if (k == '.')
                    fb_draw_pixel(fb, p->m.x + c, p->m.y + r, COLOR_WHITE);
            }
    }
    /* The old rectangle shows the clean back buffer (plus any overlap with the
     * new arrow, which is already in it), then the new one shows the arrow. */
    if (p->on_screen)
        fb_swap_rect(fb, p->sx, p->sy, POINTER_SPRITE_W * ptr_scale(), POINTER_SPRITE_H * ptr_scale());
    if (draw) {
        fb_swap_rect(fb, p->m.x, p->m.y, nw, nh);
        under_copy(p, fb, p->m.x, p->m.y, nw, nh, false);
    }
    p->on_screen = draw;
    p->repaint = false;
    p->sx = p->m.x;
    p->sy = p->m.y;
    return true;
}
