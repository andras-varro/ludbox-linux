/* platformer_save: pack -> unpack -> compare, refusal of bad buffers, level fit. */
#include <stdio.h>
#include <string.h>
#include "../platformer/platformer_save.h"
#include "../common/round_save.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

enum { O_LEVEL = 0, O_DIFF = 1, O_LIVES = 2, O_SCORE = 3, O_CREDIT = 7, O_PX = 8, O_PVX = 16, O_FLAGS = 24,
       O_STATE = 25, O_COYOTE = 26, O_JBUF = 27, O_INV = 28, O_NEN = 29, O_EN = 30, EN_SZ = 13,
       O_BM = 30 + 20 * 13 };

static PfSnap good(void)
{
    PfSnap s;
    memset(&s, 0, sizeof s);
    s.level = 4; s.difficulty = 0; s.lives = 7; s.score = 12300; s.credit = 12;
    s.p.x = 400.5f; s.p.y = 300.25f; s.p.vx = 3.0f; s.p.vy = -2.5f;
    s.p.on_ground = false; s.p.facing_right = true; s.p.jump_held = true;
    s.p.state = PF_ST_JUMPING; s.p.coyote = 2; s.p.jump_buffer = 3; s.p.invincible = 40;
    s.enemy_count = 3;
    for (int i = 0; i < 3; i++) {
        s.en[i].alive = i != 1; s.en[i].x = 100.0f + 50.0f * (float)i; s.en[i].y = 432.0f;
        s.en[i].vx = i == 2 ? -1.0f : 1.0f;
    }
    s.coin[25][10] = 1; s.coin[24][11] = 1;
    return s;
}

static void view_for(const PfSnap *s, PfLevelView *v)
{
    memset(v, 0, sizeof *v);
    v->width = 100; v->height = 30; v->enemy_count = s->enemy_count;
    for (int i = 0; i < s->enemy_count; i++) v->enemy_y[i] = s->en[i].y;
    for (int y = 20; y < 30; y++) for (int x = 0; x < 100; x++) v->coin_tile[y][x] = 1;
}

int main(void)
{
    PfSnap a = good(), b, p;
    PfLevelView v;
    uint8_t buf[PF_SAVE_BYTES + 8], bad[PF_SAVE_BYTES + 8];
    int len = pf_save_pack(&a, buf, sizeof buf);
    CHECK(len == PF_SAVE_BYTES, "pack length is the fixed size");
    memset(&b, 0, sizeof b);
    CHECK(pf_save_unpack(&b, buf, (size_t)len), "unpack accepts");
    CHECK(b.level == 4 && b.difficulty == 0 && b.lives == 7 && b.score == 12300 && b.credit == 12, "scalars round trip");
    CHECK(b.p.x == a.p.x && b.p.y == a.p.y && b.p.vx == a.p.vx && b.p.vy == a.p.vy &&
          !b.p.on_ground && b.p.facing_right && b.p.jump_held && b.p.state == PF_ST_JUMPING &&
          b.p.coyote == 2 && b.p.jump_buffer == 3 && b.p.invincible == 40, "runner round trips");
    int ok = b.enemy_count == 3;
    for (int i = 0; i < 3; i++)
        ok &= b.en[i].alive == a.en[i].alive && b.en[i].x == a.en[i].x && b.en[i].y == a.en[i].y && b.en[i].vx == a.en[i].vx;
    CHECK(ok, "every enemy round trips (dead one stays dead)");
    CHECK(memcmp(a.coin, b.coin, sizeof a.coin) == 0 && b.coin[25][10] == 1 && b.coin[0][0] == 0, "coin flags round trip");
    view_for(&b, &v);
    CHECK(pf_save_fits_level(&b, &v), "fits its level");

    CHECK(pf_save_pack(&a, buf, 10) == -1, "pack into small buffer refused");
    p = a; p.lives = 0;     CHECK(pf_save_pack(&p, buf, sizeof buf) == -1, "pack: lives 0 refused");
    p = a; p.level = 12;    CHECK(pf_save_pack(&p, buf, sizeof buf) == -1, "pack: level 12 refused");
    p = a; p.p.state = 4;   CHECK(pf_save_pack(&p, buf, sizeof buf) == -1, "pack: dying state refused");
    p = a; p.p.x = 1.0f / 0.0f; CHECK(pf_save_pack(&p, buf, sizeof buf) == -1, "pack: infinite x refused");
    p = a; p.en[0].vx = 2.0f; CHECK(pf_save_pack(&p, buf, sizeof buf) == -1, "pack: enemy speed 2 refused");
    p = a; p.difficulty = 1; CHECK(pf_save_pack(&p, buf, sizeof buf) == -1, "pack: credit on NORMAL refused");

    len = pf_save_pack(&a, buf, sizeof buf);
    CHECK(!pf_save_unpack(&b, buf, (size_t)len - 1), "truncated refused");
    CHECK(!pf_save_unpack(&b, buf, (size_t)len + 1), "extended refused");
    CHECK(!pf_save_unpack(&b, buf, 0), "empty refused");
#define BAD(msg, ...) do { memcpy(bad, buf, (size_t)len); __VA_ARGS__; \
        CHECK(!pf_save_unpack(&b, bad, (size_t)len), msg); } while (0)
    BAD("level 12 refused", bad[O_LEVEL] = 12);
    BAD("difficulty 2 refused", bad[O_DIFF] = 2);
    BAD("lives 0 refused", bad[O_LIVES] = 0);
    BAD("lives 100 refused", bad[O_LIVES] = 100);
    BAD("score over cap refused", bad[O_SCORE + 3] = 0x7F);
    BAD("credit 50 refused", bad[O_CREDIT] = 50);
    BAD("runner x NaN refused", bad[O_PX] = 0, bad[O_PX + 1] = 0, bad[O_PX + 2] = 0xC0, bad[O_PX + 3] = 0x7F);
    BAD("runner vx huge refused", bad[O_PVX + 3] = 0x42);
    BAD("flag bit 3 refused", bad[O_FLAGS] = 8);
    BAD("state dying refused", bad[O_STATE] = 4);
    BAD("coyote 6 refused", bad[O_COYOTE] = 6);
    BAD("jump buffer 7 refused", bad[O_JBUF] = 7);
    BAD("invincible 61 refused", bad[O_INV] = 61);
    BAD("enemy count 21 refused", bad[O_NEN] = 21);
    BAD("enemy alive flag 2 refused", bad[O_EN] = 2);
    BAD("enemy speed 0.5 refused", bad[O_EN + 9 + 3] = 0x3F, bad[O_EN + 9 + 2] = 0, bad[O_EN + 9 + 1] = 0, bad[O_EN + 9] = 0);
    BAD("unused enemy slot not zero refused", bad[O_EN + 5 * EN_SZ] = 1);
    CHECK(pf_save_unpack(&b, buf, (size_t)len), "untouched buffer still good");
    PfSnap keep = b;
    memcpy(bad, buf, (size_t)len); bad[O_LIVES] = 0;
    CHECK(!pf_save_unpack(&b, bad, (size_t)len) && memcmp(&keep, &b, sizeof b) == 0, "refusal leaves target untouched");

    /* fit to the loaded level */
    p = a; view_for(&p, &v);
    p.enemy_count = 2; CHECK(!pf_save_fits_level(&p, &v), "enemy count differs from the level refused");
    p = a; view_for(&p, &v); v.enemy_y[0] = 400.0f; CHECK(!pf_save_fits_level(&p, &v), "enemy off its row refused");
    p = a; view_for(&p, &v); p.en[2].x = 1590.0f; CHECK(!pf_save_fits_level(&p, &v), "enemy past the level end refused");
    p = a; view_for(&p, &v); p.coin[3][3] = 1; CHECK(!pf_save_fits_level(&p, &v), "coin flag on a non-coin tile refused");
    p = a; view_for(&p, &v); p.coin[25][105] = 1; CHECK(!pf_save_fits_level(&p, &v), "coin flag outside the level refused");
    p = a; view_for(&p, &v); p.p.x = 1700.0f; CHECK(!pf_save_fits_level(&p, &v), "runner past the level end refused");
    p = a; view_for(&p, &v); p.p.y = 600.0f; CHECK(!pf_save_fits_level(&p, &v), "runner far below the level refused");

    CHECK(PF_SAVE_LAYOUT == ((16u << 16) | (120u << 8) | 30u), "key is tile size and grid bound");
    char summary[RS_SUMMARY_MAX];
    pf_save_summary(&a, summary, sizeof summary);
    CHECK(strcmp(summary, "World 2-2  12300") == 0, "summary");

    if (fails) { printf("%d FAILED\n", fails); return 1; }
    printf("platformer_save_test: all passed\n");
    return 0;
}
