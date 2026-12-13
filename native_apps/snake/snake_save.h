/*
 * snake_save — the saved shape of a snake round, with no framebuffer in it so
 * a host test can pack and unpack it.  snake.c copies Snake/Food/GameState to
 * and from a SnakeSnap; round_save.h writes the bytes.
 *
 * The payload is variable in length: a fixed head, then one (x, y) byte pair
 * per body segment.  Unpack accepts exactly the length the head announces.
 */
#ifndef SNAKE_SAVE_HEADER
#define SNAKE_SAVE_HEADER

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SNAKE_SAVE_GRID      20      /* cells per side; snake.c's GRID_SIZE */
#define SNAKE_SAVE_MAX_LEN   400     /* snake.c's MAX_SNAKE_LENGTH */
#define SNAKE_SAVE_MIN_LEN   3
#define SNAKE_SAVE_DIFFS     3       /* EASY, NORMAL, HARD */
#define SNAKE_SAVE_SPEED_MIN 50000   /* microseconds: snake.c's floor and start */
#define SNAKE_SAVE_SPEED_MAX 150000

#define SNAKE_SAVE_GAME    "snake"
#define SNAKE_SAVE_VERSION 1u
/* The field is counted in cells (20 x 20, whatever size each is drawn at) and
 * the step interval does not depend on the screen, so a save is valid on any
 * layout: one constant key. */
#define SNAKE_SAVE_LAYOUT  1u
/* u16 length, u8 direction, next direction, difficulty, food x, food y,
 * i32 score, i32 speed, then 2 bytes per segment */
#define SNAKE_SAVE_HEAD_BYTES 15
#define SNAKE_SAVE_MAX_BYTES  (SNAKE_SAVE_HEAD_BYTES + 2 * SNAKE_SAVE_MAX_LEN)

typedef struct { int x, y; } SnakeSnapPoint;

typedef struct {
    SnakeSnapPoint body[SNAKE_SAVE_MAX_LEN];
    int length;
    int direction, next_direction;     /* 0 up, 1 down, 2 left, 3 right */
    int difficulty;
    SnakeSnapPoint food;
    int score, speed;
} SnakeSnap;

/* Bytes written, or -1 when cap is too small or the length is out of range. */
int  snake_save_pack(const SnakeSnap *s, void *buf, size_t cap);
/* True only for a buffer of exactly the announced length with in-range values:
 * body cells on the grid, adjacent and distinct, food on the grid and off the
 * body, next direction not a reversal. */
bool snake_save_unpack(SnakeSnap *s, const void *buf, size_t len);
/* "Normal  score 120" */
void snake_save_summary(const SnakeSnap *s, char *out, size_t n);

#endif /* SNAKE_SAVE_HEADER */
