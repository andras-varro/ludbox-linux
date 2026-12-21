/* profile_access.h — what a restricted profile may start: the one predicate the launcher asks twice (when it builds
 * the tile set and again right before it launches) and the Control Panel's checklist asks when it lists apps.
 *
 * A restricted profile shows the manifests named in its allowed file plus its own pins; everything else is absent.
 * The deny list wins over both: the Control Panel, the file manager and the terminal (each one a way to undo the
 * restriction or reach the account's files), and any manifest that needs root.  The exec= basename is checked as well as
 * the stem, because a pin's manifest is a file the profile itself can write and could carry a harmless stem over one of
 * these programs.  Header-only so a host test and every program share it. */
#ifndef PROFILE_ACCESS_H
#define PROFILE_ACCESS_H

#include <stdbool.h>
#include <string.h>
#include "app_manifest.h"

static const char *const profile_access_denied_names[] = { "control_panel", "file_manager", "terminal", NULL };

static inline bool profile_access__listed(const char *name) {
    for (int i = 0; name && profile_access_denied_names[i]; i++)
        if (strcmp(name, profile_access_denied_names[i]) == 0) return true;
    return false;
}

/* True when a restricted profile must never start this manifest, whatever its allowed file says.  stem may be NULL. */
static inline bool profile_access_denied(const char *stem, const AppManifest *m) {
    if (profile_access__listed(stem)) return true;
    if (!m) return false;
    if (m->privileged) return true;
    const char *b = strrchr(m->exec_path, '/');
    return profile_access__listed(b ? b + 1 : m->exec_path);
}

/* True when stem is one of the n entries of an allowed list (profiles_allowed_load). */
static inline bool profile_access_listed(const char (*allowed)[64], int n, const char *stem) {
    for (int i = 0; stem && stem[0] && i < n; i++)
        if (strcmp(allowed[i], stem) == 0) return true;
    return false;
}

#endif
