#include <math.h>
#include <stdio.h>
#include "frogger_save.h"
#include "../common/round_save.h"

static bool in_range(float v, float lo, float hi)
{
    return isfinite(v) && v >= lo && v <= hi;   /* NaN fails every compare too */
}

int frogger_save_pack(const FroggerSnap *s, void *buf, size_t cap)
{
    if (s->lives < 1 || s->lives > FROGGER_SAVE_LIVES_MAX) return -1;
    if (s->level < 1 || s->level > FROGGER_SAVE_MAX_LEVEL) return -1;
    if (s->score < 0 || s->score > FROGGER_SAVE_MAX_SCORE) return -1;
    if (s->difficulty < 0 || s->difficulty > 2) return -1;
    for (int i = 0; i < FROGGER_SAVE_LANES; i++)
        if (s->obj_count[i] < 0 || s->obj_count[i] > FROGGER_SAVE_MAX_OBJS) return -1;
    RsCursor c;
    rs_cursor_init(&c, buf, cap);
    rs_put_u8(&c, (uint8_t)s->difficulty);
    rs_put_u8(&c, (uint8_t)s->lives);
    rs_put_u16(&c, (uint16_t)s->level);
    rs_put_u32(&c, (uint32_t)s->score);
    uint8_t mask = 0;
    for (int i = 0; i < FROGGER_SAVE_GOALS; i++)
        if (s->goals_reached[i]) mask |= (uint8_t)(1u << i);
    rs_put_u8(&c, mask);
    rs_put_u8(&c, (uint8_t)s->goals_filled);
    rs_put_u8(&c, (uint8_t)s->highest_row);
    rs_put_float(&c, s->timer);
    rs_put_u8(&c, (uint8_t)s->col);
    rs_put_u8(&c, (uint8_t)s->row);
    rs_put_u8(&c, (uint8_t)s->facing);
    rs_put_u8(&c, s->hopping ? 1 : 0);
    rs_put_u8(&c, (uint8_t)s->target_col);
    rs_put_u8(&c, (uint8_t)s->target_row);
    rs_put_float(&c, s->ride_offset);
    rs_put_float(&c, s->hop_progress);
    for (int i = 0; i < FROGGER_SAVE_LANES; i++) {
        rs_put_u8(&c, (uint8_t)s->obj_count[i]);
        for (int j = 0; j < s->obj_count[i]; j++) rs_put_float(&c, s->obj_x[i][j]);
    }
    return rs_ok(&c) ? (int)rs_pos(&c) : -1;
}

bool frogger_save_unpack(FroggerSnap *s, const void *buf, size_t len, const FroggerGeom *g)
{
    if (len == 0 || len > FROGGER_SAVE_MAX_BYTES) return false;
    FroggerSnap t;
    RsCursor c;
    rs_cursor_init(&c, (void *)buf, len);
    t.difficulty = rs_get_u8(&c);
    t.lives = rs_get_u8(&c);
    t.level = rs_get_u16(&c);
    uint32_t score = rs_get_u32(&c);
    uint8_t mask = rs_get_u8(&c);
    t.goals_filled = rs_get_u8(&c);
    t.highest_row = rs_get_u8(&c);
    t.timer = rs_get_float(&c);
    t.col = rs_get_u8(&c);
    t.row = rs_get_u8(&c);
    t.facing = rs_get_u8(&c);
    uint8_t hop = rs_get_u8(&c);
    t.target_col = rs_get_u8(&c);
    t.target_row = rs_get_u8(&c);
    t.ride_offset = rs_get_float(&c);
    t.hop_progress = rs_get_float(&c);
    if (!rs_ok(&c)) return false;
    t.hopping = hop == 1;

    if (hop > 1 || score > (uint32_t)FROGGER_SAVE_MAX_SCORE) return false;
    t.score = (int)score;
    if (t.difficulty > 2) return false;
    if (t.lives < 1 || t.lives > FROGGER_SAVE_LIVES_MAX) return false;
    if (t.level < 1 || t.level > FROGGER_SAVE_MAX_LEVEL) return false;
    if (mask >= (1u << FROGGER_SAVE_GOALS)) return false;
    int bits = 0;
    for (int i = 0; i < FROGGER_SAVE_GOALS; i++) {
        t.goals_reached[i] = (mask >> i) & 1u;
        bits += t.goals_reached[i] ? 1 : 0;
    }
    /* A fifth goal advances the level and clears them, so a full set never exists. */
    if (t.goals_filled != bits || bits >= FROGGER_SAVE_GOALS) return false;
    if (t.highest_row > FROGGER_SAVE_START_ROW) return false;
    if (!in_range(t.timer, 0.0f, FROGGER_SAVE_TIMER_MAX) || t.timer <= 0.0f) return false;

    /* The frog: alive (a death is saved as its respawn), inside the grid. */
    if (t.col >= g->num_cols || t.row >= FROGGER_SAVE_ROWS || t.facing > 3) return false;
    if (t.row == 0 || t.row < t.highest_row) return false;   /* a frog never starts from row 0; the best row is never below the frog */
    if (!isfinite(t.ride_offset) || !isfinite(t.hop_progress)) return false;
    int cs = g->cell_size;
    bool river = t.row >= 1 && t.row <= 5;
    float rlim = river ? (float)cs : 0.0f;       /* only a river row carries an offset, strictly within one cell */
    if (!in_range(t.ride_offset, -rlim, rlim) || (river && fabsf(t.ride_offset) >= rlim)) return false;
    float fx = (float)(t.col * cs) + t.ride_offset;
    if (fx < -(float)cs || fx > (float)g->grid_width) return false;
    if (t.hopping) {
        int dc = t.target_col - t.col, dr = t.target_row - t.row;
        if (t.target_col >= g->num_cols || t.target_row >= FROGGER_SAVE_ROWS) return false;
        if ((dc < 0 ? -dc : dc) + (dr < 0 ? -dr : dr) != 1) return false;   /* exactly one cell */
        int want = dr < 0 ? 0 : dr > 0 ? 1 : dc < 0 ? 2 : 3;
        if (t.facing != want) return false;
        if (!in_range(t.hop_progress, 0.0f, 1.0f) || t.hop_progress >= 1.0f) return false;
        if (t.ride_offset != 0.0f) return false;        /* hop_frog() zeroes it */
        if (t.target_row < t.highest_row) return false;
    } else {
        if (t.target_col != t.col || t.target_row != t.row || t.hop_progress != 0.0f) return false;
    }

    for (int i = 0; i < FROGGER_SAVE_LANES; i++) {
        int n = rs_get_u8(&c);
        if (!rs_ok(&c) || n != g->lane_count[i] || n > FROGGER_SAVE_MAX_OBJS) return false;
        t.obj_count[i] = n;
        float lo = -(float)g->lane_obj_w[i];
        float hi = (float)(g->grid_width + g->lane_stride[i]);   /* the spawn can start past the right edge */
        for (int j = 0; j < FROGGER_SAVE_MAX_OBJS; j++) {
            float x = 0.0f;
            if (j < n) {
                x = rs_get_float(&c);
                if (!in_range(x, lo, hi)) return false;
            }
            t.obj_x[i][j] = x;
        }
    }
    if (!rs_ok(&c) || rs_pos(&c) != len) return false;
    *s = t;
    return true;
}

void frogger_save_summary(const FroggerSnap *s, char *out, size_t n)
{
    snprintf(out, n, "Level %d  %d", s->level, s->score);
}
