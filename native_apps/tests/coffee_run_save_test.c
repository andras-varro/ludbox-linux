/* coffee_run_save: pack -> unpack -> compare, and refusal of bad buffers. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../coffee_run/coffee_run_save.h"
#include "../common/round_save.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

/* Byte offsets into the payload */
enum { O_PHASE = 0, O_LEVEL = 1, O_LIVES = 3, O_SCORE = 4, O_NEXT = 8, O_CHAIN = 12, O_FACING = 13, O_WANT = 14,
       O_PX = 15, O_PY = 16, O_PDIR = 17, O_PPROG = 18, O_GMS = 19, O_PHMS = 23, O_FR = 25, O_CH = 27,
       CH_SZ = 8, C_X = 0, C_Y = 1, C_DIR = 2, C_PROG = 3, C_MODE = 4, C_FRI = 5, C_REL = 6,
       O_BM = 27 + 4 * 8 };

static CoffeeSnap good(void)
{
    static const int sx[4] = { 10, 9, 10, 11 }, sy[4] = { 7, 10, 10, 10 };
    CoffeeSnap s;
    CrMaze m;
    memset(&s, 0, sizeof s);
    s.level = 2;
    cr_maze_build(&m, s.level);
    cr_fresh_beans(&m, s.beans);
    s.phase = COFFEE_PH_RUN; s.lives = 2; s.score = 3400; s.next_life_score = 10000;
    s.eat_chain = 1; s.facing = 1; s.want = 2;
    s.player.x = CR_START_X; s.player.y = CR_START_Y; s.player.dir = -1;
    for (int d = 0; d < 4; d++)
        if (cr_open(&m, CR_START_X + CR_DX[d], CR_START_Y + CR_DY[d])) { s.player.dir = d; s.player.prog = 100; break; }
    s.game_ms = 12345; s.fright_rem = 4200;
    for (int i = 0; i < 4; i++) {
        s.chaser[i].e.x = sx[i]; s.chaser[i].e.y = sy[i];
        s.chaser[i].e.dir = i == 0 ? 3 : 0;
        s.chaser[i].mode = i == 0 ? 2 : 0;
        s.chaser[i].fright = i != 3;
        s.chaser[i].release_rem = i == 0 ? 0 : 1000u * (unsigned)i;
    }
    s.chaser[0].e.prog = 40;     /* (10,7) heading left, (9,7) must be open on level 2: found below if not */
    /* eat a few beans, an espresso corner among them */
    s.beans[1][1] = 0; s.beans[2][1] = 0; s.beans[1][2] = 0;
    return s;
}

int main(void)
{
    CoffeeSnap a = good(), b;
    CrMaze m;
    uint8_t buf[COFFEE_SAVE_BYTES + 8], bad[COFFEE_SAVE_BYTES + 8];
    cr_maze_build(&m, a.level);
    if (!cr_passable_chaser(&m, 9, 7)) a.chaser[0].e.prog = 0;   /* keep the baseline legal on any maze */
    int len = coffee_save_pack(&a, buf, sizeof buf);
    CHECK(len == COFFEE_SAVE_BYTES, "pack length is the fixed size");
    memset(&b, 0, sizeof b);
    CHECK(coffee_save_unpack(&b, buf, (size_t)len), "unpack accepts");
    CHECK(b.level == 2 && b.lives == 2 && b.score == 3400 && b.next_life_score == 10000 && b.eat_chain == 1 &&
          b.facing == 1 && b.want == 2 && b.phase == COFFEE_PH_RUN, "scalars round trip");
    CHECK(b.game_ms == 12345 && b.fright_rem == 4200 && b.phase_ms == 0, "level clock and espresso time round trip");
    CHECK(memcmp(&a.player, &b.player, sizeof a.player) == 0, "courier round trips");
    int ok = 1;
    for (int i = 0; i < 4; i++)
        ok &= memcmp(&a.chaser[i], &b.chaser[i], sizeof a.chaser[i]) == 0;
    CHECK(ok, "every chaser (mode, position, direction, fright, release) round trips");
    CHECK(memcmp(a.beans, b.beans, sizeof a.beans) == 0, "beans grid round trips, espresso kept");
    CHECK(b.beans[1][1] == 0 && b.beans[1][CR_W - 2] == 2, "eaten espresso gone, the others kept");

    /* a READY snapshot */
    CoffeeSnap r = a;
    r.phase = COFFEE_PH_READY; r.phase_ms = 700; r.game_ms = 0; r.fright_rem = 0;
    r.player.dir = -1; r.player.prog = 0; r.want = -1;
    for (int i = 0; i < 4; i++) { r.chaser[i].fright = false; r.chaser[i].e.prog = 0; }
    len = coffee_save_pack(&r, buf, sizeof buf);
    CHECK(len == COFFEE_SAVE_BYTES && coffee_save_unpack(&b, buf, (size_t)len) && b.phase == COFFEE_PH_READY &&
          b.phase_ms == 700 && b.want == -1, "READY round trips");

    CHECK(coffee_save_pack(&a, buf, 10) == -1, "pack into small buffer refused");
    CoffeeSnap p = a;
    p.lives = 0;          CHECK(coffee_save_pack(&p, buf, sizeof buf) == -1, "pack: lives 0 refused");
    p = a; p.level = 0;   CHECK(coffee_save_pack(&p, buf, sizeof buf) == -1, "pack: level 0 refused");
    p = a; p.score = -1;  CHECK(coffee_save_pack(&p, buf, sizeof buf) == -1, "pack: negative score refused");
    p = a; p.phase = 2;   CHECK(coffee_save_pack(&p, buf, sizeof buf) == -1, "pack: phase 2 refused");
    p = a; p.beans[3][3] = 3; CHECK(coffee_save_pack(&p, buf, sizeof buf) == -1, "pack: bean value 3 refused");
    p = a; p.chaser[1].mode = 4; CHECK(coffee_save_pack(&p, buf, sizeof buf) == -1, "pack: chaser mode 4 refused");

    len = coffee_save_pack(&a, buf, sizeof buf);
    CHECK(coffee_save_unpack(&b, buf, (size_t)len), "baseline good");
    CHECK(!coffee_save_unpack(&b, buf, (size_t)len - 1), "truncated refused");
    CHECK(!coffee_save_unpack(&b, buf, (size_t)len + 1), "extended refused");
    CHECK(!coffee_save_unpack(&b, buf, 0), "empty refused");
#define BAD(msg, ...) do { memcpy(bad, buf, (size_t)len); __VA_ARGS__; \
        CHECK(!coffee_save_unpack(&b, bad, (size_t)len), msg); } while (0)
    BAD("phase 2 refused", bad[O_PHASE] = 2);
    BAD("level 0 refused", bad[O_LEVEL] = 0, bad[O_LEVEL + 1] = 0);
    BAD("level 10000 refused", bad[O_LEVEL] = 0x10, bad[O_LEVEL + 1] = 0x27);
    BAD("lives 0 refused", bad[O_LIVES] = 0);
    BAD("lives 100 refused", bad[O_LIVES] = 100);
    BAD("score over cap refused", bad[O_SCORE + 3] = 0x7F);
    BAD("next-life mark not a multiple refused", bad[O_NEXT] = 0x11);
    BAD("next-life mark at or below the score refused", bad[O_NEXT] = 0x10, bad[O_NEXT + 1] = 0x27, bad[O_SCORE] = 0x10, bad[O_SCORE + 1] = 0x27);
    BAD("next-life mark a step too far refused", bad[O_NEXT] = 0x30, bad[O_NEXT + 1] = 0x75);
    BAD("eat chain 5 refused", bad[O_CHAIN] = 5);
    BAD("facing 4 refused", bad[O_FACING] = 4);
    BAD("want 5 refused", bad[O_WANT] = 5 + 1);
    BAD("courier x off the maze refused", bad[O_PX] = CR_W);
    BAD("courier on a wall refused", bad[O_PX] = 0, bad[O_PY] = 0, bad[O_PDIR] = 0, bad[O_PPROG] = 0);
    BAD("courier in the pen refused", bad[O_PX] = CR_PEN_X, bad[O_PY] = CR_PEN_Y, bad[O_PPROG] = 0, bad[O_PDIR] = 0);
    BAD("courier dir 5 refused", bad[O_PDIR] = 6);
    BAD("courier progress with no heading refused", bad[O_PDIR] = 0, bad[O_PPROG] = 10);
    BAD("courier heading into a wall refused", bad[O_PX] = 1, bad[O_PY] = 1, bad[O_PDIR] = 1 + 3 /* left */, bad[O_PPROG] = 50);
    BAD("espresso time too long refused", bad[O_FR] = 0x29, bad[O_FR + 1] = 0x23);
    BAD("level clock absurd refused", bad[O_GMS + 3] = 0x7F);
    BAD("RUN with READY time refused", bad[O_PHMS] = 5);
    BAD("chaser mode 4 refused", bad[O_CH + C_MODE] = 4);
    BAD("chaser fright flag 2 refused", bad[O_CH + C_FRI] = 2);
    BAD("frightened eyes refused", bad[O_CH + C_MODE] = 3);
    BAD("chaser on a wall refused", bad[O_CH + C_X] = 0, bad[O_CH + C_Y] = 0, bad[O_CH + C_PROG] = 0);
    BAD("pen chaser outside the pen refused", bad[O_CH + CH_SZ + C_X] = 1, bad[O_CH + CH_SZ + C_Y] = 1);
    BAD("release time on a running chaser refused", bad[O_CH + C_REL] = 5);
    BAD("release time too long refused", bad[O_CH + CH_SZ + C_REL] = 0x61, bad[O_CH + CH_SZ + C_REL + 1] = 0x3F);
    BAD("chaser x off the maze refused", bad[O_CH + C_X] = 99);
    BAD("fright with no espresso time refused", bad[O_FR] = 0, bad[O_FR + 1] = 0);
    BAD("bean where the maze has a wall refused", bad[O_BM] |= 1);                       /* tile (0,0) */
    BAD("bean on the courier's start refused", { int b2 = CR_START_Y * CR_W + CR_START_X; bad[O_BM + (b2 >> 3)] |= (uint8_t)(1u << (b2 & 7)); });
    BAD("padding bit set refused", bad[O_BM + COFFEE_SAVE_BITMAP - 1] |= 0x80);
    BAD("empty floor refused", memset(bad + O_BM, 0, COFFEE_SAVE_BITMAP));
    CHECK(coffee_save_unpack(&b, buf, (size_t)len), "untouched buffer still good");

    /* unpack leaves the target alone on refusal */
    CoffeeSnap keep = b;
    memcpy(bad, buf, (size_t)len); bad[O_LIVES] = 0;
    CHECK(!coffee_save_unpack(&b, bad, (size_t)len) && memcmp(&keep, &b, sizeof b) == 0,
          "refusal leaves target untouched");

    /* the beans must match the rebuilt maze: the same bytes under another level are not a round of it */
    memcpy(bad, buf, (size_t)len); bad[O_LEVEL] = 1;
    {
        CrMaze m1; uint8_t f1[CR_H][CR_W];
        cr_maze_build(&m1, 1); cr_fresh_beans(&m1, f1);
        int differs = 0;
        for (int y = 0; y < CR_H; y++) for (int x = 0; x < CR_W; x++) if (a.beans[y][x] && !f1[y][x]) differs = 1;
        if (differs) CHECK(!coffee_save_unpack(&b, bad, (size_t)len), "beans of another level's maze refused");
    }

    CHECK(COFFEE_SAVE_LAYOUT == ((uint32_t)(CR_W << 8) | CR_H), "key is the maze size");
    char summary[RS_SUMMARY_MAX];
    coffee_save_summary(&a, summary, sizeof summary);
    CHECK(strcmp(summary, "Level 2  3400") == 0, "summary");

    if (fails) { printf("%d FAILED\n", fails); return 1; }
    printf("coffee_run_save_test: all passed\n");
    return 0;
}
