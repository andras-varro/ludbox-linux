/* wine_paths.c - see wine_paths.h. */
#include "wine_paths.h"
#include "priv_client.h"
#include "../arca_priv/arca_priv_verbs.h"

#include <pwd.h>
#include <stdio.h>
#include <string.h>

static const char *(*lookup_fn)(const char *name);

void wine_paths_set_lookup(const char *(*lookup)(const char *name)) { lookup_fn = lookup; }

bool wine_paths_home(char *out, size_t n) {
    const char *h;
    if (lookup_fn) h = lookup_fn(ARCA_WINE_USER);
    else {
        const struct passwd *pw = getpwnam(ARCA_WINE_USER);
        h = pw ? pw->pw_dir : NULL;
    }
    if (!h || h[0] != '/' || strlen(h) >= n) { if (n) out[0] = '\0'; return false; }
    snprintf(out, n, "%s", h);
    return true;
}

static bool under_home(char *out, size_t n, const char *sub) {
    char h[256];
    if (!wine_paths_home(h, sizeof h)) { if (n) out[0] = '\0'; return false; }
    int w = snprintf(out, n, "%s%s", h, sub);
    if (w < 0 || (size_t)w >= n) { out[0] = '\0'; return false; }
    return true;
}

bool wine_paths_apps(char *out, size_t n) { return under_home(out, n, "/apps"); }
bool wine_paths_drive_c(char *out, size_t n) { return under_home(out, n, "/.wine/drive_c"); }

void wine_paths_bottle_argv(char *argv[7], const char *op, const char *a, const char *b) {
    int i = 0;
    argv[i++] = (char *)priv_client_helper_path();
    argv[i++] = (char *)"wine-bottle";
    argv[i++] = (char *)op;
    if (a) argv[i++] = (char *)a;
    if (a && b) argv[i++] = (char *)b;
    argv[i] = NULL;
}

void wine_paths_add_argv(char *argv[8], bool file_only, const char *exe, const char *name) {
    int i = 0;
    argv[i++] = (char *)priv_client_helper_path();
    argv[i++] = (char *)"wine-add";
    argv[i++] = (char *)"add";
    if (file_only) argv[i++] = (char *)"--file-only";
    argv[i++] = (char *)exe;
    argv[i++] = (char *)name;
    argv[i] = NULL;
}
