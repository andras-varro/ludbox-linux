/*
 * samegame_save — the saved shape of a SameGame round, with no framebuffer in
 * it so a host test can pack and unpack it.  samegame.c copies the settled
 * board to and from a SamegameSnap; round_save.h writes the bytes.
 *
 * Payload: u8 cols, u8 rows, u8 difficulty, i32 score, then cols * rows cell
 * bytes, column by column (0 empty, 1..colours).  The blocks-left count is
 * not stored: it is the number of non-empty cells, so it cannot disagree with
 * the grid.  Unpack accepts exactly the length the head announces, and only a
 * board a player could be looking at between moves: dealt colours only,
 * blocks resting at the bottom, no empty column left of a full one, and at
 * least one legal move.
 */
#ifndef SAMEGAME_SAVE_HEADER
#define SAMEGAME_SAVE_HEADER

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SAMEGAME_SAVE_MAX_COLS 30    /* samegame.c's MAX_COLS */
#define SAMEGAME_SAVE_MAX_ROWS 25    /* samegame.c's MAX_ROWS */
#define SAMEGAME_SAVE_MIN_DIM  5     /* init_layout clamps both to at least 5 */
#define SAMEGAME_SAVE_DIFFS    2     /* EASY (4 colours), NORMAL (5) */

#define SAMEGAME_SAVE_GAME    "samegame"
#define SAMEGAME_SAVE_VERSION 1u
/* u8 cols, u8 rows, u8 difficulty, i32 score, then the cells */
#define SAMEGAME_SAVE_HEAD_BYTES 7
#define SAMEGAME_SAVE_MAX_BYTES  (SAMEGAME_SAVE_HEAD_BYTES + \
                                  SAMEGAME_SAVE_MAX_COLS * SAMEGAME_SAVE_MAX_ROWS)

/* The layout key.  samegame.c derives cols and rows from the safe area, which
 * differs per unit, per rotation and per native mode, and a grid cannot be
 * remapped onto another size; so the key is the grid's own dimensions.  A
 * save from another layout is then reported as RS_OTHER_LAYOUT (listed, not
 * loadable) instead of being fed to a board it does not fit. */
static inline uint32_t samegame_save_layout(int cols, int rows)
{
    return ((uint32_t)cols << 8) | (uint32_t)rows;
}

typedef struct {
    int cols, rows;
    int difficulty;
    int score;
    uint8_t cell[SAMEGAME_SAVE_MAX_COLS][SAMEGAME_SAVE_MAX_ROWS];  /* [col][row], row 0 on top */
} SamegameSnap;

/* Colours dealt at a difficulty (4 or 5); 0 for an invalid one. */
int  samegame_save_colors(int difficulty);
/* Non-empty cells of the snapped grid. */
int  samegame_save_blocks(const SamegameSnap *s);
/* True when some two neighbouring cells share a colour. */
bool samegame_save_has_move(const SamegameSnap *s);
/* Bytes written, or -1 when cap is too small or the dimensions are out of range. */
int  samegame_save_pack(const SamegameSnap *s, void *buf, size_t cap);
/* True only for a buffer of exactly the announced length holding a board that
 * passes the checks above; s is untouched otherwise. */
bool samegame_save_unpack(SamegameSnap *s, const void *buf, size_t len);
/* "Normal  score 1240" */
void samegame_save_summary(const SamegameSnap *s, char *out, size_t n);

#endif /* SAMEGAME_SAVE_HEADER */
