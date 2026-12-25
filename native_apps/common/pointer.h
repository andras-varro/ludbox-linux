/*
 * pointer — the mouse pointer on the two home screens (app_launcher and the
 * Control Panel): one arrow, moved by gamepad.c's relative motion, clamped to
 * SCREEN_SAFE_* (a click must land where a finger could), and painted without
 * repainting the screen.
 *
 * Show/hide is the focus ring's rule turned round: mouse motion or a click
 * shows it, a real finger press or a nav key hides it.  It starts hidden at
 * the centre of the safe rectangle.
 *
 * A left click IS a touch: press, hold and release are written into the app's
 * TouchState at the pointer position (pointer_route_touch()), so every widget
 * that acts on a touch release over its own rect works with no code of its own.
 * A real finger always wins over the mouse.
 *
 * The RIGHT analog stick drives the same pointer (radial dead zone 20 %, quadratic
 * curve, 800 px/s at full deflection, scaled by elapsed time, sub-pixel
 * remainder kept) and a right-stick click (R3, BTN_ID_STICK_CLICK) is the left
 * button; the left stick and A do not touch it.  While the stick is deflected
 * pointer_stick_active() is true and the caller keeps its loop at the active rate.
 *
 * Drawing — the back buffer stays clean.  pointer_paint() draws the arrow into
 * the back buffer over a saved copy of what is under it, copies the old and
 * the new rectangle to the panel with fb_swap_rect(), and puts the saved pixels
 * back.  So the back buffer never holds the arrow, an erase is a plain
 * fb_swap_rect() of the old rectangle, and a full repaint by the app needs only
 * pointer_invalidate() after its fb_swap() before the next pointer_paint().
 * A partial present (a top-bar refresh, a band) takes pointer_repaint()
 * instead: the arrow may still be on the panel outside the patch, and a
 * forgotten arrow is never erased, so a moving mouse leaves pieces of it.
 * It assumes the back buffer equals the screen between frames, which is true of
 * any loop that draws only in its repaint step.  Nothing is drawn when nothing
 * moved, so an idle screen costs nothing.
 *
 * The model (pointer_model_*, pointer_route_touch) is pure, for
 * tests/pointer_test.c.
 */
#ifndef POINTER_H
#define POINTER_H

#include "framebuffer.h"
#include "touch_input.h"
#include "gamepad.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Hotspot bounds, right/bottom exclusive. */
typedef struct {
    int left, top, right, bottom;
} PointerBounds;

typedef struct {
    int  x, y;          /* the hotspot (the arrow's tip), logical pixels */
    float fx, fy;       /* sub-pixel remainder of the stick motion, in (-1, 1) */
    bool shown;
    bool down;          /* a left press went to the app; its release is owed */
} PointerModel;

/* One frame of input for the model. */
typedef struct {
    int  dx, dy;                        /* this poll's motion */
    bool abs;                           /* an absolute pointer is at (ax, ay); dx/dy are ignored */
    int  ax, ay;
    int  sx, sy;                        /* right stick, -1000..+1000 */
    int  dt_ms;                         /* time since the previous step (stick only) */
    bool left_pressed, left_released, left_held;
    bool touch_press;                   /* a real finger went down */
    bool nav_key;                       /* an arrow, Enter or Back key */
} PointerInput;

/* What the click hands to the app's touch path this frame. */
typedef struct {
    bool pressed, released, held;
} PointerTouch;

/* Right-stick velocity in px/s (radial dead zone, quadratic curve); 0 inside the zone. */
#define POINTER_STICK_DEAD      200
#define POINTER_STICK_MAX_SPEED 800
void pointer_stick_velocity(int sx, int sy, float *vx, float *vy);

void pointer_model_init(PointerModel *m, PointerBounds b);
PointerTouch pointer_model_step(PointerModel *m, const PointerInput *in,
                                PointerBounds b);

/* Writes the click into *ts at the pointer and returns true — unless the
 * mouse has no edge or level this frame, or a real finger is active (ts
 * already pressed, held or released), in which case *ts is left alone. */
bool pointer_route_touch(const PointerModel *m, PointerTouch t, TouchState *ts);

/* ── The on-screen pointer ──────────────────────────────────────────────── */

#define POINTER_SPRITE_W 12
#define POINTER_SPRITE_H 19
/* The arrow is drawn at an integer scale (1 at 800x480, 2 on a 1920 native surface) */
#define POINTER_SCALE_MAX 4
#define POINTER_UNDER_W (POINTER_SPRITE_W * POINTER_SCALE_MAX)

typedef struct {
    PointerModel m;
    bool on_screen;             /* the panel shows it at (sx, sy) */
    int  sx, sy;
    bool repaint;               /* a patch may have covered it: draw it again */
    bool stick_active;          /* the right stick is out of its dead zone */
    uint32_t last_ms;           /* previous pointer_update(), 0 = none yet */
    int  saved_x, saved_y;      /* the position last written to the shared file */
    int  prev_x, prev_y;        /* position at the previous pointer_update() */
    uint32_t moved_ms;          /* when it last moved, 0 = not since the last save */
    uint8_t under[POINTER_UNDER_W * POINTER_SPRITE_H * POINTER_SCALE_MAX * 4];   /* save-under, raw pixels */
} Pointer;

/* Hidden, at the centre of SCREEN_SAFE_* — call after fb_init() and
 * touch_init(). */
void pointer_init(Pointer *p);

/* One frame: feed this poll's mouse state, whether a real finger went down
 * and whether a nav key was used; routes a click into *ts (see
 * pointer_route_touch).  Clamps to the current SCREEN_SAFE_*, so a bezel
 * change needs no call.  Call before the app reads *ts. */
void pointer_update(Pointer *p, const InputState *in, bool touch_press,
                    bool nav_key, TouchState *ts);

/* Something else owned the input (a full-screen run, a child app) and the
 * caller has drained the touch and gamepad events it left: forget the click
 * in progress too.  Otherwise the press that started the run keeps `down`
 * set, its release having gone to the drain, and the first frame back with
 * the left button reading down (still held, or its release lost) is routed
 * as a held touch over the same button — which a rebuilt button takes as a
 * new press and starts the run again.  The position is kept. */
void pointer_drain(Pointer *p);

/* The launcher stays alive while its child runs, and the child moves the
 * pointer and shares the position (pointer_pos_save).  Call after the run:
 * adopt that position, so the arrow does not jump to where the launcher left
 * it.  False (position kept) when there is no usable file. */
bool pointer_resync(Pointer *p);

/* Share a position that has not settled yet (pointer_update saves only after
 * POINTER_SAVE_SETTLE_MS of rest).  The launcher calls it before it starts a
 * child; pointer_init also registers an exit hook that does the same, so a
 * quick move then exit is not lost. */
void pointer_flush(Pointer *p);

/* The right stick is deflected past its dead zone as of the last pointer_update():
 * the caller keeps its loop at the active rate while this holds. */
bool pointer_stick_active(const Pointer *p);

/* The app has just fb_swap()ed a full frame, which the arrow is not in. */
void pointer_invalidate(Pointer *p);

/* The app has just presented part of the panel from the back buffer, which
 * may have covered the arrow: the next pointer_paint() draws it again, and
 * still erases it where it was. */
void pointer_repaint(Pointer *p);

/* Bring the panel up to date: erase, move or draw the arrow with
 * fb_swap_rect() of its rectangles only.  Returns whether it touched the
 * panel (nothing changed: false, nothing drawn). */
bool pointer_paint(Pointer *p, Framebuffer *fb);


/* ── The shared position ────────────────────────────────────────────────────
 * Every app keeps its own Pointer, so each start used to put the arrow in the
 * centre.  One tmpfs file, ARCA_POINTER_FILE, carries the last position
 * between apps (and between the root and the arca user: /tmp is the one
 * directory both may write; the file is 0666 and rewritten in place, since a
 * rename over another user's file is refused in a sticky directory).  Format:
 * "arca-pointer 1 <nx> <ny>\n", nx/ny 0..65535 across SCREEN_SAFE_*, so a
 * different surface size scales it.  pointer_init() reads it, a corrupt or
 * missing file leaves the centre; pointer_update() writes it once the mouse
 * has been still for POINTER_SAVE_SETTLE_MS after moving, so an app needs no
 * exit hook.  The keyboard/pad focus is not part of it.  The env var
 * ARCA_POINTER_FILE replaces the path (tests). */
#define ARCA_POINTER_FILE "/tmp/arca-pointer"
#define POINTER_SAVE_SETTLE_MS 200
#define POINTER_NORM_MAX 65535

/* Text for (x,y) inside b into buf; returns its length (0 if buf is too small). */
int pointer_pos_encode(int x, int y, PointerBounds b, char *buf, size_t len);
/* Parse text and scale into b; false (x,y untouched) unless it is exactly the format above. */
bool pointer_pos_decode(const char *text, PointerBounds b, int *x, int *y);
/* File forms; path NULL = the default (env override, then ARCA_POINTER_FILE). */
bool pointer_pos_save(const char *path, int x, int y, PointerBounds b);
bool pointer_pos_load(const char *path, PointerBounds b, int *x, int *y);

#endif /* POINTER_H */
