/* cp_list_nav.h — the pad/keyboard rules for a scrolling list on a Control
 * Panel page (control_panel.c list_prepare).  Pure, so tests/cp_list_nav_test.c
 * can drive them.
 *
 * A page's list is ONE focus target and its ListView owns the cursor and the
 * scroll (common/list_view.h), so the panel hands UP/DOWN to the list instead
 * of moving a focus frame row to row.  The one exception is the edge: UP on
 * the first row and DOWN on the last row leave the list, as the arrow would
 * leave any other widget.
 *
 * ⚠️ The edge is judged on the cursor as it was BEFORE this frame's key moved
 * it.  Judged afterwards, UP from row 1 steps to row 0 and then reads "at the
 * top", so one press would both move and leave: two moves for one press.
 */
#ifndef CP_LIST_NAV_H
#define CP_LIST_NAV_H

#include <stdbool.h>
#include "../common/gamepad.h"

/* dir: -1 = UP, +1 = DOWN.  cursor is the list's cursor before this frame's
 * input (-1 = none yet), count its rows.  True = the key leaves the list
 * (the ring moves spatially); false = the list takes it.  An empty list has
 * no row to move over, so both directions leave. */
static inline bool cp_list_leaves(int cursor, int count, int dir) {
    if (count <= 0) return true;
    if (dir < 0) return cursor <= 0;
    return cursor >= count - 1;
}

#endif
