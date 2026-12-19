/* wine_paths.h - where the Wine Cellar's files live for the pages that touch them, and the argv those pages
 * hand to the privileged helper.  The Wine account is ARCA_WINE_USER (arca_priv_verbs.h); its home comes from
 * the passwd file, never from a literal, so a per-user account later changes one constant. */
#ifndef ARCA_WINE_PATHS_H
#define ARCA_WINE_PATHS_H
#include <stdbool.h>
#include <stddef.h>

/* The Wine account's home directory.  false when the account does not exist or its home is not absolute. */
bool wine_paths_home(char *out, size_t n);
/* <home>/apps: the generated tiles dir (the Control Panel writes .size/.pad/hidden_apps.list there). */
bool wine_paths_apps(char *out, size_t n);
/* <home>/.wine/drive_c: the active bottle's C: drive. */
bool wine_paths_drive_c(char *out, size_t n);

/* The exec argv for a detached job: [0] = the helper binary, then `wine-bottle op a b` (a, b may be NULL).
 * argv must hold 7 slots.  The words point at the arguments and at a static string: valid while they are. */
void wine_paths_bottle_argv(char *argv[7], const char *op, const char *a, const char *b);
/* The same for `wine-add add [--file-only] <exe> <name>`. */
void wine_paths_add_argv(char *argv[8], bool file_only, const char *exe, const char *name);

/* Test seam: replaces the passwd lookup (name -> home dir or NULL).  NULL restores getpwnam. */
void wine_paths_set_lookup(const char *(*lookup)(const char *name));
#endif
