/*
 * pong_save - the saved shape of a Pong round, with no framebuffer in it so a
 * host test can pack and unpack it.  pong.c copies its GameState to and from a
 * PongSnap; round_save.h writes the bytes.
 *
 * Payload (28 bytes): u8 two_player, u8 difficulty (1..3), u8 player score,
 * u8 AI/P2 score, then six floats, each stored as its IEEE-754 bit pattern
 * (round_save's rs_put_float, via u32): player paddle position, AI paddle
 * position, ball x, ball y, ball vx, ball vy.  There is no separate rally or
 * speed-ramp counter in pong.c: the speed-up per paddle hit lives in the ball
 * velocity itself, so saving vx/vy saves the ramp.  AI aim jitter and the LED
 * pulse are transient and not saved.
 *
 * Positions are pixels in the play area, so unpack takes the play area it is
 * being loaded into and rejects anything outside it.  Unpack accepts exactly
 * the announced length, finite floats only, and a round still in progress
 * (a finished game is never saved).
 */
#ifndef PONG_SAVE_HEADER
#define PONG_SAVE_HEADER

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PONG_SAVE_GAME        "pong"
#define PONG_SAVE_VERSION     1u
#define PONG_SAVE_BYTES       28
#define PONG_SAVE_MAX_BYTES   PONG_SAVE_BYTES

#define PONG_SAVE_WINNING     11     /* pong.c's WINNING_SCORE */
#define PONG_SAVE_PADDLE_LEN  80     /* pong.c's PADDLE_HEIGHT (the paddle's long side) */
#define PONG_SAVE_BALL_SIZE   12     /* pong.c's BALL_SIZE */
#define PONG_SAVE_MAX_SPEED   6000.0f /* px/s: far above any rally's speed-up, below garbage */

/* The layout key.  Ball and paddle coordinates are pixels in a play area whose
 * size follows the screen and the orientation (pong.c derives it from the
 * framebuffer and the safe area), and they cannot be remapped onto another
 * size without changing the rally.  So the key is the play area's own width,
 * height and the portrait flag (which swaps which axis the paddles slide on):
 * a save from another unit, rotation or native mode is then reported as
 * RS_OTHER_LAYOUT (listed, not loadable) instead of being fed to a field it
 * does not fit. */
static inline uint32_t pong_save_layout(int play_w, int play_h, bool portrait)
{
    return ((uint32_t)(play_w & 0x7FFF) << 16) | ((uint32_t)(play_h & 0x7FFF) << 1) |
           (portrait ? 1u : 0u);
}

typedef struct {
    bool two_player;
    int difficulty;                  /* 1 easy, 2 medium, 3 hard (pong.c's game.difficulty) */
    int player_score, ai_score;
    float player_y, ai_y;            /* paddle position along its slide axis */
    float ball_x, ball_y, ball_vx, ball_vy;
} PongSnap;

/* Bytes written, or -1 when cap is too small or a field is out of range. */
int  pong_save_pack(const PongSnap *s, void *buf, size_t cap);
/* True only for a buffer of exactly PONG_SAVE_BYTES holding a round in
 * progress inside the given play area; s is untouched otherwise. */
bool pong_save_unpack(PongSnap *s, const void *buf, size_t len,
                      int play_w, int play_h, bool portrait);
/* "1P Hard  7-5" / "2P  3-9" */
void pong_save_summary(const PongSnap *s, char *out, size_t n);

#endif /* PONG_SAVE_HEADER */
