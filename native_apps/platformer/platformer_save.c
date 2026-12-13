#include <math.h>
#include <stdio.h>
#include <string.h>
#include "platformer_save.h"
#include "../common/round_save.h"

#define VX_MAX    5.01f
#define VY_MIN   (-9.01f)
#define VY_MAX    11.01f
#define PY_MIN   (-512.0f)

static bool fin(float v) { return isfinite(v) != 0; }

static bool player_ok(const PfPlayer *p)
{
    if (!fin(p->x) || !fin(p->y) || !fin(p->vx) || !fin(p->vy)) return false;
    if (p->x < -(float)PF_SAVE_TILE_PX || p->x > (float)(PF_SAVE_MAX_W * PF_SAVE_TILE_PX)) return false;
    if (p->y < PY_MIN || p->y > (float)(PF_SAVE_MAX_H * PF_SAVE_TILE_PX + PF_SAVE_TILE_PX)) return false;
    if (p->vx < -VX_MAX || p->vx > VX_MAX || p->vy < VY_MIN || p->vy > VY_MAX) return false;
    if (p->state < PF_ST_IDLE || p->state > PF_ST_FALLING) return false;
    if (p->coyote < 0 || p->coyote > PF_SAVE_COYOTE_MAX) return false;
    if (p->jump_buffer < 0 || p->jump_buffer > PF_SAVE_BUFFER_MAX) return false;
    if (p->invincible < 0 || p->invincible > PF_SAVE_INVINC_MAX) return false;
    return true;
}

static bool enemy_ok(const PfEnemy *e)
{
    if (!fin(e->x) || !fin(e->y) || !fin(e->vx)) return false;
    if (e->x < 0.0f || e->x > (float)(PF_SAVE_MAX_W * PF_SAVE_TILE_PX)) return false;
    if (e->y < 0.0f || e->y > (float)(PF_SAVE_MAX_H * PF_SAVE_TILE_PX)) return false;
    return e->vx == 1.0f || e->vx == -1.0f;     /* walkers only ever go +-1 px per tick */
}

static bool scalars_ok(const PfSnap *s)
{
    if (s->level < 0 || s->level >= PF_SAVE_LEVELS) return false;
    if (s->difficulty < 0 || s->difficulty > 1) return false;
    if (s->lives < 1 || s->lives > PF_SAVE_MAX_LIVES) return false;
    if (s->score < 0 || s->score > PF_SAVE_MAX_SCORE) return false;
    if (s->credit < 0 || s->credit >= PF_SAVE_CREDIT_MAX) return false;
    if (s->difficulty != 0 && s->credit != 0) return false;   /* the credit counts in training only */
    if (s->enemy_count < 0 || s->enemy_count > PF_SAVE_MAX_ENEMIES) return false;
    return true;
}

int pf_save_pack(const PfSnap *s, void *buf, size_t cap)
{
    if (!scalars_ok(s) || !player_ok(&s->p)) return -1;
    for (int i = 0; i < s->enemy_count; i++)
        if (!enemy_ok(&s->en[i])) return -1;
    for (int y = 0; y < PF_SAVE_MAX_H; y++)
        for (int x = 0; x < PF_SAVE_MAX_W; x++)
            if (s->coin[y][x] > 1) return -1;
    RsCursor c;
    rs_cursor_init(&c, buf, cap);
    rs_put_u8(&c, (uint8_t)s->level);
    rs_put_u8(&c, (uint8_t)s->difficulty);
    rs_put_u8(&c, (uint8_t)s->lives);
    rs_put_u32(&c, (uint32_t)s->score);
    rs_put_u8(&c, (uint8_t)s->credit);
    rs_put_float(&c, s->p.x); rs_put_float(&c, s->p.y);
    rs_put_float(&c, s->p.vx); rs_put_float(&c, s->p.vy);
    rs_put_u8(&c, (uint8_t)((s->p.on_ground ? 1 : 0) | (s->p.facing_right ? 2 : 0) | (s->p.jump_held ? 4 : 0)));
    rs_put_u8(&c, (uint8_t)s->p.state);
    rs_put_u8(&c, (uint8_t)s->p.coyote);
    rs_put_u8(&c, (uint8_t)s->p.jump_buffer);
    rs_put_u8(&c, (uint8_t)s->p.invincible);
    rs_put_u8(&c, (uint8_t)s->enemy_count);
    for (int i = 0; i < PF_SAVE_MAX_ENEMIES; i++) {
        bool used = i < s->enemy_count;
        rs_put_u8(&c, (uint8_t)(used && s->en[i].alive ? 1 : 0));
        rs_put_float(&c, used ? s->en[i].x : 0.0f);
        rs_put_float(&c, used ? s->en[i].y : 0.0f);
        rs_put_float(&c, used ? s->en[i].vx : 0.0f);
    }
    uint8_t bm[PF_SAVE_COIN_BYTES];
    memset(bm, 0, sizeof bm);
    for (int y = 0; y < PF_SAVE_MAX_H; y++)
        for (int x = 0; x < PF_SAVE_MAX_W; x++)
            if (s->coin[y][x]) {
                int b = y * PF_SAVE_MAX_W + x;
                bm[b >> 3] |= (uint8_t)(1u << (b & 7));
            }
    rs_put_bytes(&c, bm, sizeof bm);
    return rs_ok(&c) ? (int)rs_pos(&c) : -1;
}

bool pf_save_unpack(PfSnap *s, const void *buf, size_t len)
{
    if (len != PF_SAVE_BYTES) return false;
    static PfSnap t;
    memset(&t, 0, sizeof t);
    RsCursor c;
    rs_cursor_init(&c, (void *)buf, len);
    t.level = rs_get_u8(&c);
    t.difficulty = rs_get_u8(&c);
    t.lives = rs_get_u8(&c);
    uint32_t score = rs_get_u32(&c);
    t.credit = rs_get_u8(&c);
    if (score > (uint32_t)PF_SAVE_MAX_SCORE) return false;
    t.score = (int)score;
    t.p.x = rs_get_float(&c); t.p.y = rs_get_float(&c);
    t.p.vx = rs_get_float(&c); t.p.vy = rs_get_float(&c);
    int fl = rs_get_u8(&c);
    if (fl & ~7) return false;
    t.p.on_ground = fl & 1; t.p.facing_right = (fl & 2) != 0; t.p.jump_held = (fl & 4) != 0;
    t.p.state = rs_get_u8(&c);
    t.p.coyote = rs_get_u8(&c);
    t.p.jump_buffer = rs_get_u8(&c);
    t.p.invincible = rs_get_u8(&c);
    t.enemy_count = rs_get_u8(&c);
    for (int i = 0; i < PF_SAVE_MAX_ENEMIES; i++) {
        int f = rs_get_u8(&c);
        float x = rs_get_float(&c), y = rs_get_float(&c), vx = rs_get_float(&c);
        if (i < t.enemy_count) {
            if (f > 1) return false;
            t.en[i].alive = f == 1; t.en[i].x = x; t.en[i].y = y; t.en[i].vx = vx;
        } else if (f != 0 || x != 0.0f || y != 0.0f || vx != 0.0f) {
            return false;                              /* unused slots stay zero */
        }
    }
    uint8_t bm[PF_SAVE_COIN_BYTES];
    rs_get_bytes(&c, bm, sizeof bm);
    if (!rs_ok(&c) || rs_pos(&c) != len) return false;
    if (!scalars_ok(&t) || !player_ok(&t.p)) return false;
    for (int i = 0; i < t.enemy_count; i++)
        if (!enemy_ok(&t.en[i])) return false;
    for (int b = 0; b < PF_SAVE_COIN_BYTES * 8; b++) {
        int bit = (bm[b >> 3] >> (b & 7)) & 1;
        if (b >= PF_SAVE_MAX_W * PF_SAVE_MAX_H) {
            if (bit) return false;                     /* padding bits stay clear */
        } else {
            t.coin[b / PF_SAVE_MAX_W][b % PF_SAVE_MAX_W] = (uint8_t)bit;
        }
    }
    *s = t;
    return true;
}

bool pf_save_fits_level(const PfSnap *s, const PfLevelView *v)
{
    if (v->width < 1 || v->width > PF_SAVE_MAX_W || v->height < 1 || v->height > PF_SAVE_MAX_H) return false;
    if (s->enemy_count != v->enemy_count) return false;
    float wpx = (float)(v->width * PF_SAVE_TILE_PX), hpx = (float)(v->height * PF_SAVE_TILE_PX);
    for (int i = 0; i < s->enemy_count; i++) {
        const PfEnemy *e = &s->en[i];
        if (e->y != v->enemy_y[i]) return false;       /* walkers never leave their row */
        if (e->x < 0.0f || e->x + PF_SAVE_ENEMY_W > wpx) return false;
    }
    if (s->p.x < -(float)PF_SAVE_TILE_PX || s->p.x + PF_SAVE_PLAYER_W > wpx + PF_SAVE_TILE_PX) return false;
    if (s->p.y < PY_MIN || s->p.y > hpx + PF_SAVE_TILE_PX) return false;
    for (int y = 0; y < PF_SAVE_MAX_H; y++)
        for (int x = 0; x < PF_SAVE_MAX_W; x++)
            if (s->coin[y][x] && !(y < v->height && x < v->width && v->coin_tile[y][x])) return false;
    return true;
}

void pf_save_summary(const PfSnap *s, char *out, size_t n)
{
    snprintf(out, n, "World %d-%d  %d", s->level / 3 + 1, s->level % 3 + 1, s->score);
}
