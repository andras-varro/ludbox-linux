/*
 * brick_breaker_save - the saved shape of a Brick Breaker round, with no
 * framebuffer in it so a host test can pack and unpack it.  brick_breaker.c
 * copies its state to and from a BbSnap; round_save.h writes the bytes.
 *
 * Payload (version 1, at most BB_SAVE_BYTES_MAX): u8 fresh, u8 easy (the
 * EASY / test_mode flag), u32 level, u16 lives, u32 score.  A FRESH snap
 * (fresh = 1) stops there: it means "this level is cleared, the next one starts
 * from scratch", and brick_breaker.c rebuilds that with its own init_level().
 * Otherwise: i8 paddle power level, i8 speed power level, u8 fireball, float
 * paddle centre x, u8 ball launched; u16 brick count and each brick (u16 x, y,
 * w, h in pixels, u8 health+1 so an indestructible one's -1 fits, u8 max
 * health, u8 type, u8 row index); u8 ball count and each ball (floats x, y, dx,
 * dy, base speed, speed, u8 flags: 1 stuck, 2 fireball); 8 falling power-up
 * slots (floats x, y, u8 type, u8 active); u16 count of queued explosions and
 * each (u16 brick index, u16 ticks left).
 *
 * Floats are IEEE-754 bit patterns (rs_put_float), so a resumed ball flies
 * exactly the path it was on.  Brick types and health are RANDOM at level
 * creation, so every brick is saved; its two colours are not, since the game
 * derives them from type and health.  Particles, ball trails, shake and the LED
 * pulse are cosmetic and dropped.  Nothing is a clock value: the game's tick
 * accumulator and stuck-ball watch are re-baselined on resume, and the queued
 * explosions count TICKS, which only run while playing.
 *
 * LAYOUT KEY: bricks, ball and paddle are in PIXELS of a field sized by the
 * screen (its edges, the paddle line, the column and row count of the brick
 * grid, which differ between landscape and portrait), so the key is a hash of
 * exactly those numbers (bb_save_layout).  A save from another screen layout
 * is then refused (shown disabled) instead of putting bricks off the field.
 *
 * Unpack accepts only values the game can reach: counts in range, finite
 * floats inside the field, bricks inside the field with a legal health for
 * their type, balls and flags that agree (a stuck ball means not launched), at
 * least one brick left unless an explosion is still queued, queued explosions
 * only on explosive bricks.  The caller's snap is untouched on refusal.
 */
#ifndef BRICK_BREAKER_SAVE_HEADER
#define BRICK_BREAKER_SAVE_HEADER

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BB_SAVE_GAME         "brick_breaker"
#define BB_SAVE_VERSION      1u
#define BB_SAVE_MAX_BRICKS   192     /* brick_breaker.c MAX_BRICKS */
#define BB_SAVE_MAX_BALLS    8       /* MAX_BALLS */
#define BB_SAVE_MAX_POWERUPS 8       /* MAX_POWERUPS */
#define BB_SAVE_POWERUP_TYPES 9      /* NUM_POWERUP_TYPES */
#define BB_SAVE_MAX_LEVEL    99999
#define BB_SAVE_MAX_LIVES    999
#define BB_SAVE_BYTES_MAX    4096    /* worst case is about 3.4 KB */
/* brick types, as the game's BrickType */
enum { BB_BRICK_NORMAL, BB_BRICK_INDESTRUCTIBLE, BB_BRICK_BONUS, BB_BRICK_EXPLOSIVE };

/* The field the save is made on and checked against. */
typedef struct { int area_x, area_y, area_w, area_h, paddle_y, cols, rows; } BbField;

typedef struct { int x, y, w, h, health, max_health, type, row; } BbSaveBrick;
typedef struct { float x, y, dx, dy, base_speed, speed; bool stuck, fireball; } BbSaveBall;
typedef struct { float x, y; int type; bool active; } BbSavePowerup;

typedef struct {
    bool fresh;                 /* level cleared: next level starts fresh (only level, lives, score, easy) */
    bool easy;
    int level, lives, score;
    int paddle_level, speed_level, fireball;
    float paddle_x;
    bool launched;
    int brick_count;
    BbSaveBrick bricks[BB_SAVE_MAX_BRICKS];
    int ball_count;
    BbSaveBall balls[BB_SAVE_MAX_BALLS];
    BbSavePowerup powerups[BB_SAVE_MAX_POWERUPS];
    int pending_count;
    int pending_idx[BB_SAVE_MAX_BRICKS], pending_ticks[BB_SAVE_MAX_BRICKS];
} BbSnap;

uint32_t bb_save_layout(const BbField *f);
/* Bytes written, or -1 when cap is too small or a field is out of range. */
int  bb_save_pack(const BbSnap *s, const BbField *f, void *buf, size_t cap);
/* True only for a round the game could be in on field f; s untouched otherwise. */
bool bb_save_unpack(BbSnap *s, const BbField *f, const void *buf, size_t len);
/* "Level 4  5300" */
void bb_save_summary(const BbSnap *s, char *out, size_t n);

#endif /* BRICK_BREAKER_SAVE_HEADER */
