/* brick_breaker_save: pack -> unpack -> compare, and refusal of bad buffers. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../brick_breaker/brick_breaker_save.h"
#include "../common/round_save.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static const BbField F = { 0, 0, 800, 480, 452, 12, 8 };

static BbSnap good(void)
{
    static BbSnap s;
    memset(&s, 0, sizeof s);
    s.level = 4; s.lives = 3; s.score = 5300; s.easy = true;
    s.paddle_level = 1; s.speed_level = -1; s.fireball = 1; s.paddle_x = 333.25f; s.launched = true;
    s.brick_count = 3;
    s.bricks[0] = (BbSaveBrick){ 10, 40, 60, 20, 2, 3, BB_BRICK_NORMAL, 0 };
    s.bricks[1] = (BbSaveBrick){ 80, 40, 60, 20, -1, 2, BB_BRICK_INDESTRUCTIBLE, 1 };
    s.bricks[2] = (BbSaveBrick){ 150, 40, 60, 20, 1, 1, BB_BRICK_EXPLOSIVE, 2 };
    s.ball_count = 2;
    s.balls[0] = (BbSaveBall){ 100.37f, 300.1f, 2.5f, -3.1f, 4.0f, 3.98f, false, true };
    s.balls[1] = (BbSaveBall){ 400.0f, 200.0f, -1.0f, -2.0f, 4.0f, 2.3f, false, true };
    s.powerups[3] = (BbSavePowerup){ 50.5f, 120.0f, 2, true };
    s.pending_count = 1; s.pending_idx[0] = 2; s.pending_ticks[0] = 4;
    return s;
}

static int pk(const BbSnap *s, uint8_t *buf) { return bb_save_pack(s, &F, buf, BB_SAVE_BYTES_MAX); }
static bool unp(uint8_t *buf, int n) { BbSnap t; return bb_save_unpack(&t, &F, buf, (size_t)n); }

int main(void)
{
    static uint8_t buf[BB_SAVE_BYTES_MAX], bad[BB_SAVE_BYTES_MAX];
    BbSnap a = good();
    static BbSnap b;
    int n = pk(&a, buf);
    CHECK(n > 0, "pack succeeds");
    memset(&b, 0, sizeof b);
    CHECK(bb_save_unpack(&b, &F, buf, (size_t)n), "unpack accepts");
    CHECK(b.level == 4 && b.lives == 3 && b.score == 5300 && b.easy && !b.fresh, "scalars round trip");
    CHECK(b.paddle_level == 1 && b.speed_level == -1 && b.fireball == 1 && b.launched, "powers round trip");
    CHECK(memcmp(&a.paddle_x, &b.paddle_x, sizeof(float)) == 0, "paddle bit-exact");
    CHECK(b.brick_count == 3 && memcmp(a.bricks, b.bricks, 3 * sizeof a.bricks[0]) == 0, "bricks round trip");
    CHECK(b.ball_count == 2 && memcmp(a.balls, b.balls, 2 * sizeof a.balls[0]) == 0, "balls bit-exact");
    CHECK(memcmp(a.powerups, b.powerups, sizeof a.powerups) == 0, "power-ups round trip");
    CHECK(b.pending_count == 1 && b.pending_idx[0] == 2 && b.pending_ticks[0] == 4, "queued explosion round trips");
    char sum[32]; bb_save_summary(&b, sum, sizeof sum);
    CHECK(strcmp(sum, "Level 4  5300") == 0, "summary");

    /* worst case fits the cap */
    BbSnap w = good();
    w.brick_count = BB_SAVE_MAX_BRICKS; w.ball_count = BB_SAVE_MAX_BALLS;
    for (int i = 0; i < w.brick_count; i++) { w.bricks[i] = (BbSaveBrick){ 10, 40, 60, 20, 1, 1, BB_BRICK_EXPLOSIVE, 0 }; }
    for (int i = 0; i < 8; i++) w.balls[i] = w.balls[0];
    for (int i = 0; i < 192; i++) { w.pending_idx[i] = i; w.pending_ticks[i] = 5; }
    w.pending_count = 192;
    int nw = pk(&w, buf);
    CHECK(nw > 0 && nw <= BB_SAVE_BYTES_MAX, "worst case fits the payload cap");
    CHECK(unp(buf, nw), "worst case unpacks");

    /* fresh */
    BbSnap fr; memset(&fr, 0, sizeof fr); fr.fresh = true; fr.level = 5; fr.lives = 2; fr.score = 900;
    int nf = pk(&fr, buf);
    CHECK(nf == 12 && unp(buf, nf), "fresh snap is the 12-byte header");
    memset(&b, 0, sizeof b);
    CHECK(bb_save_unpack(&b, &F, buf, (size_t)nf) && b.fresh && b.level == 5 && b.score == 900, "fresh round trips");

    /* length and layout */
    n = pk(&a, buf);
    CHECK(!bb_save_unpack(&b, &F, buf, (size_t)n - 1), "short buffer refused");
    memcpy(bad, buf, (size_t)n); bad[n] = 0;
    CHECK(!unp(bad, n + 1), "long buffer refused");
    BbField g = F; g.area_w = 480;
    CHECK(bb_save_layout(&g) != bb_save_layout(&F), "layout key follows the field");
    BbField g2 = F; g2.area_x = 30;     /* bricks start at x=10, left of this field; the rest stays inside it */
    CHECK(!bb_save_unpack(&b, &g2, buf, (size_t)n), "bricks off a shifted field refused");

    /* each refusal: corrupt one field in the snap before pack (pack refuses) */
    BbSnap m;
#define REFUSE(edit, msg) do { m = good(); edit; CHECK(pk(&m, bad) < 0, msg); } while (0)
    REFUSE(m.level = 0, "level 0");
    REFUSE(m.lives = 0, "no lives");
    REFUSE(m.score = -1, "negative score");
    REFUSE(m.paddle_level = 3, "paddle level");
    REFUSE(m.paddle_x = NAN, "NaN paddle");
    REFUSE(m.paddle_x = 5.0f, "paddle off the field");
    REFUSE(m.bricks[0].x = 790, "brick off the field");
    REFUSE(m.bricks[0].y = 460, "brick below paddle line");
    REFUSE(m.bricks[0].health = 9, "health above max");
    REFUSE(m.bricks[1].health = 1, "indestructible with health 1");
    REFUSE(m.bricks[0].type = 7, "brick type");
    REFUSE(m.bricks[0].row = 8, "brick row");
    REFUSE(m.ball_count = 0, "no balls");
    REFUSE(m.balls[0].x = INFINITY, "inf ball");
    REFUSE(m.balls[0].dy = 99.0f, "ball too fast");
    REFUSE(m.balls[1].fireball = false, "ball fireball disagrees");
    REFUSE(m.balls[0].stuck = true, "stuck ball while launched");
    REFUSE(m.launched = false, "not launched with free balls");
    REFUSE(m.powerups[3].type = 9, "power-up type");
    REFUSE(m.powerups[3].y = NAN, "NaN power-up");
    REFUSE(m.pending_idx[0] = 0, "queued explosion on a normal brick");
    REFUSE(m.pending_ticks[0] = 0, "queued tick 0");
    REFUSE(m.pending_count = 2; m.pending_idx[1] = 2; m.pending_ticks[1] = 3, "duplicate queued brick");
    REFUSE(m.bricks[0].health = 0; m.bricks[2].health = 0; m.pending_count = 0, "no brick left, nothing queued");

    /* corrupt bytes after pack */
    n = pk(&a, buf);
    memcpy(bad, buf, (size_t)n); bad[0] = 2;
    CHECK(!unp(bad, n), "fresh flag 2 refused");
    memcpy(bad, buf, (size_t)n); bad[11] = 0x7f; bad[12] = 0x7f;
    CHECK(!unp(bad, n), "bad paddle bytes refused");
    memcpy(bad, buf, (size_t)n); bad[n - 1] = 0xff;
    CHECK(!unp(bad, n), "bad tick refused");

    b = a; b.level = 77;
    BbSnap keep = b;
    memcpy(bad, buf, (size_t)n); bad[0] = 9;
    CHECK(!bb_save_unpack(&b, &F, bad, (size_t)n) && memcmp(&b, &keep, sizeof b) == 0, "snap untouched on refusal");

    printf(fails ? "FAILED: %d\n" : "PASS\n", fails);
    return fails ? 1 : 0;
}
