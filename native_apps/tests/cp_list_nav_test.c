/* Host test for control_panel/cp_list_nav.h (pad keys on a Control Panel list).  Build line:
 *   cd native_apps && gcc -Wall -Wextra -I control_panel -I common -o /tmp/cp_list_nav_test tests/cp_list_nav_test.c && /tmp/cp_list_nav_test
 * Define CP_NAV_STUB to compile against a leaves() that never leaves (the failing first run), and
 * CP_NAV_SABOTAGE to judge the edge AFTER the key moved the cursor (negative control).
 *
 *   A  UP leaves at row 0 only, DOWN at the last row only
 *   B  an empty list and a one-row list leave both ways
 *   C  mid-list never leaves
 *   D  one press is one move: walking a list by single presses visits every row once, then leaves
 *   E  JUMP folds into ACTION, and ACTION alone is untouched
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

    InputState in;
    memset(&in, 0, sizeof in);
    in.buttons[BTN_ID_JUMP].pressed = true;
    cp_list_fold_keys(&in);
    CHECK(in.buttons[BTN_ID_ACTION].pressed);
    CHECK(!in.buttons[BTN_ID_ACTION].held);
    memset(&in, 0, sizeof in);
    in.buttons[BTN_ID_ACTION].pressed = true;
    cp_list_fold_keys(&in);
    CHECK(in.buttons[BTN_ID_ACTION].pressed && !in.buttons[BTN_ID_JUMP].pressed);
    memset(&in, 0, sizeof in);
    cp_list_fold_keys(&in);
    CHECK(!in.buttons[BTN_ID_ACTION].pressed);

    if (fails) { printf("cp_list_nav_test: %d failed\n", fails); return 1; }
    printf("cp_list_nav_test: all passed\n");
    return 0;
}
