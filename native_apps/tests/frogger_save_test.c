/* frogger_save: pack -> unpack -> compare, and refusal of bad buffers. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../frogger/frogger_save.h"
#include "../common/round_save.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

enum { CS = 40, COLS = 19 };
/* Byte offsets: header 19 bytes, frog 16 bytes, then the lanes */
enum { O_DIFF = 0, O_LIVES = 1, O_LEVEL = 2, O_SCORE = 4, O_MASK = 8, O_FILLED = 9, O_HIGH = 10, O_TIMER = 11,
       O_COL = 15, O_ROW = 16, O_FACE = 17, O_HOP = 18, O_TCOL = 19, O_TROW = 20, O_RIDE = 21, O_PROG = 25,
       O_LANES = 29 };

static void put_f(uint8_t *b, int off, float v) { memcpy(b + off, &v, 4); }

static FroggerGeom geom(void)
{
    static const int count[FROGGER_SAVE_LANES] = { 3, 3, 3, 3, 4, 3, 3, 3, 4, 3 };
    static const int wcell[FROGGER_SAVE_LANES] = { 4, 3, 3, 2, 2, 1, 1, 2, 1, 2 };
    static const int gcell[FROGGER_SAVE_LANES] = { 6, 5, 5, 6, 4, 8, 6, 7, 5, 6 };
    FroggerGeom g;
    g.cell_size = CS; g.num_cols = COLS; g.grid_width = COLS * CS;
    for (int i = 0; i < FROGGER_SAVE_LANES; i++) {
        g.lane_count[i] = count[i];
        g.lane_obj_w[i] = wcell[i] * CS;
        g.lane_stride[i] = (wcell[i] + gcell[i]) * CS;
    }
    return g;
}

static FroggerSnap good(const FroggerGeom *g)
{
    FroggerSnap s;
    memset(&s, 0, sizeof s);
    s.difficulty = 2; s.lives = 2; s.level = 3; s.score = 1240;
    s.goals_reached[0] = s.goals_reached[3] = true; s.goals_filled = 2;
    s.highest_row = 3; s.timer = 17.640625f;
    s.col = 9; s.row = 4; s.facing = 0; s.hopping = false; s.target_col = 9; s.target_row = 4;
    s.ride_offset = -12.3125f; s.hop_progress = 0.0f;
    for (int i = 0; i < FROGGER_SAVE_LANES; i++) {
        s.obj_count[i] = g->lane_count[i];
        for (int j = 0; j < s.obj_count[i]; j++) s.obj_x[i][j] = (float)(j * g->lane_stride[i]) + 0.171875f * (float)(i + 1);
    }
    return s;
}

int main(void)
{
    FroggerGeom g = geom();
    FroggerSnap a = good(&g), b;
    uint8_t buf[FROGGER_SAVE_MAX_BYTES + 8], bad[FROGGER_SAVE_MAX_BYTES];
    int len = frogger_save_pack(&a, buf, sizeof buf);
    CHECK(len > O_LANES && len <= FROGGER_SAVE_MAX_BYTES, "pack length");
    memset(&b, 0, sizeof b);
    CHECK(frogger_save_unpack(&b, buf, (size_t)len, &g), "unpack accepts");
    CHECK(b.difficulty == 2 && b.lives == 2 && b.level == 3 && b.score == 1240 && b.goals_filled == 2 &&
          b.goals_reached[0] && b.goals_reached[3] && !b.goals_reached[1] && b.highest_row == 3, "state round trip");
    CHECK(b.timer == a.timer && b.ride_offset == a.ride_offset && b.col == 9 && b.row == 4 && !b.hopping,
          "frog and timer round trip bit-exact");
    CHECK(memcmp(b.obj_count, a.obj_count, sizeof a.obj_count) == 0 &&
          memcmp(b.obj_x, a.obj_x, sizeof a.obj_x) == 0, "every lane object x round trips bit-exact");

    /* a hop in progress round trips */
    FroggerSnap h = a;
    h.row = 6; h.col = 9; h.ride_offset = 0.0f; h.highest_row = 5; h.hopping = true;
    h.target_row = 5; h.target_col = 9; h.facing = 0; h.hop_progress = 0.40625f;
    len = frogger_save_pack(&h, buf, sizeof buf);
    CHECK(len > 0 && frogger_save_unpack(&b, buf, (size_t)len, &g) && b.hopping && b.target_row == 5 &&
          b.hop_progress == 0.40625f, "hop in progress round trips");

    CHECK(frogger_save_pack(&a, buf, 10) == -1, "pack into small buffer refused");
    len = frogger_save_pack(&a, buf, sizeof buf);
    CHECK(!frogger_save_unpack(&b, buf, (size_t)len - 1, &g), "truncated refused");
    CHECK(!frogger_save_unpack(&b, buf, (size_t)len + 1, &g), "extended refused");
    CHECK(!frogger_save_unpack(&b, buf, 0, &g), "empty refused");

    FroggerSnap p = a;
    p.lives = 0;        CHECK(frogger_save_pack(&p, buf, sizeof buf) == -1, "pack: lives 0 refused");
    p = a; p.level = 0; CHECK(frogger_save_pack(&p, buf, sizeof buf) == -1, "pack: level 0 refused");
    p = a; p.score = -1; CHECK(frogger_save_pack(&p, buf, sizeof buf) == -1, "pack: negative score refused");
    p = a; p.obj_count[2] = 7; CHECK(frogger_save_pack(&p, buf, sizeof buf) == -1, "pack: 7 objects refused");

    len = frogger_save_pack(&a, buf, sizeof buf);
    CHECK(frogger_save_unpack(&b, buf, (size_t)len, &g), "baseline good");
#define BAD(msg, ...) do { memcpy(bad, buf, (size_t)len); __VA_ARGS__; \
        CHECK(!frogger_save_unpack(&b, bad, (size_t)len, &g), msg); } while (0)
    BAD("difficulty 3 refused", bad[O_DIFF] = 3);
    BAD("lives 0 refused", bad[O_LIVES] = 0);
    BAD("lives 4 refused", bad[O_LIVES] = 4);
    BAD("level 0 refused", bad[O_LEVEL] = 0, bad[O_LEVEL + 1] = 0);
    BAD("level 10000 refused", bad[O_LEVEL] = 0x10, bad[O_LEVEL + 1] = 0x27);
    BAD("score over cap refused", bad[O_SCORE + 3] = 0x7F);
    BAD("goal mask bit 5 refused", bad[O_MASK] = 0x20 | 0x09);
    BAD("goals filled != mask count refused", bad[O_FILLED] = 3);
    BAD("all five goals refused", bad[O_MASK] = 0x1F, bad[O_FILLED] = 5);
    BAD("highest row 13 refused", bad[O_HIGH] = 13);
    BAD("highest row below the frog refused", bad[O_HIGH] = 6);
    BAD("timer 0 refused", put_f(bad, O_TIMER, 0.0f));
    BAD("timer 31 refused", put_f(bad, O_TIMER, 31.0f));
    BAD("timer negative refused", put_f(bad, O_TIMER, -1.0f));
    BAD("NaN timer refused", put_f(bad, O_TIMER, NAN));
    BAD("col past grid refused", bad[O_COL] = COLS);
    BAD("row 13 refused", bad[O_ROW] = 13);
    BAD("idle frog on row 0 refused", bad[O_ROW] = 0, bad[O_TROW] = 0, bad[O_HIGH] = 0, put_f(bad, O_RIDE, 0.0f));
    BAD("facing 4 refused", bad[O_FACE] = 4);
    BAD("hop flag 2 refused", bad[O_HOP] = 2);
    BAD("idle with a different target refused", bad[O_TROW] = 3);
    BAD("idle with hop progress refused", put_f(bad, O_PROG, 0.5f));
    BAD("ride offset of a full cell refused", put_f(bad, O_RIDE, (float)CS));
    BAD("NaN ride offset refused", put_f(bad, O_RIDE, NAN));
    BAD("ride offset on a road row refused", bad[O_ROW] = 8, bad[O_TROW] = 8, bad[O_HIGH] = 3);
    BAD("object count off its lane's count refused", bad[O_LANES] = 2);
    BAD("object x past the wrap range refused", put_f(bad, O_LANES + 1, (float)(COLS * CS + 11 * CS)));
    BAD("object x before the wrap range refused", put_f(bad, O_LANES + 1, -(float)(4 * CS) - 1.0f));
    BAD("NaN object x refused", put_f(bad, O_LANES + 1, NAN));
    BAD("inf object x refused", put_f(bad, O_LANES + 5, INFINITY));
    CHECK(frogger_save_unpack(&b, buf, (size_t)len, &g), "untouched buffer still good");

    /* hop validation, from a good hopping buffer */
    len = frogger_save_pack(&h, buf, sizeof buf);
    CHECK(frogger_save_unpack(&b, buf, (size_t)len, &g), "hop baseline good");
    BAD("hop of two cells refused", bad[O_TROW] = 4, bad[O_FACE] = 0);
    BAD("hop with the wrong facing refused", bad[O_FACE] = 1);
    BAD("diagonal hop refused", bad[O_TCOL] = 10);
    BAD("hop target off the grid refused", bad[O_COL] = 0, bad[O_TCOL] = 0xFF, bad[O_TROW] = 6);
    BAD("hop progress 1 refused", put_f(bad, O_PROG, 1.0f));
    BAD("hop progress negative refused", put_f(bad, O_PROG, -0.25f));
    BAD("hop progress NaN refused", put_f(bad, O_PROG, NAN));
    BAD("hop with a ride offset refused", put_f(bad, O_RIDE, 3.0f));
    BAD("hop target above the best row refused", bad[O_HIGH] = 6);

    /* unpack leaves the target alone on refusal */
    FroggerSnap keep = b;
    memcpy(bad, buf, (size_t)len); bad[O_DIFF] = 9;
    CHECK(!frogger_save_unpack(&b, bad, (size_t)len, &g) && memcmp(&keep, &b, sizeof b) == 0,
          "refusal leaves target untouched");

    /* the geometry is checked: the same bytes on a bigger cell are not a round of that field */
    FroggerGeom g2 = g; g2.num_cols = 9; g2.grid_width = 9 * CS;
    len = frogger_save_pack(&a, buf, sizeof buf);
    CHECK(!frogger_save_unpack(&b, buf, (size_t)len, &g2), "col outside a narrower grid refused");

    /* layout key */
    uint32_t k = frogger_save_layout(CS, COLS);
    CHECK(k != frogger_save_layout(CS + 1, COLS), "key: cell size");
    CHECK(k != frogger_save_layout(CS, COLS + 1), "key: columns");
    CHECK(k == frogger_save_layout(CS, COLS), "key: stable");

    char summary[RS_SUMMARY_MAX];
    frogger_save_summary(&a, summary, sizeof summary);
    CHECK(strcmp(summary, "Level 3  1240") == 0, "summary");

    if (fails) { printf("%d FAILED\n", fails); return 1; }
    printf("frogger_save_test: all passed\n");
    return 0;
}
