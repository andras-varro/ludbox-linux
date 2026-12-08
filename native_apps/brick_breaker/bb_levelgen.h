/*
 * Brick Breaker endless levels: a pure, deterministic layout generator.
 *
 * gen_level(level, &out) fills a left-right mirrored 12-column brick mask for
 * a level above the hand-made ones. No framebuffer, no globals, no rand():
 * level N always gives the same layout. The game maps the 12 mask columns onto
 * its own column count (12 landscape, 8 portrait) and stretches the rows the
 * same way it stretches a hand-made level's rows.
 */
#ifndef BB_LEVELGEN_H
#define BB_LEVELGEN_H

#include <stdint.h>

#define BB_GEN_COLS 12
#define BB_GEN_ROWS 8

typedef struct {
    int      rows;                 /* 6..8 */
    uint16_t mask[BB_GEN_ROWS];    /* bit c set: brick in column c (0 = left) */
} BbGenLevel;

static inline uint32_t bb_gen_hash(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU;
    x ^= x >> 15; x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

static inline uint32_t bb_gen_next(uint32_t *s) {
    *s = *s * 1664525U + 1013904223U;
    return bb_gen_hash(*s);
}

static inline int bb_gen_abs(int v) { return v < 0 ? -v : v; }

/* The pattern family a level uses (0..7); never equal to the previous level's. */
static inline int bb_gen_family(int level) {
    int f = (int)(bb_gen_hash((uint32_t)level * 2654435761U + 17U) % 8U);
    int p = (int)(bb_gen_hash((uint32_t)(level - 1) * 2654435761U + 17U) % 8U);
    return f == p ? (f + 1) % 8 : f;
}

static inline int bb_gen_cell(int fam, uint32_t prm, int rows, int row, int col) {
    int cx = bb_gen_abs(2 * col - (BB_GEN_COLS - 1));   /* 1,3,..,11: distance from centre */
    int cy = bb_gen_abs(2 * row - (rows - 1));
    int k  = (cx - 1) / 2;                              /* 0..5 */
    int a  = (int)(prm % 3U);
    int b  = (int)((prm >> 4) % 4U);
    switch (fam) {
    case 0:  /* diamond */
        return cx + 2 * cy <= 11 + 2 * a + (int)((prm >> 8) % 4U);
    case 1:  /* stripes: vertical or horizontal */
        if (prm & 0x100U) return (row + a) % (2 + (b & 1)) != 0;
        return (k + a) % (2 + (b & 1)) != 0;
    case 2:  /* checkerboard */
        return (k + row + a) % 2 == 0;
    case 3: {  /* zigzag wave */
        static const int wave[4] = { 0, 1, 2, 1 };
        return (k + wave[row % 4] + a) % 3 != 0;
    }
    case 4:  /* pyramid, point up or down */
        if (prm & 0x100U) return k <= row + a;
        return k <= (rows - 1 - row) + a;
    case 5:  /* frame, with an inner ring on some levels */
        if (k == 5 || row == 0 || row == rows - 1) return 1;
        return (b & 1) && k == 3 && row >= 2 && row <= rows - 3;
    case 6:  /* letter-like blocks: H, I, T, X */
        switch (b) {
        case 0: return k >= 4 || row == rows / 2 || row == (rows - 1) / 2;
        case 1: return row == 0 || row == rows - 1 || k <= 1;
        case 2: return row <= 1 || k <= 1;
        default: return bb_gen_abs(cx - cy * 11 / (rows - 1)) <= 2;
        }
    default: { /* noise: filled by the caller */
        return 0;
    }
    }
}

static inline int bb_gen_count(const BbGenLevel *g) {
    int n = 0;
    for (int r = 0; r < g->rows; r++)
        for (int c = 0; c < BB_GEN_COLS; c++)
            if (g->mask[r] & (1U << c)) n++;
    return n;
}

static inline void bb_gen_noise(BbGenLevel *g, uint32_t *s, int pct) {
    for (int r = 0; r < g->rows; r++) {
        g->mask[r] = 0;
        for (int c = 0; c < BB_GEN_COLS / 2; c++) {
            if ((int)(bb_gen_next(s) % 100U) < pct) {
                g->mask[r] |= (uint16_t)(1U << c);
                g->mask[r] |= (uint16_t)(1U << (BB_GEN_COLS - 1 - c));
            }
        }
    }
}

static inline void gen_level(int level, BbGenLevel *out) {
    uint32_t seed = bb_gen_hash((uint32_t)level * 2246822519U + 99U);
    uint32_t s = seed;
    int fam = bb_gen_family(level);
    uint32_t prm = bb_gen_next(&s);
    BbGenLevel g;
    g.rows = 6 + (int)(bb_gen_next(&s) % 3U);
    for (int r = 0; r < BB_GEN_ROWS; r++) g.mask[r] = 0;

    if (fam != 7) {
        for (int r = 0; r < g.rows; r++)
            for (int c = 0; c < BB_GEN_COLS; c++)
                if (bb_gen_cell(fam, prm, g.rows, r, c)) g.mask[r] |= (uint16_t)(1U << c);
    }
    /* Noise family, or a pattern outside 40..85 % density: symmetric noise,
     * retried with the next draw until its density lands in 45..80 %. */
    int total = g.rows * BB_GEN_COLS;
    int n = bb_gen_count(&g);
    if (fam == 7 || n * 100 < 40 * total || n * 100 > 85 * total) {
        for (int tries = 0; tries < 64; tries++) {
            int pct = 50 + (int)(bb_gen_next(&s) % 26U);   /* 50..75 */
            bb_gen_noise(&g, &s, pct);
            n = bb_gen_count(&g);
            if (n * 100 >= 45 * total && n * 100 <= 80 * total) break;
        }
        if (n * 100 < 40 * total || n * 100 > 85 * total) {  /* unreachable in practice */
            for (int r = 0; r < g.rows; r++) g.mask[r] = (r & 1) ? 0x0FFFU : 0x0F0FU;
        }
    }
    *out = g;
}

#endif
