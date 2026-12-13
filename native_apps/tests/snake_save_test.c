/* snake_save: pack -> unpack -> compare, and refusal of bad buffers. */
#include <stdio.h>
#include <string.h>
#include "../snake/snake_save.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

/* Byte offsets: head is 15 bytes, segments start at 15 */
enum { O_LEN = 0, O_DIR = 2, O_NEXT = 3, O_DIFF = 4, O_FX = 5, O_FY = 6, O_SPEED = 11, O_BODY = 15 };

int main(void)
{
    static SnakeSnap a, b;
    memset(&a, 0, sizeof a);
    /* a 25-segment snake winding along rows 0..1, head at the right end */
    a.length = 25;
    int n = 0;
    for (int x = 12; x >= 0 && n < 13; x--) { a.body[n].x = x; a.body[n].y = 0; n++; }
    for (int x = 0; n < 25; x++) { a.body[n].x = x; a.body[n].y = 1; n++; }
    /* body[12] = (0,0), body[13] = (0,1): adjacent */
    a.direction = 3; a.next_direction = 1; a.difficulty = 2;
    a.food = (SnakeSnapPoint){ 7, 15 };
    a.score = 220; a.speed = 105000;

    uint8_t buf[SNAKE_SAVE_MAX_BYTES + 8];
    int len = snake_save_pack(&a, buf, sizeof buf);
    CHECK(len == SNAKE_SAVE_HEAD_BYTES + 2 * 25, "pack length");
    memset(&b, 0, sizeof b);
    CHECK(snake_save_unpack(&b, buf, (size_t)len), "unpack accepts");
    CHECK(b.length == a.length && b.direction == a.direction && b.next_direction == a.next_direction &&
          b.difficulty == a.difficulty && b.food.x == 7 && b.food.y == 15 &&
          b.score == 220 && b.speed == 105000, "head fields round trip");
    CHECK(memcmp(b.body, a.body, sizeof(a.body[0]) * 25) == 0, "body round trip");

    CHECK(snake_save_pack(&a, buf, (size_t)len - 1) == -1, "pack into small buffer refused");
    CHECK(!snake_save_unpack(&b, buf, (size_t)len - 1), "truncated refused");
    CHECK(!snake_save_unpack(&b, buf, (size_t)len + 1), "extended refused");
    CHECK(!snake_save_unpack(&b, buf, 0), "empty refused");

    uint8_t bad[SNAKE_SAVE_MAX_BYTES];
#define MUT(stmt, msg) do { memcpy(bad, buf, (size_t)len); stmt; \
        CHECK(!snake_save_unpack(&b, bad, (size_t)len), msg); } while (0)
    MUT(bad[O_BODY + 4] = 20, "body x off grid refused");
    MUT(bad[O_BODY + 5] = 200, "body y off grid refused");
    MUT(bad[O_BODY + 2 * 5] = bad[O_BODY + 2 * 3]; bad[O_BODY + 2 * 5 + 1] = bad[O_BODY + 2 * 3 + 1],
        "overlapping segment refused");
    MUT(bad[O_BODY + 2 * 6] = 15, "detached segment refused");
    MUT(bad[O_LEN] = 2; bad[O_LEN + 1] = 0, "length below minimum refused");
    MUT(bad[O_LEN] = 0x91; bad[O_LEN + 1] = 0x01, "length above maximum refused");
    MUT(bad[O_LEN] = 24, "length not matching size refused");
    MUT(bad[O_DIR] = 4, "direction out of range refused");
    MUT(bad[O_NEXT] = 9, "next direction out of range refused");
    MUT(bad[O_DIR] = 3; bad[O_NEXT] = 2, "reversal refused");
    MUT(bad[O_DIFF] = 3, "difficulty out of range refused");
    MUT(bad[O_FX] = 20, "food off grid refused");
    MUT(bad[O_FX] = bad[O_BODY]; bad[O_FY] = bad[O_BODY + 1], "food on body refused");
    MUT(bad[O_SPEED] = 0xff; bad[O_SPEED + 1] = 0xff; bad[O_SPEED + 2] = 0xff; bad[O_SPEED + 3] = 0x7f,
        "speed out of range refused");
    MUT(bad[O_SPEED] = 0; bad[O_SPEED + 1] = 0; bad[O_SPEED + 2] = 0; bad[O_SPEED + 3] = 0,
        "speed zero refused");
    MUT(bad[O_SPEED - 1] = 0x80, "negative score refused");

    /* Off-grid cells that are otherwise legal (adjacent, distinct): only the range check sees them */
    SnakeSnap e = a;
    e.length = 3; e.food = (SnakeSnapPoint){ 0, 10 };
    e.body[0] = (SnakeSnapPoint){ 20, 5 }; e.body[1] = (SnakeSnapPoint){ 19, 5 }; e.body[2] = (SnakeSnapPoint){ 18, 5 };
    len = snake_save_pack(&e, buf, sizeof buf);
    CHECK(len == SNAKE_SAVE_HEAD_BYTES + 6, "edge pack length");
    CHECK(!snake_save_unpack(&b, buf, (size_t)len), "head just right of the grid refused");
    e.body[0] = (SnakeSnapPoint){ 5, 20 }; e.body[1] = (SnakeSnapPoint){ 5, 19 }; e.body[2] = (SnakeSnapPoint){ 5, 18 };
    len = snake_save_pack(&e, buf, sizeof buf);
    CHECK(!snake_save_unpack(&b, buf, (size_t)len), "head just below the grid refused");
    e.body[0] = (SnakeSnapPoint){ 19, 19 }; e.body[1] = (SnakeSnapPoint){ 19, 18 }; e.body[2] = (SnakeSnapPoint){ 18, 18 };
    len = snake_save_pack(&e, buf, sizeof buf);
    CHECK(snake_save_unpack(&b, buf, (size_t)len), "snake in the last corner accepted");

    a.length = 2;
    CHECK(snake_save_pack(&a, buf, sizeof buf) == -1, "pack refuses short length");
    a.length = 25;

    char s[40];
    snake_save_summary(&a, s, sizeof s);
    CHECK(strcmp(s, "Hard  score 220") == 0, "summary text");

    printf(fails ? "snake_save_test: %d FAILED\n" : "snake_save_test: all passed\n", fails);
    return fails ? 1 : 0;
}
