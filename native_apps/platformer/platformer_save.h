/*
 * platformer_save - the saved shape of an Office Runner round, with no
 * framebuffer in it so a host test can pack and unpack it.  platformer.c copies
 * its state to and from a PfSnap; round_save.h writes the bytes.
 *
 * Payload (version 1, always PF_SAVE_BYTES): u8 level (0..11), u8 difficulty
 * (0 EASY = training, 1 NORMAL), u8 lives, u32 score, u8 training coin credit,
 * then the runner: float x, y, vx, vy, u8 flags (bit0 on ground, bit1 facing
 * right, bit2 jump held), u8 state (idle, running, jumping, falling; never
 * dying), u8 coyote ticks, u8 jump-buffer ticks, u8 invincible ticks; then u8
 * enemy count and PF_SAVE_MAX_ENEMIES slots of (u8 flags: bit0 alive, float x,
 * y, vx; unused slots all zero); then the collected-coin flags as a bitmap
 * over the full 120 x 30 grid, row-major, bit set = collected.
 *
 * What is not saved: the level (rebuilt by load_level(n), which also gives the
 * spawn point, the enemy order and y, the coin tiles and the camera), the
 * animation frames and timers, the tick counter, the camera, every clock
 * (play clock, level-complete timer, LED effect).  Ticks are counts, not times:
 * the play clock re-baselines when play resumes, so nothing is a monotonic
 * value.  An enemy's facing is its vx sign.
 *
 * Positions are level pixels (16 px tiles, a level at most 120 x 30 tiles),
 * independent of the screen, so the layout key is a constant.  Changing the
 * tile size or the grid bound changes the key.
 *
 * LEVELS ARE CODE (build_level_N in platformer.c).  A save is only meaningful
 * against the level it was made on: whenever a level is edited (a coin, an
 * enemy, the geometry), bump PF_SAVE_VERSION so old saves are dropped instead
 * of misloaded.  pf_save_fits_level() is the second guard: after load_level(n)
 * it refuses coin flags on tiles that are not coins, an enemy count other than
 * the level's, enemies off their row, and positions outside the level.
 *
 * Unpack accepts exactly PF_SAVE_BYTES and only values the game can reach; the
 * caller's snap is untouched on refusal.
 */
#ifndef PLATFORMER_SAVE_HEADER
#define PLATFORMER_SAVE_HEADER

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PF_SAVE_GAME         "platformer"
#define PF_SAVE_VERSION      1u          /* bump on ANY level edit */
#define PF_SAVE_TILE_PX      16
#define PF_SAVE_MAX_W        120
#define PF_SAVE_MAX_H        30
#define PF_SAVE_LAYOUT       ((uint32_t)((PF_SAVE_TILE_PX << 16) | (PF_SAVE_MAX_W << 8) | PF_SAVE_MAX_H))
#define PF_SAVE_MAX_ENEMIES  20
#define PF_SAVE_LEVELS       12
#define PF_SAVE_MAX_LIVES    99
#define PF_SAVE_MAX_SCORE    99999999
#define PF_SAVE_CREDIT_MAX   50          /* TRAINING_COINS_PER_LIFE */
#define PF_SAVE_COYOTE_MAX   5
#define PF_SAVE_BUFFER_MAX   6
#define PF_SAVE_INVINC_MAX   60
#define PF_SAVE_ENEMY_W      14          /* TILE_SIZE - 2 */
#define PF_SAVE_PLAYER_W     14
#define PF_SAVE_COIN_BYTES   ((PF_SAVE_MAX_W * PF_SAVE_MAX_H + 7) / 8)
#define PF_SAVE_BYTES        (8 + 21 + 1 + PF_SAVE_MAX_ENEMIES * 13 + PF_SAVE_COIN_BYTES)

enum { PF_ST_IDLE, PF_ST_RUNNING, PF_ST_JUMPING, PF_ST_FALLING };   /* PlayerState minus DYING */

typedef struct {
    float x, y, vx, vy;
    bool on_ground, facing_right, jump_held;
    int state, coyote, jump_buffer, invincible;
} PfPlayer;

typedef struct { bool alive; float x, y, vx; } PfEnemy;

typedef struct {
    int level, difficulty, lives, score, credit;
    PfPlayer p;
    int enemy_count;
    PfEnemy en[PF_SAVE_MAX_ENEMIES];
    uint8_t coin[PF_SAVE_MAX_H][PF_SAVE_MAX_W];   /* 1 = collected */
} PfSnap;

/* What the freshly loaded level looks like, built by platformer.c after load_level(). */
typedef struct {
    int width, height;                             /* tiles */
    int enemy_count;
    float enemy_y[PF_SAVE_MAX_ENEMIES];
    uint8_t coin_tile[PF_SAVE_MAX_H][PF_SAVE_MAX_W];   /* 1 = a coin tile */
} PfLevelView;

/* Bytes written, or -1 when cap is too small or a field is out of range. */
int  pf_save_pack(const PfSnap *s, void *buf, size_t cap);
/* True only for exactly PF_SAVE_BYTES holding a round the game could be in. */
bool pf_save_unpack(PfSnap *s, const void *buf, size_t len);
/* True when the snap fits the level it names (see above). */
bool pf_save_fits_level(const PfSnap *s, const PfLevelView *v);
/* "World 2-3  12340" */
void pf_save_summary(const PfSnap *s, char *out, size_t n);

#endif /* PLATFORMER_SAVE_HEADER */
