/* Host test for brick_breaker/bb_ball.h.
 * Build: gcc -I common -I brick_breaker -fsanitize=undefined tests/bb_ball_test.c -o /tmp/bb_ball_test */
#include <stdio.h>
#include "bb_ball.h"

static int checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static float spd(float x, float y) { return bb_sqrtf(x * x + y * y); }
static float fabs_(float v) { return v < 0 ? -v : v; }

int main(void) {
    /* clamp: near-horizontal and near-vertical balls, all sign combinations */
    float sp = 6.0f;
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2) {
            float dx = sx * 5.99f, dy = sy * 0.1f;
            float s0 = spd(dx, dy);
            bb_ball_clamp(&dx, &dy);
            CHECK(fabs_(dy) >= 0.25f * sp - 0.01f);
            CHECK(fabs_(spd(dx, dy) - s0) < 0.01f * s0);
            CHECK((dx < 0) == (sx < 0) && (dy < 0) == (sy < 0));
            dx = sx * 0.05f; dy = sy * 5.99f;
            s0 = spd(dx, dy);
            bb_ball_clamp(&dx, &dy);
            CHECK(fabs_(dx) >= 0.25f * sp - 0.01f);
            CHECK(fabs_(spd(dx, dy) - s0) < 0.01f * s0);
        }
    { float dx = 3.0f, dy = -4.0f; bb_ball_clamp(&dx, &dy);
      CHECK(dx == 3.0f && dy == -4.0f); }                 /* in range: untouched */
    { float dx = 0.0f, dy = 0.0f; bb_ball_clamp(&dx, &dy);
      CHECK(dx == 0.0f && dy == 0.0f); }

    /* rotate: speed kept, angle between the two within 15..25 degrees (dot product) */
    for (int deg = 15; deg <= 25; deg += 5)
        for (int sign = -1; sign <= 1; sign += 2) {
            float dx = 2.5f, dy = -4.5f, ox = dx, oy = dy;
            float s0 = spd(dx, dy);
            bb_ball_rotate(&dx, &dy, (float)(sign * deg));
            CHECK(fabs_(spd(dx, dy) - s0) < 0.01f * s0);
            float cs = (dx * ox + dy * oy) / (spd(dx, dy) * s0);
            /* cos 25 = 0.9063, cos 15 = 0.9659; clamp may add a little */
            CHECK(cs > 0.88f && cs < 0.9700f);
            CHECK(fabs_(dx) >= 0.25f * s0 - 0.01f && fabs_(dy) >= 0.25f * s0 - 0.01f);
        }
    { /* rotating a near-horizontal ball lands clamped */
        float dx = 5.9f, dy = 0.2f, s0 = spd(dx, dy);
        bb_ball_rotate(&dx, &dy, 15.0f);
        CHECK(fabs_(dy) >= 0.25f * s0 - 0.01f);
        CHECK(fabs_(spd(dx, dy) - s0) < 0.01f * s0);
    }

    /* stuck decision */
    BbStuck s; bb_stuck_reset(&s, 1000);
    CHECK(!bb_stuck_check(&s, 1000, true));
    CHECK(!bb_stuck_check(&s, 6999, true));
    CHECK(bb_stuck_check(&s, 7000, true));
    CHECK(!bb_stuck_check(&s, 70000, false));             /* not a lone ball */
    bb_stuck_reset(&s, 1000);
    for (int i = 0; i < 9; i++) bb_stuck_bounce(&s);
    CHECK(!bb_stuck_check(&s, 1100, true));
    bb_stuck_bounce(&s);
    CHECK(bb_stuck_check(&s, 1100, true));
    CHECK(!bb_stuck_check(&s, 1100, false));
    /* progress (paddle hit / brick destroyed = reset) clears both counters */
    bb_stuck_reset(&s, 5000);
    CHECK(s.bounces == 0 && !bb_stuck_check(&s, 10999, true));
    CHECK(bb_stuck_check(&s, 11000, true));
    /* clock wrap */
    bb_stuck_reset(&s, 0xFFFFFF00u);
    CHECK(!bb_stuck_check(&s, 0x100u, true));

    printf("bb_ball_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
