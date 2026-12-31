/*
 * file_manager — a two-pane, Norton-Commander-style file manager.
 *
 * Two ListViews (common/list_view.c) side by side, each in a header-labelled
 * frame; an action bar underneath works on the marked rows of the active pane
 * (or the cursor row) into the other pane's folder.  Browsing is confined to
 * a few ROOTS: MY FILES (the profile's own data folder; Simple mode shows only this) and
 * every mounted USB stick (mounted by /usr/sbin/arca-storage); Expert adds SHARED, GAMES, AUDIO and SYSTEM.  The logic that
 * has no screen in it lives in fm_core.c, under a host test.
 *
 * Copy, move and delete are an FmJob advanced from the main loop in small
 * steps (a time budget per frame), behind a progress dialog with CANCEL; there
 * is no thread, so the UI, the pad and the touch panel stay live while a stick
 * is written.
 *
 * EXPERT mode (button, F4, or the bar by pad) is the deeper manager: a SYSTEM root over "/", absolute
 * paths, folder links you can enter, permissions in the rows; system folders stay protected.
 *
 * Input: touch (tap a row, tap the cursor row again to open it, drag to
 * scroll, tap a header to switch pane or open the root list), keyboard (Space or Insert mark, Shift+arrows mark a range, Ctrl+click toggles, Shift+click marks to the click; Tab,
 * arrows, Enter, Backspace, F2-F10, Insert, Delete, PgUp/PgDn/Home/End,
 * keypad + and -), pad (D-pad, A activate, X or Space-key mark the cursor row and step down,
 * Esc / B / Start leave at once, Backspace / Select go up a folder (or leave at a non-folder pane; the back arrow always exits), LB/RB switch pane, no Y
 * mapping).  Enter opens; Space never opens.  gamepad.c turns a keyboard into nine abstract buttons and has
 * no function keys, so the function keys are read from the keyboard nodes
 * here, the way terminal.c reads its keys.
 */
#include "../common/framebuffer.h"
#include "../common/touch_input.h"
#include "../common/hardware.h"
#include "../common/common.h"
#include "../common/focus_ring.h"
#include "../common/gamepad.h"
#include "../common/keyboard.h"
#include "../common/config.h"
#include "../common/list_view.h"
#include "../common/pointer.h"
#include "../common/top_bar.h"
#include "../common/ui_zone.h"
#include "../common/ui_flow.h"
#include "../common/usb_watch.h"
#include "../common/usb_roots.h"
#include "../common/priv_client.h"
#include "../common/priv_ui.h"
#include "../common/pin_gate.h"
#include "fm_core.h"
#include "fm_unpack.h"

#include <errno.h>
#include <dirent.h>
#include <time.h>
#include <fcntl.h>
#include <linux/loop.h>
#include <linux/input.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../common/arca_user.h"
#include "../common/cad_chord.h"

#define WINCUE          "/opt/games/wincue"         /* native_apps/build-and-deploy.sh builds it from windows_apps/wincue.c */
#define CD_MP           "/media/cd0"                /* the one mounted CD image */
#define CD_CACHE        arca_data_path("winecellar/cdcache")   /* a call (common/arca_user.h); windows_apps/wincd.sh cooks into the same directory */
#define DATA_DIR        arca_data_path("")   /* the account's shared data directory (Expert: SHARED) */
#define MYFILES_DIR     arca_pdata_path("")  /* the profile's own data directory (MY FILES) */
#define GAMES_DIR       arca_data_path("games")     /* where scummvm-arca/README.md tells users to put game folders */
#define AUDIO_DIR       "/opt/sound"                /* the effect clips and music beds (native_apps/build-and-deploy.sh) */
#define SYSTEM_DIR      "/"                         /* the expert-mode root: the whole filesystem */

#define ROW_H      40
#define HDR_H      26
#define BTN_H      38
#define GAP        4
#define STATUS_H   14
#define JOB_BUDGET_MS 12     /* of work per frame while a job runs */

#define COLOR_BG        RGB(20, 20, 30)
#define COLOR_HDR       RGB(34, 34, 50)
#define COLOR_HDR_ON    RGB(40, 70, 120)
#define COLOR_BTN       RGB(55, 65, 95)

static volatile bool running = true;
static void signal_handler(int sig) { (void)sig; running = false; }

/* ── roots ───────────────────────────────────────────────────────────────── */

typedef struct {
    char label[64];
    char path[128];
    char detail[24];     /* free space, shown right-aligned in the picker */
    char note[96];       /* what a dimmed row says when opened */
    bool usb;
    bool cd;             /* the mounted CD image (CD_MP): ejected like a stick, never written */
    bool dim;
} Root;

#define MAX_ROOTS 16
static Root roots[MAX_ROOTS];
static int  n_roots;
static bool have_helper;
static unsigned usb_sig;       /* usb_disk_sig() when the roots were last built */
static char     cd_label[64];  /* the image mounted on CD_MP, by this run */
static bool     cd_ours;       /* this run mounted it: unmount on leaving */
static bool cd_is_mounted(void);

/* Expert mode: the deeper, ordinary file manager (a SYSTEM root over "/",
 * absolute paths, enterable folder links, permissions in the rows).  Always off at start
 * (never saved); turning it on asks the admin password, kept in memory until Expert ends. */
static bool   expert;
static char   expert_pw[80];   /* the verified admin password as a helper frame ("<pw>\n"); empty in Simple mode */
static Config cfg;

static Root *root_add(const char *label, const char *path, bool usb, bool dim, const char *note) {
    if (n_roots >= MAX_ROOTS) return NULL;
    Root *r = &roots[n_roots++];
    memset(r, 0, sizeof *r);
    snprintf(r->label, sizeof r->label, "%s", label);
    snprintf(r->path, sizeof r->path, "%s", path ? path : "");
    snprintf(r->note, sizeof r->note, "%s", note ? note : "");
    r->usb = usb;
    r->dim = dim;
    long long fr;
    if (!dim && path && fm_space(path, &fr, NULL)) {
        char sz[16];
        fm_format_size(fr, sz, sizeof sz);
        snprintf(r->detail, sizeof r->detail, "%s FREE", sz);
    }
    return r;
}

static bool is_dir_path(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

/* Run `arca-storage <mount|eject> [arg]` through the privileged helper (verbs usb-mount, usb-eject: open
 * class, no password) and parse its stdout.  -1: the helper could not be run. */
static int run_storage(const char *verb, const char *arg, FmStLine *out, int max) {
    const char *av[4];
    int ac = 0;
    av[ac++] = !strcmp(verb, "eject") ? "usb-eject" : "usb-mount";
    if (arg) av[ac++] = arg;
    av[ac] = NULL;
    static char buf[4096];
    int rc = priv_run(av, NULL, 0, NULL, buf, sizeof buf);
    if (rc < 0) return -1;
    int n = 0;
    for (char *p = buf; *p && n < max;) {
        char *e = strchr(p, '\n');
        if (e) *e = '\0';
        FmStLine l = fm_parse_storage_line(p);
        if (l.kind != FM_ST_NONE) out[n++] = l;
        if (!e) break;
        p = e + 1;
    }
    return n;
}

/* Rebuild the root list; mounts any stick that is plugged in and not yet mounted. */
static int refresh_roots(void) {
    usb_sig = usb_disk_sig();          /* before the mount: a node arriving during it is seen next */
    n_roots = 0;
    FmRootKind fixed[8];
    int nf = fm_fixed_roots(expert, fixed, 8);       /* Simple: MY FILES only; Expert adds the shared folders and "/" */
    for (int i = 0; i < nf; i++) {
        switch (fixed[i]) {
        case FM_ROOT_MYFILES:
            if (!is_dir_path(MYFILES_DIR)) (void)arca_mkdirs(MYFILES_DIR);
            if (is_dir_path(MYFILES_DIR)) root_add("MY FILES", MYFILES_DIR, false, false, NULL);
            break;
        case FM_ROOT_SHARED:
            if (is_dir_path(DATA_DIR)) root_add("SHARED", DATA_DIR, false, false, NULL);
            break;
        case FM_ROOT_GAMES:
            if (!is_dir_path(GAMES_DIR)) (void)arca_mkdirs(GAMES_DIR);
            if (is_dir_path(GAMES_DIR)) root_add("GAMES", GAMES_DIR, false, false, NULL);
            break;
        case FM_ROOT_AUDIO:
            if (is_dir_path(AUDIO_DIR)) root_add("AUDIO", AUDIO_DIR, false, false, NULL);
            break;
        case FM_ROOT_SYSTEM:
            root_add("SYSTEM", SYSTEM_DIR, false, false, NULL);
            break;
        }
    }

    FmStLine lines[16];
    static char vbuf[4096];
    UsbRoot ur[USB_ROOTS_MAX];
    int nu = usb_roots_scan(ur, USB_ROOTS_MAX, vbuf, sizeof vbuf, &have_helper);
    int n = 0;
    for (int i = 0; i < nu && n < 16; i++) {          /* the mounted sticks: /proc/mounts, once each */
        memset(&lines[n], 0, sizeof lines[n]);
        lines[n].kind = FM_ST_ALREADY;
        snprintf(lines[n].mp, sizeof lines[n].mp, "%.31s", ur[i].path);
        n++;
    }
    for (char *p = vbuf; *p && n < 16;) {              /* the ones that could not be: the verb's UNSUPPORTED / FAILED lines */
        char *e = strchr(p, '\n');
        if (e) *e = '\0';
        FmStLine l = fm_parse_storage_line(p);
        if (l.kind == FM_ST_UNSUPPORTED || l.kind == FM_ST_FAILED) lines[n++] = l;
        if (!e) break;
        p = e + 1;
    }
    int sticks = 0;
    for (int i = 0; i < n; i++) {
        char label[64], note[96];
        FmStLine *l = &lines[i];
        switch (l->kind) {
        case FM_ST_MOUNTED:
        case FM_ST_ALREADY:
            snprintf(label, sizeof label, "USB %s", fm_base(l->mp));
            root_add(label, l->mp, true, false, NULL);
            sticks++;
            break;
        case FM_ST_UNSUPPORTED:
            snprintf(label, sizeof label, "USB (%s: not supported)",
                     strcmp(l->extra, "unknown") ? l->extra : "unknown format");
            snprintf(note, sizeof note, "%s IS NOT SUPPORTED. FORMAT THE STICK AS FAT32.", l->extra);
            root_add(label, "", true, true, note);
            break;
        case FM_ST_FAILED:
            snprintf(label, sizeof label, "USB (cannot be read)");
            snprintf(note, sizeof note, "%.80s", l->extra);
            root_add(label, "", true, true, note);
            break;
        default: break;
        }
    }
    if (cd_is_mounted()) {
        char label[72];
        snprintf(label, sizeof label, "CD %s", cd_label[0] ? cd_label : "IMAGE");
        Root *r = root_add(label, CD_MP, false, false, NULL);
        if (r) r->cd = true;
    }
    return sticks;
}

/* ── panes ───────────────────────────────────────────────────────────────── */

typedef enum { PM_DIR, PM_ROOTS } PaneMode;

typedef struct {
    ListView lv;
    PaneMode mode;
    char     root[FM_PATH_MAX];
    char     root_label[64];
    bool     root_usb;
    bool     root_cd;
    char     path[FM_PATH_MAX];
    FmDir    dir;
    bool     has_up;
    FmSort   sort;
    char     free_txt[24];
    char     detail[64];       /* the row being drawn */
    UiRect   hdr;
} Pane;

static const char *g_fb_path = "/dev/fb0", *g_touch_path = "/dev/input/touchscreen0";   /* for the program OPEN starts */
static Pane P[2];
static int  act;               /* the active pane */

static int pane_count(void *ctx) {
    Pane *p = ctx;
    return p->mode == PM_ROOTS ? n_roots : (p->has_up ? 1 : 0) + p->dir.n;
}

static FmEntry *entry_at(Pane *p, int row) {
    if (p->mode != PM_DIR) return NULL;
    int i = row - (p->has_up ? 1 : 0);
    return (i >= 0 && i < p->dir.n) ? &p->dir.e[i] : NULL;
}

/* The expert row detail, cut to what the row can spare.  fm_entry_detail_long
 * is "-rw-r--r-- 12.3K 2026-10-18 14:08" (33 characters, 6 px each at scale 1);
 * a half-width pane leaves the name only about ten characters if the whole of
 * that is drawn, so the date and time go first, then the year, and the
 * permissions and size stay.  The budget is measured from the pane and the font
 * rather than assumed, so the portrait layout (panes stacked, full width) keeps
 * the date.  The full line is shown in the status line when a file is opened. */
#define EXPERT_NAME_MIN 10      /* characters of name worth keeping beside the detail */

static void expert_detail(const Pane *p, const FmEntry *e, char *out, size_t n) {
    char full[64], mode[16] = "", size[16] = "", date[16] = "", tm[16] = "";
    fm_entry_detail_long(e, full, sizeof full);
    sscanf(full, "%15s %15s %15s %15s", mode, size, date, tm);
    int isz = p->lv.row_h - 8;
    if (isz < 8) isz = 8;
    int budget = p->lv.rect.w - 2 * LV_BORDER - LV_BAR_W   /* the row, as list_view.c draws it */
               - (8 + isz + 8) - 8                         /* icon column and the right margin */
               - 10                                        /* gap between name and detail */
               - text_measure_width("MMMMMMMMMM", p->lv.scale) * EXPERT_NAME_MIN / 10;
    char c[4][64];
    snprintf(c[0], sizeof c[0], "%s", full);
    snprintf(c[1], sizeof c[1], "%s %s %s", mode, size, date);
    snprintf(c[2], sizeof c[2], "%s %s %s", mode, size, strlen(date) >= 10 ? date + 5 : date);
    snprintf(c[3], sizeof c[3], "%s %s", mode, size);
    int pick = 3;
    for (int i = 0; i < 4; i++)
        if (text_measure_width(c[i], p->lv.scale) <= budget) { pick = i; break; }
    if (n) snprintf(out, n, "%.*s", (int)(n - 1), c[pick]);   /* display text: cut to the caller's buffer */
}

static void pane_row(void *ctx, int i, LvRow *out) {
    Pane *p = ctx;
    if (p->mode == PM_ROOTS) {
        if (i < 0 || i >= n_roots) return;
        out->title = roots[i].label;
        out->detail = roots[i].detail;
        out->glyph = LV_GLYPH_FOLDER;
        if (roots[i].dim) out->flags |= LV_ROW_DIM;
        return;
    }
    if (p->has_up && i == 0) {
        out->title = "..";
        out->detail = strcmp(p->path, p->root) ? "" : "ROOTS";
        out->glyph = LV_GLYPH_UP;
        return;
    }
    FmEntry *e = entry_at(p, i);
    if (!e) return;
    out->title = e->name;
    if (expert) expert_detail(p, e, p->detail, sizeof p->detail);
    else        fm_entry_detail(e, p->detail, sizeof p->detail);
    out->detail = p->detail;
    /* In expert mode a link to a folder is a folder you can enter, not a dimmed dead end. */
    bool enterable = expert && e->type == FM_T_LINK && e->link_dir;
    out->glyph = (e->type == FM_T_DIR || enterable) ? LV_GLYPH_FOLDER : LV_GLYPH_FILE;
    if ((e->type == FM_T_LINK && !enterable) || e->type == FM_T_OTHER) out->flags |= LV_ROW_DIM;
}

/* ── the status line ─────────────────────────────────────────────────────── */

static char     status[128];
static uint32_t status_color;
static uint32_t status_ms;
static bool     status_dirty;

static void set_status(uint32_t color, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(status, sizeof status, fmt, ap);
    va_end(ap);
    status_color = color;
    status_ms = get_time_ms();
    status_dirty = true;
}

#define ST_OK    RGB(110, 230, 130)
#define ST_WARN  RGB(255, 190, 70)

/* ── pane navigation ─────────────────────────────────────────────────────── */

static void pane_open_roots(Pane *p) {
    char cur[FM_PATH_MAX];
    snprintf(cur, sizeof cur, "%s", p->root);
    p->mode = PM_ROOTS;
    p->has_up = false;
    fm_dir_free(&p->dir);
    p->free_txt[0] = '\0';
    lv_reset(&p->lv);
    for (int i = 0; i < n_roots; i++)
        if (cur[0] && !strcmp(roots[i].path, cur)) { lv_move_to(&p->lv, i); break; }
}

/* Simple mode drops ssh/ from the account data folder (reached only if MY FILES falls back to it) (the unit's SSH keys, not the user's files); expert shows it.
 * A mode toggle reloads every pane, so it reappears without a rescan. */
static void hide_simple(Pane *p) {
    if (expert || strcmp(p->path, DATA_DIR)) return;
    int i = fm_dir_find(&p->dir, "ssh");
    if (i < 0) return;
    free(p->dir.e[i].name);
    memmove(&p->dir.e[i], &p->dir.e[i + 1], (size_t)(p->dir.n - i - 1) * sizeof p->dir.e[0]);
    p->dir.n--;
}

/* Read p->path.  On failure step to the parent (or the root list) with a message. */
static void pane_load(Pane *p, const char *select_name, int fallback_cursor) {
    for (;;) {
        FmDir d;
        int rc = fm_dir_read(p->path, p->sort, &d);
        if (rc == 0) {
            fm_dir_free(&p->dir);
            p->dir = d;
            hide_simple(p);
            break;
        }
        set_status(ST_WARN, "CANNOT OPEN %.60s: %s", fm_base(p->path), strerror(-rc));
        if (!strcmp(p->path, p->root) || !fm_path_parent(p->path, p->path, sizeof p->path) ||
            !fm_path_within(p->root, p->path)) {
            pane_open_roots(p);
            return;
        }
    }
    p->mode = PM_DIR;
    p->has_up = true;
    if (p->dir.truncated)       /* the header keeps saying so; this is the moment it happens */
        set_status(ST_WARN, "FIRST %d SHOWN - THE FOLDER HAS MORE", p->dir.n);
    long long fr = 0;
    if (fm_space(p->path, &fr, NULL)) {
        char sz[16];
        fm_format_size(fr, sz, sizeof sz);
        snprintf(p->free_txt, sizeof p->free_txt, "%s FREE", sz);
    } else {
        p->free_txt[0] = '\0';
    }
    lv_reset(&p->lv);
    int idx = select_name ? fm_dir_find(&p->dir, select_name) : -1;
    if (idx >= 0) lv_move_to(&p->lv, idx + 1);
    else if (fallback_cursor > 0) lv_move_to(&p->lv, fallback_cursor < p->lv.count ? fallback_cursor : p->lv.count - 1);
}

static void pane_reload(Pane *p) {
    if (p->mode != PM_DIR) return;
    char keep[FM_NAME_MAX] = "";
    FmEntry *e = entry_at(p, p->lv.cursor);
    if (e) snprintf(keep, sizeof keep, "%s", e->name);
    pane_load(p, keep[0] ? keep : NULL, p->lv.cursor);
}

static void pane_set_root(Pane *p, int idx) {
    const Root *r = &roots[idx];
    snprintf(p->root, sizeof p->root, "%s", r->path);
    snprintf(p->root_label, sizeof p->root_label, "%s", r->label);
    p->root_usb = r->usb;
    p->root_cd = r->cd;
    snprintf(p->path, sizeof p->path, "%s", r->path);
}

static void pane_enter_root(Pane *p, int idx) {
    pane_set_root(p, idx);
    pane_load(p, NULL, 0);
}

static void pane_up(Pane *p) {
    if (p->mode != PM_DIR) return;
    if (!strcmp(p->path, p->root)) { pane_open_roots(p); return; }
    char came[FM_NAME_MAX];
    snprintf(came, sizeof came, "%s", fm_base(p->path));
    char parent[FM_PATH_MAX];
    if (!fm_path_parent(p->path, parent, sizeof parent) || !fm_path_within(p->root, parent)) {
        pane_open_roots(p);
        return;
    }
    snprintf(p->path, sizeof p->path, "%s", parent);
    pane_load(p, came, 0);
}

static void pane_descend(Pane *p, const char *name) {
    char child[FM_PATH_MAX];
    if (!fm_path_join(p->path, name, child, sizeof child) || !fm_path_within(p->root, child) ||
        (!expert && !fm_root_contains_real(p->root, child))) {     /* Simple mode: a link cannot lead out of the root */
        set_status(ST_WARN, "CANNOT OPEN THAT");
        return;
    }
    snprintf(p->path, sizeof p->path, "%s", child);
    pane_load(p, NULL, 0);        /* an unreadable folder falls back to its parent, with a message */
}

/* Expert mode: open a link to a folder.  The target is resolved to a canonical
 * path first, so ".." from inside it goes to the target's real parent.  A target
 * inside the pane's root is entered there; any other target (a stick's link out
 * to /etc, say) switches the pane to the SYSTEM root, because the root is what
 * confines the pane and a path outside it would be refused everywhere else. */
static void pane_follow_link(Pane *p, const char *name) {
    char lnk[FM_PATH_MAX], tgt[FM_PATH_MAX];
    if (!fm_path_join(p->path, name, lnk, sizeof lnk)) { set_status(ST_WARN, "CANNOT OPEN THAT"); return; }
    int rc = fm_link_dir_target(lnk, tgt, sizeof tgt);
    if (rc < 0) { set_status(ST_WARN, "CANNOT FOLLOW LINK: %s", strerror(-rc)); return; }
    if (!fm_path_within(p->root, tgt)) {
        int sys = -1;
        for (int i = 0; i < n_roots; i++)
            if (!strcmp(roots[i].path, SYSTEM_DIR)) { sys = i; break; }
        if (sys < 0) { set_status(ST_WARN, "CANNOT OPEN THAT"); return; }
        pane_set_root(p, sys);
    }
    snprintf(p->path, sizeof p->path, "%s", tgt);
    pane_load(p, NULL, 0);
}

/* ── OPEN: a text file in nano (in the terminal), a picture in frame ─────── */

/* ── Root edit: nano on a private copy, written back by the privileged helper (the sudoedit way) ───────── */

static Framebuffer    *g_fb;       /* tentative definitions: the owners are further down */
static TouchInput     *g_touch;
static GamepadManager *g_gp;

static char  edit_tmp[64];                       /* the private copy; empty when no root edit is pending */
static char  edit_target[FM_PATH_MAX];           /* the real file the copy goes back to */
static char  edit_orig[FM_ROOT_EDIT_MAX];
static char  edit_cur[FM_ROOT_EDIT_MAX + 1];
static ssize_t edit_orig_n;

static void wipe_buf(void *p, size_t n) { volatile char *v = p; for (size_t i = 0; i < n; i++) v[i] = 0; }

/* Copies `path` to a fresh 0600 file.  False (status set) when it cannot be read. */
static bool root_edit_prepare(const char *path_in) {
    char resolved[FM_PATH_MAX];
    int rr = fm_resolve_file(path_in, resolved, sizeof resolved);
    if (rr < 0) { set_status(ST_WARN, "CANNOT READ %.50s: %s", fm_base(path_in), strerror(-rr)); return false; }
    const char *path = resolved;
    int in = open(path, O_RDONLY | O_NOFOLLOW);
    if (in < 0) { set_status(ST_WARN, "CANNOT READ %.50s: %s", fm_base(path), strerror(errno)); return false; }
    ssize_t n = 0, r;
    while (n < (ssize_t)sizeof edit_orig && (r = read(in, edit_orig + n, sizeof edit_orig - (size_t)n)) > 0) n += r;
    close(in);
    snprintf(edit_tmp, sizeof edit_tmp, "/tmp/files-edit-XXXXXX");
    int out = mkstemp(edit_tmp);
    if (out < 0) { edit_tmp[0] = '\0'; set_status(ST_WARN, "CANNOT MAKE A PRIVATE COPY"); return false; }
    fchmod(out, 0600);
    ssize_t w = 0;
    while (w < n) { ssize_t k = write(out, edit_orig + w, (size_t)(n - w)); if (k <= 0) break; w += k; }
    close(out);
    if (w != n) { unlink(edit_tmp); edit_tmp[0] = '\0'; set_status(ST_WARN, "CANNOT MAKE A PRIVATE COPY"); return false; }
    edit_orig_n = n;
    snprintf(edit_target, sizeof edit_target, "%s", path);
    return true;
}

/* After nano returns: if the copy changed, hand it to `file-write` with the kept password; then delete it. */
static void root_edit_finish(void) {
    if (!edit_tmp[0]) return;
    bool keep_copy = false;
    int fd = open(edit_tmp, O_RDONLY | O_NOFOLLOW);
    ssize_t n = 0, r;
    if (fd >= 0) while (n < (ssize_t)sizeof edit_cur && (r = read(fd, edit_cur + n, sizeof edit_cur - (size_t)n)) > 0) n += r;
    if (fd < 0) set_status(ST_WARN, "CANNOT READ THE EDITED COPY");
    else if (n > FM_ROOT_EDIT_MAX) { keep_copy = true; set_status(ST_WARN, "NOT SAVED - copy kept in %.40s", edit_tmp); }
    else if (n == edit_orig_n && !memcmp(edit_cur, edit_orig, (size_t)n)) set_status(COLOR_WHITE, "NO CHANGES");
    else {
        lseek(fd, 0, SEEK_SET);
        const char *av[] = { "file-write", edit_target, NULL };
        PrivState s = priv_call_fds_pw(g_fb, g_touch, g_gp, av, fd, -1, expert_pw);
        if (s == PRIV_OK) set_status(ST_OK, "SAVED %.60s", fm_base(edit_target));
        else { keep_copy = true; set_status(ST_WARN, "NOT SAVED - copy kept in %.40s", edit_tmp); }
    }
    if (fd >= 0) close(fd);
    if (!keep_copy) unlink(edit_tmp);
    edit_tmp[0] = '\0';
    wipe_buf(edit_orig, sizeof edit_orig);
    wipe_buf(edit_cur, sizeof edit_cur);
}

static FmOpenCmd open_cmd;
static bool      open_pending;

/* Looks at the file and queues the command; the main loop runs it (it must give up the screen and the
 * touch panel first).  False when the entry is not a regular file, or when it is not opened.
 * Plain OPEN (force_edit false): a small text file goes to nano, read-only, and a picture goes to frame.
 * EDIT (force_edit true): any regular file goes to nano for writing; the name and content tests and the
 * picture branch are skipped. */
static bool open_file(Pane *p, const FmEntry *e, bool force_edit) {
    if (e->type != FM_T_FILE) return false;
    if (force_edit && !fm_edit_ok(e->type, e->name)) return false;
    char path[FM_PATH_MAX];
    if (!fm_path_join(p->path, e->name, path, sizeof path)) return false;
    bool image = !force_edit && fm_name_is_image(e->name);
    if (!force_edit && !image) {
        if (!fm_name_is_text(e->name)) return false;
        unsigned char buf[FM_SNIFF_BYTES];
        int fd = open(path, O_RDONLY | O_NOFOLLOW);
        if (fd < 0) return false;
        ssize_t n = read(fd, buf, sizeof buf);
        close(fd);
        if (n < 0 || !fm_sniff_text(buf, (size_t)n, e->size)) return false;
    }
    const char *media[MAX_ROOTS];
    int nm = 0;
    for (int i = 0; i < n_roots; i++) if (roots[i].usb) media[nm++] = roots[i].path;
    bool edit = force_edit || fm_open_editable(path, media, nm);
    if (!expert && !fm_root_contains_real(p->root, path)) return false;   /* Simple mode: a link cannot lead out of the root */
    const char *run_path = path;
    bool root_copy = false;
    if (edit && !image) {
        FmEditPlan pl = fm_edit_plan(path, expert, NULL);
        if (pl == FM_EDIT_TOO_BIG) { set_status(ST_WARN, "OVER 64 KB - CANNOT BE EDITED AS ADMIN"); return true; }
        if (pl == FM_EDIT_ROOT_COPY) {
            if (!root_edit_prepare(path)) return true;
            run_path = edit_tmp;
            root_copy = true;
        }
    }
    if (!fm_open_cmd(&open_cmd, image, edit, g_fb_path, g_touch_path, run_path)) {
        if (root_copy) { unlink(edit_tmp); edit_tmp[0] = '\0'; }
        return false;
    }
    open_pending = true;
    return true;
}

static bool cd_supported(void);
static void cd_open(Pane *p, const FmEntry *e);
static void cook_cancel(void);
static void unpack_cancel(void);
static void unpack_frame(void);
static void cook_frame(void);
static void cd_unmount(void);
static void busy_banner(const char *msg);

static void pane_activate(Pane *p) {
    int idx = p->lv.cursor;
    if (idx < 0) return;
    if (p->mode == PM_ROOTS) {
        if (idx >= n_roots) return;
        if (roots[idx].dim) { set_status(ST_WARN, "%s", roots[idx].note); return; }
        pane_enter_root(p, idx);
        return;
    }
    if (p->has_up && idx == 0) { pane_up(p); return; }
    FmEntry *e = entry_at(p, idx);
    if (!e) return;
    if (e->type == FM_T_DIR) { pane_descend(p, e->name); return; }
    if (expert && e->type == FM_T_LINK && e->link_dir) { pane_follow_link(p, e->name); return; }
    if (e->type == FM_T_FILE && fm_name_cd_kind(e->name) != FM_CD_NONE && cd_supported()) { cd_open(p, e); return; }
    if (open_file(p, e, false)) return;
    char sz[16];
    fm_format_size(e->size, sz, sizeof sz);
    if (expert && e->type == FM_T_FILE) {          /* the row had room for only part of this */
        char line[64];
        fm_entry_detail_long(e, line, sizeof line);
        set_status(COLOR_WHITE, "%.60s  %s", e->name, line);
        return;
    }
    set_status(COLOR_WHITE, "%.80s  %s", e->name, e->type == FM_T_FILE ? sz : "(NOT A PLAIN FILE)");
}

static void pane_sort_next(Pane *p) {
    p->sort = (FmSort)((p->sort + 1) % FM_SORT_COUNT);
    pane_reload(p);
    set_status(COLOR_WHITE, "SORT BY %s%s", fm_sort_label(p->sort),
               p->sort == FM_SORT_SIZE ? " (LARGEST FIRST)" : p->sort == FM_SORT_DATE ? " (NEWEST FIRST)" : "");
}

/* After the root list changed: a pane inside a root that is gone goes back to the
 * list.  True when that was a USB stick (the status line already says so). */
static bool panes_revalidate(void) {
    bool dropped = false;
    for (int k = 0; k < 2; k++) {
        Pane *p = &P[k];
        if (p->mode == PM_ROOTS) { lv_reset(&p->lv); continue; }
        bool found = false;
        for (int i = 0; i < n_roots; i++)
            if (!roots[i].dim && !strcmp(roots[i].path, p->root)) { found = true; break; }
        if (!found) {
            if (p->root_usb) { set_status(ST_WARN, "THE STICK IS GONE"); dropped = true; }
            pane_open_roots(p);
        } else {
            pane_reload(p);
        }
    }
    return dropped;
}

/* ── layout and widgets ──────────────────────────────────────────────────── */

typedef enum {
    B_REN, B_EDIT, B_COPY, B_MOVE, B_MKDIR, B_DEL, B_MARK,
    B_ALL, B_SORT, B_EJECT, B_SCAN, B_UNPACK, B_MODE, B_COUNT
} BarBtn;
#define BAR_ROW1 6      /* buttons on the first bar row; the rest are on the second */

typedef enum {
    A_NONE, A_REN, A_EDIT, A_COPY, A_MOVE, A_MKDIR, A_DEL, A_MARK, A_ALL, A_SORT,
    A_EJECT, A_SCAN, A_EXIT, A_SWITCH, A_UP, A_CLEAR, A_MODE, A_UNPACK
} Act;

static const char *const btn_label[B_COUNT] = {
    "RENAME", "EDIT", "COPY", "MOVE", "MKDIR", "DELETE", "MARK",
    "ALL", "SORT", "EJECT", "RESCAN", "UNPACK", "EXPERT"
};
static const Act btn_act[B_COUNT] = {
    A_REN, A_EDIT, A_COPY, A_MOVE, A_MKDIR, A_DEL, A_MARK, A_ALL, A_SORT, A_EJECT, A_SCAN, A_UNPACK, A_MODE
};

static Button  btn[B_COUNT];

/* The mode button names the mode a tap switches TO.  Both labels are six
 * characters, so the fit rule in layout() holds for either. */
static const char *mode_label(void) { return expert ? "SIMPLE" : "EXPERT"; }
static TopBar  bar;
static int     status_y;
/* Pad / keyboard focus: ui_zone cycle mode, the model Ludfin uses.  Tab / RB next pane, Shift+Tab / LB previous, arrows stay inside the pane. */
enum { Z_BAR, Z_LEFT, Z_RIGHT, Z_ACT, Z_N };
_Static_assert(B_COUNT <= UZ_BUTTONS, "every action-bar button must fit one ui_zone button zone");
static UiZoneFocus zf;

static Framebuffer    *g_fb;
static TouchInput     *g_touch;
static GamepadManager *g_gp;

static void set_active(int k) {
    act = k;
    P[0].lv.active = k == 0;
    P[1].lv.active = k == 1;
    zf.zone = Z_LEFT + k;      /* a tap, a header or a pane switch puts the pad focus on that list */
    zf.id = -1;
}

/* The focus zones of this frame, rebuilt from what is present: the top bar's X, the two lists, the enabled action buttons. */
static void build_zones(UiZone z[UZ_ZONES]) {
    memset(z, 0, UZ_ZONES * sizeof z[0]);
    top_bar_zone_add(&z[Z_BAR], &bar, TB_BACK, 0);
    z[Z_LEFT].lv = &P[0].lv;
    z[Z_RIGHT].lv = &P[1].lv;
    for (int i = 0; i < B_COUNT; i++) {
        if (btn[i].disabled || z[Z_ACT].n >= UZ_BUTTONS) continue;
        int n = z[Z_ACT].n++;
        z[Z_ACT].r[n] = (UiRect){ btn[i].x, btn[i].y, btn[i].width, btn[i].height };
        z[Z_ACT].id[n] = i;
    }
}

/* Everything below the top bar, from SCREEN_SAFE_* so every target is pressable. */
static void layout(Framebuffer *fb) {
    top_bar_layout(&bar);
    int left = SCREEN_SAFE_LEFT, w = SCREEN_SAFE_WIDTH;
    int top = TOP_BAR_BOTTOM + 1 + GAP;
    int row2_y = SCREEN_SAFE_BOTTOM - BTN_H - 2;
    int row1_y = row2_y - BTN_H - GAP;
    status_y = row1_y - STATUS_H - GAP;
    int pane_bottom = status_y - GAP;

    for (int k = 0; k < 2; k++) {
        int x, y, pw, ph;
        if (fb->portrait_mode) {                 /* narrow screen: stack the panes */
            ph = (pane_bottom - top - GAP) / 2;
            x = left; y = top + k * (ph + GAP); pw = w;
        } else {
            pw = (w - GAP) / 2;
            ph = pane_bottom - top;
            x = left + k * (pw + GAP); y = top;
        }
        P[k].hdr = (UiRect){ x, y, pw, HDR_H };
        LvSource src = { pane_count, pane_row, &P[k] };
        UiRect lr = { x, y + HDR_H, pw, ph - HDR_H };
        /* A second call (after OPEN) moves the rectangle only: lv_init would clear active, cursor and marks. */
        if (P[k].lv.src.count) P[k].lv.rect = lr;
        else lv_init(&P[k].lv, src, lr, ROW_H);
    }

    for (int row = 0; row < 2; row++) {
        int first = row ? BAR_ROW1 : 0, n = row ? B_COUNT - BAR_ROW1 : BAR_ROW1;
        int bw = (w - (n - 1) * GAP) / n, y = row ? row2_y : row1_y;
        int scale = 2;
        for (int i = 0; i < n; i++)
            if (!ui_label_fits(btn_label[first + i], 2, bw)) scale = 1;
        for (int i = 0; i < n; i++) {
            int b = first + i;
            uint32_t bg = b == B_DEL ? BTN_COLOR_DANGER : COLOR_BTN;
            button_init_full(&btn[b], left + i * (bw + GAP), y, bw, BTN_H, b == B_MODE ? mode_label() : btn_label[b],
                             bg, COLOR_WHITE, BTN_COLOR_HIGHLIGHT, scale);
        }
    }
}

/* ── dialogs ─────────────────────────────────────────────────────────────── */

typedef enum { D_NONE, D_INFO, D_DELETE, D_CONFLICT, D_ERROR, D_ERROR_FATAL, D_PROGRESS, D_COOK, D_UNPACK } DlgKind;
static ModalDialog dlg;
static DlgKind     dlg_kind;

static void dlg_show(DlgKind k, int focus) {
    dlg_kind = k;
    modal_dialog_set_focus(&dlg, focus);
    modal_dialog_show(&dlg);
}

static void dlg_info(const char *title, const char *msg) {
    modal_dialog_init(&dlg, title, msg, 1);
    modal_dialog_set_button(&dlg, 0, "OK", BTN_COLOR_PRIMARY, COLOR_WHITE);
    dlg_show(D_INFO, 0);
}

/* ── the job ─────────────────────────────────────────────────────────────── */

static FmJob job;
static bool  job_active;
static int   job_pct = -1;      /* last bar value, so the bar never steps back */

static void show_progress(void) {
    modal_dialog_init(&dlg, job.op == FM_OP_COPY ? "COPYING" : job.op == FM_OP_MOVE ? "MOVING" : "DELETING", "", 1);
    modal_dialog_set_button(&dlg, 0, "CANCEL", BTN_COLOR_DANGER, COLOR_WHITE);
    dlg_show(D_PROGRESS, -1);
}

static void update_progress(void) {
    char nm[96], l2[48] = "", l3[64];
    if (job.files_done == 0) job_pct = -1;
    if (job.op != FM_OP_DELETE) { job_pct = fm_job_pct(&job, job_pct, false); modal_dialog_set_progress(&dlg, job_pct); }
    lv_fit(nm, sizeof nm, fm_base(fm_job_current(&job)), 380, 2);
    if (job.in_fd >= 0 && job.cur_total > 0) {
        char a[16], b[16];
        fm_format_size(job.cur_done, a, sizeof a);
        fm_format_size(job.cur_total, b, sizeof b);
        snprintf(l2, sizeof l2, "%s OF %s", a, b);
    }
    char t[16];
    fm_format_size(job.bytes_done, t, sizeof t);
    char pcs[8] = "";
    if (job_pct >= 0) snprintf(pcs, sizeof pcs, "%d%%  ", job_pct);
    if (job.op == FM_OP_DELETE) snprintf(l3, sizeof l3, "%d DELETED", job.files_done);
    else if (job.files_total >= 0) snprintf(l3, sizeof l3, "%s%s  %d OF %d FILES", pcs, t, fm_progress_index(job.files_done, job.files_total, true), job.files_total);
    else                        snprintf(l3, sizeof l3, "TOTAL %s  %d FILES", t, job.files_done);
    snprintf(dlg.message, sizeof dlg.message, "%.70s\n%.20s\n%.38s", nm, l2, l3);
}

static void open_conflict(void) {
    struct stat so, dn;
    char nm[96], a[16] = "?", b[16] = "?", msg[128];
    lv_fit(nm, sizeof nm, fm_base(job.pend_dst), 380, 2);
    if (lstat(job.pend_src, &so) == 0) fm_format_size((long long)so.st_size, a, sizeof a);
    if (lstat(job.pend_dst, &dn) == 0) fm_format_size((long long)dn.st_size, b, sizeof b);
    snprintf(msg, sizeof msg, "%.70s\nNEW %.10s   OLD %.10s", nm, a, b);
    modal_dialog_init(&dlg, "FILE EXISTS", msg, 4);
    modal_dialog_set_button(&dlg, 0, "OVERWRITE", BTN_COLOR_WARNING, COLOR_BLACK);
    modal_dialog_set_button(&dlg, 1, "SKIP", BTN_COLOR_SECONDARY, COLOR_WHITE);
    modal_dialog_set_button(&dlg, 2, "ALL", BTN_COLOR_WARNING, COLOR_BLACK);
    modal_dialog_set_button(&dlg, 3, "CANCEL", BTN_COLOR_DANGER, COLOR_WHITE);
    dlg.dialog_height = 360;       /* the stacked buttons start under the message */
    dlg_show(D_CONFLICT, 1);
}

static void open_error(void) {
    /* err_msg is "what\npath\nreason" (the reason is absent when there is no errno) */
    char what[64] = "", path[FM_PATH_MAX] = "", why[64] = "", fit[96], msg[128];
    const char *s = job.err_msg, *nl;
    if ((nl = strchr(s, '\n')) != NULL) {
        snprintf(what, sizeof what, "%.*s", (int)(nl - s), s);
        s = nl + 1;
        if ((nl = strchr(s, '\n')) != NULL) {
            snprintf(path, sizeof path, "%.*s", (int)(nl - s), s);
            snprintf(why, sizeof why, "%s", nl + 1);
        } else {
            snprintf(path, sizeof path, "%s", s);
        }
    } else {
        snprintf(what, sizeof what, "%.60s", s);
    }
    lv_fit(fit, sizeof fit, fm_base(path), 380, 2);
    snprintf(msg, sizeof msg, "%.45s\n%.45s\n%.30s", what, fit, why);
    if (job.err_fatal) {
        modal_dialog_init(&dlg, "STOPPED", msg, 1);
        modal_dialog_set_button(&dlg, 0, "OK", BTN_COLOR_DANGER, COLOR_WHITE);
        dlg.dialog_height = 230;
        dlg_show(D_ERROR_FATAL, 0);
    } else {
        modal_dialog_init(&dlg, "ERROR", msg, 2);
        modal_dialog_set_button(&dlg, 0, "SKIP", BTN_COLOR_SECONDARY, COLOR_WHITE);
        modal_dialog_set_button(&dlg, 1, "CANCEL", BTN_COLOR_DANGER, COLOR_WHITE);
        dlg.dialog_height = 240;
        dlg_show(D_ERROR, 0);
    }
}

static void finish_job(FmJobState st) {
    FmOp op = job.op;
    int files = job.files_done, skipped = job.skipped, errors = job.errors;
    long long bytes = job.bytes_done;
    fm_job_free(&job);
    job_active = false;
    modal_dialog_hide(&dlg);
    dlg_kind = D_NONE;
    pane_reload(&P[0]);
    pane_reload(&P[1]);
    char sz[16], tail[48] = "";
    fm_format_size(bytes, sz, sizeof sz);
    if (skipped || errors) snprintf(tail, sizeof tail, "  (%d SKIPPED, %d FAILED)", skipped, errors);
    const char *verb = op == FM_OP_COPY ? "COPIED" : op == FM_OP_MOVE ? "MOVED" : "DELETED";
    if (st == FM_J_CANCELLED)
        set_status(ST_WARN, "CANCELLED AFTER %d FILE%s", files, files == 1 ? "" : "S");
    else if (op == FM_OP_DELETE)
        set_status(errors ? ST_WARN : ST_OK, "DELETED %d ITEM%s%s", files, files == 1 ? "" : "S", tail);
    else
        set_status(errors ? ST_WARN : ST_OK, "%s %d FILE%s (%s)%s", verb, files, files == 1 ? "" : "S", sz, tail);
}

/* One frame of the job: as much work as fits the time budget. */
static void job_frame(void) {
    uint32_t t0 = get_time_ms();
    FmJobState st;
    do st = fm_job_step(&job, FM_CHUNK); while (st == FM_J_RUN && get_time_ms() - t0 < JOB_BUDGET_MS);
    switch (st) {
    case FM_J_RUN:       update_progress(); break;
    case FM_J_CONFLICT:  open_conflict(); break;
    case FM_J_ERROR:     open_error(); break;
    default:             finish_job(st); break;
    }
}

static void dialog_answered(int a) {
    switch (dlg_kind) {
    case D_DELETE:
        if (a == 0) { job_active = true; show_progress(); update_progress(); }
        else        { fm_job_free(&job); dlg_kind = D_NONE; }
        break;
    case D_UNPACK:
        unpack_cancel();
        break;
    case D_COOK:
        cook_cancel();
        break;
    case D_PROGRESS:
        fm_job_cancel(&job);
        finish_job(FM_J_CANCELLED);
        break;
    case D_CONFLICT:
        if (a == 3) { fm_job_cancel(&job); finish_job(FM_J_CANCELLED); break; }
        fm_job_decide(&job, a == 0 ? FM_DECIDE_OVERWRITE : a == 1 ? FM_DECIDE_SKIP : FM_DECIDE_OVERWRITE_ALL);
        show_progress();
        break;
    case D_ERROR:
        if (a == 1) { fm_job_ack_error(&job, true); finish_job(FM_J_CANCELLED); break; }
        fm_job_ack_error(&job, false);
        show_progress();
        break;
    case D_ERROR_FATAL:
        fm_job_ack_error(&job, true);
        finish_job(FM_J_CANCELLED);
        break;
    default:
        dlg_kind = D_NONE;
        break;
    }
}

/* Which button Esc / Start / Select answers for the open dialog. */
static int dialog_cancel_idx(void) {
    switch (dlg_kind) {
    case D_DELETE:   return 1;
    case D_CONFLICT: return 3;
    case D_ERROR:    return 1;
    default:         return 0;
    }
}

/* ── CD images: .iso, and .cue through wincue, mounted read-only on CD_MP ── */

static bool cd_is_mounted(void) {
    FILE *f = fopen("/proc/mounts", "r");
    if (!f) return false;
    char l[512];
    bool found = false;
    while (fgets(l, sizeof l, f)) {
        char *sp = strchr(l, ' ');
        if (sp && !strncmp(sp + 1, CD_MP " ", sizeof CD_MP)) { found = true; break; }
    }
    fclose(f);
    return found;
}

static bool cd_helper;   /* not root: the setuid helper mounts and unmounts (verbs cd-mount, cd-umount) */

/* Ask the helper for a mount (image != NULL) or an unmount; true on exit 0. */
static bool cd_helper_run(const char *image) {
    const char *av[3];
    (void)fm_cd_helper_argv(image, av);
    char out[256];
    return priv_run(av, NULL, 0, NULL, out, sizeof out) == 0;
}

static bool cd_umount_now(void) { return cd_helper ? cd_helper_run(NULL) : umount2(CD_MP, 0) == 0; }

/* The kernel has a disc filesystem (built in, or a module on disk) and a loop device: else the feature is not offered. */
static bool cd_supported(void) {
    static int known = -1;
    if (known >= 0) return known;
    known = 0;
    FmCdPath via = fm_cd_path((int)geteuid(), access("/dev/loop-control", R_OK | W_OK) == 0, access(priv_client_helper_path(), X_OK) == 0);
    if (via == FM_CDP_NONE) return false;
    if (via == FM_CDP_HELPER) cd_helper = true;
    char txt[4096];
    FILE *f = fopen("/proc/filesystems", "r");
    size_t n = f ? fread(txt, 1, sizeof txt - 1, f) : 0;
    if (f) fclose(f);
    txt[n] = '\0';
    if (fm_fs_listed(txt, "iso9660") || fm_fs_listed(txt, "udf")) { known = 1; return true; }
    struct utsname u;
    if (uname(&u) == 0) {
        char d[160];
        snprintf(d, sizeof d, "/lib/modules/%s/kernel/fs/isofs", u.release);
        if (is_dir_path(d)) known = 1;
        snprintf(d, sizeof d, "/lib/modules/%s/kernel/fs/udf", u.release);
        if (is_dir_path(d)) known = 1;
    }
    return known;
}

/* Run argv, capture its first stdout line.  Returns the exit status, or -1 when it could not run. */
static int run_capture(const char *const *argv, char *out, size_t n) {
    int pf[2];
    if (pipe(pf) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(pf[0]); close(pf[1]); return -1; }
    if (pid == 0) {
        dup2(pf[1], 1);
        int nul = open("/dev/null", O_WRONLY);
        if (nul >= 0) dup2(nul, 2);
        close(pf[0]); close(pf[1]);
        execv(argv[0], (char *const *)argv);
        _exit(127);
    }
    close(pf[1]);
    size_t got = 0;
    ssize_t r;
    while (got + 1 < n && (r = read(pf[0], out + got, n - 1 - got)) != 0) {
        if (r < 0) { if (errno == EINTR) continue; break; }
        got += (size_t)r;
    }
    out[got] = '\0';
    char *nl = strchr(out, '\n');
    if (nl) *nl = '\0';
    close(pf[0]);
    int st;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* Loop-mount `image` read-only on CD_MP.  The loop device autoclears, so a failed mount leaves none behind. */
static bool cd_mount_image(const char *image, const char *label) {
    if (cd_is_mounted() && !cd_umount_now()) {
        set_status(ST_WARN, "THE CURRENT DISC IS BUSY");
        return false;
    }
    if (cd_helper) {
        if (!cd_helper_run(image)) { set_status(ST_WARN, "CANNOT MOUNT IT (NOT A DATA DISC?)"); return false; }
        snprintf(cd_label, sizeof cd_label, "%s", label);
        cd_ours = true;
        return true;
    }
    (void)mkdir("/media", 0755);
    (void)mkdir(CD_MP, 0755);
    int ctl = open("/dev/loop-control", O_RDWR | O_CLOEXEC);
    int idx = ctl >= 0 ? ioctl(ctl, LOOP_CTL_GET_FREE) : -1;
    if (ctl >= 0) close(ctl);
    if (idx < 0) { set_status(ST_WARN, "NO FREE LOOP DEVICE"); return false; }
    char dev[32];
    snprintf(dev, sizeof dev, "/dev/loop%d", idx);
    int lfd = open(dev, O_RDWR | O_CLOEXEC), ifd = open(image, O_RDONLY | O_CLOEXEC);
    bool ok = false;
    if (lfd >= 0 && ifd >= 0) {
        /* LOOP_SET_FD + LOOP_SET_STATUS64 (the cross sysroot's linux/loop.h predates LOOP_CONFIGURE) */
        struct loop_info64 li;
        memset(&li, 0, sizeof li);
        li.lo_flags = LO_FLAGS_READ_ONLY | LO_FLAGS_AUTOCLEAR;
        bool bound = ioctl(lfd, LOOP_SET_FD, ifd) == 0;
        if (bound && ioctl(lfd, LOOP_SET_STATUS64, &li) != 0) { (void)ioctl(lfd, LOOP_CLR_FD, 0); bound = false; }
        if (bound) {
            unsigned long fl = MS_RDONLY | MS_NOSUID | MS_NODEV;
            ok = mount(dev, CD_MP, "iso9660", fl, "") == 0 || mount(dev, CD_MP, "udf", fl, "") == 0;
        }
    }
    if (ifd >= 0) close(ifd);
    if (lfd >= 0) close(lfd);            /* autoclear: a device nothing mounted is detached here */
    if (!ok) { set_status(ST_WARN, "CANNOT MOUNT IT (NOT A DATA DISC?)"); return false; }
    snprintf(cd_label, sizeof cd_label, "%s", label);
    cd_ours = true;
    return true;
}

static void cd_unmount(void) {
    if (!cd_is_mounted()) return;
    if (!cd_umount_now() && !cd_helper) (void)umount2(CD_MP, MNT_DETACH);
    cd_ours = false;
}

/* After a mount: rebuild the roots and put the pane inside the disc. */
static void cd_enter(Pane *p) {
    refresh_roots();
    for (int i = 0; i < n_roots; i++)
        if (roots[i].cd) { pane_enter_root(p, i); set_status(ST_OK, "MOUNTED READ-ONLY - EJECT WHEN DONE"); return; }
}

static pid_t cook_pid = -1;
static bool  cook_active;
static char  cook_iso[FM_PATH_MAX], cook_part[FM_PATH_MAX + 8], cook_label[64];
static int   cook_pane;
static long long cook_est;

static void cook_progress(void) {
    struct stat st;
    long long done = stat(cook_part, &st) == 0 ? (long long)st.st_size : 0;
    char a[16], b[16];
    fm_format_size(done, a, sizeof a);
    fm_format_size(cook_est, b, sizeof b);
    snprintf(dlg.message, sizeof dlg.message, "%.40s\n%s OF ABOUT %s", cook_label, a, b);
}

static void cook_end(void) {
    cook_active = false;
    cook_pid = -1;
    modal_dialog_hide(&dlg);
    dlg_kind = D_NONE;
}

static void cook_cancel(void) {
    if (cook_pid > 0) { kill(cook_pid, SIGTERM); while (waitpid(cook_pid, NULL, 0) < 0 && errno == EINTR) {} }
    (void)unlink(cook_part);
    cook_end();
    set_status(ST_WARN, "CANCELLED");
}

static void cook_frame(void) {
    int st;
    pid_t w = waitpid(cook_pid, &st, WNOHANG);
    if (w == 0) { cook_progress(); return; }
    bool ok = w == cook_pid && WIFEXITED(st) && WEXITSTATUS(st) == 0;
    cook_end();
    if (!ok) { (void)unlink(cook_part); dlg_info("CANNOT READ THE DISC", "THE .CUE COULD NOT BE CONVERTED.\nIS THE DISK FULL, OR THE .BIN MISSING?"); return; }
    if (cd_mount_image(cook_iso, cook_label)) cd_enter(&P[cook_pane]);
}

static void cd_open(Pane *p, const FmEntry *e) {
    char path[FM_PATH_MAX], image[FM_PATH_MAX + 64];
    if (!fm_path_join(p->path, e->name, path, sizeof path)) return;
    char label[64];
    snprintf(label, sizeof label, "%.60s", e->name);
    if (fm_name_cd_kind(e->name) == FM_CD_ISO) {
        busy_banner("MOUNTING...");
        if (cd_mount_image(path, label)) cd_enter(p);
        return;
    }
    if (access(WINCUE, X_OK) != 0) { set_status(ST_WARN, "NO .CUE SUPPORT ON THIS SYSTEM"); return; }
    char out[FM_PATH_MAX + 64];
    const char *a1[] = { WINCUE, "--data-file", path, NULL };
    busy_banner("READING THE CUE SHEET...");
    int rc = run_capture(a1, out, sizeof out);
    if (rc == 0 && out[0] == '/') {                 /* a 2048-byte-sector .bin: mounted as it is */
        snprintf(image, sizeof image, "%s", out);
        if (cd_mount_image(image, label)) cd_enter(p);
        return;
    }
    if (rc != 3) { set_status(ST_WARN, "CANNOT READ THE CUE SHEET"); return; }
    const char *a2[] = { WINCUE, "--key", path, NULL };
    char bin[FM_PATH_MAX];
    long long bsz;
    if (run_capture(a2, out, sizeof out) != 0 || !fm_parse_cd_key(out, bin, sizeof bin, &bsz)) {
        set_status(ST_WARN, "CANNOT READ THE CUE SHEET");
        return;
    }
    const char *a3[] = { "/bin/sh", "-c", "printf '%s\\n%s\\n' \"$1\" \"$2\" | md5sum", "sh", path, out, NULL };
    char md[96];
    if (run_capture(a3, md, sizeof md) != 0 || strlen(md) < 16) { set_status(ST_WARN, "CANNOT MAKE A CACHE NAME (NO MD5SUM)"); return; }
    md[16] = '\0';
    if (!fm_cd_cache_path(CD_CACHE, md, cook_iso, sizeof cook_iso)) { set_status(ST_WARN, "CANNOT MAKE A CACHE NAME"); return; }
    struct stat cs;
    if (stat(cook_iso, &cs) == 0 && cs.st_size > 0) {            /* cooked before, by us or by wincd */
        if (cd_mount_image(cook_iso, label)) cd_enter(p);
        return;
    }
    (void)arca_mkdirs(arca_data_path("winecellar"));
    (void)mkdir(CD_CACHE, 0755);
    long long fr = 0;
    cook_est = fm_cd_cook_bytes(bsz);
    if (!fm_space(CD_CACHE, &fr, NULL) || !fm_cd_space_ok(fr, cook_est)) {
        char need[16], have[16], msg[128];
        fm_format_size(cook_est + FM_CD_MARGIN, need, sizeof need);
        fm_format_size(fr, have, sizeof have);
        snprintf(msg, sizeof msg, "CONVERTING THE DISC NEEDS %s FREE\nON THE DATA PARTITION; %s IS FREE.", need, have);
        dlg_info("NOT ENOUGH SPACE", msg);
        return;
    }
    snprintf(cook_part, sizeof cook_part, "%s.part", cook_iso);
    snprintf(cook_label, sizeof cook_label, "%s", label);
    cook_pane = (int)(p - P);
    pid_t pid = fork();
    if (pid < 0) { set_status(ST_WARN, "CANNOT START THE CONVERSION"); return; }
    if (pid == 0) {
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 1); dup2(nul, 2); }
        execl(WINCUE, WINCUE, path, cook_iso, (char *)NULL);
        _exit(127);
    }
    cook_pid = pid;
    cook_active = true;
    modal_dialog_init(&dlg, "CONVERTING THE DISC", "", 1);
    modal_dialog_set_button(&dlg, 0, "CANCEL", BTN_COLOR_DANGER, COLOR_WHITE);
    dlg_show(D_COOK, -1);
    cook_progress();
}


/* ── UNPACK: an archive into a new folder named after it ─────────────────── */
/* The child processes live in fm_unpack.c (shared with the Retro picker); this half is the dialog, the cancel button,
 * the pane reload and the status lines.  Permissions are the user's own: a folder this user cannot write fails at mkdir. */

static struct {
    bool active;
    FmUnpack u;
    char dest_name[FM_NAME_MAX];
    int pane;
} up;

static void unpack_end(void) {
    up.active = false;
    modal_dialog_hide(&dlg);
    dlg_kind = D_NONE;
}

static void unpack_cancel(void) {
    fmu_cancel(&up.u);
    unpack_end();
    pane_reload(&P[up.pane]);
    set_status(ST_WARN, "CANCELLED");
}

static void unpack_message(void) {
    char nm[96];
    lv_fit(nm, sizeof nm, up.u.arc_name, 380, 2);
    if (fmu_phase(&up.u) == 1) snprintf(dlg.message, sizeof dlg.message, "%.70s\nCHECKING THE FILE LIST", nm);
    else if (fmu_kind(&up.u) == FM_ARC_GZ) snprintf(dlg.message, sizeof dlg.message, "%.70s\nINTO A NEW FOLDER", nm);
    else {
        int pct = fmu_percent(&up.u);
        if (pct >= 0) snprintf(dlg.message, sizeof dlg.message, "%.70s\n%d%%  %d FILES SO FAR", nm, pct, up.u.count);
        else snprintf(dlg.message, sizeof dlg.message, "%.70s\n%d FILES SO FAR", nm, up.u.count);
    }
    if (fmu_kind(&up.u) != FM_ARC_GZ) modal_dialog_set_progress(&dlg, fmu_percent(&up.u));   /* the shared bar; empty while the list is read */
}

static void unpack_fail(const char *what) {
    int pane = up.pane;
    unpack_end();
    pane_reload(&P[pane]);
    dlg_info("CANNOT UNPACK", what);
}

static void unpack_frame(void) {
    FmuState s = fmu_step(&up.u, get_time_ms());
    if (s == FMU_RUN) { unpack_message(); return; }
    if (s == FMU_FAIL) { unpack_fail(up.u.err); return; }
    char name[FM_NAME_MAX];
    snprintf(name, sizeof name, "%s", up.dest_name);
    int pane = up.pane;
    unpack_end();
    pane_load(&P[pane], name, 0);
    if (P[1 - pane].mode == PM_DIR) pane_reload(&P[1 - pane]);
    set_status(ST_OK, "UNPACKED INTO %.60s", name);
}

static Pane *AP(void);
static void do_unpack(void) {
    Pane *p = AP();
    if (p->mode != PM_DIR) { set_status(ST_WARN, "OPEN A FOLDER FIRST"); return; }
    FmEntry *e = entry_at(p, p->lv.cursor);
    if (!e || e->type != FM_T_FILE || fm_archive_kind(e->name) == FM_ARC_NONE) { set_status(ST_WARN, "SELECT AN ARCHIVE: .ZIP .TAR .TGZ .GZ .7Z .RAR .XZ .BZ2"); return; }
    if (expert && fm_path_pseudo(p->path)) { set_status(ST_WARN, "SYSTEM FOLDER"); return; }
    char src[FM_PATH_MAX], dest[FM_PATH_MAX];
    memset(&up, 0, sizeof up);
    if (!fm_path_join(p->path, e->name, src, sizeof src) ||
        !fm_archive_dest_name(p->path, e->name, up.dest_name, sizeof up.dest_name) ||
        !fm_path_join(p->path, up.dest_name, dest, sizeof dest)) { set_status(ST_WARN, "CANNOT NAME THE NEW FOLDER"); return; }
    up.pane = (int)(p - P);
    modal_dialog_init(&dlg, "UNPACKING", "", 1);
    modal_dialog_set_button(&dlg, 0, "CANCEL", BTN_COLOR_DANGER, COLOR_WHITE);
    dlg_show(D_UNPACK, -1);
    up.active = true;
    if (fmu_start(&up.u, src, e->name, dest, p->path, up.dest_name) < 0) { unpack_fail(up.u.err); return; }
    unpack_message();
}

/* ── physical keyboard (function keys and friends) ───────────────────────── */

#define RK_MAX 8
static InputNode    rk_nodes[RK_MAX];
static int          rk_n;
static InputSigGate rk_gate;
static int          rk_q[32];
static int          rk_qn;
static CadChord     rk_chord;

static void rk_scan(void) {
    static const int cap[INPUT_KIND_COUNT] = { [INPUT_KIND_KEYBOARD] = 4, [INPUT_KIND_MOUSE] = 4 };
    int before = rk_n;
    input_sig_gate_baseline(&rk_gate, input_node_sig());
    rk_n = input_scan(rk_nodes, rk_n, RK_MAX, cap);
    for (int i = rk_n - 1; i >= before; i--)         /* a mouse is no use here; a keyboard+touchpad combo is a keyboard */
        if (rk_nodes[i].kind != INPUT_KIND_KEYBOARD &&
            !(rk_nodes[i].kind == INPUT_KIND_MOUSE && rk_nodes[i].keys))
            rk_n = input_scan_drop(rk_nodes, rk_n, i);
}

static void rk_poll(uint32_t now) {
    if (input_sig_gate_poll(&rk_gate, now)) rk_scan();
    for (int i = 0; i < rk_n; i++) {
        InputSynDrop sd = { false, false };
        struct input_event ev;
        ssize_t r;
        while ((r = read(rk_nodes[i].fd, &ev, sizeof ev)) == (ssize_t)sizeof ev) {
            if (input_syn_drop_skip(&sd, &ev)) continue;
            if (ev.type != EV_KEY) continue;
            if (cad_chord_drop(&rk_chord, ev.code, ev.value)) continue;   /* Del of Ctrl+Alt+Del: would delete a file */
            if (ev.value == 1 && rk_qn < (int)(sizeof rk_q / sizeof rk_q[0]))
                rk_q[rk_qn++] = ev.code;
        }
        if (r < 0 && errno == ENODEV) { rk_n = input_scan_drop(rk_nodes, rk_n, i); i--; }
    }
}

static bool rk_take(int code) {
    for (int i = 0; i < rk_qn; i++)
        if (rk_q[i] == code) {
            memmove(&rk_q[i], &rk_q[i + 1], (size_t)(rk_qn - i - 1) * sizeof rk_q[0]);
            rk_qn--;
            return true;
        }
    return false;
}

/* After a blocking screen (the on-screen keyboard) or while a dialog owns the input. */
static void rk_drain(uint32_t now) {
    rk_poll(now);
    rk_qn = 0;
}

/* ── drawing ─────────────────────────────────────────────────────────────── */

/* src cut from the LEFT with "..." to fit max_w px: a path's end matters most. */
static void tail_fit(char *dest, size_t size, const char *src, int max_w, int scale) {
    if (text_measure_width(src, scale) <= max_w) { snprintf(dest, size, "%s", src); return; }
    for (const char *s = src; *s; s++) {
        snprintf(dest, size, "...%.*s", (int)size - 4, s);
        if (text_measure_width(dest, scale) <= max_w) return;
    }
    snprintf(dest, size, "...");
}

static void draw_pane(Framebuffer *fb, Pane *p, bool on) {
    UiRect h = p->hdr;
    fb_fill_rect(fb, h.x, h.y, h.w, h.h, on ? COLOR_HDR_ON : COLOR_HDR);
    char rt[48], lt[FM_PATH_MAX + 80], cut[FM_PATH_MAX + 80];
    if (p->mode == PM_DIR) {
        const char *rel = fm_path_within(p->root, p->path) ? p->path + strlen(p->root) : "";
        snprintf(rt, sizeof rt, "%s  %s", fm_sort_label(p->sort), p->free_txt);
        if (p->dir.truncated)         /* the listing stops at the reader's cap: say so, in place of the free space */
            snprintf(rt, sizeof rt, "FIRST %d SHOWN  %s", p->dir.n, fm_sort_label(p->sort));
        if (expert) snprintf(lt, sizeof lt, "%s", p->path);       /* absolute; tail_fit keeps the end */
        else        snprintf(lt, sizeof lt, "%s%s", p->root_label, rel);
    } else {
        snprintf(rt, sizeof rt, "FOLDERS");
        snprintf(lt, sizeof lt, "OPEN A FOLDER");
    }
    int rw = text_measure_width(rt, 1);
    fb_draw_text(fb, h.x + h.w - 8 - rw, h.y + (h.h - text_measure_height(1)) / 2, rt, RGB(200, 200, 215), 1);
    tail_fit(cut, sizeof cut, lt, h.w - 24 - rw, 2);
    fb_draw_text(fb, h.x + 8, h.y + (h.h - text_measure_height(2)) / 2, cut, COLOR_WHITE, 2);
    lv_draw(fb, &p->lv, "EMPTY");
}

static void draw_all(Framebuffer *fb, const InputState *in) {
    fb_clear(fb, COLOR_BG);
    bar.title = "FILES";
    bar.title_color = COLOR_WHITE;
    bar.title_scale = 3;
    bar.title_cut = false;
    top_bar_draw(fb, &bar);

    for (int k = 0; k < 2; k++) draw_pane(fb, &P[k], k == act);

    int sw = SCREEN_SAFE_WIDTH - 8;
    if (status[0]) {
        char cut[128];
        lv_fit(cut, sizeof cut, status, sw, 2);
        fb_draw_text(fb, SCREEN_SAFE_LEFT + 4, status_y, cut, status_color, 2);
    } else {
        const char *hint = in && in->keyboard_connected
            ? "TAB PANE ENTER OPEN BKSP UP SPACE MARK SHIFT+ARROW RANGE F2 REN F3 SORT F4 MODE F5 COPY F6 MOVE F7 MKDIR F8 DEL F9 SCAN F10 EXIT"
            : in && in->gamepad_connected
            ? "PAD: DPAD MOVE   A OR X OPEN   LB RB PANE   B OR SELECT UP   MARK IS A BUTTON"
            : "TAP A ROW, TAP AGAIN TO OPEN   TAP A HEADER FOR THE FOLDER LIST   DRAG TO SCROLL";
        fb_draw_text(fb, SCREEN_SAFE_LEFT + 4, status_y + 3, hint, RGB(130, 130, 150), 1);
    }

    for (int i = 0; i < B_COUNT; i++) button_draw(fb, &btn[i]);
    if (zf.shown && !dlg.active) {
        if (zf.zone == Z_BAR) top_bar_draw_focus(fb, &bar.L, TB_BACK);
        else if (zf.zone == Z_ACT && zf.id >= 0 && zf.id < B_COUNT) {
            const Button *b = &btn[zf.id];
            ui_focus_ring(fb, b->x, b->y, b->width, b->height, 0, true);
        }
    }
    modal_dialog_draw(&dlg, fb);
}

/* A message over the current frame, for a call that blocks for a second. */
static void busy_banner(const char *msg) {
    draw_all(g_fb, NULL);
    int w = text_measure_width(msg, 2) + 40, h = 50;
    int x = (g_fb->width - w) / 2, y = (g_fb->height - h) / 2;
    fb_fill_rect(g_fb, x, y, w, h, RGB(30, 30, 45));
    fb_draw_rect(g_fb, x, y, w, h, COLOR_WHITE);
    text_draw_centered(g_fb, g_fb->width / 2, y + h / 2, msg, COLOR_YELLOW, 2);
    fb_swap(g_fb);
}
/* ── actions ─────────────────────────────────────────────────────────────── */

static Pane *AP(void) { return &P[act]; }
static Pane *OP(void) { return &P[1 - act]; }

/* The marked names of the active pane, else the cursor row.  Returns the count;
 * the pointers belong to the pane's directory listing. */
static int selection(Pane *p, const char **names, int max) {
    int n = 0;
    for (int i = lv_marked_next(&p->lv, 0); i >= 0 && n < max; i = lv_marked_next(&p->lv, i + 1)) {
        FmEntry *e = entry_at(p, i);
        if (e) names[n++] = e->name;
    }
    if (n == 0) {
        FmEntry *e = entry_at(p, p->lv.cursor);
        if (e) names[n++] = e->name;
    }
    return n;
}

/* Expert mode reaches the real system, so a few things are not offered: nothing
 * is renamed, moved or deleted if it is "/", a folder directly under "/" or
 * anything in /proc, /sys, /dev; and nothing is copied or moved into or out of
 * those pseudo folders (their files are not data, and a "copy" of /dev/zero never
 * ends).  Copying out of /etc and the rest to a stick stays allowed.  Simple mode
 * cannot get there, so it is not asked.  True, with a status shown, when refused. */
static bool system_refuses(FmOp op, const char *src_dir, const char *dst_dir,
                           const char *const *names, int n) {
    if (!expert) return false;
    if (fm_path_pseudo(src_dir) || (dst_dir && fm_path_pseudo(dst_dir))) {
        set_status(ST_WARN, "SYSTEM FOLDER");
        return true;
    }
    if (op == FM_OP_COPY) return false;       /* the source is only read */
    for (int i = 0; i < n; i++) {
        char full[FM_PATH_MAX];
        if (!fm_path_join(src_dir, names[i], full, sizeof full) || fm_path_protected(full)) {
            set_status(ST_WARN, "PROTECTED");
            return true;
        }
    }
    return false;
}

static void start_transfer(FmOp op) {
    Pane *s = AP(), *d = OP();
    if (s->mode != PM_DIR) { set_status(ST_WARN, "OPEN A FOLDER FIRST"); return; }
    if (op != FM_OP_DELETE && d->mode != PM_DIR) { set_status(ST_WARN, "OPEN A FOLDER IN THE OTHER PANE FIRST"); return; }
    const char **names = malloc((size_t)(s->dir.n + 1) * sizeof *names);
    if (!names) { set_status(ST_WARN, "OUT OF MEMORY"); return; }
    int n = selection(s, names, s->dir.n);
    if (n == 0) { free(names); set_status(ST_WARN, "NOTHING SELECTED"); return; }
    if (system_refuses(op, s->path, op == FM_OP_DELETE ? NULL : d->path, names, n)) { free(names); return; }
    char err[160];
    int rc = fm_job_init(&job, op, s->path, op == FM_OP_DELETE ? NULL : d->path, names, n, err, sizeof err);
    char first[96];
    if (expert && n == 1) {          /* the whole path: a bare name does not say which folder it is about to leave */
        char full[FM_PATH_MAX];
        if (!fm_path_join(s->path, names[0], full, sizeof full)) snprintf(full, sizeof full, "%s", names[0]);
        tail_fit(first, sizeof first, full, 380, 2);
    } else {
        lv_fit(first, sizeof first, names[0], 380, 2);
    }
    char where[96] = "";
    if (expert) tail_fit(where, sizeof where, s->path, 380, 2);
    free(names);
    if (rc < 0) { dlg_info(op == FM_OP_DELETE ? "CANNOT DELETE" : "CANNOT DO THAT", err); return; }
    if (op != FM_OP_DELETE) { job_active = true; show_progress(); update_progress(); return; }

    char msg[256];
    if (n == 1) snprintf(msg, sizeof msg, "%s\nCANNOT BE UNDONE", first);
    else if (expert) snprintf(msg, sizeof msg, "%d ITEMS IN\n%s\nCANNOT BE UNDONE", n, where);
    else        snprintf(msg, sizeof msg, "%d ITEMS\nCANNOT BE UNDONE", n);
    modal_dialog_init(&dlg, "DELETE?", msg, 2);
    modal_dialog_set_button(&dlg, 0, "DELETE", BTN_COLOR_DANGER, COLOR_WHITE);
    modal_dialog_set_button(&dlg, 1, "CANCEL", BTN_COLOR_SECONDARY, COLOR_WHITE);
    if (expert && n > 1) dlg.dialog_height = 240;      /* three message lines, as open_error's two-button case */
    dlg_show(D_DELETE, 1);
}

/* Blocking on-screen keyboard; true when the user confirmed a non-empty text. */
static bool ask_name(const char *title, char *buf) {
    int rc = keyboard_enter(g_fb, g_touch, g_gp, title, buf, FM_NAME_MAX - 1, KB_LAYOUT_FULL);
    touch_poll(g_touch);                   /* the tap that closed it must not reach the lists */
    rk_drain(get_time_ms());
    return rc == KB_RESULT_OK && buf[0];
}

static void do_rename(void) {
    Pane *p = AP();
    FmEntry *e = entry_at(p, p->lv.cursor);
    if (!e) { set_status(ST_WARN, "SELECT AN ITEM TO RENAME"); return; }
    { const char *nm[1] = { e->name }; if (system_refuses(FM_OP_MOVE, p->path, NULL, nm, 1)) return; }
    char old[FM_NAME_MAX], buf[FM_NAME_MAX];
    snprintf(old, sizeof old, "%s", e->name);
    snprintf(buf, sizeof buf, "%s", e->name);
    if (!ask_name("RENAME", buf) || !strcmp(buf, old)) return;
    int rc = fm_rename(p->path, old, buf);
    if (rc) { dlg_info("RENAME FAILED", rc == EEXIST ? "THAT NAME IS ALREADY IN USE" : rc == EINVAL ? "THAT IS NOT A VALID NAME" : strerror(rc)); return; }
    pane_load(p, buf, 0);
    if (OP()->mode == PM_DIR) pane_reload(OP());
    set_status(ST_OK, "RENAMED");
}

static void do_mkdir(void) {
    Pane *p = AP();
    if (p->mode != PM_DIR) { set_status(ST_WARN, "OPEN A FOLDER FIRST"); return; }
    if (expert && fm_path_pseudo(p->path)) { set_status(ST_WARN, "SYSTEM FOLDER"); return; }
    char buf[FM_NAME_MAX] = "";
    if (!ask_name("NEW FOLDER", buf)) return;
    int rc = fm_mkdir(p->path, buf);
    if (rc) { dlg_info("CANNOT CREATE", rc == EEXIST ? "THAT NAME IS ALREADY IN USE" : rc == EINVAL ? "THAT IS NOT A VALID NAME" : strerror(rc)); return; }
    pane_load(p, buf, 0);
    if (OP()->mode == PM_DIR) pane_reload(OP());
    set_status(ST_OK, "FOLDER CREATED");
}

static void mark_next(void) {
    Pane *p = AP();
    if (p->mode != PM_DIR) return;
    lv_key(&p->lv, LV_KEY_MARK_NEXT);   /* mark_skip keeps ".." unmarked and still steps down */
}

static void mark_all_toggle(void) {
    Pane *p = AP();
    if (p->mode != PM_DIR || p->dir.n == 0) return;
    if (lv_mark_count(&p->lv) >= p->dir.n) { lv_key(&p->lv, LV_KEY_MARK_CLEAR); return; }
    lv_key(&p->lv, LV_KEY_MARK_ALL);
    if (p->has_up && lv_is_marked(&p->lv, 0)) {      /* take ".." out again */
        int cur = p->lv.cursor;
        lv_move_to(&p->lv, 0);
        lv_key(&p->lv, LV_KEY_MARK);
        lv_move_to(&p->lv, cur);
    }
}

static void roots_remove(const char *path) {
    for (int i = 0; i < n_roots; i++)
        if (!strcmp(roots[i].path, path)) {
            memmove(&roots[i], &roots[i + 1], (size_t)(n_roots - i - 1) * sizeof roots[0]);
            n_roots--;
            return;
        }
}

static void rescan(const char *banner) {
    busy_banner(banner);
    int sticks = refresh_roots();
    bool dropped = panes_revalidate();
    if (!have_helper) set_status(ST_WARN, "NO USB SUPPORT ON THIS SYSTEM");
    else if (!dropped) set_status(ST_OK, "%d USB STICK%s READY", sticks, sticks == 1 ? "" : "S");
}

static void do_rescan(void) { rescan("LOOKING FOR USB STICKS..."); }

/* Once a second, when nothing else holds the screen (not during a copy or a
 * dialog): a disk node that appeared or went in /dev re-runs the mount step
 * and rebuilds the roots.  A pane inside a stick that went drops to the list. */
static bool usb_follow(uint32_t now) {
    static uint32_t next_ms;
    if ((int32_t)(now - next_ms) < 0) return false;
    next_ms = now + 1000;
    if (usb_disk_sig() == usb_sig) return false;
    rescan("READING USB...");
    return true;
}

static void do_eject(void) {
    Pane *p = AP();
    if (p->mode == PM_DIR && p->root_cd) {
        busy_banner("UNMOUNTING THE DISC...");
        if (!cd_umount_now()) { dlg_info("DISC IS BUSY", "SOMETHING IS STILL USING IT.\nTRY AGAIN IN A MOMENT."); return; }
        cd_ours = false;
        roots_remove(CD_MP);
        panes_revalidate();
        set_status(ST_OK, "DISC EJECTED");
        return;
    }
    if (p->mode != PM_DIR || !p->root_usb) { set_status(ST_WARN, "EJECT NEEDS A PANE ON A USB STICK OR A DISC"); return; }
    char mp[FM_PATH_MAX];
    snprintf(mp, sizeof mp, "%s", p->root);
    busy_banner("WRITING TO THE STICK...");
    FmStLine out[4];
    int n = run_storage("eject", mp, out, 4);
    bool ejected = false, busy = false;
    for (int i = 0; i < n; i++) {
        if (out[i].kind == FM_ST_EJECTED && !strcmp(out[i].mp, mp)) ejected = true;
        if (out[i].kind == FM_ST_BUSY) busy = true;
    }
    if (ejected) {
        roots_remove(mp);
        panes_revalidate();
        set_status(ST_OK, "EJECTED - SAFE TO REMOVE THE STICK");
    } else if (busy) {
        dlg_info("STICK IS BUSY", "SOMETHING IS STILL USING IT.\nTRY AGAIN IN A MOMENT.");
    } else {
        set_status(ST_WARN, n < 0 ? "NO USB SUPPORT ON THIS SYSTEM" : "EJECT FAILED");
    }
}

static void wipe_pw(void) {
    volatile char *v = expert_pw;
    for (size_t i = 0; i < sizeof expert_pw; i++) v[i] = 0;
}

/* Switch modes.  Turning Expert on asks the admin password (a wrong one leaves Simple mode on); the password is
 * kept in memory for the privileged write-back of system files and wiped when Expert ends or Files closes.  The
 * root list is rebuilt (SYSTEM and AUDIO come and go); a pane that was inside what Simple mode cannot reach falls
 * back to the folder list through panes_revalidate, the same path a vanished stick takes. */
static void toggle_expert(void) {
    if (!expert) {
        if (!pin_gate_admin_check_keep(g_fb, g_touch, g_gp, expert_pw, sizeof expert_pw)) {
            wipe_pw();
            set_status(ST_WARN, "STAYING IN SIMPLE MODE");
            return;
        }
        expert = true;
        prctl(PR_SET_DUMPABLE, 0);                       /* no core dump or ptrace of the kept password */
        (void)mlock(expert_pw, sizeof expert_pw);       /* keep it out of swap; failure is harmless */
    } else {
        expert = false;
        wipe_pw();
    }
    refresh_roots();
    panes_revalidate();
    button_set_text(&btn[B_MODE], mode_label());
    set_status(ST_OK, expert ? "EXPERT MODE (ENDS WHEN FILES CLOSES)" : "SIMPLE MODE");
}

static void do_edit(void) {
    Pane *p = AP();
    FmEntry *e = p->mode == PM_DIR ? entry_at(p, p->lv.cursor) : NULL;
    if (!e || !fm_edit_ok(e->type, e->name)) return;
    if (!open_file(p, e, true)) set_status(ST_WARN, "CANNOT EDIT %.60s", e->name);
}

static void do_action(Act a) {
    switch (a) {
    case A_REN:    do_rename(); break;
    case A_EDIT:   do_edit(); break;
    case A_COPY:   start_transfer(FM_OP_COPY); break;
    case A_MOVE:   start_transfer(FM_OP_MOVE); break;
    case A_DEL:    start_transfer(FM_OP_DELETE); break;
    case A_MKDIR:  do_mkdir(); break;
    case A_MARK:   mark_next(); break;
    case A_ALL:    mark_all_toggle(); break;
    case A_CLEAR:  if (AP()->mode == PM_DIR) lv_key(&AP()->lv, LV_KEY_MARK_CLEAR); break;
    case A_SORT:   if (AP()->mode == PM_DIR) pane_sort_next(AP()); break;
    case A_EJECT:  do_eject(); break;
    case A_SCAN:   do_rescan(); break;
    case A_UNPACK: do_unpack(); break;
    case A_MODE:   toggle_expert(); break;
    case A_EXIT:   running = false; break;
    case A_SWITCH: set_active(1 - act); break;
    case A_UP:     pane_up(AP()); break;
    case A_NONE:   break;
    }
}

/* ── main ────────────────────────────────────────────────────────────────── */

int main(int argc, char *argv[]) {
    setvbuf(stdout, NULL, _IOLBF, 0);       /* at boot stdout is a log file */

    const char *fb_device = (argc > 1) ? argv[1] : "/dev/fb0";
    const char *touch_device = (argc > 2) ? argv[2] : "/dev/input/touchscreen0";
    g_fb_path = fb_device; g_touch_path = touch_device;

    int lock_fd = acquire_instance_lock("file_manager");
    if (lock_fd < 0) {
        fprintf(stderr, "file_manager: another instance is already running\n");
        return 1;
    }

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGPIPE, SIG_IGN);

    hw_init();
    hw_set_backlight(100);

    config_init(&cfg);
    config_load(&cfg);                      /* a missing file just leaves the defaults */
    expert = fm_expert_at_start();          /* always Simple: Expert is never read from the config or saved */
    {   /* leftover private copies of earlier root edits: ours, older than a day */
        DIR *td = opendir("/tmp");
        struct dirent *de;
        while (td && (de = readdir(td))) {
            char tp[300]; struct stat ts;
            if (strncmp(de->d_name, "files-edit-", 11) != 0) continue;
            snprintf(tp, sizeof tp, "/tmp/%s", de->d_name);
            if (lstat(tp, &ts) == 0 && S_ISREG(ts.st_mode) && ts.st_uid == getuid() && time(NULL) - ts.st_mtime > 86400) unlink(tp);
        }
        if (td) closedir(td);
    }

    fb_set_bpp(fb_device, 32);
    Framebuffer fb;
    if (fb_init(&fb, fb_device) < 0) {
        fprintf(stderr, "file_manager: cannot open framebuffer %s\n", fb_device);
        return 1;
    }
    /* First frame before anything blocks (touch/config/mount); the screen is black until a frame is shown. */
    fb_clear(&fb, COLOR_BG);
    text_draw_centered(&fb, fb.width / 2, fb.height / 2, "LOADING...", COLOR_WHITE, 3);
    fb_swap(&fb);
    TouchInput touch;
    if (touch_init(&touch, touch_device) < 0) {
        fprintf(stderr, "no touch input, continuing from the gamepad and keyboard\n");
    }
    touch_set_screen_size(&touch, fb.width, fb.height);

    GamepadManager gp;
    gamepad_init(&gp);
    g_fb = &fb; g_touch = &touch; g_gp = &gp;

    Pointer ptr;
    pointer_init(&ptr);
    top_bar_init(&bar, true, false);
    memset(P, 0, sizeof P);
    memset(&dlg, 0, sizeof dlg);
    layout(&fb);
    rk_scan();

    int sticks = refresh_roots();
    printf("file_manager: %d root(s), %d stick(s), helper %s\n", n_roots, sticks, have_helper ? "present" : "absent");
    for (int k = 0; k < 2; k++) { P[k].sort = FM_SORT_NAME; pane_open_roots(&P[k]); }
    uz_begin_cycle(&zf, Z_LEFT);
    for (int k = 0; k < 2; k++) P[k].lv.lr_page = true;   /* Left / Right page the list, as in Ludfin */
    set_active(0);
    if (n_roots > 0) pane_enter_root(&P[0], 0);
    if (n_roots > 0) {
        int r = n_roots > 1 ? 1 : 0;
        for (int i = 0; i < n_roots; i++)
            if (roots[i].usb && !roots[i].dim) { r = i; break; }
        pane_enter_root(&P[1], r);
    }
    set_status(have_helper ? COLOR_WHITE : ST_WARN, have_helper ? "%d USB STICK%s" : "NO USB SUPPORT ON THIS SYSTEM (NO HELPER)", sticks, sticks == 1 ? "" : "S");

    bool needs_redraw = true, prev_eject_off = true, prev_edit_off = true;
    int  hdr_press = -1;
    uint32_t last_job_draw = 0;
    InputState in;
    memset(&in, 0, sizeof in);
    TouchGuard tguard;
    touch_guard_init(&tguard);

    while (running) {
        uint32_t now = get_time_ms();

        if (status[0] && now - status_ms > 6000) { status[0] = '\0'; needs_redraw = true; }
        if (status_dirty) { needs_redraw = true; status_dirty = false; }
        /* The bar's CPU / clock text alone: patched into the drawing buffer and its rectangle presented (top_bar_info_present);
         * a pending frame, a dialog over the bar, or text that moves another section draws the whole frame. */
        if (top_bar_tick(&bar, now)) {
            if (!needs_redraw && !dlg.active && top_bar_info_present(&fb, &bar, NULL)) pointer_repaint(&ptr);
            else needs_redraw = true;
        }

        bool eject_off = !(P[act].mode == PM_DIR && (P[act].root_usb || P[act].root_cd));
        btn[B_EJECT].disabled = eject_off;
        if (eject_off != prev_eject_off) { prev_eject_off = eject_off; needs_redraw = true; }
        {   /* EDIT: only on a plain text file under the cursor of the active pane (greyed, as EJECT is) */
            const FmEntry *ce = P[act].mode == PM_DIR ? entry_at(&P[act], P[act].lv.cursor) : NULL;
            bool edit_off = !(ce && fm_edit_ok(ce->type, ce->name));
            btn[B_EDIT].disabled = edit_off;
            if (edit_off != prev_edit_off) { prev_edit_off = edit_off; needs_redraw = true; }
        }

        /* A plug or pull in /dev: not while a copy runs or a dialog is open. */
        if (!job_active && !dlg.active && usb_follow(now)) needs_redraw = true;

        if (needs_redraw) {
            draw_all(&fb, &in);
            fb_swap(&fb);
            needs_redraw = false;
            last_job_draw = now;
            pointer_invalidate(&ptr);
            pointer_paint(&ptr, &fb);
        }

        touch_poll(&touch);
        TouchState ts = touch_get_state(&touch);
        /* A finger still down from the child (the terminal's EXIT fires on press) must not act on this screen:
         * its release would tap the row under it and open the same file again. */
        if (!touch_guard_pass(&tguard, ts.pressed || ts.held, now)) memset(&ts, 0, sizeof ts);
        gamepad_poll(&gp, &in, 0, 0, false);
        gamepad_tick(&gp, now);
        rk_poll(now);
        const ButtonState *bt = in.buttons;
        bool navkey = false;
        for (int i = 0; i < BTN_ID_COUNT; i++) if (btn_step(&bt[i])) navkey = true;
        pointer_update(&ptr, &in, ts.pressed, navkey || rk_qn > 0, &ts);
        bool touching = ts.pressed || ts.held;
        if (ts.pressed || ts.released || navkey || rk_qn > 0) needs_redraw = true;

        /* A frame that answered a dialog does nothing else: the key or tap that
         * closed it must not also act on the lists. */
        bool had_dialog = dlg.active;
        if (had_dialog) {
            rk_qn = 0;
            int a = modal_dialog_input(&dlg, &in, dialog_cancel_idx());
            if (a < 0) a = modal_dialog_update(&dlg, ts.x, ts.y, touching, now);
            if (a >= 0) dialog_answered(a);
            needs_redraw = true;
        }

        if (cook_active) { cook_frame(); needs_redraw = true; }
        if (up.active) { unpack_frame(); needs_redraw = true; }
        if (job_active && (!dlg.active || dlg_kind == D_PROGRESS)) {
            job_frame();
            if (now - last_job_draw >= 100 || !job_active || dlg_kind != D_PROGRESS) needs_redraw = true;
        } else if (!had_dialog && !dlg.active) {
            Act action = A_NONE;
            bool back_req = false;   /* Esc, Start, pad B leave; Backspace, Select: one folder up, or leave at the top */
            bool bar_exit = false;   /* the bar's back arrow: leave the app from any folder, like every app */

            /* the touch targets: action bar, top-bar exit, pane headers */
            for (int i = 0; i < B_COUNT; i++)
                if (button_check_tap(&btn[i], &ts, now)) action = btn_act[i];
            TbHit bar_hit = top_bar_touch(&bar, &ts);
            if (ts.pressed) {
                hdr_press = -1;
                for (int k = 0; k < 2; k++)
                    if (ts.x >= P[k].hdr.x && ts.x < P[k].hdr.x + P[k].hdr.w &&
                        ts.y >= P[k].hdr.y && ts.y < P[k].hdr.y + P[k].hdr.h) hdr_press = k;
            }
            if (ts.released) {
                if (bar_hit == TB_BACK) bar_exit = true;
                if (hdr_press >= 0 && ts.x >= P[hdr_press].hdr.x && ts.x < P[hdr_press].hdr.x + P[hdr_press].hdr.w &&
                    ts.y >= P[hdr_press].hdr.y && ts.y < P[hdr_press].hdr.y + P[hdr_press].hdr.h) {
                    if (hdr_press == act) pane_open_roots(&P[act]);      /* the active header opens the folder list */
                    else set_active(hdr_press);
                }
                hdr_press = -1;
            }
            /* the lists: touch on both, keys on the active one.  Paging keys (and their repeat) come
             * from gamepad.c through list_view; a paging key also reveals the focus ring. */
            for (int k = 0; k < 2; k++) {       /* the list widget does the multi-select keys and clicks (list_view.h multi_keys) */
                P[k].lv.multi_keys = P[k].mode == PM_DIR;
                P[k].lv.mark_skip = (P[k].mode == PM_DIR && P[k].has_up) ? 1 : 0;      /* ".." is never marked */
                P[k].lv.mod_shift = in.kb_shift; P[k].lv.mod_ctrl = in.kb_ctrl;
            }
            InputState lin = in;
            for (int pb = BTN_ID_PGUP; pb <= BTN_ID_END; pb++)
                if (btn_step(&in.buttons[pb])) zf.shown = true;

            /* Pad X marks the cursor row and steps down (A_MARK) and never opens; keyboard Space and Insert are marked inside list_view.  gamepad.c
             * latches X as ACTION (Keyboard Enter does too) and Space as JUMP (pad A does too), so the raw
             * keyboard reader says which key this frame was: Enter keeps ACTION, Space takes JUMP.  The
             * stripped copy is cleared before uz_input, so the zone code cannot also activate on it. */
            /* rk_poll reads after gamepad_poll, so a key landing between the two reaches the raw queue one
             * frame before the abstract latch: the owed flags carry that key into the next frame only. */
            static bool space_owed, enter_owed;
            bool kb_enter = rk_take(KEY_ENTER);
            bool kb_space = rk_take(KEY_SPACE);
            bool enter_now = kb_enter || enter_owed, space_now = space_owed;
            enter_owed = kb_enter && !lin.buttons[BTN_ID_ACTION].pressed;
            space_owed = kb_space && !lin.buttons[BTN_ID_JUMP].pressed;
            bool mark_key = false;      /* pad X only: Space and Insert mark inside list_view (multi_keys) */
            if (in.kb_mark_pressed) zf.shown = true;
            if (kb_space || space_now) lin.buttons[BTN_ID_JUMP].pressed = false;
            if (lin.buttons[BTN_ID_ACTION].pressed && !enter_now) { mark_key = true; lin.buttons[BTN_ID_ACTION].pressed = false; }
            if (mark_key) zf.shown = true;

            /* pad and abstract keys: one uz_input call per frame (Tab / RB, Shift+Tab / LB change pane; arrows stay in it;
             * Enter / A activate; X / Space mark; Esc / Backspace / B / Select / Start are back) */
            UiZone zones[UZ_ZONES];
            build_zones(zones);
            UzOut zo;
            uz_input(&zf, zones, Z_N, &lin, ts.pressed, &zo);
            if (zo.moved) needs_redraw = true;
            if (zf.zone == Z_LEFT || zf.zone == Z_RIGHT) {
                if (zf.zone - Z_LEFT != act) { int keep = zf.zone; set_active(keep - Z_LEFT); zf.zone = keep; }
            }
            for (int k = 0; k < 2; k++) {
                lv_focus_look(&P[k].lv, k == act, zf.shown && zf.zone == Z_LEFT + k);
                LvEvent ev = lv_input(&P[k].lv, &ts, (zf.zone == Z_LEFT + k) ? zo.list_in : NULL, now);
                if (ev == LV_EV_TAP && k != act) set_active(k);
                else if (ev == LV_EV_ACTIVATE) pane_activate(&P[k]);
                if (ev != LV_EV_NONE) needs_redraw = true;
            }
            if (zo.activate_row >= 0) pane_activate(&P[act]);
            if (zo.activate >= 0) {
                if (zf.zone == Z_BAR) bar_exit = true;      /* the bar's back arrow, as Enter on it */
                else action = btn_act[zo.activate];
            }
            if (zo.back) back_req = true;
            /* Esc, Start and pad B leave at once; Backspace and Select go up a folder */
            bool esc_exit = lin.buttons[BTN_ID_PAUSE].pressed || lin.buttons[BTN_ID_CANCEL].pressed;
            if (back_req) action = fm_back_exits(esc_exit, P[act].mode == PM_DIR) ? A_EXIT : A_UP;   /* the one back path */
            if (bar_exit) action = A_EXIT;
            if (mark_key) action = A_MARK;      /* mark_next(): toggle the cursor row, step down */

            /* keyboard */
            if (rk_take(KEY_F2))       action = A_REN;
            if (rk_take(KEY_F3))       action = A_SORT;
            if (rk_take(KEY_F4))       action = A_MODE;
            if (rk_take(KEY_F5))       action = A_COPY;
            if (rk_take(KEY_F6))       action = A_MOVE;
            if (rk_take(KEY_F7))       action = A_MKDIR;
            if (rk_take(KEY_F8) || rk_take(KEY_DELETE)) action = A_DEL;
            if (rk_take(KEY_F9))       action = A_SCAN;
            if (rk_take(KEY_F11))      action = A_UNPACK;
            if (rk_take(KEY_F10))      action = A_EXIT;
            if (rk_take(KEY_KPPLUS))   action = A_ALL;
            if (rk_take(KEY_KPMINUS))  action = A_CLEAR;
            rk_qn = 0;

            if (action != A_NONE) { do_action(action); needs_redraw = true; }
        }

        /* OPEN: give the screen, the panel and the pads to the child (the launcher's model), wait, take
         * them back, and draw everything again.  Nothing here draws or reads input while it runs. */
        if (open_pending) {
            open_pending = false;
            gamepad_close(&gp);
            touch_close(&touch);
            fb_close(&fb);
            int cst = -1;
            pid_t pid = fork();
            if (pid == 0) {
                execv(open_cmd.av[0], (char *const *)open_cmd.av);
                perror("file_manager: exec");
                _exit(127);
            } else if (pid > 0) {
                pid_t w;
                do { w = waitpid(pid, &cst, 0); } while (w == -1 && errno == EINTR);
            }
            fb_set_bpp(fb_device, 32);                  /* the child may have left 16 bpp */
            if (fb_init(&fb, fb_device) < 0) {
                fprintf(stderr, "file_manager: cannot reopen the screen after OPEN\n");
                break;
            }
            touch_init(&touch, touch_device);
            touch_set_screen_size(&touch, fb.width, fb.height);
            touch_drain_events(&touch);
            gamepad_init(&gp);
            memset(&in, 0, sizeof in);
            pointer_drain(&ptr);
            top_bar_layout(&bar);
            layout(&fb);
            root_edit_finish();                         /* a root edit: write the private copy back, then delete it */
            for (int k = 0; k < 2; k++) pane_reload(&P[k]);     /* the file may have changed; the cursor stays on it */
            if (pid < 0 || (WIFEXITED(cst) && WEXITSTATUS(cst) == 127)) set_status(ST_WARN, "CANNOT START THE VIEWER");
            hdr_press = -1; bar.press = TB_NONE;
            touch_guard_screen_changed(&tguard, get_time_ms());
            needs_redraw = true;
            continue;
        }

        if (button_take_dirty()) needs_redraw = true;

        bool ptr_moved = !needs_redraw && pointer_paint(&ptr, &fb);
        fb_overtemp_poll(&fb);
        bool lists_live = lv_needs_frames(&P[0].lv) || lv_needs_frames(&P[1].lv);
        usleep((needs_redraw || job_active || cook_active || up.active || ptr_moved || lists_live) ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US);
    }

    if (job_active) { fm_job_cancel(&job); fm_job_free(&job); }
    if (cook_active) cook_cancel();
    if (up.active) unpack_cancel();
    wipe_pw();
    if (cd_ours) cd_unmount();
    for (int k = 0; k < 2; k++) { fm_dir_free(&P[k].dir); lv_free(&P[k].lv); }
    hw_leds_off();
    hw_reload_config();
    hw_set_backlight(100);
    gamepad_close(&gp);
    touch_close(&touch);
    fb_close(&fb);
    return 0;
}
