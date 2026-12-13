#include <math.h>
#include <stdio.h>
#include <string.h>
#include "brick_breaker_save.h"
#include "../common/round_save.h"

static const int PADDLE_W[5] = { 40, 70, 100, 140, 180 };   /* brick_breaker.c PADDLE_WIDTHS */
#define BALL_MARGIN     24.0f   /* a ball centre may sit a little past the field edge */
#define SPEED_CAP       11.5f   /* BALL_MAX_SPEED plus slack */
#define BASE_SPEED_CAP  200.0f
#define MAX_PENDING_TICKS 10    /* deferred explosions are queued with 5 */

uint32_t bb_save_layout(const BbField *f)
{
    uint32_t h = 2166136261u;
    const int v[7] = { f->area_x, f->area_y, f->area_w, f->area_h, f->paddle_y, f->cols, f->rows };
    for (int i = 0; i < 7; i++) { h ^= (uint32_t)v[i]; h *= 16777619u; }
    return h;
}

static bool fin(float v) { return isfinite(v); }

static bool in_field(const BbField *f, float x, float y, float m)
{
    return fin(x) && fin(y) && x >= f->area_x - m && x <= f->area_x + f->area_w + m &&
           y >= f->area_y - m && y <= f->area_y + f->area_h + m;
}

static bool header_ok(const BbSnap *s)
{
    return s->level >= 1 && s->level <= BB_SAVE_MAX_LEVEL && s->lives >= 1 &&
           s->lives <= BB_SAVE_MAX_LIVES && s->score >= 0;
}

/* The shared checks of a round, on a snap from either pack or unpack. */
static bool snap_ok(const BbSnap *s, const BbField *f)
{
    if (!header_ok(s)) return false;
    if (s->fresh) return true;
    if (s->paddle_level < -2 || s->paddle_level > 2 || s->speed_level < -2 || s->speed_level > 2) return false;
    if (s->fireball != 0 && s->fireball != 1) return false;
    float half = PADDLE_W[s->paddle_level + 2] / 2.0f;
    if (!fin(s->paddle_x) || s->paddle_x < f->area_x + half - 0.5f ||
        s->paddle_x > f->area_x + f->area_w - half + 0.5f) return false;
    if (s->brick_count < 0 || s->brick_count > BB_SAVE_MAX_BRICKS) return false;
    int left = 0;
    for (int i = 0; i < s->brick_count; i++) {
        const BbSaveBrick *b = &s->bricks[i];
        if (b->w < 1 || b->h < 1 || b->x < f->area_x || b->x + b->w > f->area_x + f->area_w ||
            b->y < f->area_y || b->y + b->h > f->paddle_y) return false;
        if (b->row < 0 || b->row >= f->rows) return false;
        if (b->type < BB_BRICK_NORMAL || b->type > BB_BRICK_EXPLOSIVE) return false;
        if (b->max_health < 1 || b->max_health > 9) return false;
        if (b->type == BB_BRICK_INDESTRUCTIBLE) {
            if (b->health != -1 && b->health != 0) return false;   /* 0: a fireball broke it */
        } else {
            if (b->health < 0 || b->health > b->max_health) return false;
            if (b->health != 0) left++;
        }
    }
    if (s->ball_count < 1 || s->ball_count > BB_SAVE_MAX_BALLS) return false;
    int stuck = 0;
    for (int i = 0; i < s->ball_count; i++) {
        const BbSaveBall *b = &s->balls[i];
        if (!in_field(f, b->x, b->y, BALL_MARGIN)) return false;
        if (!fin(b->dx) || !fin(b->dy) || !fin(b->base_speed) || !fin(b->speed)) return false;
        if (b->base_speed <= 0.0f || b->base_speed > BASE_SPEED_CAP) return false;
        if (b->speed <= 0.0f || b->speed > SPEED_CAP) return false;
        if (fabsf(b->dx) > SPEED_CAP || fabsf(b->dy) > SPEED_CAP) return false;
        if (b->fireball != (s->fireball == 1)) return false;
        if (b->stuck) { stuck++; if (b->dx != 0.0f || b->dy != 0.0f) return false; }
    }
    if (s->launched ? stuck != 0 : (stuck != 1 || s->ball_count != 1)) return false;
    for (int i = 0; i < BB_SAVE_MAX_POWERUPS; i++) {
        const BbSavePowerup *p = &s->powerups[i];
        if (!p->active) continue;
        if (p->type < 0 || p->type >= BB_SAVE_POWERUP_TYPES || !in_field(f, p->x, p->y, BALL_MARGIN)) return false;
    }
    if (s->pending_count < 0 || s->pending_count > s->brick_count) return false;
    for (int i = 0; i < s->pending_count; i++) {
        int k = s->pending_idx[i];
        if (k < 0 || k >= s->brick_count || s->bricks[k].type != BB_BRICK_EXPLOSIVE) return false;
        if (s->pending_ticks[i] < 1 || s->pending_ticks[i] > MAX_PENDING_TICKS) return false;
        for (int j = 0; j < i; j++) if (s->pending_idx[j] == k) return false;
    }
    /* A cleared field starts the clear countdown in the same tick, unless a
     * queued explosion is still to go off; the countdown is saved as FRESH. */
    if (left == 0 && s->pending_count == 0) return false;
    return true;
}

int bb_save_pack(const BbSnap *s, const BbField *f, void *buf, size_t cap)
{
    if (!snap_ok(s, f)) return -1;
    RsCursor c;
    rs_cursor_init(&c, buf, cap);
    rs_put_u8(&c, s->fresh ? 1 : 0);
    rs_put_u8(&c, s->easy ? 1 : 0);
    rs_put_u32(&c, (uint32_t)s->level);
    rs_put_u16(&c, (uint16_t)s->lives);
    rs_put_u32(&c, (uint32_t)s->score);
    if (s->fresh) return rs_ok(&c) ? (int)rs_pos(&c) : -1;
    rs_put_u8(&c, (uint8_t)(int8_t)s->paddle_level);
    rs_put_u8(&c, (uint8_t)(int8_t)s->speed_level);
    rs_put_u8(&c, (uint8_t)s->fireball);
    rs_put_float(&c, s->paddle_x);
    rs_put_u8(&c, s->launched ? 1 : 0);
    rs_put_u16(&c, (uint16_t)s->brick_count);
    for (int i = 0; i < s->brick_count; i++) {
        const BbSaveBrick *b = &s->bricks[i];
        rs_put_u16(&c, (uint16_t)b->x); rs_put_u16(&c, (uint16_t)b->y);
        rs_put_u16(&c, (uint16_t)b->w); rs_put_u16(&c, (uint16_t)b->h);
        rs_put_u8(&c, (uint8_t)(b->health + 1));
        rs_put_u8(&c, (uint8_t)b->max_health);
        rs_put_u8(&c, (uint8_t)b->type);
        rs_put_u8(&c, (uint8_t)b->row);
    }
    rs_put_u8(&c, (uint8_t)s->ball_count);
    for (int i = 0; i < s->ball_count; i++) {
        const BbSaveBall *b = &s->balls[i];
        rs_put_float(&c, b->x); rs_put_float(&c, b->y);
        rs_put_float(&c, b->dx); rs_put_float(&c, b->dy);
        rs_put_float(&c, b->base_speed); rs_put_float(&c, b->speed);
        rs_put_u8(&c, (uint8_t)((b->stuck ? 1 : 0) | (b->fireball ? 2 : 0)));
    }
    for (int i = 0; i < BB_SAVE_MAX_POWERUPS; i++) {
        const BbSavePowerup *p = &s->powerups[i];
        rs_put_float(&c, p->active ? p->x : 0.0f); rs_put_float(&c, p->active ? p->y : 0.0f);
        rs_put_u8(&c, (uint8_t)(p->active ? p->type : 0));
        rs_put_u8(&c, p->active ? 1 : 0);
    }
    rs_put_u16(&c, (uint16_t)s->pending_count);
    for (int i = 0; i < s->pending_count; i++) {
        rs_put_u16(&c, (uint16_t)s->pending_idx[i]);
        rs_put_u16(&c, (uint16_t)s->pending_ticks[i]);
    }
    return rs_ok(&c) ? (int)rs_pos(&c) : -1;
}

bool bb_save_unpack(BbSnap *s, const BbField *f, const void *buf, size_t len)
{
    if (len > BB_SAVE_BYTES_MAX) return false;
    static BbSnap t;                       /* ~4 KB: not on the stack of a small thread */
    memset(&t, 0, sizeof t);
    RsCursor c;
    rs_cursor_init(&c, (void *)buf, len);
    int fresh = rs_get_u8(&c), easy = rs_get_u8(&c);
    if (fresh > 1 || easy > 1) return false;
    t.fresh = fresh == 1; t.easy = easy == 1;
    uint32_t level = rs_get_u32(&c);
    t.lives = rs_get_u16(&c);
    uint32_t score = rs_get_u32(&c);
    if (level > (uint32_t)BB_SAVE_MAX_LEVEL || score > 0x7FFFFFFFu) return false;
    t.level = (int)level; t.score = (int)score;
    if (!t.fresh) {
        t.paddle_level = (int8_t)rs_get_u8(&c);
        t.speed_level = (int8_t)rs_get_u8(&c);
        t.fireball = rs_get_u8(&c);
        t.paddle_x = rs_get_float(&c);
        int launched = rs_get_u8(&c);
        if (launched > 1) return false;
        t.launched = launched == 1;
        t.brick_count = rs_get_u16(&c);
        if (t.brick_count > BB_SAVE_MAX_BRICKS) return false;
        for (int i = 0; i < t.brick_count; i++) {
            BbSaveBrick *b = &t.bricks[i];
            b->x = rs_get_u16(&c); b->y = rs_get_u16(&c); b->w = rs_get_u16(&c); b->h = rs_get_u16(&c);
            b->health = (int)rs_get_u8(&c) - 1;
            b->max_health = rs_get_u8(&c); b->type = rs_get_u8(&c); b->row = rs_get_u8(&c);
        }
        t.ball_count = rs_get_u8(&c);
        if (t.ball_count > BB_SAVE_MAX_BALLS) return false;
        for (int i = 0; i < t.ball_count; i++) {
            BbSaveBall *b = &t.balls[i];
            b->x = rs_get_float(&c); b->y = rs_get_float(&c);
            b->dx = rs_get_float(&c); b->dy = rs_get_float(&c);
            b->base_speed = rs_get_float(&c); b->speed = rs_get_float(&c);
            int fl = rs_get_u8(&c);
            if (fl > 3) return false;
            b->stuck = (fl & 1) != 0; b->fireball = (fl & 2) != 0;
        }
        for (int i = 0; i < BB_SAVE_MAX_POWERUPS; i++) {
            BbSavePowerup *p = &t.powerups[i];
            p->x = rs_get_float(&c); p->y = rs_get_float(&c);
            p->type = rs_get_u8(&c);
            int act = rs_get_u8(&c);
            if (act > 1) return false;
            p->active = act == 1;
            if (!p->active && (p->type != 0 || p->x != 0.0f || p->y != 0.0f)) return false;
        }
        t.pending_count = rs_get_u16(&c);
        if (t.pending_count > BB_SAVE_MAX_BRICKS) return false;
        for (int i = 0; i < t.pending_count; i++) {
            t.pending_idx[i] = rs_get_u16(&c);
            t.pending_ticks[i] = rs_get_u16(&c);
        }
    }
    if (!rs_ok(&c) || rs_pos(&c) != len) return false;
    if (!snap_ok(&t, f)) return false;
    *s = t;
    return true;
}

void bb_save_summary(const BbSnap *s, char *out, size_t n)
{
    snprintf(out, n, "Level %d  %d", s->level, s->score);
}
