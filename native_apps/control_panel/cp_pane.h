/* cp_pane.h — Tab / Shift+Tab (pad RB / LB) over a Control Panel page's panes.  Pure, header-only.
 *
 * A page's focus list is the bar (indices [0, bar_n)) then the page's own widgets.  A page that
 * names a split (CpPage.pane_split) has two body panes: the first widgets (its list) in
 * [bar_n, split), the controls under it in [split, n).  The cycle is bar -> list -> controls -> bar
 * (Shift: the reverse), an empty pane is skipped and each pane remembers its last stop in mem[].
 * split < 0 or >= n: one body pane.  Arrows never leave a pane; that is control_panel.c's.
 * Host test: tests/cp_pane_test.c.
 */
#ifndef CP_PANE_H
#define CP_PANE_H

#include <stdbool.h>

/* 0 bar, 1 list, 2 controls. */
static inline int cp_pane_of(int idx, int bar_n, int split, int n) {
    if (idx < bar_n) return 0;
    return (split >= 0 && split < n && idx >= split) ? 2 : 1;
}

static inline void cp_pane_range(int p, int bar_n, int split, int n, int *lo, int *hi) {
    bool two = split >= 0 && split < n;
    if (p == 0)      { *lo = 0;     *hi = bar_n; }
    else if (p == 1) { *lo = bar_n; *hi = two ? split : n; }
    else             { *lo = two ? split : n; *hi = n; }
}

/* The stop one Tab (dir +1) or Shift+Tab (dir -1) reaches from idx; idx when no other pane has a stop.
 * mem[3] is the caller's per-pane memory (-1 = none yet); this records idx in it. */
static inline int cp_pane_step(int idx, int bar_n, int split, int n, int dir, int mem[3]) {
    int cur = cp_pane_of(idx, bar_n, split, n);
    mem[cur] = idx;
    for (int k = 1; k <= 3; k++) {
        int p = ((cur + dir * k) % 3 + 3) % 3;
        int lo, hi;
        cp_pane_range(p, bar_n, split, n, &lo, &hi);
        if (hi <= lo) continue;
        if (p == cur) break;
        return (mem[p] >= lo && mem[p] < hi) ? mem[p] : lo;
    }
    return idx;
}

#endif
