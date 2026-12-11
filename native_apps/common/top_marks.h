/* top_marks.h — the launcher's and the Control Panel's top-bar marks, as one TbMark table
 * (top_bar.h): network, Bluetooth and the CPU chip.  Linked by app_launcher and control_panel only;
 * every other app's bar has no marks.  To add a mark: one TbMark entry in top_marks.c (its drawer,
 * width, shown(), switch key and default, open/tick/close, page) and the TopBar state it draws from;
 * nothing else in the bar, the focus code or the two apps changes. */
#ifndef TOP_MARKS_H
#define TOP_MARKS_H

#include "top_bar.h"
#include "config.h"

extern const TbMark top_marks[];
extern const int    top_marks_n;

/* Point t.marks at the table (do it once, after top_bar_init). */
void top_marks_attach(TopBar *t);
/* Open every mark whose switch (cfg, the table's key and default) is on and not yet open, close the
 * ones that are off: a hidden mark opens no socket and reads no file.  Opens sample nothing:
 * call top_marks_tick() once for the first reading. */
void top_marks_sync(TopBar *t, const Config *cfg);
/* Tick every open mark; bit i of the result is set when mark i's TopBar state changed (repaint it
 * with top_bar_mark_present(), or redraw the frame). */
unsigned top_marks_tick(TopBar *t, uint32_t now_ms);
/* The ICON_GRID_BAR_MARK(i) bits of the marks showing that have a page: the bar stops icon_grid_focus_frame() is passed. */
unsigned top_marks_stops(const TopBar *t);
/* Close every open mark (shutdown). */
void top_marks_close(TopBar *t);

#endif
