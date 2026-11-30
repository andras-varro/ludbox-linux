/* Host test for control_panel/cp_list_edge.h (key nav scrolling a Control Panel list).  Build line:
 *   cd native_apps && gcc -Wall -Wextra -I control_panel -o /tmp/cp_list_edge_test tests/cp_list_edge_test.c && /tmp/cp_list_edge_test
 *
 *   A  DOWN on the last drawn row scrolls one row while more rows exist below
 *   B  UP on the first row scrolls one row up while top > 0
 *   C  the true ends, middle rows and a short list never scroll (ring moves)
 *   D  a slot outside the drawn rows (a button) never scrolls
 *   E  walking DOWN from the top reaches every row, UP returns to row 0
 */
#include "cp_list_edge.h"
#include <stdio.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(void) {
    /* A: 10 rows, 4 visible, top 0: slot 3 is the last drawn */
    CHECK(cp_list_edge_top(3, +1, 0, 10, 4) == 1);
    CHECK(cp_list_edge_top(3, +1, 5, 10, 4) == 6);
    /* B */
    CHECK(cp_list_edge_top(0, -1, 3, 10, 4) == 2);
    CHECK(cp_list_edge_top(0, -1, 1, 10, 4) == 0);
    /* C */
    CHECK(cp_list_edge_top(3, +1, 6, 10, 4) == 6);   /* top+vis == count: last row */
    CHECK(cp_list_edge_top(0, -1, 0, 10, 4) == 0);   /* already at the top */
    CHECK(cp_list_edge_top(1, +1, 0, 10, 4) == 0);   /* middle rows move the ring */
    CHECK(cp_list_edge_top(2, -1, 0, 10, 4) == 0);
    CHECK(cp_list_edge_top(2, +1, 0, 3, 4) == 0);    /* list shorter than the view */
    CHECK(cp_list_edge_top(0, -1, 0, 0, 4) == 0);    /* empty */
    /* D */
    CHECK(cp_list_edge_top(4, +1, 0, 10, 4) == 0);   /* UP/DN button slot */
    CHECK(cp_list_edge_top(-1, +1, 0, 10, 4) == 0);
    CHECK(cp_list_edge_top(3, +1, 0, 10, 0) == 0);
    /* E */
    int top = 0, slot = 3, steps = 0;
    while (steps < 100) {
        int nt = cp_list_edge_top(slot, +1, top, 10, 4);
        if (nt == top) break;
        top = nt; steps++;
    }
    CHECK(top == 6 && steps == 6);
    steps = 0;
    while (steps < 100) {
        int nt = cp_list_edge_top(0, -1, top, 10, 4);
        if (nt == top) break;
        top = nt; steps++;
    }
    CHECK(top == 0 && steps == 6);

    if (fails) { printf("%d FAILED\n", fails); return 1; }
    printf("cp_list_edge_test: all passed\n");
    return 0;
}
