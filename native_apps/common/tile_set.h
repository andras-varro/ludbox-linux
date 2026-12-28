/* tile_set.h — one tile set for every grid: the composition and the rules, no drawing.
 *
 * A grid (the home launcher, a folder such as Wine Cellar, the Control Panel's Apps page, later the
 * Control Panel's own page grid) is a TileSet.  Fill it from a directory of .app manifests
 * (tile_set_scan) or from tiles the caller supplies (tile_set_add), then tile_set_compose() applies
 * the grid's hidden list, the default order and the grid's order list, and picks the fallback.
 *
 * THE RULES (the one home; other documents point here):
 *  - Any tile can be hidden.  `pinned` (manifest pinned=yes) is ORDER ONLY: pinned tiles come first in
 *    the default order (then by name, case-insensitive), and it never blocks a hide anywhere.  A table
 *    set (tile_set_add_table) skips both: its default order is the order the table was filled in.
 *  - The only guard against an empty grid is the FALLBACK: when no tile would be shown, every tile
 *    with `keep` (manifest keep=yes) is shown anyway.  Decided at compose time, never when hiding; the
 *    hidden list is not changed, so unhiding any other tile puts the keeper back to hidden.  A grid
 *    with no keep tile and everything hidden shows nothing.
 *  - A fallback tile has its full tile menu; its "Show/hide apps..." is the way back in.
 *  - The hidden list (hidden_apps.h, one stem per line) and the order list beside it (app_order.list)
 *    keep their formats and paths.  Stems the order list names come first, in its order.
 *  - "Visible" = shown on the grid: not in the hidden list, or forced by the fallback.  Visible tiles
 *    keep the relative order of the whole set, so the launcher and the Apps page agree.
 *
 * The tile menu (tile_set_menu): START, HIDE THIS (a tile with a stem that the list does not hide),
 * MOVE (more than one visible tile), GAME SETTINGS... (the manifest has settings=), ADD TO HOME (same
 * condition: a Wine Cellar game, shortcut.h), REMOVE (a shortcut only), TILES...; no
 * CANCEL button (a tap outside closes it).  Move mode: tile_set_move_visible() then
 * tile_set_save_order().
 *
 * Header-only and free of framebuffer calls, so a host test (tests/tile_set_test.c) and every
 * program share the one implementation without a new object to link.
 */
#ifndef TILE_SET_H
#define TILE_SET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <unistd.h>

#include "app_manifest.h"
#include "arca_priv_path.h"
#include "hidden_apps.h"
#include "profile_access.h"

#define TILE_SET_MAX 64

typedef struct {
    char        stem[64];   /* the manifest file name without ".app"; "" = cannot be hidden or ordered */
    AppManifest m;          /* name, icon_path, pinned, keep (a caller-supplied tile fills just these) */
    bool        hidden;     /* in the hidden list */
    bool        forced;     /* hidden, but shown by the fallback */
    int         seq;        /* the order it was added in (the default order of a table set) */
    bool        user;       /* read from the user directory (tile_set_scan_merged): its files live there */
} Tile;

typedef struct {
    Tile  t[TILE_SET_MAX];  /* every usable tile, in the grid's order, hidden ones included */
    int   n;
    int   over;             /* manifests left out because the set was full */
    char  list_path[512];   /* the hidden list; the order list sits beside it */
    char *hidden;           /* the hidden list as last read (heap) */
    char  dir[512];         /* the directory tile_set_scan read (a shortcut's files are removed from it) */
    char  user_dir[512];    /* the user directory tile_set_scan_merged read ("" = none) */
    bool  by_fill;          /* a table set (tile_set_add_table): the default order is the fill order */
    bool  restricted;       /* tile_set_restrict was applied: no hide list, no fallback, START is the only menu entry */
} TileSet;

static inline void tile_set_init(TileSet *s, const char *list_path) {
    memset(s, 0, sizeof *s);
    snprintf(s->list_path, sizeof s->list_path, "%s", list_path ? list_path : "");
}

static inline void tile_set_free(TileSet *s) {
    free(s->hidden);
    s->hidden = NULL;
}

/* Adds a caller-supplied tile (name, icon, pinned, keep taken from *m; stem may be ""); false when full. */
static inline bool tile_set_add(TileSet *s, const char *stem, const AppManifest *m) {
    if (s->n >= TILE_SET_MAX) { s->over++; return false; }
    int seq = s->n;
    Tile *t = &s->t[s->n++];
    memset(t, 0, sizeof *t);
    t->seq = seq;
    snprintf(t->stem, sizeof t->stem, "%s", stem ? stem : "");
    t->m = *m;
    return true;
}

/* The stem of a table tile from its name: lower case, every other run of characters one '_', none at
 * either end ("Wi-Fi" -> "wi_fi").  false (out "") when nothing is left or it does not fit. */
static inline bool tile_set_stem_of(const char *name, char *out, size_t cap) {
    size_t n = 0;
    bool gap = false;
    if (cap) out[0] = '\0';
    for (const char *p = name ? name : ""; *p; p++) {
        char c = *p;
        bool word = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z');
        if (!word) { gap = n > 0; continue; }
        if (gap) { if (n + 1 >= cap) return out[0] = '\0', false; out[n++] = '_'; gap = false; }
        if (n + 1 >= cap) return out[0] = '\0', false;
        out[n++] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    if (cap) out[n] = '\0';
    return n > 0;
}

/* The table source: one tile per names[i] (stem tile_set_stem_of, icon icon_dir/icons[i].ppm when
 * icons[i] is not NULL), names[keep] carrying keep (-1 = none).  The Control Panel fills its page
 * grid this way; a .app grid uses tile_set_scan.  Returns the number added. */
static inline int tile_set_add_table(TileSet *s, const char *const names[], const char *const icons[], int n,
                                     int keep, const char *icon_dir) {
    s->by_fill = true;
    int added = 0;
    for (int i = 0; i < n; i++) {
        AppManifest m;
        memset(&m, 0, sizeof m);
        snprintf(m.name, sizeof m.name, "%s", names[i]);
        if (icons && icons[i]) snprintf(m.icon_path, sizeof m.icon_path, "%s/%s.ppm", icon_dir, icons[i]);
        m.keep = (i == keep);
        char stem[64];
        tile_set_stem_of(names[i], stem, sizeof stem);
        if (tile_set_add(s, stem, &m)) added++;
    }
    return added;
}

/* Index into t[] of the tile with this stem, or -1. */
static inline int tile_set_find(const TileSet *s, const char *stem) {
    for (int i = 0; stem && stem[0] && i < s->n; i++)
        if (!strcmp(s->t[i].stem, stem)) return i;
    return -1;
}

/* The helper the launcher starts a privileged tile through.  A variable only so a host test can point it at a file that
 * exists there. */
static const char *tile_set_folder_helper = ARCA_PRIV_PATH;

/* The one privileged manifest a user directory may hold: a Wine Cellar shortcut (ADD TO HOME, shortcut.h).  It must name
 * the helper as its exec (never a program), be a shortcut, and target <dir>/<stem>.app with a plain stem: the launcher
 * hands only that stem to the helper's wine-launch verb, whose own table decides what runs.  Anything else privileged in
 * a directory the user can write is refused. */
static inline bool tile_set__user_priv_ok(const AppManifest *m) {
    if (!m->shortcut || strcmp(m->exec_path, tile_set_folder_helper) != 0) return false;
    const char *b = strrchr(m->target, '/');
    b = b ? b + 1 : m->target;
    size_t bl = strlen(b);
    if (bl < 5 || bl - 4 >= 64 || strcmp(b + bl - 4, ".app") != 0 || b[0] == '-') return false;
    for (size_t i = 0; i < bl - 4; i++) {
        char c = b[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    return true;
}

/* Does the system directory hold a manifest with this stem, listed or not?  A user pin never takes the stem of a
 * shipped app even when the scan left that app out (requires=touch on a unit without touch): the set alone cannot say. */
static inline bool tile_set__sys_has(const TileSet *s, const char *stem) {
    char p[sizeof s->dir + 70];
    if (!s->dir[0] || snprintf(p, sizeof p, "%s/%s.app", s->dir, stem) >= (int)sizeof p) return false;
    return access(p, F_OK) == 0;
}

/* Adds every usable manifest of dir; one that needs a touchscreen is left out when has_touch is
 * false (an absent option is removed, not greyed).  Returns the number added. */
static inline int tile_set__scan_dir(TileSet *s, const char *dir, bool has_touch, bool user) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    int added = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        char stem[64], path[512];
        size_t len = strlen(e->d_name);
        if (len < 5 || strcmp(e->d_name + len - 4, ".app") != 0) continue;
        if (!hidden_apps_stem(e->d_name, stem, sizeof stem)) stem[0] = '\0';
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        AppManifest m;
        if ((user ? app_manifest_load_lenient(path, &m) : app_manifest_load(path, &m)) != 0) continue;   /* a user pin that cannot start stays: the launcher offers to remove it */
        if (!hidden_apps_listed(stem[0] ? stem : "-", m.needs_touch, has_touch)) continue;
        if (user) {
            /* THE TWO-DIRECTORY RULES: a user file never shadows a shipped tile of the same name (so it
             * cannot swap in its own exec=), and carries privileged=yes unless it is a Wine Cellar shortcut (other root-needing tiles are
             * the system directory's alone). */
            if ((m.privileged && !tile_set__user_priv_ok(&m)) || !stem[0] || tile_set_find(s, stem) >= 0 || tile_set__sys_has(s, stem)) continue;
        }
        int before = s->n;
        if (tile_set_add(s, stem, &m)) { added++; s->t[before].user = user; }
    }
    closedir(d);
    return added;
}

static inline int tile_set_scan(TileSet *s, const char *dir, bool has_touch) {
    snprintf(s->dir, sizeof s->dir, "%s", dir);
    return tile_set__scan_dir(s, dir, has_touch, false);
}

/* FOLDER MODE: a folder's directory belongs to another account (the Wine Cellar's is written by the wine account), so
 * a manifest there is data from a less trusted writer.  The launcher would execv its exec= as the default user, so a
 * tile is accepted only when it cannot choose a program: a privileged one, which the launcher starts as the helper's
 * wine-launch <stem> and whose exec= merely names the helper, or one whose exec= is a fixed root-owned wrapper.  The two
 * values are variables only so a host test can point them at files that exist there. */
static const char *tile_set_folder_wrappers[] = { "/opt/arca/wine-add.sh", NULL };
/* The one settings= a folder tile may keep: winentries.sh writes it, and GAME SETTINGS execs a settings= command as the
 * default user, so any other value in another account's manifest would be a program that account chose. */
static const char *tile_set_folder_settings = "/opt/games/control_panel --game-settings";

static inline bool tile_set_folder_ok(const AppManifest *m, const char *stem) {
    if (m->privileged) return stem && stem[0] && strcmp(m->exec_path, tile_set_folder_helper) == 0;
    for (int i = 0; tile_set_folder_wrappers[i]; i++)
        if (strcmp(m->exec_path, tile_set_folder_wrappers[i]) == 0) return true;
    return false;
}

/* True when icon names a file directly inside dir (no "..", no other directory): a folder's icons are its own. */
static inline bool tile_set_icon_in_dir(const char *icon, const char *dir) {
    size_t dl = strlen(dir);
    while (dl > 1 && dir[dl - 1] == '/') dl--;
    if (strncmp(icon, dir, dl) != 0 || icon[dl] != '/') return false;
    const char *name = icon + dl + 1;
    return name[0] && !strchr(name, '/') && strcmp(name, "..") != 0 && strcmp(name, ".") != 0;
}

/* tile_set_scan for a folder: the tiles tile_set_folder_ok refuses are dropped (their number goes to *refused, which
 * may be NULL), and an icon outside dir is cleared so the tile draws its letter instead. */
static inline int tile_set_scan_folder(TileSet *s, const char *dir, bool has_touch, int *refused) {
    int first = s->n;
    tile_set_scan(s, dir, has_touch);
    int out = first, bad = 0;
    for (int i = first; i < s->n; i++) {
        if (!tile_set_folder_ok(&s->t[i].m, s->t[i].stem)) { bad++; continue; }
        if (s->t[i].m.icon_path[0] && !tile_set_icon_in_dir(s->t[i].m.icon_path, dir)) s->t[i].m.icon_path[0] = '\0';
        if (strcmp(s->t[i].m.settings, tile_set_folder_settings) != 0) s->t[i].m.settings[0] = '\0';
        if (out != i) s->t[out] = s->t[i];
        out++;
    }
    s->n = out;
    if (refused) *refused = bad;
    return out - first;
}

/* The home grid's scan: the system directory first, then the user's (shortcuts the user added).  The
 * system entry wins a name collision and a privileged=yes manifest in the user directory is ignored unless it is a Wine shortcut. */
static inline int tile_set_scan_merged(TileSet *s, const char *sys_dir, const char *user_dir, bool has_touch) {
    int added = tile_set_scan(s, sys_dir, has_touch);
    if (user_dir && user_dir[0]) {
        snprintf(s->user_dir, sizeof s->user_dir, "%s", user_dir);
        added += tile_set__scan_dir(s, user_dir, has_touch, true);
    }
    return added;
}

/* A restricted profile's grid (call after the scan, before tile_set_compose): a tile stays when it is not denied
 * (profile_access.h) and is either one of the profile's own pins (read from the user directory) or named in allowed.  The
 * hidden list no longer counts and the fallback is off, so an empty result is an empty grid. */
static inline void tile_set_restrict(TileSet *s, const char (*allowed)[64], int n) {
    int out = 0;
    for (int i = 0; i < s->n; i++) {
        const Tile *t = &s->t[i];
        if (profile_access_denied(t->stem, &t->m)) continue;
        if (!t->user && !profile_access_listed(allowed, n, t->stem)) continue;
        if (out != i) s->t[out] = s->t[i];
        out++;
    }
    s->n = out;
    s->restricted = true;
}

static inline bool tile_set__before(const TileSet *s, const Tile *a, const Tile *b) {
    if (s->by_fill) return a->seq < b->seq;
    if (a->m.pinned != b->m.pinned) return a->m.pinned;
    return strcasecmp(a->m.name, b->m.name) < 0;
}

/* Reads the hidden list and the order list, sorts (pinned first, then name, then the order list) and
 * marks hidden and forced.  Call after filling the set and again to pick up a change on disk. */
static inline void tile_set_compose(TileSet *s) {
    for (int i = 1; i < s->n; i++)                  /* stable insertion sort: the default order */
        for (int j = i; j > 0 && tile_set__before(s, &s->t[j], &s->t[j - 1]); j--) {
            Tile tmp = s->t[j]; s->t[j] = s->t[j - 1]; s->t[j - 1] = tmp;
        }
    char order_path[512];
    if (app_order_path(s->list_path, order_path, sizeof order_path)) {
        char *order = hidden_apps_load(order_path);
        if (order) app_order_sort(s->t, (size_t)s->n, sizeof s->t[0], offsetof(Tile, stem), order);
        free(order);
    }
    free(s->hidden);
    s->hidden = hidden_apps_load(s->list_path);     /* NULL (no memory) reads as the empty list */
    int shown = 0;
    for (int i = 0; i < s->n; i++) {
        Tile *t = &s->t[i];
        t->hidden = !s->restricted && t->stem[0] && hidden_apps_has(s->hidden, t->stem);
        t->forced = false;
        if (!t->hidden) shown++;
    }
    if (shown == 0 && !s->restricted)              /* the fallback: the keep tiles, list untouched */
        for (int i = 0; i < s->n; i++)
            if (s->t[i].hidden && s->t[i].m.keep) s->t[i].forced = true;
}

static inline bool tile_set_visible(const TileSet *s, int i) {
    return i >= 0 && i < s->n && (!s->t[i].hidden || s->t[i].forced);
}

static inline int tile_set_visible_count(const TileSet *s) {
    int c = 0;
    for (int i = 0; i < s->n; i++) c += tile_set_visible(s, i);
    return c;
}

/* Index into t[] of the v-th visible tile, or -1. */
static inline int tile_set_visible_at(const TileSet *s, int v) {
    for (int i = 0; i < s->n; i++)
        if (tile_set_visible(s, i) && v-- == 0) return i;
    return -1;
}

/* May tile i be hidden now: it has a stem and the list does not already hide it. */
static inline bool tile_set_can_hide(const TileSet *s, int i) {
    return i >= 0 && i < s->n && s->t[i].stem[0] && !s->t[i].hidden;
}

/* Hides (or shows) tile i: the list is re-read first so an entry another writer added is kept, saved,
 * and the set recomposed (the tile indices may change only through the order list: they do not).
 * 0 on success, -1 on failure (list untouched). */
static inline int tile_set_hide(TileSet *s, int i, bool hide) {
    if (i < 0 || i >= s->n || !s->t[i].stem[0]) return -1;
    char *disk = hidden_apps_load(s->list_path);
    char *next = disk ? hidden_apps_with(disk, s->t[i].stem, hide) : NULL;
    int rc = next ? hidden_apps_save(s->list_path, next) : -1;
    free(next);
    free(disk);
    char stem[64];
    snprintf(stem, sizeof stem, "%s", s->t[i].stem);
    tile_set_compose(s);
    return rc;
}

/* Clears both lists (every tile comes back, in the default order). */
static inline int tile_set_reset(TileSet *s) {
    char order_path[512];
    int rc = hidden_apps_save(s->list_path, "");
    if (app_order_path(s->list_path, order_path, sizeof order_path) && hidden_apps_save(order_path, "") != 0) rc = -1;
    return rc;
}

/* Moves the tile at t[] index from to index to (hidden ones between shift by one). */
static inline bool tile_set_move(TileSet *s, int from, int to) {
    return app_order_move(s->t, (size_t)s->n, sizeof s->t[0], (size_t)from, (size_t)to);
}

/* Swaps the tiles at t[] indices a and b; tiles between them keep their place (the Apps page's MOVE UP/DOWN). */
static inline bool tile_set_swap(TileSet *s, int a, int b) {
    if (a < 0 || b < 0 || a >= s->n || b >= s->n) return false;
    Tile tmp = s->t[a]; s->t[a] = s->t[b]; s->t[b] = tmp;
    return true;
}

/* Move mode on the visible tiles: the v-th goes to place w among them.  False when out of range. */
static inline bool tile_set_move_visible(TileSet *s, int vfrom, int vto) {
    int a = tile_set_visible_at(s, vfrom), b = tile_set_visible_at(s, vto);
    return a >= 0 && b >= 0 && tile_set_move(s, a, b);
}

/* Writes the whole order (every tile, hidden ones in place, then stems of the old file that match no
 * tile).  0 on success, -1 on failure. */
static inline int tile_set_save_order(const TileSet *s) {
    char order_path[512];
    if (!app_order_path(s->list_path, order_path, sizeof order_path)) return -1;
    char *old = hidden_apps_load(order_path);
    char *text = app_order_text(s->t, (size_t)s->n, sizeof s->t[0], offsetof(Tile, stem), old);
    int rc = text ? hidden_apps_save(order_path, text) : -1;
    free(text);
    free(old);
    return rc;
}

/* What a tap on a tile does about its program (the one rule; the launcher only acts on the answer).  A tile that
 * cannot start asks to be removed when it is a pin of the user's own directory, and only says so when it is a
 * shipped tile: a system manifest is never deleted. */
typedef enum { TILE_START_OK = 0, TILE_START_ASK_REMOVE, TILE_START_NOTICE } TileStart;
static inline TileStart tile_set_start_check(const AppManifest *m, bool user_tile) {
    if (app_manifest_startable(m)) return TILE_START_OK;
    return user_tile ? TILE_START_ASK_REMOVE : TILE_START_NOTICE;
}

/* The pin owns its icon only when the icon lies inside the user's launcher directory: the parent of the apps
 * directory (<launcher>/apps), which is where a pin keeps its icon. */
static inline bool tile_set_icon_owned(const char *icon, const char *user_dir) {
    const char *slash = user_dir ? strrchr(user_dir, '/') : NULL;
    size_t n = slash ? (size_t)(slash - user_dir) : 0;
    if (!icon || !icon[0] || n == 0 || strncmp(icon, user_dir, n) != 0 || icon[n] != '/') return false;
    return strstr(icon, "/../") == NULL && icon[n + 1] != '\0';
}

/* THE REMOVABLE RULE (the one home): only a shortcut (manifest shortcut=yes) or a tile that names a removal verb
 * (removeverb=: a helper deletes what the tile is made from) with a stem can be removed; a built-in tile can only be hidden. */
static inline bool tile_set_can_remove(const TileSet *s, int i) {
    return i >= 0 && i < s->n && (s->t[i].m.shortcut || s->t[i].m.remove_verb[0]) && s->t[i].stem[0] && s->dir[0];
}

/* Removes shortcut i: its <stem>.app, and the <stem>.sh (wrapper) and <stem>.ppm (icon) it may own, from
 * the scanned directory; the stem leaves the hidden list and the set.  0 on success, -1 when the tile
 * is not removable or its manifest could not be deleted. */
typedef int (*TileRemoveRun)(const char *verb, const char *stem);   /* runs the helper verb; 0 = done (tile_remove.h) */
static inline int tile_set__drop(TileSet *s, int i, TileRemoveRun run) {
    char p[640];
    const char *dir = s->t[i].user ? s->user_dir : s->dir;
    snprintf(p, sizeof p, "%s/%s.app", dir, s->t[i].stem);
    bool via = s->t[i].m.remove_verb[0] && !s->t[i].user;   /* the helper owns the files: it deletes the source and rebuilds the folder */
    if (via) {
        if (!run || run(s->t[i].m.remove_verb, s->t[i].stem) != 0) return -1;
    } else {
        if (unlink(p) != 0) return -1;
        if (s->t[i].user && tile_set_icon_owned(s->t[i].m.icon_path, s->user_dir)) unlink(s->t[i].m.icon_path);   /* the icon the pin carried in its own directory */
    }
    snprintf(p, sizeof p, "%s/%s.sh", dir, s->t[i].stem);
    unlink(p);
    snprintf(p, sizeof p, "%s/%s.ppm", dir, s->t[i].stem);
    unlink(p);
    char *disk = hidden_apps_load(s->list_path);
    char *next = disk ? hidden_apps_with(disk, s->t[i].stem, false) : NULL;
    if (next) hidden_apps_save(s->list_path, next);
    free(next);
    free(disk);
    char order_path[512];                       /* and from the order list, so no dead stem lingers there */
    if (app_order_path(s->list_path, order_path, sizeof order_path)) {
        disk = hidden_apps_load(order_path);
        next = disk ? hidden_apps_with(disk, s->t[i].stem, false) : NULL;
        if (next) hidden_apps_save(order_path, next);
        free(next);
        free(disk);
    }
    for (int j = i; j < s->n - 1; j++) s->t[j] = s->t[j + 1];
    s->n--;
    tile_set_compose(s);
    return 0;
}

/* What the tile menu says where REMOVE is missing: the manifest's removehint= (a tile made in Windows is removed there), else nothing. */
static inline const char *tile_set_remove_hint(const TileSet *s, int i) {
    if (i < 0 || i >= s->n || tile_set_can_remove(s, i)) return "";
    return s->t[i].m.remove_hint;
}

static inline int tile_set_remove_with(TileSet *s, int i, TileRemoveRun run) {
    return tile_set_can_remove(s, i) ? tile_set__drop(s, i, run) : -1;
}

/* Without a helper runner: a shortcut is deleted here, a removeverb tile is refused (tile_remove.h supplies the runner). */
static inline int tile_set_remove(TileSet *s, int i) { return tile_set_remove_with(s, i, NULL); }

/* Removes tile i when it is one of the user's own pins (read from the user directory), shortcut=yes or not: the
 * launcher's answer to a pin whose program cannot start.  A tile of the system directory is never removed here. */
static inline int tile_set_remove_user(TileSet *s, int i) {
    if (i < 0 || i >= s->n || !s->t[i].user || !s->t[i].stem[0] || !s->user_dir[0]) return -1;
    return tile_set__drop(s, i, NULL);
}

/* ── The tile menu ──────────────────────────────────────────────────────────── */

typedef enum { TILE_ACT_START, TILE_ACT_HIDE, TILE_ACT_MOVE, TILE_ACT_SETTINGS, TILE_ACT_ADDHOME, TILE_ACT_REMOVE, TILE_ACT_APPS } TileAct;

/* The buttons of the tile menu for tile i, in order, into out[6]; returns how many.  No CANCEL button:
 * the menu closes on a tap outside it, B and Esc (ModalDialog.close_outside). */
static inline int tile_set_menu(const TileSet *s, int i, TileAct out[6]) {
    int n = 0;
    out[n++] = TILE_ACT_START;
    if (s->restricted) return n;                    /* nothing to edit: the allowed file is the parent's to change */
    if (tile_set_can_hide(s, i)) out[n++] = TILE_ACT_HIDE;
    if (tile_set_visible_count(s) > 1) out[n++] = TILE_ACT_MOVE;
    if (i >= 0 && i < s->n && s->t[i].m.settings[0]) out[n++] = TILE_ACT_SETTINGS;
    if (i >= 0 && i < s->n && s->t[i].m.settings[0] && !s->t[i].m.shortcut) out[n++] = TILE_ACT_ADDHOME;
    if (tile_set_can_remove(s, i)) out[n++] = TILE_ACT_REMOVE;
    out[n++] = TILE_ACT_APPS;
    return n;
}

#endif
