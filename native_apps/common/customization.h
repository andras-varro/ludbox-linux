/**
 * customization.h — the operator's look-and-feel choices, kept in
 * customization.conf in the user's data directory (arca_data_path) as `key=value` lines (one per setting).
 *
 * First key: launcher_title, the text of the launcher's title bar.  The file is
 * never /etc/os-release: product_name() stays the product's name (the Update page
 * and the logs use it) and launcher_title only replaces what the launcher draws.
 * Later keys (colour mode, icon sets) live in the same file, so every write here
 * keeps the lines it does not own.
 *
 * Nothing is cached: the launcher stays alive while an app runs and asks again
 * when the app returns, which is how the Control Panel's change reaches it.
 */
#ifndef CUSTOMIZATION_H
#define CUSTOMIZATION_H

#include <stddef.h>
#include "arca_user.h"

#define CUSTOM_CONF_PATH   arca_pdata_path("customization.conf")   /* the user's data directory */
#define CUSTOM_KEY_TITLE   "launcher_title"

/* The longest launcher title, in characters.  The launcher's top bar tries the
 * title at scale 3, then 2, then 1, and DROPS it when scale 1 does not fit
 * (common/top_bar.c); one glyph is 6 px at scale 1, so 24 characters are 144 px
 * at scale 1 and 288 px at scale 2, inside the room left on an 800 px bar after
 * the power button (55 px), the CPU/clock block (about 220 px) and padding.  The bar
 * shrinks the text rather than clipping it. */
#define CUSTOM_TITLE_MAX   24

/* Results of the setters (0 is success). */
#define CUSTOM_OK           0
#define CUSTOM_ERR_CHARS   -1   /* a control character, or an unusable key */
#define CUSTOM_ERR_LONG    -2   /* longer than CUSTOM_TITLE_MAX after trimming */
#define CUSTOM_ERR_IO      -3   /* the file could not be read or written */

/* The launcher's title: the launcher_title value of the file when it is present,
 * non-empty after trimming and free of control characters (one pair of matching
 * quotes and a trailing CR are stripped; longer than CUSTOM_TITLE_MAX is cut),
 * else product_name().  Never NULL, never empty, re-read on every call.  The
 * result lives in a static buffer that the next call overwrites: a caller that
 * keeps it copies it. */
const char *customization_launcher_title(void);
const char *customization_launcher_title_from(const char *path);   /* the test seam */

/* True when the file holds a launcher_title that customization_launcher_title_from()
 * would use (so the page can tell a custom title from the default). */
int customization_title_is_set_in(const char *path);

/* Sets launcher_title.  The value is trimmed first; an empty result removes the
 * key (the default).  CUSTOM_ERR_CHARS / CUSTOM_ERR_LONG leave the file alone. */
int customization_set_title(const char *value);
int customization_set_title_in(const char *path, const char *value);

/* Removes launcher_title; every other line stays.  OK when it was not there. */
int customization_clear_title(void);
int customization_clear_title_in(const char *path);

/* The general write the setters use: sets `key` to `value` in the file at path
 * (replacing its first line, dropping repeats, appending when absent), or
 * removes it when value is NULL.  Every other line, comments and unknown keys
 * included, is kept byte for byte.  The parent directory is created when missing
 * and the file is replaced atomically (temp file, fsync, rename). */
int customization_write_key_in(const char *path, const char *key, const char *value);

#endif
