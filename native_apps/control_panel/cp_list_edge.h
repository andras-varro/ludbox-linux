/* cp_list_edge.h — the one rule for keyboard/pad UP/DOWN at the edge of a
 * scrolling list on a Control Panel page (control_panel.c focus_update).
 *
 * A page's focusables() lists only the VISIBLE rows of its ListView, so the
 * spatial focus move can never reach a row that is scrolled out.  At the first
 * or last drawn row the list scrolls one row instead and the ring stays on the
 * same slot; anywhere else, and at the true ends, the ring moves as usual.
 * Pure, so tests/cp_list_edge_test.c can drive it.
 */
#ifndef CP_LIST_EDGE_H
#define CP_LIST_EDGE_H

/* slot: index of the focused row among the DRAWN rows (0 = first visible);
 * dir: -1 = UP, +1 = DOWN; top/count/vis: the list's scroll state.
 * Returns the new top; equal to top = no scroll, the ring moves as usual. */
static inline int cp_list_edge_top(int slot, int dir, int top, int count, int vis) {
    int rows = count - top < vis ? count - top : vis;   /* rows drawn */
    if (vis <= 0 || slot < 0 || slot >= rows) return top;   /* not a row */
    if (dir < 0 && slot == 0 && top > 0) return top - 1;
    if (dir > 0 && slot == rows - 1 && top + vis < count) return top + 1;
    return top;
}

#endif
