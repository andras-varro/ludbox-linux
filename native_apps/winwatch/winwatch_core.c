/* winwatch_core.c - see winwatch_core.h. */
#include "winwatch_core.h"

#include <ctype.h>
#include <linux/input.h>
#include <stdlib.h>
#include <string.h>

#define K(n) { #n, n }
static const struct { const char *name; uint16_t code; } keys[] = {
    K(KEY_ESC), K(KEY_ENTER), K(KEY_SPACE), K(KEY_TAB), K(KEY_BACKSPACE), K(KEY_DELETE), K(KEY_INSERT),
    K(KEY_UP), K(KEY_DOWN), K(KEY_LEFT), K(KEY_RIGHT), K(KEY_PAGEUP), K(KEY_PAGEDOWN), K(KEY_HOME), K(KEY_END),
    K(KEY_LEFTCTRL), K(KEY_RIGHTCTRL), K(KEY_LEFTALT), K(KEY_RIGHTALT), K(KEY_LEFTSHIFT), K(KEY_RIGHTSHIFT),
    K(KEY_GRAVE), K(KEY_MINUS), K(KEY_EQUAL), K(KEY_COMMA), K(KEY_DOT), K(KEY_SLASH), K(KEY_SEMICOLON),
    K(KEY_1), K(KEY_2), K(KEY_3), K(KEY_4), K(KEY_5), K(KEY_6), K(KEY_7), K(KEY_8), K(KEY_9), K(KEY_0),
    K(KEY_A), K(KEY_B), K(KEY_C), K(KEY_D), K(KEY_E), K(KEY_F), K(KEY_G), K(KEY_H), K(KEY_I), K(KEY_J),
    K(KEY_K), K(KEY_L), K(KEY_M), K(KEY_N), K(KEY_O), K(KEY_P), K(KEY_Q), K(KEY_R), K(KEY_S), K(KEY_T),
    K(KEY_U), K(KEY_V), K(KEY_W), K(KEY_X), K(KEY_Y), K(KEY_Z),
    K(KEY_F1), K(KEY_F2), K(KEY_F3), K(KEY_F4), K(KEY_F5), K(KEY_F6), K(KEY_F7), K(KEY_F8), K(KEY_F9),
    K(KEY_F10), K(KEY_F11), K(KEY_F12),
    K(KEY_KP0), K(KEY_KP1), K(KEY_KP2), K(KEY_KP3), K(KEY_KP4), K(KEY_KP5), K(KEY_KP6), K(KEY_KP7),
    K(KEY_KP8), K(KEY_KP9), K(KEY_KPENTER), K(KEY_KPPLUS), K(KEY_KPMINUS),
    K(BTN_LEFT), K(BTN_RIGHT), K(BTN_MIDDLE),
};
#define NKEYS ((int)(sizeof keys / sizeof keys[0]))

int ww_key_count(void) { return NKEYS; }
int ww_key_at(int i) { return keys[i].code; }
bool ww_is_button(int code) { return code >= BTN_LEFT && code <= BTN_MIDDLE; }

int ww_key_code(const char *name)
{
    char u[40];
    size_t n = 0;
    if (!name)
        return -1;
    for (; *name && n < sizeof u - 5; name++)
        u[n++] = (char)toupper((unsigned char)*name);
    u[n] = 0;
    if (!strcmp(u, "NONE"))
        return 0;
    char full[48];
    if (!strncmp(u, "KEY_", 4) || !strncmp(u, "BTN_", 4))
        strcpy(full, u);
    else {
        strcpy(full, "KEY_");
        strcat(full, u);
    }
    for (int i = 0; i < NKEYS; i++)
        if (!strcmp(full, keys[i].name))
            return keys[i].code;
    return -1;
}

void ww_cfg_defaults(WwCfg *c)
{
    memset(c, 0, sizeof *c);
    c->pad_mouse = true;
    c->pointer_speed = 100;
    c->map[WW_A] = KEY_ENTER;
    c->map[WW_B] = KEY_ESC;
    c->map[WW_X] = KEY_SPACE;
    c->map[WW_Y] = KEY_TAB;
    c->map[WW_LB] = KEY_PAGEUP;
    c->map[WW_RB] = KEY_PAGEDOWN;
    c->map[WW_START] = KEY_ENTER;
    c->map[WW_SELECT] = KEY_ESC;
    c->map[WW_UP] = KEY_UP;
    c->map[WW_DOWN] = KEY_DOWN;
    c->map[WW_LEFT] = KEY_LEFT;
    c->map[WW_RIGHT] = KEY_RIGHT;
    c->map[WW_LT] = BTN_RIGHT;
    c->map[WW_RT] = BTN_LEFT;
    c->map[WW_R3] = BTN_LEFT;
}

static const char *const act_names[WW_ACT_COUNT] = {
    "a", "b", "x", "y", "lb", "rb", "start", "select", "up", "down", "left", "right", "lt", "rt", "l3", "r3",
};

static void cfg_line(WwCfg *c, char *k, char *v)
{
    for (char *p = k; *p; p++)
        *p = (char)tolower((unsigned char)*p);
    if (!strcmp(k, "pad_mouse")) {
        if (!strcmp(v, "0") || !strcmp(v, "1"))
            c->pad_mouse = v[0] == '1';
        return;
    }
    if (!strcmp(k, "pointer_speed")) {
        char *e;
        long n = strtol(v, &e, 10);
        if (*v && !*e && n >= 10 && n <= 400)
            c->pointer_speed = (int)n;
        return;
    }
    for (int a = 0; a < WW_ACT_COUNT; a++) {
        if (strcmp(k, act_names[a]))
            continue;
        int code = ww_key_code(v);
        if (code >= 0)
            c->map[a] = (uint16_t)code;
        return;
    }
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'))
        *--e = 0;
    return s;
}

void ww_cfg_parse(WwCfg *c, const char *text)
{
    char line[96];
    while (text && *text) {
        size_t n = strcspn(text, "\n");
        if (n < sizeof line) {
            memcpy(line, text, n);
            line[n] = 0;
            char *eq = strchr(line, '=');
            if (eq && line[strspn(line, " \t")] != '#') {
                *eq = 0;
                cfg_line(c, trim(line), trim(eq + 1));
            }
        }
        text += n;
        if (*text == '\n')
            text++;
    }
}

bool ww_hold_update(WwHold *h, bool cond, uint32_t now)
{
    if (!cond) {
        h->on = h->fired = false;
        return false;
    }
    if (!h->on) {
        h->on = true;
        h->fired = false;
        h->t0 = now;
    }
    if (!h->fired && (uint32_t)(now - h->t0) >= WW_HOLD_MS) {
        h->fired = true;
        return true;
    }
    return false;
}

int ww_hold_timeout(const WwHold *h, uint32_t now)
{
    if (!h->on || h->fired)
        return -1;
    uint32_t el = now - h->t0;
    return el >= WW_HOLD_MS ? 0 : (int)(WW_HOLD_MS - el);
}

bool ww_ss_event(WwSS *s, int which, bool down)
{
    int o = !which;
    if (down) {
        s->down[which] = true;
        s->taint[which] = s->down[o];
        if (s->down[o])
            s->taint[o] = true;
        return false;
    }
    bool was = s->down[which];
    s->down[which] = false;
    return was && !s->taint[which];
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

int ww_axis_permille(int v, int lo, int hi)
{
    if (hi <= lo)
        return 0;
    int half = (hi - lo) / 2;
    if (half <= 0)
        return 0;
    int mid = lo + half;
    return clampi((int)((long long)(v - mid) * 1000 / half), -1000, 1000);
}

int ww_trigger_permille(int v, int lo, int hi)
{
    if (hi <= lo)
        return 0;
    return clampi((int)((long long)(v - lo) * 1000 / (hi - lo)), 0, 1000);
}

int ww_stick_dir(int pm, int prev)
{
    int on = 500, off = 300;
    if (pm > on)
        return 1;
    if (pm < -on)
        return -1;
    if (prev > 0 && pm > off)
        return 1;
    if (prev < 0 && pm < -off)
        return -1;
    return 0;
}

int ww_ptr_speed(int n, int speed_pct)
{
    int a = n < 0 ? -n : n;
    if (a <= WW_DEADZONE)
        return 0;
    a = (a - WW_DEADZONE) * 1000 / (1000 - WW_DEADZONE);
    if (a > 1000)
        a = 1000;
    /* 60 px/s just past the dead zone, 1200 px/s at full deflection, squared in between */
    int v = 60 * a / 1000 + 1140 * a / 1000 * a / 1000;
    v = v * speed_pct / 100;
    return n < 0 ? -v : v;
}

static int accum(int *frac, int speed, unsigned dt_ms)
{
    *frac += speed * (int)dt_ms;
    int px = *frac / 1000;
    *frac -= px * 1000;
    return px;
}

void ww_ptr_step(WwPtr *p, int nx, int ny, unsigned dt_ms, int speed_pct, int *dx, int *dy)
{
    if (dt_ms > 100)
        dt_ms = 100;
    int sx = ww_ptr_speed(nx, speed_pct), sy = ww_ptr_speed(ny, speed_pct);
    if (!sx)
        p->fx = 0;
    if (!sy)
        p->fy = 0;
    *dx = sx ? accum(&p->fx, sx, dt_ms) : 0;
    *dy = sy ? accum(&p->fy, sy, dt_ms) : 0;
}

bool ww_corner(int x, int y, int xmin, int xmax, int ymin, int ymax, int w, int h)
{
    if (xmax <= xmin || ymax <= ymin)
        return false;
    int px = (int)((long long)(x - xmin) * w / (xmax - xmin + 1));
    int py = (int)((long long)(y - ymin) * h / (ymax - ymin + 1));
    return x >= xmin && y >= ymin && px < WW_CORNER_PX && py < WW_CORNER_PX;
}
