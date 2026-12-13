/*
 * tetris_save — the saved shape of a tetris round, with no framebuffer in it so
 * a host test can pack and unpack it.  tetris.c copies GameState to and from
 * a TetrisSnap; round_save.h writes the bytes.
 *
 * Level and drop interval are derived from lines, and the gravity clock is
 * absolute time, so neither is saved.
 */
#ifndef TETRIS_SAVE_HEADER
#define TETRIS_SAVE_HEADER

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TETRIS_SAVE_COLS 10
#define TETRIS_SAVE_ROWS 20

#define TETRIS_SAVE_GAME    "tetris"
#define TETRIS_SAVE_VERSION 1u
/* The board is counted in cells and every cell is drawn at whatever size fits,
 * so a save is valid on any screen layout: one constant key. */
#define TETRIS_SAVE_LAYOUT  1u
/* 200 board + 2 x (1 type + 1 rotation + 4 x + 4 y) + score + lines */
#define TETRIS_SAVE_BYTES   228

typedef struct {
    int type, rotation, x, y;
} TetrisSnapPiece;

typedef struct {
    int board[TETRIS_SAVE_ROWS][TETRIS_SAVE_COLS];   /* 0 empty, else piece type + 1 */
    TetrisSnapPiece current, next;
    int score, lines;
} TetrisSnap;

/* Bytes written, or -1 when cap is too small. */
int  tetris_save_pack(const TetrisSnap *s, void *buf, size_t cap);
/* True only for exactly TETRIS_SAVE_BYTES of in-range values. */
bool tetris_save_unpack(TetrisSnap *s, const void *buf, size_t len);
/* "Level <n>  <score>" */
void tetris_save_summary(const TetrisSnap *s, char *out, size_t n);

#endif /* TETRIS_SAVE_HEADER */
