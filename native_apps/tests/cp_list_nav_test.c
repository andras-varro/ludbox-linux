/* Host test for control_panel/cp_list_nav.h (pad keys on a Control Panel list).  Build line:
 *   cd native_apps && gcc -Wall -Wextra -I control_panel -I common -o /tmp/cp_list_nav_test tests/cp_list_nav_test.c && /tmp/cp_list_nav_test
 * Define CP_NAV_STUB to compile against a leaves() that never leaves (the failing first run), and
 * CP_NAV_SABOTAGE to judge the edge AFTER the key moved the cursor (negative control).
 *
 *   A  UP leaves at row 0 only, DOWN at the last row only
 *   B  an empty list and a one-row list leave both ways
 *   C  mid-list never leaves
 *   D  one press is one move: walking a list by single presses visits every row once, then leaves
 */
#include "cp_list_nav.h"
#include <stdio.h>
#include <string.h>

#if defined(CP_NAV_STUB)
#define LEAVES(cur, cnt, dir) ((void)(cur), (void)(cnt), (void)(dir), false)
#elif defined(CP_NAV_SABOTAGE)
/* the cursor after the key: UP from row 1 reads as row 0 */
#define LEAVES(cur, cnt, dir) cp_list_leaves((cur) + (dir), (cnt), (dir))
#else
#define LEAVES(cur, cnt, dir) cp_list_leaves((cur), (cnt), (dir))
#endif

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(void) {
    CHECK(LEAVES(0, 5, -1));
    CHECK(!LEAVES(0, 5, +1));
    CHECK(LEAVES(4, 5, +1));
    CHECK(!LEAVES(4, 5, -1));
    CHECK(LEAVES(-1, 5, -1));          /* no cursor yet: UP leaves */

    CHECK(LEAVES(0, 0, -1));
    CHECK(LEAVES(0, 0, +1));
    CHECK(LEAVES(0, 1, -1));
    CHECK(LEAVES(0, 1, +1));

    CHECK(!LEAVES(1, 5, -1));          /* the bug: UP from row 1 must NOT leave */
    CHECK(!LEAVES(3, 5, +1));
    CHECK(!LEAVES(2, 5, -1));
    CHECK(!LEAVES(2, 5, +1));

    /* D: single presses DOWN from the top visit rows 1..n-1, leave on the next; UP back */
    {
        int cur = 0, n = 6, moves = 0;
        while (!LEAVES(cur, n, +1) && moves < 100) { cur++; moves++; }
        CHECK(moves == n - 1);
        CHECK(cur == n - 1);
        moves = 0;
        while (!LEAVES(cur, n, -1) && moves < 100) { cur--; moves++; }
        CHECK(moves == n - 1);
        CHECK(cur == 0);
    }

    /* E: the wheel reaches a list whose ring is hidden (a mouse click hides the ring) */
    CHECK(cp_list_input_mode(true, false, false, false) == CP_LIST_IN_WHEEL);  /* the bug: was none */
    CHECK(cp_list_input_mode(true, false, true, true) == CP_LIST_IN_FULL);     /* ring on the list: all keys */
    CHECK(cp_list_input_mode(true, false, true, false) == CP_LIST_IN_NONE);    /* ring elsewhere: list dimmed */
    CHECK(cp_list_input_mode(true, true, false, false) == CP_LIST_IN_NONE);    /* a confirm dialog has the input */
    CHECK(cp_list_input_mode(false, false, false, false) == CP_LIST_IN_NONE);  /* no list on the page */
    if (fails) { printf("cp_list_nav_test: %d failed\n", fails); return 1; }
    printf("cp_list_nav_test: all passed\n");
    return 0;
}
