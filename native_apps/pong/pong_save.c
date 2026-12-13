#include <math.h>
#include <stdio.h>
#include "pong_save.h"
#include "../common/round_save.h"

static const char *const DIFF_TEXT[3] = { "Easy", "Normal", "Hard" };

static bool snap_in_range(const PongSnap *s)
{
    return s->difficulty >= 1 && s->difficulty <= 3 &&
           s->player_score >= 0 && s->player_score < PONG_SAVE_WINNING &&
           s->ai_score >= 0 && s->ai_score < PONG_SAVE_WINNING;
}

int pong_save_pack(const PongSnap *s, void *buf, size_t cap)
{
    if (!snap_in_range(s)) return -1;
    RsCursor c;
    rs_cursor_init(&c, buf, cap);
    rs_put_u8(&c, s->two_player ? 1 : 0);
    rs_put_u8(&c, (uint8_t)s->difficulty);
    rs_put_u8(&c, (uint8_t)s->player_score);
    rs_put_u8(&c, (uint8_t)s->ai_score);
    rs_put_float(&c, s->player_y);
    rs_put_float(&c, s->ai_y);
    rs_put_float(&c, s->ball_x);
    rs_put_float(&c, s->ball_y);
    rs_put_float(&c, s->ball_vx);
    rs_put_float(&c, s->ball_vy);
    return rs_ok(&c) ? (int)rs_pos(&c) : -1;
}

static bool in_range(float v, float lo, float hi)
{
    return isfinite(v) && v >= lo && v <= hi;   /* NaN fails every compare too */
}

bool pong_save_unpack(PongSnap *s, const void *buf, size_t len,
                      int play_w, int play_h, bool portrait)
{
    if (len != PONG_SAVE_BYTES) return false;
    PongSnap t;
    RsCursor c;
    rs_cursor_init(&c, (void *)buf, len);
    uint8_t flag = rs_get_u8(&c);
    t.two_player = flag == 1;
    t.difficulty = rs_get_u8(&c);
    t.player_score = rs_get_u8(&c);
    t.ai_score = rs_get_u8(&c);
    t.player_y = rs_get_float(&c);
    t.ai_y = rs_get_float(&c);
    t.ball_x = rs_get_float(&c);
    t.ball_y = rs_get_float(&c);
    t.ball_vx = rs_get_float(&c);
    t.ball_vy = rs_get_float(&c);
    if (!rs_ok(&c) || rs_pos(&c) != len) return false;
    if (flag > 1 || !snap_in_range(&t)) return false;
    /* Paddles slide along y (landscape) or x (portrait) of the play area. */
    float pad_max = (float)((portrait ? play_w : play_h) - PONG_SAVE_PADDLE_LEN);
    if (pad_max < 0) return false;
    if (!in_range(t.player_y, 0.0f, pad_max) || !in_range(t.ai_y, 0.0f, pad_max)) return false;
    if (!in_range(t.ball_x, 0.0f, (float)play_w) || !in_range(t.ball_y, 0.0f, (float)play_h)) return false;
    if (!in_range(t.ball_vx, -PONG_SAVE_MAX_SPEED, PONG_SAVE_MAX_SPEED) ||
        !in_range(t.ball_vy, -PONG_SAVE_MAX_SPEED, PONG_SAVE_MAX_SPEED)) return false;
    *s = t;
    return true;
}

void pong_save_summary(const PongSnap *s, char *out, size_t n)
{
    if (s->two_player) {
        snprintf(out, n, "2P  %d-%d", s->player_score, s->ai_score);
    } else {
        int d = s->difficulty;
        snprintf(out, n, "1P %s  %d-%d", DIFF_TEXT[d >= 1 && d <= 3 ? d - 1 : 1],
                 s->player_score, s->ai_score);
    }
}
