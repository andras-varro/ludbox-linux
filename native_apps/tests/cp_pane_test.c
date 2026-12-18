/* Host test for control_panel/cp_pane.h (Tab / Shift+Tab over the bar, a page's list and its controls).  Build line:
 *   cd native_apps && gcc -Wall -Wextra -I control_panel -I common -o /tmp/cp_pane_test tests/cp_pane_test.c && /tmp/cp_pane_test
 * Define CP_PANE_STUB to compile against a step that never leaves its pane (the failing first run), and
 * CP_PANE_SABOTAGE to ignore the split (negative control).
 *
 *   A  with a split the cycle is bar -> list -> controls -> bar, and the reverse
 *   B  each pane remembers its last stop
 *   C  an empty list pane (split == bar_n) is skipped; no split is the old two-pane cycle
 *   D  a page with no body leaves focus alone
 */
#include <stdbool.h>
#include <stdio.h>
#include "cp_pane.h"

#if defined(CP_PANE_STUB)
#define STEP(i, b, s, n, d, m) ((void)(b), (void)(s), (void)(n), (void)(d), (void)(m), (i))
#elif defined(CP_PANE_SABOTAGE)
#define STEP(i, b, s, n, d, m) cp_pane_step((i), (b), -1, (n), (d), (m))
#else
#define STEP(i, b, s, n, d, m) cp_pane_step((i), (b), (s), (n), (d), (m))
#endif

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(void) {
    /* bar = 0..1, list = 2, controls = 3..7 */
    int m[3] = { -1, -1, -1 };
    CHECK(STEP(0, 2, 3, 8, +1, m) == 2);       /* bar -> list */
    CHECK(STEP(2, 2, 3, 8, +1, m) == 3);       /* list -> controls (first) */
    CHECK(STEP(3, 2, 3, 8, +1, m) == 0);       /* controls -> bar (its remembered stop) */
    int m2[3] = { -1, -1, -1 };
    CHECK(STEP(2, 2, 3, 8, -1, m2) == 0);      /* list -> bar, backwards */
    CHECK(STEP(0, 2, 3, 8, -1, m2) == 3);      /* bar -> controls */
    CHECK(STEP(3, 2, 3, 8, -1, m2) == 2);      /* controls -> list */
    /* B: memory */
    int m3[3] = { -1, -1, -1 };
    CHECK(STEP(2, 2, 3, 8, +1, m3) == 3);
    CHECK(STEP(6, 2, 3, 8, +1, m3) == 0);       /* controls (6) -> bar */
    CHECK(STEP(0, 2, 3, 8, -1, m3) == 6);      /* back into controls: where it was left */
    /* C: empty list pane, no split */
    int m4[3] = { -1, -1, -1 };
    CHECK(STEP(0, 2, 2, 7, +1, m4) == 2);      /* bar -> controls, the list is empty */
    CHECK(STEP(2, 2, 2, 7, +1, m4) == 0);
    int m5[3] = { -1, -1, -1 };
    CHECK(STEP(0, 2, -1, 5, +1, m5) == 2);     /* no split: bar -> body -> bar */
    CHECK(STEP(2, 2, -1, 5, +1, m5) == 0);
    /* D: no body */
    int m6[3] = { -1, -1, -1 };
    CHECK(STEP(1, 2, -1, 2, +1, m6) == 1);
    if (fails) { printf("cp_pane_test: %d FAIL\n", fails); return 1; }
    printf("cp_pane_test: OK\n");
    return 0;
}
