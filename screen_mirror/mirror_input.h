/* mirror_input.h: the pure input rules of arca_mirror's remote control: X keysym to
 * Linux key code, the held-key tracker and the pointer model that turns noVNC's pointer
 * into absolute axis events or, in relative mode, relative motion. libc only, no I/O.
 *
 * Host test: native_apps/tests/mirror_input_test.c.
 */
#ifndef MIRROR_INPUT_H
#define MIRROR_INPUT_H

#include <stdint.h>

/* The numeric values are the Linux EV_KEY, EV_REL and EV_ABS types. */
#define MIRROR_EV_KEY 1
#define MIRROR_EV_REL 2
#define MIRROR_EV_ABS 3

typedef struct {
    int type;     /* MIRROR_EV_KEY, MIRROR_EV_REL or MIRROR_EV_ABS */
    int code;     /* KEY_*, BTN_*, ABS_X, ABS_Y, REL_X, REL_Y or REL_WHEEL */
    int value;    /* key: 1 down, 0 up; REL: the delta; ABS: 0..MIRROR_ABS_MAX */
} MirrorEv;

/* The Linux key code of an X keysym on a US layout, 0 when there is none. A shifted symbol
 * gives the key it sits on; Shift is a key of its own. */
int mirror_keysym_to_key(uint32_t keysym);

#define MIRROR_HELD_MAX 32

typedef struct {
    uint32_t sym[MIRROR_HELD_MAX];
    int code[MIRROR_HELD_MAX];
    int n;
} MirrorKeys;

void mirror_keys_init(MirrorKeys *k);

/* A key down: the code to press, or 0 when the keysym is unknown, already held, its key is
 * held under another keysym, or the table is full. The apps make their own key repeat. */
int mirror_keys_down(MirrorKeys *k, uint32_t keysym);

/* A key up: the code recorded at the down, or 0 when the keysym is not held. */
int mirror_keys_up(MirrorKeys *k, uint32_t keysym);

/* Every held code (at most cap) into codes, then forgets them. Returns the count. */
int mirror_keys_release_all(MirrorKeys *k, int *codes, int cap);

/* noVNC button mask bits */
#define MIRROR_MASK_LEFT   0x01
#define MIRROR_MASK_MIDDLE 0x02
#define MIRROR_MASK_RIGHT  0x04
#define MIRROR_MASK_WHEEL_UP   0x08
#define MIRROR_MASK_WHEEL_DOWN 0x10

/* The absolute axes run 0..MIRROR_ABS_MAX over the served framebuffer. */
#define MIRROR_ABS_MAX 32767

/* The most events one call can return: two axes, three buttons, two wheel detents. */
#define MIRROR_PTR_OUT_MAX 8

typedef struct {
    int mask;               /* last button mask seen */
    int held;               /* BTN_* held, as bits 0..2 of MIRROR_MASK_* */
} MirrorPtr;

void mirror_ptr_init(MirrorPtr *p);

/* A pointer event: position in pixels of a w x h framebuffer and the button mask. Returns
 * the events to write (ABS_X, ABS_Y, button edges, wheel edges; cap must be at least
 * MIRROR_PTR_OUT_MAX). The position comes first, so a click lands where the viewer clicked. */
int mirror_ptr_event(MirrorPtr *p, int x, int y, int w, int h, int mask, MirrorEv *out, int cap);

/* In relative mode (RFB pseudo-encoding -257) the PointerEvent position is a signed delta
 * plus this offset; a button change without motion sends the offset itself. */
#define MIRROR_REL_CENTER 0x7FFF

/* A relative pointer event: REL_X and REL_Y when nonzero, then button edges and wheel edges.
 * The state is a MirrorPtr of its own, so the absolute and relative devices keep separate
 * buttons. cap must be at least MIRROR_PTR_OUT_MAX. */
int mirror_rel_event(MirrorPtr *p, int x, int y, int mask, MirrorEv *out, int cap);

/* Pointer mode of one client. seq counts the client's SetEncodings messages from 1 and
 * listed_seq is the one that listed -257, so only the latest message decides. */
typedef struct {
    uint32_t listed_seq;
    int rel;
} MirrorMode;

enum { MIRROR_MODE_KEEP, MIRROR_MODE_TO_REL, MIRROR_MODE_TO_ABS };

void mirror_mode_init(MirrorMode *m);

/* A SetEncodings message, number seq, lists -257. */
void mirror_mode_listed(MirrorMode *m, uint32_t seq);

/* The mode change owed after the messages up to number seq: TO_REL means the client is
 * sent the -257 rectangle, TO_ABS needs nothing on the wire. */
int mirror_mode_step(MirrorMode *m, uint32_t seq);

/* Releases every held button and forgets the mask. */
int mirror_ptr_release_all(MirrorPtr *p, MirrorEv *out, int cap);

#endif
