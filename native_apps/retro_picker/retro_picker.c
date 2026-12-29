/*
 * retro_picker — the "Retro" station front end: one screen, one game list;
 * runs the libretro frontend `retro` on the chosen game and comes back to the
 * list when it exits.
 *
 * Screen: the common top bar (X exits) whose title is a drop-down: "Favourites",
 * "Recent", "All games", then one entry per installed system.  The list below
 * shows the chosen view (outside a system view each row carries its system name
 * as a right-aligned detail; a favourite's detail starts with "*").
 * The last view is kept in <data>/last-view and restored on the next start.
 *
 * Favourites and Recent are lists of games (retro_lists.h) in <data>/favourites
 * and <data>/recent.  Recent is the last RL_RECENT_MAX games started, newest
 * first; Favourites is sorted by title.  A listed game whose system or file is
 * gone (a USB stick out) is not shown and stays in the file.  Each view is in the
 * drop-down only while it shows a game: an empty view is left out, not greyed.
 *
 * Systems are DATA, not code: one INI-like file per system in
 * <shared>/systems/<id>.sys, then <data>/systems/<id>.sys (shared: /opt/arca/retro, every user's; data: the
 * user's ~/data/retro; the shared file wins on the same id):
 *
 *     name=Commodore 64            display name
 *     core=vice_x64_libretro.so    bare file name -> <shared>/cores/<name>, else <data>/cores/<name>; a path with '/' is used as is
 *     core.rpi4=x_libretro.so      optional; replaces core= on that board (board_name(board_profile()))
 *     exts=m3u,d64,t64,prg,crt,zip content extensions, comma separated, case-insensitive, no dot
 *                                  (a .m3u playlist is one game; the files it lists are hidden from the list)
 *     opts=key=value,key=value     optional core options, passed to retro as RETRO_OPTS
 *     roms=/some/dir               optional; default <data>/roms/<id> (the user's own games; <shared>/games/<id> is
 *                                  always listed too)
 *                                  (a subfolder there is one game, named by the folder)
 *     video=sw|overlay             optional; passed as retro -v
 *     nogame=BASIC                 optional; a first list entry with this label that starts
 *                                  retro with no content ("-"), for cores that run without a game
 *     requires=gles3               optional; the core needs OpenGL ES 3 through the V3D render node: the
 *                                  system is left out where gpu_cap_gles3() is false (common/gpu_cap.h).
 *                                  An unknown value leaves it out everywhere
 *
 * A system whose core file is missing is left out (not greyed).  Cores and
 * content are not part of any image.  Adding a system = dropping a .sys file.
 *
 * Input: touch (tap a row, drag to scroll, tap the title for the drop-down, X to
 * exit); keyboard and pad: Up/Down move (Up on the first row opens the drop-down),
 * Left/Right and PgUp/PgDn page, RB/LB or Tab/Shift+Tab cycle the views,
 * Enter/Space/A/X launch on release, Esc/Backspace/B/Start/Select close the
 * drop-down if open, else exit.  B never launches.  A row held LONG_PRESS_MS
 * (finger or mouse button still on it, or Enter/Space/A/X held) opens a menu and launches
 * nothing: FAVOURITE (UNFAVOURITE on a favourite), ADD TO HOME (a home-grid shortcut tile that
 * starts the game, `--play`), CANCEL, and in the Recent view also REMOVE and CLEAR ALL (after a
 * confirm); HIDE (UNHIDE in the Hidden view) takes the game out of every normal view of this profile, no password, no file
 * deleted; the list is <data>/hidden beside favourites, and the Hidden view shows only while it holds a game; driven by touch, mouse, keyboard and pad alike.
 *
 * ADD (in All games and the system views, not in Favourites, Recent or Hidden: a button right of the search field; Right from the search field focuses it, Left returns, Down goes to the
 * list, Enter/Space/A/X act; disabled when no system is installed) opens retro_add.h: browse any folder or file
 * (Right = SELECT the highlighted item), choose the system (prefilled from the view or the extension), confirm the
 * admin or user password once, then copy or unpack into the system's roms folder; duplicates are checked by
 * add_logic.h.
 *
 * Launch model mirrors app_launcher: release pad, touch and framebuffer, fork +
 * exec, waitpid, restore 32bpp, re-open everything, swallow the keys still held.
 *
 * Environment (test only): RETRO_DATA overrides the data dir, RETRO_BIN the
 * frontend binary (default /opt/games/retro).
 */
#include "../common/framebuffer.h"
#include "../common/touch_input.h"
#include "../common/hardware.h"
#include "../common/common.h"
#include "../common/arca_user.h"
#include "../common/gamepad.h"
#include "../common/pointer.h"
#include "../common/shortcut.h"
#include "../common/list_view.h"
#include "../common/top_bar.h"
#include "../common/top_pick.h"
#include "../common/board.h"
#include "../common/gpu_cap.h"
#include "../common/keyboard.h"
#include "../common/focus_ring.h"
#include "../common/term_keymap.h"
#include "retro_lists.h"
#include "unpack_hint.h"
#include "retro_add.h"
#include "add_logic.h"
#include "log_rotate.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define DEFAULT_DATA_SUB "retro"   /* under the user's data directory (common/arca_user.h) */
#define DEFAULT_BIN  "/opt/games/retro"
#define DEFAULT_SHARED "/opt/arca/retro"
#define MAX_SYSTEMS  32
#define RETURN_COOLDOWN_MS 500
#define LONG_PRESS_MS 600       /* a row held this long toggles its favourite */

typedef struct {
    char id[32], name[48], core[256], corepath[464], exts[96], opts[256], roms[256], roms2[256], video[16];   /* corepath: a shared or the user's cores dir + core; roms2: the shared games dir */
    char nogame[48];
    enum { REQ_NONE, REQ_GLES3, REQ_UNKNOWN } requires;

} System;

/* file is empty for the nogame entry: retro is started with no content. */
typedef struct { char file[600]; char title[256]; int sys; int unpack; } Game;   /* sys: index into g_sys; unpack: an archive the system cannot read, listed greyed */

static System  g_sys[MAX_SYSTEMS];
static int     g_nsys;
static Game   *g_games;                /* the rows shown: g_full filtered by g_query */
static int     g_ngames;
static Game   *g_full;                 /* the whole current view */
static int     g_nfull;
#define SEARCH_MAX 40
static char    g_query[SEARCH_MAX + 1];   /* the search text; kept across views, not saved */
static int     g_sfocus;               /* pad/keyboard focus: 0 the list, 1 the search field, 2 its clear box, 3 the ADD button */
enum { VK_FAV, VK_RECENT, VK_HIDDEN, VK_ALL, VK_SYS };
typedef struct { int kind, sys; } View;  /* sys: index into g_sys for VK_SYS */
static View    g_views[MAX_SYSTEMS + 3];
static int     g_nviews;
static int     g_view;                 /* index into g_views */
static RlList  g_fav, g_recent, g_hidden;   /* g_hidden: games this profile hid; kept like favourites */
static char    g_data[200];   /* set in main: ~/data/retro unless RETRO_DATA: the shared user games, cores, systems and the log */
static char    g_pdata[200];  /* this profile's lists (favourites, recent, last-view): ~/data/retro, or under profiles/<id>; RETRO_DATA overrides both */
static char    g_shared[200] = DEFAULT_SHARED;   /* the folder every user shares (cores, systems, BIOS, games); RETRO_SHARED overrides */
static char    g_bin[200]  = DEFAULT_BIN;
static char    g_msg[80];
static uint32_t g_msg_ms;

static volatile sig_atomic_t g_running = 1;
static volatile pid_t g_child;

static void on_signal(int sig)
{
    (void)sig;
    g_running = 0;
    if (g_child > 0) kill(g_child, SIGTERM);   /* arca-app stop reaches the picker, not the grandchild */
}

/* ── system files ───────────────────────────────────────────────────────── */

/* Text copy: a longer source is cut to the field (names, titles).  Paths go through set_path(). */
static void copy_str(char *dst, size_t n, const char *s) { if (n) snprintf(dst, n, "%.*s", (int)(n - 1), s); }

/* Path copy: 0 on success; a path that does not fit is refused (-1, dst left empty), never used truncated. */
static int set_path(char *dst, size_t n, const char *s)
{
    size_t len = strlen(s);
    if (len >= n) { if (n) dst[0] = 0; return -1; }
    memcpy(dst, s, len + 1);
    return 0;
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = 0;
    return s;
}

/* Parse one .sys file into *s; returns 0 when it has the keys it needs. */
static int parse_sys(const char *path, const char *id, System *s)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    memset(s, 0, sizeof *s);
    copy_str(s->id, sizeof s->id, id);
    int path_bad = 0;
    char line[512], board_key[16], board_core[sizeof s->core] = "";
    snprintf(board_key, sizeof board_key, "core.%s", board_name(board_profile()));
    while (fgets(line, sizeof line, f)) {
        char *l = trim(line);
        if (!*l || *l == '#') continue;
        char *eq = strchr(l, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(l), *v = trim(eq + 1);
        if      (!strcmp(k, "name"))  copy_str(s->name,  sizeof s->name,  v);
        else if (!strcmp(k, "core"))  { if (set_path(s->core, sizeof s->core, v) < 0) path_bad = 1; }
        else if (!strcmp(k, board_key)) { if (set_path(board_core, sizeof board_core, v) < 0) path_bad = 1; }
        else if (!strcmp(k, "exts"))  copy_str(s->exts,  sizeof s->exts,  v);
        else if (!strcmp(k, "opts"))  copy_str(s->opts,  sizeof s->opts,  v);
        else if (!strcmp(k, "roms"))  { if (set_path(s->roms, sizeof s->roms, v) < 0) path_bad = 1; }
        else if (!strcmp(k, "video")) copy_str(s->video, sizeof s->video, v);
        else if (!strcmp(k, "nogame")) copy_str(s->nogame, sizeof s->nogame, v);
        else if (!strcmp(k, "requires")) s->requires = !strcmp(v, "gles3") ? REQ_GLES3 : REQ_UNKNOWN;
    }
    fclose(f);
    if (!s->core[0] || !s->exts[0]) return -1;
    if (board_core[0]) copy_str(s->core, sizeof s->core, board_core);
    if (!s->name[0]) copy_str(s->name, sizeof s->name, id);
    if (!s->roms[0] && snprintf(s->roms, sizeof s->roms, "%s/roms/%s", g_data, id) >= (int)sizeof s->roms) path_bad = 1;
    if (strchr(s->core, '/')) { if (set_path(s->corepath, sizeof s->corepath, s->core) < 0) path_bad = 1; }
    else {                                                   /* a bare name: the shared cores dir, else the user's own */
        if (snprintf(s->corepath, sizeof s->corepath, "%s/cores/%s", g_shared, s->core) >= (int)sizeof s->corepath) path_bad = 1;
        else if (access(s->corepath, R_OK) != 0 &&
                 snprintf(s->corepath, sizeof s->corepath, "%s/cores/%s", g_data, s->core) >= (int)sizeof s->corepath) path_bad = 1;
    }
    if (snprintf(s->roms2, sizeof s->roms2, "%s/games/%s", g_shared, id) >= (int)sizeof s->roms2) path_bad = 1;
    if (path_bad) {                                          /* a path that does not fit is refused, never used cut */
        fprintf(stderr, "retro_picker: %s: roms or core path too long, system skipped\n", path);
        return -1;
    }
    return 0;
}

/* Which of the comma separated extensions does the file name end in?  1 for
 * the first, 2 for the second, ...; 0 for none. */
static int ext_rank(const char *exts, const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot || !dot[1]) return 0;
    dot++;
    size_t dl = strlen(dot);
    for (int rank = 1; *exts; rank++) {
        size_t n = strcspn(exts, ",");
        if (n == dl && !strncasecmp(exts, dot, n)) return rank;
        exts += n;
        if (*exts) exts++;
    }
    return 0;
}

/* A game folder (e.g. CAULDRON/ holding CAULDRON.COM and its data files) is
 * one game.  Its program is the matching file named like the folder, else the
 * one whose extension comes first in exts, else the first by name.  Writes the
 * path into out; returns 0 if the folder holds no matching file. */
static int pick_in_folder(const char *exts, const char *dir, const char *folder,
                          char *out, size_t outsz)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    char best[256] = "";
    int best_score = 0;
    size_t fl = strlen(folder);
    struct dirent *e;
    while ((e = readdir(d))) {
        int rank = e->d_name[0] == '.' ? 0 : ext_rank(exts, e->d_name);
        if (!rank) continue;
        const char *dot = strrchr(e->d_name, '.');
        int named = (size_t)(dot - e->d_name) == fl && !strncasecmp(e->d_name, folder, fl);
        int score = (named ? 1000 : 0) + 100 - rank;
        if (score > best_score ||
            (score == best_score && strcasecmp(e->d_name, best) < 0)) {
            best_score = score;
            copy_str(best, sizeof best, e->d_name);
        }
    }
    closedir(d);
    if (!best_score) return 0;
    int k = snprintf(out, outsz, "%s/%s", dir, best);
    return k > 0 && (size_t)k < outsz;
}

static int cmp_game(const void *a, const void *b)
{
    const Game *x = a, *y = b;
    if (x->unpack != y->unpack) return x->unpack - y->unpack;     /* greyed archives after the playable */
    return strcasecmp(x->title, y->title);
}

static void free_games(void) { free(g_games); free(g_full); g_games = g_full = NULL; g_ngames = g_nfull = 0; }

/* g_games = the rows of g_full whose title holds g_query (every row for an empty query). */
static void refilter(void)
{
    free(g_games);
    g_games = g_nfull ? malloc((size_t)g_nfull * sizeof *g_games) : NULL;
    g_ngames = 0;
    for (int i = 0; g_games && i < g_nfull; i++)
        if (rl_title_match(g_full[i].title, g_query)) g_games[g_ngames++] = g_full[i];
}

/* build_view has filled g_games with the whole view: keep it as g_full and filter. */
static void filter_built(void)
{
    g_full = g_games;
    g_nfull = g_ngames;
    g_games = NULL;
    refilter();
}

/* The names the .m3u playlists of one folder list, read once per scan.  A playlist is one
 * game with several disks/sides; the disks it lists are not offered on their own (the playlist is).
 * Lines are matched by file name only, '#' lines and blanks are skipped.
 * Built only for a system whose exts lists m3u: elsewhere a playlist is not a game, so hides nothing. */
typedef struct { char *base; int pl; int isdir; } M3uLine;   /* pl: index into M3uIndex.pl; isdir: base is the first folder of a relative entry like CD1/x.mdf, not a file name */
typedef struct { M3uLine *line; int nline, capline; char (*pl)[256]; int npl, cappl; } M3uIndex;

static int cmp_m3u_line(const void *a, const void *b)
{
    return strcmp(((const M3uLine *)a)->base, ((const M3uLine *)b)->base);
}

static void m3u_free(M3uIndex *x)
{
    for (int i = 0; i < x->nline; i++) {
        free(x->line[i].base);
    }
    free(x->line);
    free(x->pl);
    memset(x, 0, sizeof *x);
}

/* Append one listed name; 0 when out of memory. */
static int m3u_add_line(M3uIndex *x, const char *base, int pl, int isdir)
{
    if (x->nline == x->capline) {
        int nc = x->capline ? x->capline * 2 : 64;
        void *nl = realloc(x->line, (size_t)nc * sizeof *x->line);
        if (!nl) {
            return 0;
        }
        x->line = nl;
        x->capline = nc;
    }
    char *dup = strdup(base);
    if (!dup) {
        return 0;
    }
    x->line[x->nline].base = dup;
    x->line[x->nline].pl = pl;
    x->line[x->nline].isdir = isdir;
    x->nline++;
    return 1;
}

static void m3u_add_playlist(M3uIndex *x, const char *dir, const char *plname, int uae)
{
    char p[600], line[600];
    snprintf(p, sizeof p, "%s/%s", dir, plname);
    FILE *f = fopen(p, "r");
    if (!f) {
        return;
    }
    if (x->npl == x->cappl) {
        int nc = x->cappl ? x->cappl * 2 : 8;
        void *np = realloc(x->pl, (size_t)nc * sizeof *x->pl);
        if (!np) {
            fclose(f);
            return;
        }
        x->pl = np;
        x->cappl = nc;
    }
    copy_str(x->pl[x->npl], sizeof x->pl[0], plname);
    int pl = x->npl++;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (uae) {                                       /* .uae: the floppyN=<path> values are the listed images */
            const char *lp = line;
            char val[600];
            if (!add_uae_image_next(&lp, val, sizeof val)) {
                continue;
            }
            memmove(line, val, strlen(val) + 1);
        }
        if (!line[0] || line[0] == '#') {
            continue;
        }
        char *b = line, *s;
        while ((s = strpbrk(b, "/\\"))) {
            b = s + 1;
        }
        /* a relative entry in a subfolder ("CD1/x.mdf", "./CD1/x.mdf") also lists that folder */
        char dirn[256] = "";
        const char *r = line;
        while (r[0] == '.' && (r[1] == '/' || r[1] == '\\')) {
            r += 2;
        }
        if (b != line && r[0] != '/' && r[0] != '\\' && r[0] != '.' && !strchr(r, ':')) {
            size_t dl = strcspn(r, "/\\");
            if (r[dl] && dl < sizeof dirn) {
                memcpy(dirn, r, dl);
                dirn[dl] = 0;
            }
        }
        if (!m3u_add_line(x, b, pl, 0) || (dirn[0] && !m3u_add_line(x, dirn, pl, 1))) {
            break;
        }
    }
    fclose(f);
}

static void m3u_load(M3uIndex *x, const char *dir, int m3u, int uae)
{
    memset(x, 0, sizeof *x);
    DIR *d = opendir(dir);
    if (!d) {
        return;
    }
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') {
            continue;
        }
        if (m3u && ext_rank("m3u", e->d_name)) {
            m3u_add_playlist(x, dir, e->d_name, 0);
        } else if (uae && ext_rank("uae", e->d_name)) {
            m3u_add_playlist(x, dir, e->d_name, 1);
        }
    }
    closedir(d);
    if (x->nline > 1) {
        qsort(x->line, (size_t)x->nline, sizeof *x->line, cmp_m3u_line);
    }
}

/* Is `name` listed by a playlist other than itself (isdir: is the folder `name` a first path part of a relative entry)? */
static int m3u_listed(const M3uIndex *x, const char *name, int isdir)
{
    int lo = 0, hi = x->nline;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (strcmp(x->line[mid].base, name) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    for (int i = lo; i < x->nline && !strcmp(x->line[i].base, name); i++) {
        if (x->line[i].isdir == isdir && strcasecmp(x->pl[x->line[i].pl], name)) {
            return 1;
        }
    }
    return 0;
}

/* Scan one games dir for system sidx: each matching file, and each subfolder holding
 * one (titled by the folder, see pick_in_folder), appended to *parr (*pn used, *pcap allocated). */
static void scan_dir(const System *s, const char *root, int sidx, Game **parr, int *pn, int *pcap)
{
    DIR *d = root[0] ? opendir(root) : NULL;
    if (!d) return;
    M3uIndex m3u = {0};
    int use_m3u = ext_rank(s->exts, "x.m3u"), use_uae = ext_rank(s->exts, "x.uae");
    if (use_m3u || use_uae) {
        m3u_load(&m3u, root, use_m3u, use_uae);
    }
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char full[600];
        struct stat st;
        snprintf(full, sizeof full, "%s/%s", root, e->d_name);
        if (stat(full, &st) != 0) continue;
        int folder = S_ISDIR(st.st_mode);
        int unpack = 0;
        if (folder) {
            char dir[600];
            copy_str(dir, sizeof dir, full);
            if ((use_m3u || use_uae) && m3u_listed(&m3u, e->d_name, 1)) continue;   /* a disc folder of a playlist here */
            if (!pick_in_folder(s->exts, dir, e->d_name, full, sizeof full)) continue;
        } else if (!S_ISREG(st.st_mode)) {
            continue;
        } else if (!ext_rank(s->exts, e->d_name)) {
            unpack = unpack_hint(s->exts, e->d_name);       /* an archive the system cannot read: listed greyed */
            if (!unpack) continue;
        } else if ((use_m3u || use_uae) && m3u_listed(&m3u, e->d_name, 0)) {
            continue;
        }
        if (*pn == *pcap) {
            int nc = *pcap ? *pcap * 2 : 32;
            Game *na = realloc(*parr, (size_t)nc * sizeof **parr);
            if (!na) break;
            *parr = na;
            *pcap = nc;
        }
        Game *g = &(*parr)[*pn];
        g->sys = sidx;
        copy_str(g->file, sizeof g->file, full);
        g->unpack = unpack;
        if (unpack) {
            snprintf(g->title, sizeof g->title, "Please unzip: %.200s", e->d_name);
        } else {
            copy_str(g->title, sizeof g->title, e->d_name);
            char *dot = strrchr(g->title, '.');
            if (dot && !folder) *dot = 0;
        }
        (*pn)++;
    }
    m3u_free(&m3u);
    closedir(d);
}

/* Scan the system's two games dirs, the shared one (s->roms2) and the user's own (s->roms),
 * sorted by title; returns the count and, when out is not NULL, a malloc'd array in *out
 * (the caller frees it). */
static int scan_games(const System *s, int sidx, Game **out)
{
    int cap = 0, n = 0;
    Game *arr = NULL;
    scan_dir(s, s->roms2, sidx, &arr, &n, &cap);
    if (strcmp(s->roms, s->roms2) != 0) scan_dir(s, s->roms, sidx, &arr, &n, &cap);
    if (n > 1) qsort(arr, (size_t)n, sizeof *arr, cmp_game);
    if (!out) { free(arr); return n; }
    *out = arr;
    return n;
}

/* Put the nogame entry first in g_games (after scan_games, which fills the rest). */
static void add_nogame(const System *s, int sidx)
{
    if (!s->nogame[0]) return;
    Game *arr = realloc(g_games, (size_t)(g_ngames + 1) * sizeof *arr);
    if (!arr) return;
    memmove(arr + 1, arr, (size_t)g_ngames * sizeof *arr);
    arr[0].file[0] = 0;
    arr[0].sys = sidx;
    copy_str(arr[0].title, sizeof arr[0].title, s->nogame);
    g_games = arr;
    g_ngames++;
}

static int cmp_sys(const void *a, const void *b)
{
    return strcasecmp(((const System *)a)->name, ((const System *)b)->name);
}

static bool requirement_met(const System *s)
{
    switch (s->requires) {
    case REQ_NONE: return true;
    case REQ_GLES3: return gpu_cap_gles3();
    default:       return false;
    }
}

static void load_systems_from(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && g_nsys < MAX_SYSTEMS) {
        size_t n = strlen(e->d_name);
        if (e->d_name[0] == '.' || n < 5 || strcmp(e->d_name + n - 4, ".sys")) continue;
        char id[32], path[600];
        if (n - 4 >= sizeof id) continue;
        memcpy(id, e->d_name, n - 4);
        id[n - 4] = 0;
        int dup = 0;
        for (int i = 0; i < g_nsys; i++) if (!strcmp(g_sys[i].id, id)) dup = 1;
        if (dup) continue;                                    /* the shared definition, read first, wins */
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        System s;
        if (parse_sys(path, id, &s) != 0) continue;
        if (access(s.corepath, R_OK) != 0) continue;          /* no core: omitted, not greyed */
        if (!requirement_met(&s)) { continue; }
        g_sys[g_nsys++] = s;
    }
    closedir(d);
}

static void load_systems(void)
{
    char dir[260];
    g_nsys = 0;
    snprintf(dir, sizeof dir, "%s/systems", g_shared);
    load_systems_from(dir);
    snprintf(dir, sizeof dir, "%s/systems", g_data);
    load_systems_from(dir);
    qsort(g_sys, (size_t)g_nsys, sizeof g_sys[0], cmp_sys);
}

/* ── views ──────────────────────────────────────────────────────────────── */
/* g_views is rebuilt by build_views() whenever a list changes: Favourites and
 * Recent first, each only while it shows a game, then All games, then the
 * systems.  The choice is kept in <data>/last-view ("fav", "recent", "all" or
 * the system id) and restored on the next start. */

static int cmp_game_all(const void *a, const void *b)
{
    const Game *x = a, *y = b;
    if (x->unpack != y->unpack) return x->unpack - y->unpack;
    int c = strcasecmp(x->title, y->title);
    return c ? c : strcasecmp(g_sys[x->sys].name, g_sys[y->sys].name);
}

static void list_path(char *p, size_t n, const char *name) { snprintf(p, n, "%s/%s", g_pdata, name); }

/* A game's name in a list: its content path, "-" for the no-content entry. */
static const char *list_file(const Game *g) { return g->file[0] ? g->file : "-"; }

/* The Game a list entry names, titled as scan_games titles it (a file in the
 * system's roms dir by its name without the extension, a file in a game folder
 * by the folder).  0 when its system is not installed or its file is gone. */
static int entry_game(const RlEntry *e, Game *out)
{
    int s = -1;
    for (int i = 0; i < g_nsys && s < 0; i++) if (!strcmp(g_sys[i].id, e->sys)) s = i;
    if (s < 0) return 0;
    memset(out, 0, sizeof *out);
    out->sys = s;
    if (!strcmp(e->file, "-")) {
        if (!g_sys[s].nogame[0]) return 0;
        copy_str(out->title, sizeof out->title, g_sys[s].nogame);
        return 1;
    }
    if (access(e->file, R_OK) != 0) return 0;
    copy_str(out->file, sizeof out->file, e->file);
    char dir[RL_FILE_MAX];
    copy_str(dir, sizeof dir, e->file);
    char *slash = strrchr(dir, '/');
    const char *base = slash ? slash + 1 : dir;
    if (slash) *slash = 0;
    if (slash && strcmp(dir, g_sys[s].roms) != 0 && strcmp(dir, g_sys[s].roms2) != 0) {          /* a game folder: its name */
        char *up = strrchr(dir, '/');
        copy_str(out->title, sizeof out->title, up ? up + 1 : dir);
    } else if (unpack_hint(g_sys[s].exts, base)) {                                               /* as scan_dir lists it */
        out->unpack = 1;
        snprintf(out->title, sizeof out->title, "Please unzip: %.200s", base);
    } else {
        copy_str(out->title, sizeof out->title, base);
        char *dot = strrchr(out->title, '.');
        if (dot && dot != out->title) *dot = 0;
    }
    return 1;
}

/* Fill g_games from a list (append order); returns the count. */
static int games_from_list(const RlList *l, Game **out)
{
    Game *arr = l->n ? malloc((size_t)l->n * sizeof *arr) : NULL;
    int n = 0;
    for (int i = 0; arr && i < l->n; i++)
        if (rl_visible(&g_hidden, l->e[i].sys, l->e[i].file, l == &g_hidden) && entry_game(&l->e[i], &arr[n])) n++;
    if (out) *out = arr; else free(arr);
    return n;
}

static void build_views(void)
{
    g_nviews = 0;
    if (games_from_list(&g_fav, NULL) > 0)    g_views[g_nviews++] = (View){ VK_FAV, -1 };
    if (games_from_list(&g_recent, NULL) > 0) g_views[g_nviews++] = (View){ VK_RECENT, -1 };
    if (games_from_list(&g_hidden, NULL) > 0) g_views[g_nviews++] = (View){ VK_HIDDEN, -1 };   /* only while it holds a game, like the other two */
    g_views[g_nviews++] = (View){ VK_ALL, -1 };
    for (int i = 0; i < g_nsys; i++) g_views[g_nviews++] = (View){ VK_SYS, i };
}

static const char *view_key(int v)
{
    switch (g_views[v].kind) {
    case VK_FAV:    return "fav";
    case VK_RECENT: return "recent";
    case VK_HIDDEN: return "hidden";
    case VK_ALL:    return "all";
    default:        return g_sys[g_views[v].sys].id;
    }
}

/* The view with this key, else All games. */
static int find_view(const char *key)
{
    int all = 0;
    for (int v = 0; v < g_nviews; v++) {
        if (!strcmp(view_key(v), key)) return v;
        if (g_views[v].kind == VK_ALL) all = v;
    }
    return all;
}

/* Fill g_games for view v.  "nogame" entries (BASIC...) belong to their own
 * system view, and to Favourites and Recent when put there. */
static void build_view(int v)
{
    free_games();
    int kind = g_views[v].kind;
    if (kind == VK_FAV || kind == VK_RECENT || kind == VK_HIDDEN) {
        g_ngames = games_from_list(kind == VK_FAV ? &g_fav : kind == VK_HIDDEN ? &g_hidden : &g_recent, &g_games);
        if (kind == VK_FAV && g_ngames > 1) qsort(g_games, (size_t)g_ngames, sizeof *g_games, cmp_game_all);
    } else if (kind == VK_ALL) {
        for (int i = 0; i < g_nsys; i++) {
            Game *a = NULL;
            int n = scan_games(&g_sys[i], i, &a);
            if (n > 0) {
                Game *na = realloc(g_games, (size_t)(g_ngames + n) * sizeof *na);
                if (!na) { free(a); break; }
                memcpy(na + g_ngames, a, (size_t)n * sizeof *a);
                g_games = na;
                g_ngames += n;
            }
            free(a);
        }
        if (g_ngames > 1) qsort(g_games, (size_t)g_ngames, sizeof *g_games, cmp_game_all);
    } else {
        int s = g_views[v].sys;
        g_ngames = scan_games(&g_sys[s], s, &g_games);
        add_nogame(&g_sys[s], s);
    }
    if (kind == VK_ALL || kind == VK_SYS) {          /* a hidden game is in no normal view; the lists were filtered as they were read */
        int k = 0;
        for (int i = 0; i < g_ngames; i++)
            if (rl_visible(&g_hidden, g_sys[g_games[i].sys].id, list_file(&g_games[i]), 0)) g_games[k++] = g_games[i];
        g_ngames = k;
    }
    filter_built();
}

static void save_view(void)
{
    char p[260];
    list_path(p, sizeof p, "last-view");
    FILE *f = fopen(p, "w");
    if (!f) return;
    fprintf(f, "%s\n", view_key(g_view));
    fclose(f);
}

static int load_view(void)
{
    char p[260], line[64] = "";
    list_path(p, sizeof p, "last-view");
    FILE *f = fopen(p, "r");
    if (f) {
        if (!fgets(line, sizeof line, f)) line[0] = 0;
        fclose(f);
    }
    return find_view(trim(line));
}

static const char *view_name(int v)
{
    switch (g_views[v].kind) {
    case VK_FAV:    return "Favourites";
    case VK_RECENT: return "Recent";
    case VK_HIDDEN: return "Hidden";
    case VK_ALL:    return "All games";
    default:        return g_sys[g_views[v].sys].name;
    }
}

/* ── list and drop-down sources ─────────────────────────────────────────── */

static int game_count(void *c) { (void)c; return g_ngames; }

static int is_fav(const Game *g) { return rl_find(&g_fav, g_sys[g->sys].id, list_file(g)) >= 0; }

/* The list draws a row's title with lv_fit(), a tail cut: two disks of one game ("... (Disk 1 of 2)",
 * "... (Disk 2 of 2)") then show the same text.  So the title is cut here, in the middle, to the width
 * list_view.c's draw_row() would give it (same pads, icon square, detail), and lv_fit() finds it fits. */
static ListView g_lv;                        /* the games list (drawn in main) */
static void title_fit(char *dst, size_t n, const char *title, const char *detail)
{
    int pad = fb_ui_pc(8);
    int isz = g_lv.row_h - pad;
    if (isz < 8) isz = 8;
    int w = g_lv.rect.w - 2 * LV_BORDER - LV_BAR_W;
    int tw = w - pad - isz - pad - pad;
    if (detail && detail[0]) tw -= text_measure_width(detail, g_lv.scale) + fb_ui_pc(10);
    text_fit_mid(dst, n, title, tw, g_lv.scale);
}

static void game_row(void *c, int i, LvRow *out)
{
    (void)c;
    static char detail[16][64];                 /* a ring: the rows of one draw each keep their own */
    static int  slot;
    const Game *g = &g_games[i];
    int kind = g_views[g_view].kind;
    bool star = kind != VK_FAV && is_fav(g);
    static char title[16][128];
    int sl = slot++ % 16;
    char *t = title[sl];
    out->glyph = LV_GLYPH_FILE;
    if (g->unpack) out->flags |= LV_ROW_DIM;
    if (kind == VK_SYS && !star) { title_fit(t, sizeof title[0], g->title, NULL); out->title = t; return; }
    char *d = detail[sl];
    if (kind == VK_SYS) snprintf(d, 64, "*");                                  /* the system is in the title */
    else snprintf(d, 64, "%s%s", star ? "* " : "", g_sys[g->sys].name);        /* say which system */
    out->detail = d;
    title_fit(t, sizeof title[0], g->title, d);
    out->title = t;
}

static int         pick_count(void *c) { (void)c; return g_nviews; }
static const char *pick_name(void *c, int i) { (void)c; return view_name(i); }


/* ── launching ──────────────────────────────────────────────────────────── */

typedef struct { Framebuffer fb; TouchInput touch; GamepadManager gp; Pointer ptr; } Dev;

static const char *g_fb_dev = "/dev/fb0", *g_touch_dev = "/dev/input/touchscreen0";

static int dev_open(Dev *d)
{
    fb_set_bpp(g_fb_dev, 32);
    if (fb_init(&d->fb, g_fb_dev) < 0) return -1;
    if (touch_init(&d->touch, g_touch_dev) == 0) {
        touch_set_screen_size(&d->touch, d->fb.width, d->fb.height);
        touch_drain_events(&d->touch);
    }
    gamepad_init(&d->gp);
    gamepad_text_entry(&d->gp, true);     /* typed keys reach the search field (gamepad_take_keys) */
    pointer_init(&d->ptr);        /* after touch_init: SCREEN_SAFE_* */
    return 0;
}

static void dev_close(Dev *d)
{
    gamepad_close(&d->gp);
    touch_close(&d->touch);
    fb_close(&d->fb);
}

/* retro_video.c's ov_init enables the overlay plane on fb1 and sets omapdss
 * scale_mode to 1; ov_close undoes both, but only when retro exits through its
 * own cleanup. After a crash the saved state (the plane as it was, the previous
 * scale_mode) died with the child, so this undo cannot restore it. It does the
 * closest thing: disable the plane as it now stands (query, clear enabled, set),
 * and write scale_mode back to the stock 0 if the file exists. The plane memory
 * and vscreen are not restored. Same ioctl numbers and struct as retro_video.c. */
#define OMAP_IOW_P(nr, t)  _IOW('O', nr, t)
struct ofb_plane_p { uint32_t pos_x, pos_y; uint8_t enabled, channel_out, mirror, mem_idx;
    uint32_t out_width, out_height; uint32_t reserved2[12]; };
#define OMAPFB_SETUP_PLANE_P  OMAP_IOW_P(52, struct ofb_plane_p)
#define OMAPFB_QUERY_PLANE_P  OMAP_IOW_P(53, struct ofb_plane_p)
#define SCALE_MODE_PATH "/sys/module/omapdss/parameters/scale_mode"

static void retro_overlay_undo(const char *why)
{
    /* No OMAP display subsystem (retro ran its fbdev backend): there is no plane or scale_mode to undo. */
    if (access("/sys/module/omapdss", F_OK) != 0) {
        fprintf(stderr, "retro_picker: retro ended %s\n", why);
        return;
    }
    int fd1 = open("/dev/fb1", O_RDWR);
    if (fd1 >= 0) {
        struct ofb_plane_p pl;
        memset(&pl, 0, sizeof pl);
        if (ioctl(fd1, OMAPFB_QUERY_PLANE_P, &pl) == 0 && pl.enabled) {
            pl.enabled = 0;
            ioctl(fd1, OMAPFB_SETUP_PLANE_P, &pl);
        }
        close(fd1);
    }
    if (access(SCALE_MODE_PATH, F_OK) == 0) {
        FILE *f = fopen(SCALE_MODE_PATH, "w");
        if (f) { fputs("0", f); fclose(f); }
    }
    fprintf(stderr, "retro_picker: retro ended %s; overlay disabled, scale_mode reset to 0\n", why);
}

static void run_game(Dev *d, const System *s, const Game *g)
{
    if (g->unpack) return;                              /* an archive the system cannot read is never started */
    dev_close(d);
    pid_t pid = fork();
    if (pid == 0) {
        char logp[260];
        snprintf(logp, sizeof logp, "%s/last.log", g_data);
        log_rotate(logp);                               /* keep the previous run's log as last.log.1 */
        int fd = open(logp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); close(fd); }
        if (s->opts[0]) setenv("RETRO_OPTS", s->opts, 1);
        setenv("RETRO_SYSID", s->id, 1);                /* state files are kept per system */
        const char *av[6];
        int n = 0;
        av[n++] = g_bin;
        if (s->video[0]) { av[n++] = "-v"; av[n++] = s->video; }
        av[n++] = s->corepath;
        av[n++] = g->file[0] ? g->file : "-";           /* "-" = no content (retro_main) */
        av[n] = NULL;
        execv(g_bin, (char *const *)av);
        _exit(127);
    }
    int ok = 0;
    if (pid > 0) {
        g_child = pid;
        int st = 0;
        pid_t r;
        do { r = waitpid(pid, &st, 0); } while (r == -1 && errno == EINTR);
        g_child = 0;
        ok = r > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0;
        if (r > 0 && !ok) {
            char why[32];
            if (WIFSIGNALED(st)) snprintf(why, sizeof why, "after signal %d", WTERMSIG(st));
            else snprintf(why, sizeof why, "with status %d", WEXITSTATUS(st));
            retro_overlay_undo(why);
        }
    }
    if (dev_open(d) < 0) { g_running = 0; return; }
    if (!ok) { snprintf(g_msg, sizeof g_msg, "RETRO ENDED WITH AN ERROR - SEE LAST.LOG"); g_msg_ms = get_time_ms(); }
    /* Keys still held from the quit combo must not act here (app_launcher's drain). */
    InputState dr;
    memset(&dr, 0, sizeof dr);
    for (int i = 0; i < 120; i++) {
        gamepad_poll(&d->gp, &dr, 0, 0, false);
        usleep(16000);
        int any = 0;
        for (int b = 0; b < BTN_ID_COUNT; b++) any |= dr.buttons[b].held;
        if (!any && i > 3) break;
    }
}

/* ── screen ─────────────────────────────────────────────────────────────── */

#define ROW_H   48
#define MSG_H   18          /* the strip under the list for the error message */
#define COLOR_BG RGB(20, 20, 30)

static TopBar   g_bar;
static TopPick  g_pick;
static bool g_lv_edge;   /* the list's yellow cursor edge: a touch hides it, a key shows it */

static TpExt pick_ext(void)
{
    TpExt te = { SCREEN_SAFE_LEFT, SCREEN_SAFE_TOP, SCREEN_SAFE_RIGHT, SCREEN_SAFE_BOTTOM };
    return te;
}

static UiRect   g_sr;           /* the search field, clear box included */
static UiRect   g_ar;           /* the ADD button right of it */

/* ADD is offered in All games and the system views only: in Favourites, Recent and Hidden it would not add to that list. */
static bool add_shown(void) { int k = g_views[g_view].kind; return k == VK_ALL || k == VK_SYS; }

/* Bar, search field and list against the live screen: call after fb_init() + touch_init() and after every dev_open(). */
static void layout(void)
{
    g_bar.title = g_nsys ? view_name(g_view) : "RETRO";
    g_bar.title_extra = g_nsys ? TP_EXTRA : 0;
    top_bar_layout(&g_bar);
    int top = g_bar.L.bottom + 7, bot = SCREEN_SAFE_BOTTOM - MSG_H;
    int sh = fb_ui_pc(36);
    if (g_sfocus == 3 && !add_shown()) g_sfocus = 1;
    int aw = add_shown() ? fb_ui_pc(80) : 0, gap = add_shown() ? fb_ui_pc(6) : 0;
    g_sr = (UiRect){ SCREEN_SAFE_LEFT + 8, top, SCREEN_SAFE_WIDTH - 16 - aw - gap, sh };
    g_ar = (UiRect){ g_sr.x + g_sr.w + gap, top, aw, sh };
    top += sh + fb_ui_pc(6);
    g_lv.rect = (UiRect){ SCREEN_SAFE_LEFT + 8, top, SCREEN_SAFE_WIDTH - 16, bot - top };
}

/* 1 = the text part of the search field, 2 = its clear box (shown only with a query), 0 = neither. */
static int search_hit(int x, int y)
{
    const UiRect *r = &g_sr;
    if (x < r->x || x >= r->x + r->w || y < r->y || y >= r->y + r->h) return 0;
    if (g_query[0] && x >= r->x + r->w - r->h) return 2;
    return 1;
}

static void draw_search(Framebuffer *fb)
{
    const UiRect *r = &g_sr;
    int sh = r->h, sc = fb_ui_text(2), cw = 6 * sc, ty = r->y + (sh - 7 * sc) / 2, tx = r->x + fb_ui_pc(10);
    fb_fill_rect(fb, r->x, r->y, r->w, sh, RGB(36, 38, 56));
    fb_draw_rect(fb, r->x, r->y, r->w, sh, RGB(90, 95, 130));
    if (g_query[0]) {
        int room = (r->w - sh - fb_ui_pc(20)) / cw, n = (int)strlen(g_query);
        fb_draw_text(fb, tx, ty, g_query + (n > room && room > 0 ? n - room : 0), COLOR_WHITE, sc);
        fb_draw_rect(fb, r->x + r->w - sh, r->y, sh, sh, RGB(90, 95, 130));
        text_draw_centered(fb, r->x + r->w - sh / 2, r->y + sh / 2, "X", COLOR_ORANGE, sc);
    } else {
        fb_draw_text(fb, tx, ty, "SEARCH", RGB(130, 134, 160), sc);
    }
    if (g_sfocus == 1) ui_focus_ring(fb, r->x, r->y, g_query[0] ? r->w - sh : r->w, sh, 0, false);
    if (g_sfocus == 2) ui_focus_ring(fb, r->x + r->w - sh, r->y, sh, sh, 0, false);
    if (add_shown()) {
        fb_fill_rect(fb, g_ar.x, g_ar.y, g_ar.w, g_ar.h, g_nsys ? RGB(40, 110, 60) : RGB(50, 52, 62));
        text_draw_centered(fb, g_ar.x + g_ar.w / 2, g_ar.y + g_ar.h / 2, "ADD", g_nsys ? COLOR_WHITE : RGB(130, 134, 160), sc);
        if (g_sfocus == 3) ui_focus_ring(fb, g_ar.x, g_ar.y, g_ar.w, g_ar.h, 0, false);
    }
}

/* The query changed: refilter the current view and put the list back on its first row. */
static void query_changed(void)
{
    refilter();
    lv_reset(&g_lv);
    lv_sync(&g_lv);
    if (!g_query[0] && g_sfocus == 2) g_sfocus = 1;
}

/* The on-screen keyboard edits the query (it applies on OK). */
static void edit_query(Dev *d)
{
    char buf[SEARCH_MAX + 1];
    copy_str(buf, sizeof buf, g_query);
    int r = keyboard_enter(&d->fb, &d->touch, &d->gp, "SEARCH", buf, SEARCH_MAX, KB_LAYOUT_FULL);
    gamepad_text_entry(&d->gp, true);                 /* the keyboard switched it off */
    if (r == KB_RESULT_OK) { copy_str(g_query, sizeof g_query, buf); query_changed(); }
    touch_drain_events(&d->touch);
    pointer_drain(&d->ptr);
}

static UiRect head_rect(void)
{
    layout();
    TpExt te = pick_ext();
    const TopBarLayout *L = &g_bar.L;
    return tp_head_rect(L->title_x, L->title_w, L->top, L->bottom, &te, true);
}

static void open_pick(void)
{
    if (!g_nsys) return;
    TpExt te = pick_ext();
    g_pick.sel = g_view;
    tp_open(&g_pick, head_rect(), &te);
}

/* The frame shown while the games are scanned (the file manager's "LOADING..."). */
static void loading_frame(Dev *d)
{
    fb_clear(&d->fb, COLOR_BG);
    text_draw_centered(&d->fb, d->fb.width / 2, d->fb.height / 2, "LOADING...", COLOR_WHITE, 3);
    fb_swap(&d->fb);
}

static void set_view(Dev *d, int v)
{
    loading_frame(d);
    g_view = v;
    build_view(v);
    lv_reset(&g_lv);
    g_msg[0] = 0;
    save_view();
    layout();
}

/* A list changed: rebuild the drop-down, stay in the view (All games if it
 * just emptied) and keep the cursor on game `at` (a row of the current list),
 * else on the same row number. */
static bool g_force_rebuild;               /* set by ADD: the open view lists games that did not exist when it was built */
static void lists_changed(Dev *d, int at)
{
    Game cur;
    int have = at >= 0 && at < g_ngames;
    if (have) cur = g_games[at];
    char key[40];
    copy_str(key, sizeof key, view_key(g_view));
    int kind = g_views[g_view].kind;
    build_views();
    g_view = find_view(key);
    if (g_force_rebuild || kind == VK_FAV || kind == VK_RECENT || kind == VK_HIDDEN || strcmp(view_key(g_view), key) != 0) {
        g_force_rebuild = false;
        loading_frame(d);
        build_view(g_view);
        lv_reset(&g_lv);
        lv_sync(&g_lv);
        int to = at;
        for (int i = 0; have && i < g_ngames; i++)
            if (g_games[i].sys == cur.sys && !strcmp(g_games[i].file, cur.file)) { to = i; break; }
        if (g_ngames) lv_move_to(&g_lv, to < 0 ? 0 : to >= g_ngames ? g_ngames - 1 : to);
    }
    save_view();
    layout();
}

/* The row menu (a held row, in every view): FAVOURITE, ADD TO HOME, and in Recent also REMOVE and CLEAR ALL,
 * then CANCEL.  A ModalDialog every input kind drives -- touch and mouse tap a button, the
 * D-pad / arrows move the focus, A / Enter / Space press it, Back closes. */
enum { DLG_NONE, DLG_ROW, DLG_CLEAR, DLG_UNZIP };
enum { RA_FAV, RA_HOME, RA_HIDE, RA_REMOVE, RA_CLEAR, RA_CANCEL };
static ModalDialog g_dlg;
static int  g_dlg_kind;
static int  g_dlg_act[MODAL_MAX_BUTTONS];                      /* the action of each button of the row menu */
static bool g_dlg_touch;      /* false until the finger that opened the dialog has lifted, so its release presses nothing */
static char g_dlg_sys[RL_SYS_MAX], g_dlg_file[RL_FILE_MAX], g_dlg_title[64];   /* the game the row menu is about */

static void save_recent(void)
{
    char p[260];
    list_path(p, sizeof p, "recent");
    if (rl_save(&g_recent, p) != 0) snprintf(g_msg, sizeof g_msg, "COULD NOT SAVE RECENT");
}

static void open_row_menu(int i)
{
    const Game *g = &g_games[i];
    bool recent = g_views[g_view].kind == VK_RECENT;
    bool hview = g_views[g_view].kind == VK_HIDDEN;
    copy_str(g_dlg_sys, sizeof g_dlg_sys, g_sys[g->sys].id);
    copy_str(g_dlg_file, sizeof g_dlg_file, list_file(g));
    copy_str(g_dlg_title, sizeof g_dlg_title, g->title);
    int n = 0;
    g_dlg_act[n++] = RA_FAV;
    g_dlg_act[n++] = RA_HOME;
    g_dlg_act[n++] = RA_HIDE;                    /* HIDE, or UNHIDE in the Hidden view: no password, this profile only */
    if (recent) { g_dlg_act[n++] = RA_REMOVE; g_dlg_act[n++] = RA_CLEAR; }
    g_dlg_act[n++] = RA_CANCEL;
    char dlg_title[64];                        /* the dialog's title row fits about 20 characters; g_dlg_title keeps the full name */
    text_fit_mid(dlg_title, sizeof dlg_title, g->title, fb_ui_pc(360), fb_ui_text(3));
    modal_dialog_init(&g_dlg, dlg_title, recent ? "RECENT GAMES" : "", n);
    for (int b = 0; b < n; b++) {
        switch (g_dlg_act[b]) {
        case RA_FAV:    modal_dialog_set_button(&g_dlg, b, is_fav(g) ? "UNFAVOURITE" : "FAVOURITE", BTN_COLOR_INFO, COLOR_WHITE); break;
        case RA_HOME:   modal_dialog_set_button(&g_dlg, b, "ADD TO HOME", BTN_COLOR_INFO, COLOR_WHITE); break;
        case RA_HIDE:   modal_dialog_set_button(&g_dlg, b, hview ? "UNHIDE" : "HIDE", BTN_COLOR_INFO, COLOR_WHITE); break;
        case RA_REMOVE: modal_dialog_set_button(&g_dlg, b, "REMOVE", BTN_COLOR_WARNING, COLOR_BLACK); break;
        case RA_CLEAR:  modal_dialog_set_button(&g_dlg, b, "CLEAR ALL", BTN_COLOR_DANGER, COLOR_WHITE); break;
        default:        modal_dialog_set_button(&g_dlg, b, "CANCEL", BTN_COLOR_SECONDARY, COLOR_WHITE); break;
        }
    }
    modal_dialog_set_focus(&g_dlg, n - 1);
    modal_dialog_show(&g_dlg);
    g_dlg_kind = DLG_ROW;
    g_dlg_touch = false;
}

/* ADD TO HOME: a home-grid tile that starts this game (common/shortcut.h).  The icon is the system's
 * <SHORTCUT_ICON_DIR>/<system id>.ppm, else the Retro tile's own. */
#define SHORTCUT_APPS_DIR  arca_plauncher_path("apps")   /* the user directory the launcher merges (tile_set_scan_merged) */
#define SHORTCUT_ICON_DIR  "/opt/arca/icons/retro"
#define SHORTCUT_ICON_FALL "/opt/arca/icons/retro_picker.ppm"
static void add_to_home(void)
{
    char icon[160], self[260], stem[64];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n <= 0) { snprintf(self, sizeof self, "/opt/games/retro_picker"); n = (ssize_t)strlen(self); }
    self[n] = '\0';
    snprintf(icon, sizeof icon, SHORTCUT_ICON_DIR "/%s.ppm", g_dlg_sys);
    if (!strcmp(g_dlg_file, "-") ||
        shortcut_write_retro(SHORTCUT_APPS_DIR, g_dlg_title, g_dlg_sys, g_dlg_file, self, icon, SHORTCUT_ICON_FALL,
                             stem, sizeof stem) != 0)
        snprintf(g_msg, sizeof g_msg, "COULD NOT ADD TO HOME");
    else snprintf(g_msg, sizeof g_msg, "ADDED TO HOME");
    g_msg_ms = get_time_ms();
}

static void open_clear_confirm(void)
{
    char m[64];
    snprintf(m, sizeof m, "%d GAME%s LEAVE RECENT", g_recent.n, g_recent.n == 1 ? "" : "S");
    modal_dialog_init_confirm(&g_dlg, "CLEAR RECENT?", m, "CLEAR", BTN_COLOR_DANGER, "CANCEL", BTN_COLOR_SECONDARY);
    modal_dialog_set_focus(&g_dlg, 1);
    modal_dialog_show(&g_dlg);
    g_dlg_kind = DLG_CLEAR;
    g_dlg_touch = false;
}

/* A greyed archive was chosen: say why nothing starts.  One OK button. */
static void open_unzip_note(const Game *g)
{
    const char *base = strrchr(g->file, '/');
    base = base ? base + 1 : g->file;
    char m[96];
    snprintf(m, sizeof m, "%.50s MUST BE UNPACKED BEFORE IT CAN BE PLAYED", base);
    modal_dialog_init(&g_dlg, "PLEASE UNZIP", m, 1);
    modal_dialog_set_button(&g_dlg, 0, "OK", BTN_COLOR_INFO, COLOR_WHITE);
    modal_dialog_set_focus(&g_dlg, 0);
    modal_dialog_show(&g_dlg);
    g_dlg_kind = DLG_UNZIP;
    g_dlg_touch = false;
}

/* The dialog answered button `a`. */
static void dialog_answered(Dev *d, int a)
{
    int kind = g_dlg_kind;
    g_dlg_kind = DLG_NONE;
    if (kind == DLG_UNZIP) return;
    if (kind == DLG_CLEAR) {
        if (a != 0) return;
        rl_clear(&g_recent);
        save_recent();
        snprintf(g_msg, sizeof g_msg, "RECENT CLEARED");
        g_msg_ms = get_time_ms();
        lists_changed(d, 0);
    } else if (kind == DLG_ROW) {
        int act = (a >= 0 && a < MODAL_MAX_BUTTONS) ? g_dlg_act[a] : RA_CANCEL;
        if (act == RA_FAV) {
            int r = rl_toggle(&g_fav, g_dlg_sys, g_dlg_file);
            char p[260];
            list_path(p, sizeof p, "favourites");
            if (r < 0 || rl_save(&g_fav, p) != 0) snprintf(g_msg, sizeof g_msg, "COULD NOT SAVE FAVOURITES");
            else snprintf(g_msg, sizeof g_msg, r ? "ADDED TO FAVOURITES" : "REMOVED FROM FAVOURITES");
            g_msg_ms = get_time_ms();
            lists_changed(d, g_lv.cursor);
        } else if (act == RA_HIDE) {
            int r = rl_toggle(&g_hidden, g_dlg_sys, g_dlg_file);
            char p[260];
            list_path(p, sizeof p, "hidden");
            if (r < 0 || rl_save(&g_hidden, p) != 0) snprintf(g_msg, sizeof g_msg, "COULD NOT SAVE HIDDEN GAMES");
            else snprintf(g_msg, sizeof g_msg, r ? "HIDDEN" : "UNHIDDEN");
            g_msg_ms = get_time_ms();
            g_force_rebuild = true;
            lists_changed(d, g_lv.cursor);
        } else if (act == RA_HOME) {
            add_to_home();
        } else if (act == RA_REMOVE) {
            int at = g_lv.cursor;
            rl_remove(&g_recent, rl_find(&g_recent, g_dlg_sys, g_dlg_file));
            save_recent();
            snprintf(g_msg, sizeof g_msg, "REMOVED FROM RECENT");
            g_msg_ms = get_time_ms();
            lists_changed(d, at);
        } else if (act == RA_CLEAR) {
            open_clear_confirm();
        }
    }
}

static void record_recent(const Game *g)
{
    char p[260];
    list_path(p, sizeof p, "recent");
    if (rl_push_front(&g_recent, g_sys[g->sys].id, list_file(g), RL_RECENT_MAX) == 0)
        rl_save(&g_recent, p);
}

static void draw_screen(Dev *d, uint32_t now)
{
    Framebuffer *fb = &d->fb;
    fb_clear(fb, COLOR_BG);
    lv_sync(&g_lv);
    lv_draw(fb, &g_lv, !g_nsys ? "NO SYSTEMS INSTALLED" : (g_query[0] && g_nfull) ? "NO MATCHES" : "NO GAMES FOUND");
    draw_search(fb);
    top_bar_draw(fb, &g_bar);
    if (g_nsys) tp_draw_arrow(fb, g_bar.L.title_x, g_bar.L.title_w, g_bar.L.top, g_bar.L.h);
    if (g_msg[0] && now - g_msg_ms < 8000)
        fb_draw_text(fb, SCREEN_SAFE_LEFT + 8, SCREEN_SAFE_BOTTOM - MSG_H + 6, g_msg, COLOR_ORANGE, 1);
    tp_draw(fb, &g_pick);
    if (g_dlg.active) modal_dialog_draw(&g_dlg, fb);
    fb_swap(fb);
}

int main(int argc, char **argv)
{
    snprintf(g_data, sizeof g_data, "%s", arca_data_path(DEFAULT_DATA_SUB));
    snprintf(g_pdata, sizeof g_pdata, "%s", arca_pdata_path(DEFAULT_DATA_SUB));
    if (arca_profile_id()) (void)arca_mkdirs(g_pdata);   /* a profile starts without one: its lists are written here */
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc > 1) g_fb_dev = argv[1];
    if (argc > 2) g_touch_dev = argv[2];
    if (getenv("RETRO_DATA")) {
        if (strlen(getenv("RETRO_DATA")) < sizeof g_data) { set_path(g_data, sizeof g_data, getenv("RETRO_DATA")); set_path(g_pdata, sizeof g_pdata, getenv("RETRO_DATA")); }
        else fprintf(stderr, "retro_picker: RETRO_DATA too long, ignored\n");
    }
    if (getenv("RETRO_SHARED")) {
        if (strlen(getenv("RETRO_SHARED")) < sizeof g_shared) set_path(g_shared, sizeof g_shared, getenv("RETRO_SHARED"));
        else fprintf(stderr, "retro_picker: RETRO_SHARED too long, ignored\n");
    }
    if (getenv("RETRO_BIN")) {
        if (strlen(getenv("RETRO_BIN")) < sizeof g_bin) set_path(g_bin, sizeof g_bin, getenv("RETRO_BIN"));
        else fprintf(stderr, "retro_picker: RETRO_BIN too long, ignored\n");
    }

    int lock_fd = acquire_instance_lock("retro_picker");
    if (lock_fd < 0) { fprintf(stderr, "retro_picker: another instance is already running\n"); return 1; }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    hw_init();
    hw_set_backlight(100);

    Dev dev;
    memset(&dev, 0, sizeof dev);
    if (dev_open(&dev) < 0) { fprintf(stderr, "retro_picker: cannot open framebuffer %s\n", g_fb_dev); return 1; }
    loading_frame(&dev);

    top_bar_init(&g_bar, true, false);
    g_bar.title_color = COLOR_WHITE;
    g_bar.title_cut = true;
    LvSource gs = { game_count, game_row, NULL };
    lv_init(&g_lv, gs, (UiRect){ 0, 0, 0, 0 }, ROW_H);
    g_lv.tap2_any = true;
    TpSource ps = { pick_count, pick_name, NULL };
    tp_init(&g_pick, ps);

    load_systems();
    printf("retro_picker: %d system(s) from %s/systems and %s/systems\n", g_nsys, g_shared, g_data);
    char lp[260];
    list_path(lp, sizeof lp, "favourites");
    rl_load(&g_fav, lp);
    list_path(lp, sizeof lp, "recent");
    rl_load(&g_recent, lp);
    list_path(lp, sizeof lp, "hidden");
    rl_load(&g_hidden, lp);
    /* A home-grid shortcut (common/shortcut.h): `retro_picker <fb> <touch> --play <system id> <content>` starts that
     * system's configured core on that file, then exits, which returns to the launcher's grid. */
    if (argc > 5 && !strcmp(argv[3], "--play")) {
        int si = -1;
        for (int k = 0; k < g_nsys; k++) if (!strcmp(g_sys[k].id, argv[4])) si = k;
        if (si < 0 || strlen(argv[5]) >= sizeof(((Game *)0)->file)) {
            fprintf(stderr, "retro_picker: --play: system %s is not installed or the path is too long\n", argv[4]);
            dev_close(&dev);
            return 1;
        }
        Game pg;
        memset(&pg, 0, sizeof pg);
        pg.sys = si;
        copy_str(pg.file, sizeof pg.file, argv[5]);
        copy_str(pg.title, sizeof pg.title, argv[5]);
        record_recent(&pg);
        run_game(&dev, &g_sys[si], &pg);
        dev_close(&dev);
        return 0;
    }
    build_views();
    g_view = load_view();
    build_view(g_view);
    lv_reset(&g_lv);
    layout();

    bool redraw = true, swallow_touch = false;
    bool key_armed = false, lp_on = false;      /* a launch key, a finger: held toward LONG_PRESS_MS */
    uint32_t key_ms = 0, lp_ms = 0;
    int lp_x = 0, lp_y = 0;
    uint32_t cooldown_until = 0;
    InputState in;
    memset(&in, 0, sizeof in);

    while (g_running) {
        uint32_t now = get_time_ms();

        touch_poll(&dev.touch);
        TouchState ts = touch_get_state(&dev.touch);
        gamepad_poll(&dev.gp, &in, 0, 0, false);
        gamepad_tick(&dev.gp, now);
        const ButtonState *bt = in.buttons;

        if (now < cooldown_until) { usleep(16000); continue; }

        /* The mouse: motion moves the arrow, a left click becomes this frame's
         * touch at it (pointer.h), so everything below takes it as a tap. */
        {
            bool nav = bt[BTN_ID_UP].pressed   || bt[BTN_ID_DOWN].pressed  ||
                       bt[BTN_ID_LEFT].pressed || bt[BTN_ID_RIGHT].pressed ||
                       bt[BTN_ID_JUMP].pressed || bt[BTN_ID_ACTION].pressed ||
                       bt[BTN_ID_BACK].pressed || bt[BTN_ID_PAUSE].pressed;
            pointer_update(&dev.ptr, &in, ts.pressed, nav, &ts);
            bool was_edge = g_lv_edge;
            if (ts.pressed) g_lv_edge = false;
            else if (nav || bt[BTN_ID_PGUP].pressed || bt[BTN_ID_PGDN].pressed || bt[BTN_ID_HOME].pressed || bt[BTN_ID_END].pressed) g_lv_edge = true;
            if (g_lv_edge != was_edge) redraw = true;
        }

        if (top_bar_tick(&g_bar, now)) redraw = true;

        bool had_dlg = g_dlg.active;
        bool was_up = g_pick.up, open = false, quit = false, edit = false, add_now = false;
        int  want_view = -1, fav_row = -1;

        /* Typed keys (gamepad_text_entry is on): printable ones extend the search, Backspace
         * trims it (and then is not a Back), Esc / Start clear it before they mean Back. */
        bool bs_eaten = false, esc_clear = false, typed = false;
        {
            GamepadKeyEv ke[GAMEPAD_KEYQ_MAX];
            int nk = gamepad_take_keys(&dev.gp, ke, GAMEPAD_KEYQ_MAX);
            for (int k = 0; k < nk && !was_up && !had_dlg; k++) {
                size_t ql = strlen(g_query);
                if (ke[k].code == KEY_BACKSPACE) {
                    if (ql) { g_query[ql - 1] = 0; bs_eaten = typed = true; }
                    continue;
                }
                TermKeyOut o = term_keymap(ke[k].code, ke[k].shift ? TMOD_SHIFT : 0, ke[k].caps);
                if (o.kind == TK_CHAR && o.ch >= 0x20 && o.ch <= 0x7e && ql < SEARCH_MAX) {
                    g_query[ql] = (char)o.ch; g_query[ql + 1] = 0; typed = true;
                }
            }
            if (!was_up && !had_dlg && bt[BTN_ID_PAUSE].pressed && g_query[0]) { g_query[0] = 0; esc_clear = typed = true; }
            if (typed) { query_changed(); redraw = true; }
        }
        bool go_back = (bt[BTN_ID_BACK].pressed && !bs_eaten) || bt[BTN_ID_CANCEL].pressed ||
                       (bt[BTN_ID_PAUSE].pressed && !esc_clear);
        if (had_dlg) go_back = false;           /* Back / Start answer the dialog */
        lv_focus_look(&g_lv, g_sfocus == 0, g_lv_edge);

        if (had_dlg) {
            /* The dialog owns every input; the tap or key that answers it acts on nothing below. */
            int a = modal_dialog_input(&g_dlg, &in, g_dlg_kind == DLG_CLEAR ? 1 : g_dlg_kind == DLG_UNZIP ? 0 : 3);
            if (!ts.pressed && !ts.held && !ts.released) g_dlg_touch = true;
            if (a < 0) a = modal_dialog_update(&g_dlg, ts.x, ts.y, g_dlg_touch && (ts.pressed || ts.held), now);
            if (a >= 0) {
                swallow_touch = ts.pressed || ts.held || ts.released;
                dialog_answered(&dev, a);
            }
            key_armed = lp_on = false;
            redraw = true;
        } else
        if (was_up) {
            /* The drop-down owns every input (Back / Start close it). */
            TpEvent ev = tp_input(&g_pick, &ts, &in, now);
            if (ev != TP_NONE || ts.pressed || ts.released || ts.held ||
                bt[BTN_ID_UP].pressed || bt[BTN_ID_DOWN].pressed || bt[BTN_ID_JUMP].pressed || bt[BTN_ID_ACTION].pressed)
                redraw = true;
            if (ev == TP_PICKED) {
                int v = tp_take(&g_pick);
                if (v >= 0 && v < g_nviews) want_view = v;
            }
            if (ev == TP_PICKED || ev == TP_CLOSED) swallow_touch = ts.held || ts.released;   /* the finger that closed it acts on nothing below */
            g_bar.press = TB_NONE;
        } else {
            TouchState tz;
            memset(&tz, 0, sizeof tz);
            const TouchState *lts = &ts;
            if (swallow_touch) {
                if (!ts.held && !ts.released) swallow_touch = false;
                else lts = &tz;
            }
            if (lts == &ts) {
                TbHit bar_hit = top_bar_touch(&g_bar, &ts);
                static int s_press;                 /* search_hit() at the press, acted on at the release */
                if (ts.pressed) { s_press = search_hit(ts.x, ts.y); if (s_press) g_sfocus = 0; }
                static bool s_add;
                bool on_add = add_shown() && ts.x >= g_ar.x && ts.x < g_ar.x + g_ar.w && ts.y >= g_ar.y && ts.y < g_ar.y + g_ar.h;
                if (ts.pressed) s_add = on_add;
                if (ts.released) { if (s_add && on_add && g_nsys) add_now = true; s_add = false; }
                if (ts.released) {
                    if (bar_hit == TB_BACK) quit = true;
                    int sh = search_hit(ts.x, ts.y);
                    if (!quit && s_press && s_press == sh) {
                        if (sh == 2) { g_query[0] = 0; query_changed(); redraw = true; }
                        else edit = true;
                    }
                    s_press = 0;
                }
                if (g_nsys && !quit) {
                    InputState nokeys;
                    memset(&nokeys, 0, sizeof nokeys);
                    TpExt te = pick_ext();
                    g_pick.sel = g_view;
                    if (tp_head_input(&g_pick, head_rect(), &te, &ts, &nokeys) == TP_OPENED) {
                        open_pick();
                        redraw = true;
                    }
                }
            }
            if (!go_back && !quit && !g_pick.up && !edit) {
                if (g_sfocus == 1 && bt[BTN_ID_UP].pressed) {
                    /* Up on the search field: the header drop-down */
                    if (g_nsys) open_pick();
                    key_armed = lp_on = false;
                    redraw = true;
                } else if (g_sfocus == 0 && bt[BTN_ID_UP].pressed && g_lv.cursor <= 0) {
                    /* Up on the first row: the search field */
                    g_sfocus = 1;
                    key_armed = lp_on = false;
                    redraw = true;
                } else if (g_sfocus) {
                    if (g_nsys && bt[BTN_ID_NEXT].pressed)
                        want_view = (g_view + ((bt[BTN_ID_RUN].held && !bt[BTN_ID_CANCEL].held) ? -1 : 1) + g_nviews) % g_nviews;
                    if (g_nsys && bt[BTN_ID_PREV].pressed) want_view = (g_view - 1 + g_nviews) % g_nviews;
                    if (bt[BTN_ID_DOWN].pressed) { g_sfocus = 0; redraw = true; }
                    if (bt[BTN_ID_LEFT].pressed && g_sfocus == 2) { g_sfocus = 1; redraw = true; }
                    if (bt[BTN_ID_LEFT].pressed && g_sfocus == 3) { g_sfocus = 1; redraw = true; }
                    if (bt[BTN_ID_RIGHT].pressed && ((g_sfocus == 1 && !g_query[0]) || g_sfocus == 2) && g_nsys && add_shown()) { g_sfocus = 3; redraw = true; }
                    if (bt[BTN_ID_RIGHT].pressed && g_sfocus == 1 && g_query[0]) { g_sfocus = 2; redraw = true; }
                    if (bt[BTN_ID_JUMP].pressed || bt[BTN_ID_ACTION].pressed) {
                        if (g_sfocus == 3) { if (g_nsys) add_now = true; }
                        else if (g_sfocus == 2) { g_query[0] = 0; query_changed(); }
                        else edit = true;
                        redraw = true;
                    }
                    key_armed = lp_on = false;
                } else {
                    int step = 0;
                    if (g_nsys && bt[BTN_ID_NEXT].pressed)
                        step = (bt[BTN_ID_RUN].held && !bt[BTN_ID_CANCEL].held) ? -1 : 1;   /* Tab / RB next, Shift+Tab previous */
                    if (g_nsys && bt[BTN_ID_PREV].pressed) step = -1;
                    if (step) want_view = (g_view + step + g_nviews) % g_nviews;
                    if (bt[BTN_ID_LEFT].pressed)  { lv_key(&g_lv, LV_KEY_PGUP); redraw = true; }
                    if (bt[BTN_ID_RIGHT].pressed) { lv_key(&g_lv, LV_KEY_PGDN); redraw = true; }
                    LvEvent ev = lv_input(&g_lv, lts, &in, now);
                    if (ev != LV_EV_NONE) redraw = true;

                    /* A launch key launches on release; held LONG_PRESS_MS it toggles the favourite. */
                    bool kdown = bt[BTN_ID_JUMP].pressed || bt[BTN_ID_ACTION].pressed;
                    bool kheld = bt[BTN_ID_JUMP].held || bt[BTN_ID_ACTION].held;
                    if (kdown) { key_armed = true; key_ms = now; }
                    else if (key_armed && kheld && now - key_ms >= LONG_PRESS_MS) { key_armed = false; fav_row = g_lv.cursor; }
                    else if (key_armed && !kheld) { key_armed = false; open = true; }
                    if (ev == LV_EV_ACTIVATE && !kdown && !key_armed) open = true;   /* the second tap on the selected row (the first only selects; the list's ACTIVATE on Enter is the key's) */

                    /* A finger (or mouse button) still on a row for LONG_PRESS_MS toggles it; its release then taps nothing. */
                    UiRect r = g_lv.rect;
                    if (lts->pressed && lts->x >= r.x && lts->x < r.x + r.w && lts->y >= r.y && lts->y < r.y + r.h) {
                        lp_on = true; lp_ms = now; lp_x = lts->x; lp_y = lts->y;
                    } else if (lp_on && (!lts->held || abs(lts->x - lp_x) > LV_DRAG_DEADZONE ||
                                         abs(lts->y - lp_y) > LV_DRAG_DEADZONE)) {
                        lp_on = false;
                    } else if (lp_on && now - lp_ms >= LONG_PRESS_MS) {
                        lp_on = false;
                        int row = lv_hit_row(g_lv.top, lp_y - (r.y + LV_BORDER), g_lv.row_h,
                                             lv_visible_rows(&g_lv), g_lv.count);
                        if (row >= 0) { fav_row = row; g_lv.swallow_tap = true; }
                    }
                }
            }
        }
        if (lv_needs_frames(&g_lv) || go_back) redraw = true;

        if ((go_back && !was_up) || quit) break;      /* with the drop-down open, Back only closed it */
        if (want_view >= 0 && want_view != g_view) {
            set_view(&dev, want_view);
            redraw = true;
        } else if (add_now) {
            AddSys as[MAX_SYSTEMS];
            for (int i = 0; i < g_nsys; i++) {
                memset(&as[i], 0, sizeof as[i]);
                copy_str(as[i].id, sizeof as[i].id, g_sys[i].id);
                copy_str(as[i].name, sizeof as[i].name, g_sys[i].name);
                copy_str(as[i].exts, sizeof as[i].exts, g_sys[i].exts);
                copy_str(as[i].roms, sizeof as[i].roms, g_sys[i].roms);
            }
            int pre = g_views[g_view].kind == VK_SYS ? g_views[g_view].sys : -1;
            char am[80];
            int added = retro_add_run(&dev.fb, &dev.touch, &dev.gp, &dev.ptr, as, g_nsys, pre, am, sizeof am);
            memset(&in, 0, sizeof in);
            pointer_drain(&dev.ptr);
            touch_drain_events(&dev.touch);
            cooldown_until = get_time_ms() + RETURN_COOLDOWN_MS;
            g_bar.press = TB_NONE;
            key_armed = lp_on = false;
            top_bar_info_invalidate(&g_bar);
            if (added > 0) { g_force_rebuild = true; lists_changed(&dev, g_lv.cursor); }
            if (am[0]) { snprintf(g_msg, sizeof g_msg, "%s", am); g_msg_ms = get_time_ms(); }
            redraw = true;
        } else if (edit) {
            edit_query(&dev);
            memset(&in, 0, sizeof in);
            cooldown_until = get_time_ms() + RETURN_COOLDOWN_MS;
            g_bar.press = TB_NONE;
            key_armed = lp_on = false;
            top_bar_info_invalidate(&g_bar);
            redraw = true;
        } else if (!g_dlg.active && fav_row >= 0 && fav_row < g_ngames) {
            open_row_menu(fav_row);
            redraw = true;
        } else if (open && g_lv.count > 0) {
            int i = g_lv.cursor;
            if (i >= 0 && i < g_ngames && g_games[i].unpack) {
                open_unzip_note(&g_games[i]);          /* never started, never recorded */
                memset(&in, 0, sizeof in);
                redraw = true;
            } else if (i >= 0 && i < g_ngames) {
                record_recent(&g_games[i]);
                run_game(&dev, &g_sys[g_games[i].sys], &g_games[i]);
                memset(&in, 0, sizeof in);
                pointer_drain(&dev.ptr);      /* the click that launched it must not replay */
                cooldown_until = get_time_ms() + RETURN_COOLDOWN_MS;
                g_bar.press = TB_NONE;
                key_armed = lp_on = false;
                top_bar_info_invalidate(&g_bar);
                lists_changed(&dev, i);       /* Recent may be new, or reordered */
            }
            redraw = true;
        }

        static uint32_t last_draw;
        if (now - last_draw > 1000) redraw = true;      /* something else may have taken the panel */
        lv_focus_look(&g_lv, g_sfocus == 0, g_lv_edge);   /* a focus move above (search field <-> list) shows this frame */
        if (redraw) {
            last_draw = now;
            draw_screen(&dev, now);
            pointer_invalidate(&dev.ptr);   /* the frame lacks the arrow */
            redraw = false;
        }
        bool moved = pointer_paint(&dev.ptr, &dev.fb);   /* the arrow alone, a moving mouse keeps the active rate */
        usleep(moved || lv_needs_frames(&g_lv) || g_pick.up ? 8000 : 16000);
    }

    free_games();
    lv_free(&g_lv);
    tp_free(&g_pick);
    hw_leds_off();
    hw_reload_config();
    hw_set_backlight(100);
    dev_close(&dev);
    return 0;
}
