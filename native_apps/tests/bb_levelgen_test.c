/*
 * Host test for the Brick Breaker endless-level generator (bb_levelgen.h).
 * Build: gcc -Wall -Wextra -I brick_breaker -I common tests/bb_levelgen_test.c -o /tmp/bbt
 */
#include <stdio.h>
#include <string.h>
#include "bb_levelgen.h"

static int checks = 0, failures = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; \
    printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int same(const BbGenLevel *a, const BbGenLevel *b) {
    if (a->rows != b->rows) return 0;
    for (int r = 0; r < BB_GEN_ROWS; r++)
        if (a->mask[r] != b->mask[r]) return 0;
    return 1;
}

int main(void) {
    int fam_seen[8] = {0};
    for (int lv = 11; lv <= 500; lv++) {
        BbGenLevel a, b, p;
        gen_level(lv, &a);
        gen_level(lv, &b);
        CHECK(same(&a, &b), "level %d not deterministic", lv);
        CHECK(a.rows >= 6 && a.rows <= BB_GEN_ROWS, "level %d rows %d", lv, a.rows);
        int sym = 1;
        for (int r = 0; r < a.rows; r++)
            for (int c = 0; c < BB_GEN_COLS; c++) {
                int l = (a.mask[r] >> c) & 1, m = (a.mask[r] >> (BB_GEN_COLS - 1 - c)) & 1;
                if (l != m) sym = 0;
            }
        CHECK(sym, "level %d not symmetric", lv);
        int bits_outside = 0;
        for (int r = 0; r < BB_GEN_ROWS; r++)
            if (a.mask[r] & ~0x0FFFU) bits_outside = 1;
        CHECK(!bits_outside, "level %d bits outside 12 columns", lv);
        for (int r = a.rows; r < BB_GEN_ROWS; r++)
            CHECK(a.mask[r] == 0, "level %d row %d beyond rows set", lv, r);
        int n = bb_gen_count(&a), total = a.rows * BB_GEN_COLS;
        CHECK(n >= 1, "level %d has no brick", lv);
        CHECK(n * 100 >= 40 * total && n * 100 <= 85 * total,
              "level %d density %d/%d", lv, n, total);
        gen_level(lv - 1, &p);   /* level 10 is only a generator input here */
        if (lv <= 30) CHECK(!same(&a, &p), "level %d equals its predecessor", lv);
        fam_seen[bb_gen_family(lv)]++;
    }
    for (int f = 0; f < 8; f++) CHECK(fam_seen[f] > 0, "family %d never used", f);
    printf("bb_levelgen_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
