/*
 * frogger_save - the saved shape of a Frogger round, with no framebuffer in it
 * so a host test can pack and unpack it.  frogger.c copies its state, frog and
 * lane objects to and from a FroggerSnap; round_save.h writes the bytes.
 *
 * Payload (version 1): u8 difficulty (0..2), u8 lives (1..3), u16 level,
 * u32 score, u8 goal bitmask (5 bits), u8 goals filled (must equal the bit
 * count, below 5), u8 highest row (0..12), float timer REMAINING seconds
 * (never a clock value), then the frog: u8 col, u8 row, u8 facing (0..3),
 * u8 hopping, u8 target col, u8 target row, float ride offset (px), float hop
 * progress (0..1); then for each of the 10 lanes: u8 object count and that
 * many floats, each object's x in pixels from the lane origin, as the IEEE-754
 * bit pattern (round_save's rs_put_float).  Everything else about a lane (row,
 * direction, speed, object type, width, colour) is constant and rebuilt by
 * frogger.c's init_lanes(), so the unpacker is told each lane's expected
 * object count and object width and checks the saved ones against them.
 *
 * A hop in progress is saved as it is (the score for it was already added when
 * it began, and the timer does not run while hopping), so a resume finishes the
 * same hop.  A round saved during the death animation is saved as the respawn
 * would leave it (lives already decremented, frog at the start, timer full);
 * that conversion is frogger.c's, this module only sees the result.
 *
 * Unpack accepts exactly the announced length, finite floats only, and only
 * values the game can reach: object x inside its lane's wrap range, a frog
 * inside the grid, a hop of one cell.  The caller's snap is untouched on refusal.
 */
#ifndef FROGGER_SAVE_HEADER
#define FROGGER_SAVE_HEADER

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FROGGER_SAVE_GAME        "frogger"
#define FROGGER_SAVE_VERSION     1u
#define FROGGER_SAVE_LANES       10
#define FROGGER_SAVE_MAX_OBJS    6      /* frogger.c's MAX_OBJECTS_PER_LANE */
#define FROGGER_SAVE_GOALS       5      /* NUM_GOALS */
#define FROGGER_SAVE_ROWS        13     /* NUM_ROWS: rows 0..12 */
#define FROGGER_SAVE_START_ROW   12
#define FROGGER_SAVE_LIVES_MAX   3      /* INITIAL_LIVES */
#define FROGGER_SAVE_TIMER_MAX   30.0f  /* TIMER_MAX */
#define FROGGER_SAVE_MAX_LEVEL   9999
#define FROGGER_SAVE_MAX_SCORE   99999999
/* header (19) + frog (16) + 10 count bytes + the most objects possible */
#define FROGGER_SAVE_MAX_BYTES   (19 + 16 + FROGGER_SAVE_LANES + FROGGER_SAVE_LANES * FROGGER_SAVE_MAX_OBJS * 4)

/* The layout key.  Lane objects and the frog's ride offset are PIXELS in a
 * field sized by the screen (frogger.c's compute_grid(): cell size from the
 * height under the HUD, column count from the width), and objects cannot be
 * rescaled onto another field without moving them relative to the frog.  So
 * the key is the cell size and the column count: a save from another unit or
 * rotation is listed as RS_OTHER_LAYOUT, not fed to a field it does not fit. */
static inline uint32_t frogger_save_layout(int cell_size, int num_cols)
{
    return ((uint32_t)(cell_size & 0x3FF) << 10) | (uint32_t)(num_cols & 0x3FF);
}

/* What the receiving field looks like, built by frogger.c after init_lanes(). */
typedef struct {
    int cell_size, num_cols, grid_width;
    int lane_count[FROGGER_SAVE_LANES];     /* objects the lane spawns with */
    int lane_obj_w[FROGGER_SAVE_LANES];     /* object width in pixels */
    int lane_stride[FROGGER_SAVE_LANES];    /* object + gap in pixels (spawn spacing) */
} FroggerGeom;

typedef struct {
    int difficulty;                         /* 0 easy, 1 normal, 2 hard */
    int lives, level, score;
    bool goals_reached[FROGGER_SAVE_GOALS];
    int goals_filled;
    int highest_row;
    float timer;
    int col, row, facing;
    bool hopping;
    int target_col, target_row;
    float ride_offset, hop_progress;
    int obj_count[FROGGER_SAVE_LANES];
    float obj_x[FROGGER_SAVE_LANES][FROGGER_SAVE_MAX_OBJS];
} FroggerSnap;

/* Bytes written, or -1 when cap is too small or a count/lives/level is out of range. */
int  frogger_save_pack(const FroggerSnap *s, void *buf, size_t cap);
/* True only for a buffer of exactly the announced length holding a round the
 * game could be in on the given field; s is untouched otherwise. */
bool frogger_save_unpack(FroggerSnap *s, const void *buf, size_t len, const FroggerGeom *g);
/* "Level 3  1240" */
void frogger_save_summary(const FroggerSnap *s, char *out, size_t n);

#endif /* FROGGER_SAVE_HEADER */
