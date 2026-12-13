/* tetris_save: pack -> unpack -> compare, and refusal of bad buffers. */
#include <stdio.h>
#include <string.h>
#include "../tetris/tetris_save.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

int main(void)
{
    TetrisSnap a, b;
    memset(&a, 0, sizeof a);
    for (int y = 0; y < TETRIS_SAVE_ROWS; y++)
        for (int x = 0; x < TETRIS_SAVE_COLS; x++)
            a.board[y][x] = (x * 3 + y) % 8;
    a.current = (TetrisSnapPiece){ 4, 2, -1, -2 };
    a.next = (TetrisSnapPiece){ 6, 0, 3, 0 };
    a.score = 12340;
    a.lines = 37;

    uint8_t buf[TETRIS_SAVE_BYTES + 8];
    int n = tetris_save_pack(&a, buf, sizeof buf);
    CHECK(n == TETRIS_SAVE_BYTES, "pack length");
    memset(&b, 0, sizeof b);
    CHECK(tetris_save_unpack(&b, buf, n), "unpack accepts");
    CHECK(memcmp(&a, &b, sizeof a) == 0, "round trip equal");

    CHECK(tetris_save_pack(&a, buf, TETRIS_SAVE_BYTES - 1) == -1, "pack into small buffer refused");
    CHECK(!tetris_save_unpack(&b, buf, n - 1), "truncated refused");
    CHECK(!tetris_save_unpack(&b, buf, n + 1), "extended refused");
    CHECK(!tetris_save_unpack(&b, buf, 0), "empty refused");

    uint8_t bad[TETRIS_SAVE_BYTES];
    memcpy(bad, buf, n);
    bad[5] = 9;                       /* board cell out of range */
    CHECK(!tetris_save_unpack(&b, bad, n), "bad cell refused");
    memcpy(bad, buf, n);
    bad[200] = 7;                     /* piece type out of range */
    CHECK(!tetris_save_unpack(&b, bad, n), "bad piece type refused");

    char s[40];
    tetris_save_summary(&a, s, sizeof s);
    CHECK(strcmp(s, "Level 4  12340") == 0, "summary text");

    printf(fails ? "tetris_save_test: %d FAILED\n" : "tetris_save_test: all passed\n", fails);
    return fails ? 1 : 0;
}
