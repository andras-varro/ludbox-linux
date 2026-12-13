/*
 * coffee_run_save - the saved shape of a Coffee Run round, with no framebuffer
 * in it so a host test can pack and unpack it.  coffee_run.c copies its state
 * to and from a CoffeeSnap; round_save.h writes the bytes.
 *
 * Payload (version 1, always COFFEE_SAVE_BYTES): u8 phase (0 READY, 1 RUN),
 * u16 level, u8 lives, u32 score, u32 next-extra-life score, u8 eat chain,
 * u8 facing, u8 want+1, the courier (u8 x, u8 y, u8 dir+1, u8 prog), u32 game
 * ms (the level's own clock, 0 at every respawn), u16 READY ms so far, u16
 * espresso time REMAINING, then 4 chasers (u8 x, y, dir+1, prog, u8 mode, u8
 * frightened, u16 pen-release time REMAINING), then the beans still on the floor
 * as a bitmap (row-major, bit set = bean or espresso left).
 *
 * Every time is the REMAINING time or a level-relative clock, never a value
 * of the device's monotonic clock; coffee_run.c rebuilds fright_until and each
 * release_ms as game_ms + remaining.  The maze is not saved: it is rebuilt from
 * the level number (cr_maze_build is deterministic), and so is the value of each
 * remaining bean (1 or 2 espresso) via cr_fresh_beans().
 *
 * Positions are tiles plus 1/256-tile progress, independent of any pixel size,
 * so the layout key is a constant (the maze is CR_W x CR_H on every screen; the
 * tile size is only a drawing detail).  Changing the maze size changes the key.
 *
 * Unpack accepts exactly COFFEE_SAVE_BYTES and only values the game can reach:
 * every entity on a tile it may stand on (courier on a path tile; a pen
 * chaser inside the pen; others on any non-wall tile), a move in progress
 * heading onto a tile it may enter, beans only where the rebuilt maze has them,
 * at least one bean left.  The caller's snap is untouched on refusal.
 */
#ifndef COFFEE_RUN_SAVE_HEADER
#define COFFEE_RUN_SAVE_HEADER

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cr_maze.h"

#define COFFEE_SAVE_GAME      "coffee_run"
#define COFFEE_SAVE_VERSION   1u
#define COFFEE_SAVE_LAYOUT    ((uint32_t)((CR_W << 8) | CR_H))
#define COFFEE_SAVE_BITMAP    ((CR_W * CR_H + 7) / 8)
#define COFFEE_SAVE_BYTES     (27 + 4 * 8 + COFFEE_SAVE_BITMAP)
#define COFFEE_SAVE_MAX_LEVEL 9999
#define COFFEE_SAVE_MAX_LIVES 99
#define COFFEE_SAVE_MAX_SCORE 99999999

enum { COFFEE_PH_READY, COFFEE_PH_RUN };           /* the only phases a save holds */

typedef struct { int x, y, dir, prog; } CoffeeEnt;  /* dir -1..3, prog 0..255 */
typedef struct { CoffeeEnt e; int mode; bool fright; uint32_t release_rem; } CoffeeChaser;

typedef struct {
    int phase;
    int level, lives, score, next_life_score, eat_chain, facing, want;
    CoffeeEnt player;
    uint32_t game_ms, phase_ms, fright_rem;
    CoffeeChaser chaser[CR_CH_COUNT];
    uint8_t beans[CR_H][CR_W];              /* 0 none, 1 bean, 2 espresso (as the game keeps it) */
} CoffeeSnap;

/* Bytes written, or -1 when cap is too small or a field is out of range. */
int  coffee_save_pack(const CoffeeSnap *s, void *buf, size_t cap);
/* True only for exactly COFFEE_SAVE_BYTES holding a round the game could be in;
 * s is untouched otherwise. */
bool coffee_save_unpack(CoffeeSnap *s, const void *buf, size_t len);
/* "Level 2  3400" */
void coffee_save_summary(const CoffeeSnap *s, char *out, size_t n);

#endif /* COFFEE_RUN_SAVE_HEADER */
