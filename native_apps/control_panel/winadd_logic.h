/* winadd_logic.h — the pure half of the Wine Cellar "Add program" page
 * (winadd_page.c): which directory entries are shown and in what order, the default
 * program name, path steps, and the parsers for what `winadd.sh` and /proc/mounts print.
 * No I/O, so tests/winadd_logic_test.c drives all of it. */
#ifndef WINADD_LOGIC_H
#define WINADD_LOGIC_H

#include <stdbool.h>
#include <stddef.h>

typedef struct { const char *name; bool is_dir; } WaEntry;

/* A name ending in ".exe", any case, with something before the dot. */
bool wa_is_exe(const char *name);
/* Listed at all: a folder or an .exe, never a dot-entry. */
bool wa_entry_visible(const char *name, bool is_dir);
/* Folders first, then by name ignoring case, bytes breaking a tie (qsort-style). */
int  wa_entry_cmp(const WaEntry *a, const WaEntry *b);
/* The exe's name without ".exe", cut to fit n. */
void wa_default_name(const char *exe, char *out, size_t n);
/* dir + "/" + name; false when it does not fit or name holds a '/'. */
bool wa_path_join(const char *dir, const char *name, char *out, size_t n);
/* The parent of an absolute path without a trailing slash; false for "/" or relative. */
bool wa_path_parent(const char *path, char *out, size_t n);

/* "need <KB> free <KB> copy yes|no" */
bool wa_parse_size(const char *line, long long *need_kb, long long *free_kb, bool *copy);
/* "progress <done KB> <total KB>" */
bool wa_parse_progress(const char *line, long long *done_kb, long long *total_kb);
/* The last well-formed progress line of a block of output. */
bool wa_last_progress(const char *text, long long *done_kb, long long *total_kb);
/* The last non-empty line that is neither a progress nor an "added" line (the script's
 * stderr message); false when there is none. */
bool wa_last_error(const char *text, char *out, size_t n);
/* Does the output hold an "added " line? */
bool wa_has_added(const char *text);
/* One /proc/mounts line whose mount point is /media/usb<...> (one component): the root
 * path and a label such as "USB stick (usb4)". */
bool wa_usb_from_mounts_line(const char *line, char *root, size_t rn, char *label, size_t ln);

/* One line of `winadd.sh ls`: "d <name>" or "f <name>" (the wine account's own tree, which the caller cannot read). */
bool wa_parse_ls_line(const char *line, char *name, size_t n, bool *is_dir);
/* path is root itself or below it (whole components). */
bool wa_path_within(const char *root, const char *path);

#endif
