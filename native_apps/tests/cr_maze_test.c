/*
 * cr_maze_test.c - host test of coffee_run/cr_maze.h.
 * Build: gcc -Wall -Wextra -I coffee_run -I common tests/cr_maze_test.c -o /tmp/crt && /tmp/crt
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cr_maze.h"

static int checks, failures;

#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; \
    printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
    static CrMaze a, b;
    for (int lv = 1; lv <= 300; lv++) {
        cr_maze_build(&a, lv);
        cr_maze_build(&b, lv);
        CHECK(memcmp(a.t, b.t, sizeof a.t) == 0, "level %d not deterministic", lv);
        CHECK(cr_maze_symmetric(&a), "level %d not symmetric", lv);
        CHECK(cr_maze_dead_ends(&a) == 0, "level %d has %d dead ends", lv, cr_maze_dead_ends(&a));
        CHECK(cr_maze_unreachable(&a) == 0, "level %d has %d unreachable beans", lv, cr_maze_unreachable(&a));
        CHECK(cr_maze_pen_ok(&a), "level %d pen or door missing", lv);
        CHECK(cr_open(&a, CR_START_X, CR_START_Y), "level %d start closed", lv);
        CHECK(cr_maze_bean_count(&a) > 60, "level %d too few beans", lv);
        int edge = 0;
        for (int i = 0; i < CR_W; i++)
            edge += a.t[0][i] != CR_WALL || a.t[CR_H - 1][i] != CR_WALL;
        for (int i = 0; i < CR_H; i++)
            edge += a.t[i][0] != CR_WALL || a.t[i][CR_W - 1] != CR_WALL;
        CHECK(edge == 0, "level %d border open", lv);
    }
    /* generated levels differ from each other */
    cr_maze_build(&a, 5);
    cr_maze_build(&b, 6);
    CHECK(memcmp(a.t, b.t, sizeof a.t) != 0, "levels 5 and 6 identical");
    /* negative control: a dead end must be seen */
    cr_maze_build(&a, 7);
    a.t[1][1] = CR_PATH; a.t[1][2] = CR_WALL; a.t[2][1] = CR_WALL;
    CHECK(cr_maze_dead_ends(&a) > 0, "control: dead end not detected");
    cr_maze_build(&a, 7);
    a.t[1][2] = CR_WALL; a.t[2][1] = CR_WALL;
    CHECK(cr_maze_unreachable(&a) > 0, "control: isolated bean not detected");
    printf("cr_maze_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
