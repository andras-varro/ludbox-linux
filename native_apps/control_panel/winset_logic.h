/* winset_logic.h — the pure half of the Wine Cellar "Game settings" page
 * (winset_page.c, `control_panel --game-settings <apps dir> <tile stem>`): the tile-stem
 * rule, the screen-size list, and the three per-tile files it edits in the apps dir:
 *   <stem>.size    "WxH\n", the user's choice; absent = Auto.  windows_apps/win.sh reads it first, then
 *                  the session-recorded <stem>.screen (never touched here), then its own probe.
 *   <stem>.pad     `key=value` lines read by winwatch (winwatch_core.c ww_cfg_parse); this
 *                  page owns only `pad_mouse=0|1` (default 1) and keeps every other line.
 *   <stem>.winver  "win98\n": this tile's Windows version; absent = the common one (WS_VER_COUNT below).
 *   <stem>.audio   "resampler=linear\n": FAST SOUND MIXING on; absent = off (ws_read_audio below).
 * The text builders touch no file; the read/write helpers take a directory, so
 * tests/winset_logic_test.c drives all of it. */
#ifndef WINSET_LOGIC_H
#define WINSET_LOGIC_H

#include <stdbool.h>
#include <stddef.h>

#define WS_SCREEN_COUNT 6          /* row 0 is Auto */

/* A tile stem: one or more of [a-z0-9-], nothing else (it becomes part of a path). */
bool        ws_stem_valid(const char *stem);
/* Row label of screen choice i ("AUTO", "640x480", ...), NULL out of range. */
const char *ws_screen_label(int i);
/* "WxH\n" for choice i; false for Auto (i = 0, the file is removed) or out of range. */
bool        ws_screen_text(int i, char *out, size_t n);
/* The choice a .size file's whole content names; 0 (Auto) for anything unknown. */
int         ws_screen_parse(const char *text);

/* pad_mouse state of a .pad text: the last valid `pad_mouse=0|1` line, default true. */
bool        ws_pad_mouse(const char *text);
/* New .pad text: every pad_mouse line replaced by one at the end, every other line kept
 * byte for byte.  Turning it on leaves no pad_mouse line when nothing else remains (the
 * result is then empty and the caller deletes the file).  False when it does not fit n. */
bool        ws_pad_set(const char *text, bool on, char *out, size_t n);

/* <dir>/<stem>.<ext>; false when the stem is invalid or it does not fit. */
bool        ws_path(const char *dir, const char *stem, const char *ext, char *out, size_t n);
/* choice index; -1 = a valid WxH the list lacks (no row is selected), 0 = absent or invalid */
int         ws_read_screen(const char *dir, const char *stem);
bool        ws_write_screen(const char *dir, const char *stem, int choice);
bool        ws_read_pad(const char *dir, const char *stem);             /* pad_mouse */
bool        ws_write_pad(const char *dir, const char *stem, bool on);


/* The Windows version of one tile: <stem>.winver holds a Wine version name ("win98"); absent = the
 * common version (the prefix's HKCU\Software\Wine\Version).  windows_apps/winsession.sh reads it at each
 * start and writes or removes that program's AppDefaults version key.  Row 0 is "same as common". */
#define WS_VER_COUNT 8
const char *ws_ver_label(int i);                  /* "95" ... "10"; NULL for 0 and out of range */
const char *ws_ver_token(int i);                  /* "win95" ... "win10"; NULL for 0 and out of range */
int         ws_ver_parse(const char *text);       /* the choice a .winver content names; 0 for anything else */
/* The label of the common version, read from the text of the prefix's user.reg: the Version value of the
 * [Software\\Wine] section; none there means Wine's own default (10).  An unlisted name is shown upper-cased. */
void        ws_common_label(const char *userreg, char *out, size_t n);
bool        ws_common_label_file(const char *path, char *out, size_t n);   /* false: file unreadable */
int         ws_read_ver(const char *dir, const char *stem);                /* choice, 0 = same as common */
bool        ws_write_ver(const char *dir, const char *stem, int choice);   /* 0 removes the file */


/* FAST SOUND MIXING of one tile: <stem>.audio holds "resampler=linear\n" when on, absent = off.
 * windows_apps/winsession.sh reads it at each start and sets or removes Wine's DirectSound
 * Resampler value for that session. */
bool        ws_read_audio(const char *dir, const char *stem);
bool        ws_write_audio(const char *dir, const char *stem, bool on);   /* off removes the file */
#endif
