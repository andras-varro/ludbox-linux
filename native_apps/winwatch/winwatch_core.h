/*
 * winwatch_core.h - the pure logic of winwatch (no evdev, no uinput, no clock, no file I/O): the
 * per-game <id>.pad mapping file, the 2 s exit holds, the Start/Select short-press rule and the
 * stick maths. Host-tested by tests/winwatch_test.c; winwatch.c does the I/O around it.
 */
#ifndef WINWATCH_CORE_H
#define WINWATCH_CORE_H

#include <stdbool.h>
#include <stdint.h>

#define WW_HOLD_MS     2000   /* how long an exit gesture must be held */
#define WW_CORNER_PX   48     /* the touch corner: a square this many panel pixels on a side */
#define WW_DEADZONE    150    /* right-stick dead zone, permille of full deflection */

/* What a pad control does. The d-pad and the left stick share the four direction actions. */
typedef enum {
    WW_A, WW_B, WW_X, WW_Y, WW_LB, WW_RB, WW_START, WW_SELECT,
    WW_UP, WW_DOWN, WW_LEFT, WW_RIGHT, WW_LT, WW_RT, WW_L3, WW_R3,
    WW_ACT_COUNT
} WwAct;

typedef struct {
    bool pad_mouse;               /* false: the pad is left alone (the exit chord still works) */
    int  pointer_speed;           /* percent, 10..400 */
    uint16_t map[WW_ACT_COUNT];   /* evdev key or BTN_LEFT/RIGHT/MIDDLE code; 0 = nothing */
} WwCfg;

void ww_cfg_defaults(WwCfg *c);
/* key=value lines; '#' comments, blanks, unknown keys and bad values are ignored (the default stays). */
void ww_cfg_parse(WwCfg *c, const char *text);
/* A key name ("KEY_ENTER", "enter", "BTN_LEFT", "none") to its code: 0 for none, -1 if unknown. */
int  ww_key_code(const char *name);
/* True for a mouse button code (BTN_LEFT..BTN_MIDDLE), false for a keyboard key. */
bool ww_is_button(int code);
/* The highest code ww_key_code can return, and the names table size, for the uinput setup. */
int  ww_key_count(void);
int  ww_key_at(int i);

/* A hold of a condition for WW_HOLD_MS. update() returns true once, when the time is reached. */
typedef struct { bool on, fired; uint32_t t0; } WwHold;
bool ww_hold_update(WwHold *h, bool cond, uint32_t now);
/* Milliseconds until the hold fires; -1 when none is running (poll can then block forever). */
int  ww_hold_timeout(const WwHold *h, uint32_t now);

/* Start and Select act as short presses, emitted on release, unless the other was down meanwhile. */
typedef struct { bool down[2], taint[2]; } WwSS;
/* which: 0 Select, 1 Start. Returns true when this release is a short press to emit. */
bool ww_ss_event(WwSS *s, int which, bool down);

/* A raw axis value to permille (-1000..1000) about the middle of its range; a trigger to 0..1000. */
int  ww_axis_permille(int v, int lo, int hi);
int  ww_trigger_permille(int v, int lo, int hi);
/* An axis past on_pm is a direction; once on, it holds until it falls under off_pm. */
int  ww_stick_dir(int permille, int prev);

/* Pointer motion from the right stick. n: permille, one axis; returns px/s (signed). */
int  ww_ptr_speed(int n, int speed_pct);
typedef struct { int fx, fy; } WwPtr;   /* sub-pixel remainders, in 1/1000 px */
/* Advance dt_ms with the stick at (nx, ny) permille: whole pixels to move. */
void ww_ptr_step(WwPtr *p, int nx, int ny, unsigned dt_ms, int speed_pct, int *dx, int *dy);

/* A touch at raw (x, y) in [xmin,xmax] x [ymin,ymax] on a w x h panel: inside the exit corner? */
bool ww_corner(int x, int y, int xmin, int xmax, int ymin, int ymax, int w, int h);

#endif
