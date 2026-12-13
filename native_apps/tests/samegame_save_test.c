/* samegame_save: pack -> unpack -> compare, and refusal of bad buffers. */
#include <stdio.h>
#include <string.h>
#include "../samegame/samegame_save.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

/* Byte offsets: head is 7 bytes, then the cells column by column */
enum { O_COLS = 0, O_ROWS = 1, O_DIFF = 2, O_SCORE = 3, O_CELLS = 7 };

#define COLS 8
#define ROWS 6
/* cell (c, r) in the buffer of an 8 x 6 board */
#define AT(c, r) (O_CELLS + (c) * ROWS + (r))

int main(void)
{
    static SamegameSnap a, b;
    memset(&a, 0, sizeof a);
    a.cols = COLS; a.rows = ROWS; a.difficulty = 1; a.score = 1240;
    /* A settled board: columns 0..5 occupied, bottoms filled to varying heights,
     * columns 6 and 7 empty (collapsed to the right). */
    for (int c = 0; c < 6; c++) {
        int h = 2 + c % 4;                         /* column height */
        for (int k = 0; k < h; k++)
            a.cell[c][ROWS - 1 - k] = (uint8_t)(1 + (c * 3 + k) % 5);
    }
    a.cell[0][ROWS - 1] = 2; a.cell[1][ROWS - 1] = 2;   /* a legal move: two 2s side by side */
    CHECK(samegame_save_has_move(&a), "fixture has a move");

    uint8_t buf[SAMEGAME_SAVE_MAX_BYTES + 8];
    int len = samegame_save_pack(&a, buf, sizeof buf);
    CHECK(len == SAMEGAME_SAVE_HEAD_BYTES + COLS * ROWS, "pack length");
    memset(&b, 0, sizeof b);
    CHECK(samegame_save_unpack(&b, buf, (size_t)len), "unpack accepts");
    CHECK(b.cols == COLS && b.rows == ROWS && b.difficulty == 1 && b.score == 1240, "head fields round trip");
    CHECK(memcmp(b.cell, a.cell, sizeof a.cell) == 0, "grid round trip");
    CHECK(samegame_save_blocks(&b) == samegame_save_blocks(&a) && samegame_save_blocks(&b) > 0, "blocks count");

    CHECK(samegame_save_pack(&a, buf, (size_t)len - 1) == -1, "pack into small buffer refused");
    CHECK(!samegame_save_unpack(&b, buf, (size_t)len - 1), "truncated refused");
    CHECK(!samegame_save_unpack(&b, buf, (size_t)len + 1), "extended refused");
    CHECK(!samegame_save_unpack(&b, buf, 0), "empty refused");

    uint8_t bad[SAMEGAME_SAVE_MAX_BYTES];
#define MUT(stmt, msg) do { memcpy(bad, buf, (size_t)len); stmt; \
        CHECK(!samegame_save_unpack(&b, bad, (size_t)len), msg); } while (0)
    MUT(bad[O_COLS] = 4, "cols below minimum refused");
    MUT(bad[O_COLS] = 31, "cols above maximum refused");
    MUT(bad[O_COLS] = 7, "cols not matching size refused");
    MUT(bad[O_ROWS] = 4, "rows below minimum refused");
    MUT(bad[O_ROWS] = 26, "rows above maximum refused");
    MUT(bad[O_ROWS] = 5, "rows not matching size refused");
    MUT(bad[O_DIFF] = 2, "difficulty out of range refused");
    MUT(bad[O_SCORE + 3] = 0x80, "negative score refused");
    MUT(bad[AT(2, ROWS - 1)] = 6, "colour above NORMAL range refused");
    MUT(bad[AT(2, ROWS - 1)] = 255, "colour 255 refused");
    MUT(bad[O_DIFF] = 0; bad[AT(0, ROWS - 1)] = 5, "colour 5 on EASY refused");
    MUT(bad[AT(3, ROWS - 1)] = 0, "block floating over a gap refused");
    MUT(memset(&bad[AT(2, 0)], 0, ROWS), "empty column left of a full one refused");
    MUT(memset(&bad[O_CELLS], 0, COLS * ROWS), "empty board refused");
    /* a board with blocks and no two neighbours alike */
    MUT(memset(&bad[O_CELLS], 0, COLS * ROWS);
        bad[AT(0, ROWS - 1)] = 1; bad[AT(1, ROWS - 1)] = 2; bad[AT(2, ROWS - 1)] = 1; bad[AT(0, ROWS - 2)] = 2,
        "board with no move refused");

    /* The same board as EASY with colours <= 4 is fine */
    SamegameSnap e = a;
    e.difficulty = 0;
    for (int c = 0; c < COLS; c++) for (int r = 0; r < ROWS; r++) if (e.cell[c][r] > 4) e.cell[c][r] = 3;
    len = samegame_save_pack(&e, buf, sizeof buf);
    CHECK(samegame_save_unpack(&b, buf, (size_t)len) && b.difficulty == 0, "EASY board accepted");

    /* Largest board */
    SamegameSnap big;
    memset(&big, 0, sizeof big);
    big.cols = SAMEGAME_SAVE_MAX_COLS; big.rows = SAMEGAME_SAVE_MAX_ROWS; big.difficulty = 1; big.score = 99999;
    for (int c = 0; c < big.cols; c++) for (int r = 0; r < big.rows; r++) big.cell[c][r] = (uint8_t)(1 + (c / 2 + r / 2) % 5);
    len = samegame_save_pack(&big, buf, sizeof buf);
    CHECK(len == SAMEGAME_SAVE_MAX_BYTES, "largest board is the maximum payload");
    CHECK(samegame_save_unpack(&b, buf, (size_t)len) && memcmp(b.cell, big.cell, sizeof big.cell) == 0, "largest board round trip");

    /* A refused unpack leaves the destination alone */
    memset(&b, 0, sizeof b); b.score = 77;
    samegame_save_unpack(&b, bad, (size_t)len);
    CHECK(b.score == 77, "refused unpack leaves destination untouched");

    a.cols = 4;
    CHECK(samegame_save_pack(&a, buf, sizeof buf) == -1, "pack refuses short width");
    a.cols = COLS; a.rows = 26;
    CHECK(samegame_save_pack(&a, buf, sizeof buf) == -1, "pack refuses tall height");
    a.rows = ROWS;

    CHECK(samegame_save_layout(26, 12) != samegame_save_layout(12, 26), "layout key tells cols from rows");
    CHECK(samegame_save_layout(26, 12) != samegame_save_layout(26, 11), "layout key changes with rows");

    char s[40];
    samegame_save_summary(&a, s, sizeof s);
    CHECK(strcmp(s, "Normal  score 1240") == 0, "summary text");
    a.difficulty = 0;
    samegame_save_summary(&a, s, sizeof s);
    CHECK(strcmp(s, "Easy  score 1240") == 0, "summary text easy");

    printf(fails ? "samegame_save_test: %d FAILED\n" : "samegame_save_test: all passed\n", fails);
    return fails ? 1 : 0;
}
