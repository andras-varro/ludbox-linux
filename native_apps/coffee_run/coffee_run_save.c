#include <stdio.h>
#include <string.h>
#include "coffee_run_save.h"
#include "../common/round_save.h"

/* Longest clocks the game can hold: 3 x 3000..9000 ms espresso, pen release up
 * to 8000 x 2 ms at level 1 (and 1000 after a chaser returns), READY 1500 ms. */
#define FRIGHT_MAX_MS  9000u
#define RELEASE_MAX_MS 16000u
#define READY_MAX_MS   1500u
#define GAME_MS_MAX    86400000u

static void put_ent(RsCursor *c, const CoffeeEnt *e)
{
    rs_put_u8(c, (uint8_t)e->x);
    rs_put_u8(c, (uint8_t)e->y);
    rs_put_u8(c, (uint8_t)(e->dir + 1));
    rs_put_u8(c, (uint8_t)e->prog);
}

static void get_ent(RsCursor *c, CoffeeEnt *e)
{
    e->x = rs_get_u8(c);
    e->y = rs_get_u8(c);
    e->dir = (int)rs_get_u8(c) - 1;
    e->prog = rs_get_u8(c);
}

static bool ent_range_ok(const CoffeeEnt *e)
{
    return e->x >= 0 && e->x < CR_W && e->y >= 0 && e->y < CR_H &&
           e->dir >= -1 && e->dir <= 3 && e->prog >= 0 && e->prog <= 255;
}

int coffee_save_pack(const CoffeeSnap *s, void *buf, size_t cap)
{
    if (s->phase != COFFEE_PH_READY && s->phase != COFFEE_PH_RUN) return -1;
    if (s->level < 1 || s->level > COFFEE_SAVE_MAX_LEVEL) return -1;
    if (s->lives < 1 || s->lives > COFFEE_SAVE_MAX_LIVES) return -1;
    if (s->score < 0 || s->score > COFFEE_SAVE_MAX_SCORE) return -1;
    if (s->next_life_score < 0 || s->eat_chain < 0 || s->eat_chain > 255) return -1;
    if (s->facing < 0 || s->facing > 3 || s->want < -1 || s->want > 3) return -1;
    if (!ent_range_ok(&s->player)) return -1;
    if (s->game_ms > GAME_MS_MAX || s->phase_ms > 0xFFFFu || s->fright_rem > 0xFFFFu) return -1;
    for (int i = 0; i < CR_CH_COUNT; i++) {
        const CoffeeChaser *c = &s->chaser[i];
        if (!ent_range_ok(&c->e) || c->mode < 0 || c->mode > 3 || c->release_rem > 0xFFFFu) return -1;
    }
    for (int y = 0; y < CR_H; y++)
        for (int x = 0; x < CR_W; x++)
            if (s->beans[y][x] > 2) return -1;
    RsCursor c;
    rs_cursor_init(&c, buf, cap);
    rs_put_u8(&c, (uint8_t)s->phase);
    rs_put_u16(&c, (uint16_t)s->level);
    rs_put_u8(&c, (uint8_t)s->lives);
    rs_put_u32(&c, (uint32_t)s->score);
    rs_put_u32(&c, (uint32_t)s->next_life_score);
    rs_put_u8(&c, (uint8_t)s->eat_chain);
    rs_put_u8(&c, (uint8_t)s->facing);
    rs_put_u8(&c, (uint8_t)(s->want + 1));
    put_ent(&c, &s->player);
    rs_put_u32(&c, s->game_ms);
    rs_put_u16(&c, (uint16_t)s->phase_ms);
    rs_put_u16(&c, (uint16_t)s->fright_rem);
    for (int i = 0; i < CR_CH_COUNT; i++) {
        put_ent(&c, &s->chaser[i].e);
        rs_put_u8(&c, (uint8_t)s->chaser[i].mode);
        rs_put_u8(&c, s->chaser[i].fright ? 1 : 0);
        rs_put_u16(&c, (uint16_t)s->chaser[i].release_rem);
    }
    uint8_t bm[COFFEE_SAVE_BITMAP];
    memset(bm, 0, sizeof bm);
    for (int y = 0; y < CR_H; y++)
        for (int x = 0; x < CR_W; x++)
            if (s->beans[y][x]) bm[(y * CR_W + x) >> 3] |= (uint8_t)(1u << ((y * CR_W + x) & 7));
    rs_put_bytes(&c, bm, sizeof bm);
    return rs_ok(&c) ? (int)rs_pos(&c) : -1;
}

/* The courier moves on path tiles only; the chasers also use pen and door tiles. */
static bool tile_ok(const CrMaze *m, const CoffeeEnt *e, bool chaser, bool pen_only)
{
    if (pen_only) {
        if (m->t[e->y][e->x] != CR_PEN) return false;
    } else if (chaser ? !cr_passable_chaser(m, e->x, e->y) : !cr_open(m, e->x, e->y)) {
        return false;
    }
    if (e->dir < 0) return e->prog == 0;          /* standing still: no progress */
    int nx = e->x + CR_DX[e->dir], ny = e->y + CR_DY[e->dir];
    if (e->prog == 0) return true;                /* at a tile centre the heading is only a memory */
    if (pen_only) return nx >= 0 && nx < CR_W && ny >= 0 && ny < CR_H && m->t[ny][nx] == CR_PEN;
    return chaser ? cr_passable_chaser(m, nx, ny) : cr_open(m, nx, ny);
}

bool coffee_save_unpack(CoffeeSnap *s, const void *buf, size_t len)
{
    if (len != COFFEE_SAVE_BYTES) return false;
    CoffeeSnap t;
    memset(&t, 0, sizeof t);
    RsCursor c;
    rs_cursor_init(&c, (void *)buf, len);
    t.phase = rs_get_u8(&c);
    t.level = rs_get_u16(&c);
    t.lives = rs_get_u8(&c);
    uint32_t score = rs_get_u32(&c);
    uint32_t next = rs_get_u32(&c);
    t.eat_chain = rs_get_u8(&c);
    t.facing = rs_get_u8(&c);
    t.want = (int)rs_get_u8(&c) - 1;
    get_ent(&c, &t.player);
    t.game_ms = rs_get_u32(&c);
    t.phase_ms = rs_get_u16(&c);
    t.fright_rem = rs_get_u16(&c);
    int mode[CR_CH_COUNT], fr[CR_CH_COUNT];
    for (int i = 0; i < CR_CH_COUNT; i++) {
        get_ent(&c, &t.chaser[i].e);
        mode[i] = rs_get_u8(&c);
        fr[i] = rs_get_u8(&c);
        t.chaser[i].release_rem = rs_get_u16(&c);
    }
    uint8_t bm[COFFEE_SAVE_BITMAP];
    rs_get_bytes(&c, bm, sizeof bm);
    if (!rs_ok(&c) || rs_pos(&c) != len) return false;

    if (t.phase != COFFEE_PH_READY && t.phase != COFFEE_PH_RUN) return false;
    if (t.level < 1 || t.level > COFFEE_SAVE_MAX_LEVEL) return false;
    if (t.lives < 1 || t.lives > COFFEE_SAVE_MAX_LIVES) return false;
    if (score > (uint32_t)COFFEE_SAVE_MAX_SCORE) return false;
    t.score = (int)score;
    /* The extra-life mark steps by 10000 each time the score passes it. */
    if (next < 10000u || next % 10000u != 0 || next <= score || next - 10000u > score) return false;
    t.next_life_score = (int)next;
    if (t.eat_chain > CR_CH_COUNT || t.facing > 3 || t.want < -1 || t.want > 3) return false;
    if (t.game_ms > GAME_MS_MAX || t.fright_rem > FRIGHT_MAX_MS) return false;
    /* READY counts its own time and holds the level clock at 0; RUN has none. */
    if (t.phase == COFFEE_PH_READY) {
        if (t.phase_ms > READY_MAX_MS || t.game_ms != 0 || t.fright_rem != 0) return false;
    } else if (t.phase_ms != 0) {
        return false;
    }

    CrMaze m;
    cr_maze_build(&m, t.level);
    uint8_t fresh[CR_H][CR_W];
    cr_fresh_beans(&m, fresh);
    int left = 0;
    for (int y = 0; y < CR_H; y++)
        for (int x = 0; x < CR_W; x++) {
            int bit = (bm[(y * CR_W + x) >> 3] >> ((y * CR_W + x) & 7)) & 1;
            if (bit && !fresh[y][x]) return false;          /* a bean where the maze has none */
            t.beans[y][x] = bit ? fresh[y][x] : 0;
            left += bit;
        }
    for (int b = CR_W * CR_H; b < COFFEE_SAVE_BITMAP * 8; b++)
        if ((bm[b >> 3] >> (b & 7)) & 1) return false;      /* padding bits stay clear */
    if (left < 1) return false;                              /* a cleared floor is saved as the next level */

    if (!tile_ok(&m, &t.player, false, false)) return false;
    for (int i = 0; i < CR_CH_COUNT; i++) {
        CoffeeChaser *ch = &t.chaser[i];
        if (mode[i] < 0 || mode[i] > 3 || fr[i] > 1) return false;
        ch->mode = mode[i];
        ch->fright = fr[i] == 1;
        if (ch->fright && (t.fright_rem == 0 || ch->mode == 3)) return false;   /* eyes are never frightened */
        if (ch->release_rem > RELEASE_MAX_MS) return false;
        if (ch->mode != 0 && ch->release_rem != 0) return false;                 /* only a pen chaser waits */
        if (!tile_ok(&m, &ch->e, true, ch->mode == 0)) return false;
    }
    *s = t;
    return true;
}

void coffee_save_summary(const CoffeeSnap *s, char *out, size_t n)
{
    snprintf(out, n, "Level %d  %d", s->level, s->score);
}
