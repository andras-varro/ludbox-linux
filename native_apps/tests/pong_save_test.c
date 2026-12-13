/* pong_save: pack -> unpack -> compare, and refusal of bad buffers. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../pong/pong_save.h"
#include "../common/round_save.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

enum { W = 760, H = 320 };
/* Byte offsets: 4 head bytes, then six floats */
enum { O_2P = 0, O_DIFF = 1, O_PS = 2, O_AS = 3, O_PY = 4, O_AY = 8, O_BX = 12, O_BY = 16, O_VX = 20, O_VY = 24 };

static void put_f(uint8_t *b, int off, float v) { memcpy(b + off, &v, 4); }

int main(void)
{
    PongSnap a = { .two_player = false, .difficulty = 3, .player_score = 7, .ai_score = 5,
                   .player_y = 123.5f, .ai_y = 77.25f, .ball_x = 301.125f, .ball_y = 99.75f,
                   .ball_vx = -412.5f, .ball_vy = 87.0625f }, b;
    uint8_t buf[PONG_SAVE_MAX_BYTES + 8], bad[PONG_SAVE_MAX_BYTES];
    int len = pong_save_pack(&a, buf, sizeof buf);
    CHECK(len == PONG_SAVE_BYTES, "pack length");
    memset(&b, 0, sizeof b);
    CHECK(pong_save_unpack(&b, buf, (size_t)len, W, H, false), "unpack accepts");
    CHECK(b.two_player == false && b.difficulty == 3 && b.player_score == 7 && b.ai_score == 5, "int fields round trip");
    CHECK(b.player_y == a.player_y && b.ai_y == a.ai_y && b.ball_x == a.ball_x && b.ball_y == a.ball_y &&
          b.ball_vx == a.ball_vx && b.ball_vy == a.ball_vy, "floats round trip bit-exact");

    /* two-player and portrait: the paddle axis is the width */
    a.two_player = true; a.player_score = 3; a.ai_score = 10; a.player_y = 600.0f;
    len = pong_save_pack(&a, buf, sizeof buf);
    CHECK(len == PONG_SAVE_BYTES && pong_save_unpack(&b, buf, (size_t)len, W, H, true) && b.two_player,
          "2P round trip, portrait paddle range is the width");
    CHECK(!pong_save_unpack(&b, buf, (size_t)len, W, H, false), "same paddle outside the landscape range refused");

    CHECK(pong_save_pack(&a, buf, PONG_SAVE_BYTES - 1) == -1, "pack into small buffer refused");
    CHECK(!pong_save_unpack(&b, buf, PONG_SAVE_BYTES - 1, W, H, true), "truncated refused");
    CHECK(!pong_save_unpack(&b, buf, PONG_SAVE_BYTES + 1, W, H, true), "extended refused");
    CHECK(!pong_save_unpack(&b, buf, 0, W, H, true), "empty refused");

    /* pack refuses a finished game and bad fields */
    PongSnap p = a;
    p.player_score = PONG_SAVE_WINNING; CHECK(pong_save_pack(&p, buf, sizeof buf) == -1, "pack: finished game refused");
    p = a; p.difficulty = 0;           CHECK(pong_save_pack(&p, buf, sizeof buf) == -1, "pack: difficulty 0 refused");
    p = a; p.ai_score = -1;            CHECK(pong_save_pack(&p, buf, sizeof buf) == -1, "pack: negative score refused");

    /* one rejection per validated field, from a good landscape buffer */
    a.two_player = false; a.player_score = 7; a.ai_score = 5; a.player_y = 123.5f;
    len = pong_save_pack(&a, buf, sizeof buf);
    CHECK(pong_save_unpack(&b, buf, (size_t)len, W, H, false), "baseline good");
#define BAD(msg, stmt) do { memcpy(bad, buf, sizeof bad); stmt; \
        CHECK(!pong_save_unpack(&b, bad, PONG_SAVE_BYTES, W, H, false), msg); } while (0)
    BAD("2P flag 2 refused", bad[O_2P] = 2);
    BAD("difficulty 0 refused", bad[O_DIFF] = 0);
    BAD("difficulty 4 refused", bad[O_DIFF] = 4);
    BAD("player score 11 refused", bad[O_PS] = PONG_SAVE_WINNING);
    BAD("AI score 11 refused", bad[O_AS] = PONG_SAVE_WINNING);
    BAD("AI score 255 refused", bad[O_AS] = 255);
    BAD("player paddle negative refused", put_f(bad, O_PY, -1.0f));
    BAD("player paddle past end refused", put_f(bad, O_PY, (float)(H - PONG_SAVE_PADDLE_LEN) + 1.0f));
    BAD("AI paddle past end refused", put_f(bad, O_AY, (float)H));
    BAD("ball x negative refused", put_f(bad, O_BX, -0.5f));
    BAD("ball x past play width refused", put_f(bad, O_BX, (float)W + 1.0f));
    BAD("ball y negative refused", put_f(bad, O_BY, -2.0f));
    BAD("ball y past play height refused", put_f(bad, O_BY, (float)H + 1.0f));
    BAD("ball vx too fast refused", put_f(bad, O_VX, 1e6f));
    BAD("ball vy too fast refused", put_f(bad, O_VY, -1e6f));
    BAD("NaN paddle refused", put_f(bad, O_PY, NAN));
    BAD("NaN ball x refused", put_f(bad, O_BX, NAN));
    BAD("NaN ball vy refused", put_f(bad, O_VY, NAN));
    BAD("inf ball y refused", put_f(bad, O_BY, INFINITY));
    BAD("-inf vx refused", put_f(bad, O_VX, -INFINITY));
    CHECK(pong_save_unpack(&b, buf, (size_t)len, W, H, false), "untouched buffer still good");

    /* unpack leaves the target alone on refusal */
    PongSnap keep = b;
    memcpy(bad, buf, sizeof bad); bad[O_DIFF] = 9;
    CHECK(!pong_save_unpack(&b, bad, PONG_SAVE_BYTES, W, H, false) && memcmp(&keep, &b, sizeof b) == 0,
          "refusal leaves target untouched");

    /* layout key: width, height and portrait each change it */
    uint32_t k = pong_save_layout(W, H, false);
    CHECK(k != pong_save_layout(W + 1, H, false), "key: width");
    CHECK(k != pong_save_layout(W, H + 1, false), "key: height");
    CHECK(k != pong_save_layout(W, H, true), "key: portrait");
    CHECK(k == pong_save_layout(W, H, false), "key: stable");

    /* summaries */
    char summary[RS_SUMMARY_MAX];
    pong_save_summary(&a, summary, sizeof summary);
    CHECK(strcmp(summary, "1P Hard  7-5") == 0, "summary 1P");
    a.two_player = true; a.player_score = 3; a.ai_score = 9;
    pong_save_summary(&a, summary, sizeof summary);
    CHECK(strcmp(summary, "2P  3-9") == 0, "summary 2P");

    if (fails) { printf("%d FAILED\n", fails); return 1; }
    printf("pong_save_test: all passed\n");
    return 0;
}
