/*
 * cr_maze.h - Coffee Run maze logic, no framebuffer, header-only.
 *
 * The floor is CR_W x CR_H tiles.  Walls, corridors, the meeting-room pen in
 * the middle and its door are tile types.  Levels 1..CR_HAND_COUNT are hand
 * drawn (left half only, mirrored); every later level is generated from the
 * level number alone, so a level is the same maze every time.
 *
 * Generated mazes: a perfect maze is carved over the odd-coordinate lattice
 * of the left half, mirrored, joined across the centre column, then every
 * dead end is braided open (a wall beside it is removed, with its mirror),
 * so the result has loops and no dead end.  The pen cells are excluded from
 * the carve, and the door approach and the player start are forced open.
 */
#ifndef CR_MAZE_H
#define CR_MAZE_H

#include <stdint.h>
#include <string.h>

#define CR_W 21
#define CR_H 21
#define CR_HALF 11            /* columns 0..10, column 10 is the centre */
#define CR_HAND_COUNT 4

enum { CR_WALL = 0, CR_PATH = 1, CR_PEN = 2, CR_DOOR = 3 };

#define CR_START_X 10
#define CR_START_Y 15
#define CR_DOOR_X 10
#define CR_DOOR_Y 8
#define CR_PEN_X 10           /* centre of the pen */
#define CR_PEN_Y 10

typedef struct {
    uint8_t t[CR_H][CR_W];
    int level;
} CrMaze;

/* Left halves, 21 rows of 11 columns.  # wall, . path, o pen, D door. */
static const char *const CR_HAND[CR_HAND_COUNT][CR_H] = {
    { /* blocks */
      "###########", "#..........", "#.##.##.##.", "#.##.##.##.", "#..........",
      "#.##.##.##.", "#.##.##.##.", "#..........", "#.##.##.##D", "#.##.##.#oo",
      "#.##.##.#oo", "#.##.##.#oo", "#.##.##.###", "#..........", "#.##.##.##.",
      "#.##.##.##.", "#..........", "#.##.##.##.", "#.##.##.##.", "#..........",
      "###########" },
    { /* stripes */
      "###########", "#..........", "#.####.###.", "#..........", "#.##.####.#",
      "#..........", "#.#####.###", "#..........", "#.#####.##D", "#.#####.#oo",
      "#.#####.#oo", "#.#####.#oo", "#.#####.###", "#..........", "#.#####.###",
      "#..........", "#.##.####.#", "#..........", "#.####.###.", "#..........",
      "###########" },
    { /* columns */
      "###########", "#..........", "#.#.#.#.#.#", "#.#.#.#.#.#", "#...#...#.#",
      "#.#.#.#.#.#", "#.#.#.#.#.#", "#..........", "#.#.#.#.##D", "#.#.#.#.#oo",
      "#...#...#oo", "#.#.#.#.#oo", "#.#.#.#.###", "#..........", "#.#.#.#.#.#",
      "#.#.#.#.#..", "#...#...#.#", "#.#.#.#.#.#", "#.#.#.#.#.#", "#..........",
      "###########" },
    { /* mixed */
      "###########", "#..........", "#.#.#.#.#.#", "#.#.#.#.#.#", "#...#...#.#",
      "#.#.#.#.#.#", "#.#.#.#.#.#", "#..........", "#.##.##.##D", "#.##.##.#oo",
      "#.##.##.#oo", "#.##.##.#oo", "#.##.##.###", "#..........", "#.#####.###",
      "#..........", "#.##.####.#", "#..........", "#.####.###.", "#..........",
      "###########" },
};

/* ---- deterministic generator -------------------------------------------- */

typedef struct { uint32_t s; } CrRng;

static inline void cr_rng_seed(CrRng *r, uint32_t seed) {
    r->s = seed * 2654435761u ^ 0x9E3779B9u;
    if (r->s == 0) r->s = 1;
}

static inline uint32_t cr_rng_next(CrRng *r) {
    uint32_t x = r->s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    r->s = x;
    return x;
}

static inline int cr_open(const CrMaze *m, int x, int y) {
    return x >= 0 && y >= 0 && x < CR_W && y < CR_H && m->t[y][x] == CR_PATH;
}

/* Chasers may also use pen and door tiles. */
static inline int cr_passable_chaser(const CrMaze *m, int x, int y) {
    return x >= 0 && y >= 0 && x < CR_W && y < CR_H && m->t[y][x] != CR_WALL;
}

static const int CR_DX[4] = { 0, 1, 0, -1 };   /* up, right, down, left */
static const int CR_DY[4] = { -1, 0, 1, 0 };

static inline int cr_path_neighbours(const CrMaze *m, int x, int y) {
    int n = 0;
    for (int d = 0; d < 4; d++) n += cr_open(m, x + CR_DX[d], y + CR_DY[d]);
    return n;
}

static inline void cr_set_mirrored(CrMaze *m, int x, int y, uint8_t v) {
    m->t[y][x] = v;
    m->t[y][CR_W - 1 - x] = v;
}

static inline int cr_in_pen_ring(int x, int y) {
    return x >= 8 && x <= 12 && y >= 8 && y <= 12;
}

static inline void cr_build_hand(CrMaze *m, int idx) {
    memset(m->t, CR_WALL, sizeof m->t);
    for (int y = 0; y < CR_H; y++)
        for (int x = 0; x < CR_HALF; x++) {
            char c = CR_HAND[idx][y][x];
            uint8_t v = c == '.' ? CR_PATH : c == 'o' ? CR_PEN : c == 'D' ? CR_DOOR : CR_WALL;
            cr_set_mirrored(m, x, y, v);
        }
}

static inline void cr_build_generated(CrMaze *m, int level) {
    CrRng rng;
    cr_rng_seed(&rng, (uint32_t)level);
    memset(m->t, CR_WALL, sizeof m->t);

    /* 1. depth-first carve of the left lattice: cells at odd x 1..9, odd y 1..19 */
    static uint8_t seen[CR_H][CR_W];
    memset(seen, 0, sizeof seen);
    int stack[64][2], sp = 0;
    seen[1][1] = 1;
    cr_set_mirrored(m, 1, 1, CR_PATH);
    stack[sp][0] = 1; stack[sp][1] = 1; sp++;
    /* the four lattice cells inside the pen are never carved */
    seen[9][9] = seen[11][9] = seen[9][11] = seen[11][11] = 1;
    while (sp > 0) {
        int cx = stack[sp - 1][0], cy = stack[sp - 1][1];
        int cand[4], nc = 0;
        for (int d = 0; d < 4; d++) {
            int nx = cx + 2 * CR_DX[d], ny = cy + 2 * CR_DY[d];
            if (nx < 1 || nx > 9 || ny < 1 || ny > 19 || seen[ny][nx]) continue;
            cand[nc++] = d;
        }
        if (nc == 0) { sp--; continue; }
        int d = cand[cr_rng_next(&rng) % (uint32_t)nc];
        int nx = cx + 2 * CR_DX[d], ny = cy + 2 * CR_DY[d];
        seen[ny][nx] = 1;
        cr_set_mirrored(m, cx + CR_DX[d], cy + CR_DY[d], CR_PATH);
        cr_set_mirrored(m, nx, ny, CR_PATH);
        stack[sp][0] = nx; stack[sp][1] = ny; sp++;
    }

    /* 2. join the halves across the centre column; the door approach and the
     *    player start are always joined */
    m->t[7][10] = CR_PATH;
    m->t[CR_START_Y][10] = CR_PATH;
    for (int y = 1; y <= 19; y += 2) {
        if (y >= 9 && y <= 11) continue;
        if (cr_rng_next(&rng) & 1) m->t[y][10] = CR_PATH;
    }

    /* 3. the pen */
    for (int y = 9; y <= 11; y++)
        for (int x = 9; x <= 11; x++) m->t[y][x] = CR_PEN;
    m->t[CR_DOOR_Y][CR_DOOR_X] = CR_DOOR;

    /* 4. braid: open a wall beside every dead end until none is left */
    for (int pass = 0; pass < 64; pass++) {
        int changed = 0;
        for (int y = 1; y < CR_H - 1; y++)
            for (int x = 1; x < CR_W - 1; x++) {
                if (!cr_open(m, x, y) || cr_path_neighbours(m, x, y) >= 2) continue;
                int cand[4], nc = 0;
                for (int d = 0; d < 4; d++) {
                    int wx = x + CR_DX[d], wy = y + CR_DY[d];
                    int fx = x + 2 * CR_DX[d], fy = y + 2 * CR_DY[d];
                    if (wx < 1 || wy < 1 || wx > CR_W - 2 || wy > CR_H - 2) continue;
                    if (m->t[wy][wx] != CR_WALL || cr_in_pen_ring(wx, wy)) continue;
                    if (!cr_open(m, fx, fy)) continue;
                    cand[nc++] = d;
                }
                if (nc == 0) {
                    /* corridor tile with no wall to remove: extend to any wall */
                    for (int d = 0; d < 4; d++) {
                        int wx = x + CR_DX[d], wy = y + CR_DY[d];
                        if (wx < 1 || wy < 1 || wx > CR_W - 2 || wy > CR_H - 2) continue;
                        if (m->t[wy][wx] != CR_WALL || cr_in_pen_ring(wx, wy)) continue;
                        cand[nc++] = d;
                    }
                }
                if (nc == 0) continue;
                int d = cand[cr_rng_next(&rng) % (uint32_t)nc];
                cr_set_mirrored(m, x + CR_DX[d], y + CR_DY[d], CR_PATH);
                changed = 1;
            }
        if (!changed) break;
    }
}

static inline void cr_maze_build(CrMaze *m, int level) {
    if (level < 1) level = 1;
    m->level = level;
    if (level <= CR_HAND_COUNT) cr_build_hand(m, level - 1);
    else cr_build_generated(m, level);
}

/* ---- checks (used by the host test) -------------------------------------- */

static inline int cr_maze_dead_ends(const CrMaze *m) {
    int n = 0;
    for (int y = 0; y < CR_H; y++)
        for (int x = 0; x < CR_W; x++)
            if (cr_open(m, x, y) && cr_path_neighbours(m, x, y) < 2) n++;
    return n;
}

static inline int cr_maze_symmetric(const CrMaze *m) {
    for (int y = 0; y < CR_H; y++)
        for (int x = 0; x < CR_W; x++)
            if (m->t[y][x] != m->t[y][CR_W - 1 - x]) return 0;
    return 1;
}

/* Path tiles the player cannot reach from the start without the pen. */
static inline int cr_maze_unreachable(const CrMaze *m) {
    static uint8_t vis[CR_H][CR_W];
    int q[CR_W * CR_H][2], qh = 0, qt = 0, total = 0, got = 0;
    memset(vis, 0, sizeof vis);
    if (!cr_open(m, CR_START_X, CR_START_Y)) return CR_W * CR_H;
    vis[CR_START_Y][CR_START_X] = 1;
    q[qt][0] = CR_START_X; q[qt][1] = CR_START_Y; qt++;
    while (qh < qt) {
        int x = q[qh][0], y = q[qh][1]; qh++;
        got++;
        for (int d = 0; d < 4; d++) {
            int nx = x + CR_DX[d], ny = y + CR_DY[d];
            if (cr_open(m, nx, ny) && !vis[ny][nx]) {
                vis[ny][nx] = 1;
                q[qt][0] = nx; q[qt][1] = ny; qt++;
            }
        }
    }
    for (int y = 0; y < CR_H; y++)
        for (int x = 0; x < CR_W; x++) total += cr_open(m, x, y);
    return total - got;
}

static inline int cr_maze_pen_ok(const CrMaze *m) {
    for (int y = 9; y <= 11; y++)
        for (int x = 9; x <= 11; x++)
            if (m->t[y][x] != CR_PEN) return 0;
    return m->t[CR_DOOR_Y][CR_DOOR_X] == CR_DOOR && cr_open(m, 10, CR_DOOR_Y - 1);
}

static inline int cr_maze_bean_count(const CrMaze *m) {
    int n = 0;
    for (int y = 0; y < CR_H; y++)
        for (int x = 0; x < CR_W; x++)
            if (cr_open(m, x, y) && !(x == CR_START_X && y == CR_START_Y)) n++;
    return n;
}

/* The beans a fresh floor starts with: 1 on every open tile but the courier's
 * start, 2 (espresso) on the four corner cells that hold a bean.  Returns the
 * count.  One home for the game's level setup and the save's validation. */
static inline int cr_fresh_beans(const CrMaze *m, uint8_t beans[CR_H][CR_W]) {
    int n = 0;
    for (int y = 0; y < CR_H; y++)
        for (int x = 0; x < CR_W; x++) {
            beans[y][x] = 0;
            if (cr_open(m, x, y) && !(x == CR_START_X && y == CR_START_Y)) { beans[y][x] = 1; n++; }
        }
    static const int px[4] = { 1, CR_W - 2, 1, CR_W - 2 };
    static const int py[4] = { 1, 1, CR_H - 2, CR_H - 2 };
    for (int i = 0; i < 4; i++)
        if (beans[py[i]][px[i]] == 1) beans[py[i]][px[i]] = 2;
    return n;
}

/* ---- chaser decisions ----------------------------------------------------- */

enum { CR_CH_DIRECT, CR_CH_AHEAD, CR_CH_PATROL, CR_CH_WANDER, CR_CH_COUNT };

/* Target tile of a chaser in the chase phase.  The player is at (px,py)
 * heading pd (0..3); the patrol one trails the player: it aims four tiles
 * behind. */
static inline void cr_chase_target(int kind, int px, int py, int pd, int *tx, int *ty) {
    int ax = CR_DX[pd], ay = CR_DY[pd];
    switch (kind) {
    case CR_CH_AHEAD:  *tx = px + 4 * ax; *ty = py + 4 * ay; break;
    case CR_CH_PATROL: *tx = px - 4 * ax; *ty = py - 4 * ay; break;
    default:           *tx = px;          *ty = py;          break;
    }
    if (*tx < 0) *tx = 0;
    if (*ty < 0) *ty = 0;
    if (*tx > CR_W - 1) *tx = CR_W - 1;
    if (*ty > CR_H - 1) *ty = CR_H - 1;
}

/* Corner each chaser patrols in the scatter phase. */
static inline void cr_scatter_corner(int kind, int *tx, int *ty) {
    *tx = (kind & 1) ? CR_W - 1 : 0;
    *ty = (kind & 2) ? CR_H - 1 : 0;
}

/* Pick the direction a chaser takes at a tile centre.  came_from is the
 * direction it arrived by (it never reverses unless boxed in).  random_pick
 * is a number used when `wander` is set.  allow_pen lets it use pen tiles
 * and the door.  Returns 0..3. */
static inline int cr_pick_dir(const CrMaze *m, int x, int y, int cur,
                              int tx, int ty, int wander, uint32_t random_pick,
                              int allow_pen) {
    int ok[4], n = 0;
    for (int d = 0; d < 4; d++) {
        if (d == ((cur + 2) & 3)) continue;
        int nx = x + CR_DX[d], ny = y + CR_DY[d];
        int pass = allow_pen ? cr_passable_chaser(m, nx, ny) : cr_open(m, nx, ny);
        /* never re-enter the pen from the corridor unless sent there */
        if (!allow_pen && m->t[ny][nx] != CR_PATH) pass = 0;
        if (pass) ok[n++] = d;
    }
    if (n == 0) return (cur + 2) & 3;
    if (wander) return ok[random_pick % (uint32_t)n];
    int best = ok[0], bd = 0x7fffffff;
    for (int i = 0; i < n; i++) {
        int dx = x + CR_DX[ok[i]] - tx, dy = y + CR_DY[ok[i]] - ty;
        int dist = dx * dx + dy * dy;
        if (dist < bd) { bd = dist; best = ok[i]; }
    }
    return best;
}

#endif
