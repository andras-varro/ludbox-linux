#include "retro_add.h"
#include "unpack_hint.h"
#include "../common/common.h"
#include "../common/arca_user.h"
#include "../common/list_view.h"
#include "../common/top_bar.h"
#include "../common/priv_ui.h"
#include "../common/usb_roots.h"
#include "../common/usb_watch.h"
#include "../common/focus_ring.h"
#include "../file_manager/fm_core.h"
#include "../file_manager/fm_unpack.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/wait.h>
#include <errno.h>

#define COLOR_BG RGB(20, 20, 30)
static void copy_str(char *dst, size_t n, const char *s) { if (n) snprintf(dst, n, "%.*s", (int)(n - 1), s); }
typedef struct { Framebuffer *fb; TouchInput *touch; GamepadManager *gm; Pointer *ptr; InputState in; TouchState ts; uint32_t now; } Ctx;

static void tick(Ctx *c)
{
    touch_poll(c->touch);
    c->ts = touch_get_state(c->touch);
    gamepad_poll(c->gm, &c->in, 0, 0, false);
    gamepad_tick(c->gm, c->now = get_time_ms());
    const ButtonState *k = c->in.buttons;
    bool nav = k[BTN_ID_UP].pressed || k[BTN_ID_DOWN].pressed || k[BTN_ID_LEFT].pressed || k[BTN_ID_RIGHT].pressed ||
               k[BTN_ID_JUMP].pressed || k[BTN_ID_ACTION].pressed || k[BTN_ID_BACK].pressed || k[BTN_ID_PAUSE].pressed;
    pointer_update(c->ptr, &c->in, c->ts.pressed, nav, &c->ts);   /* a click becomes this frame's touch; keys hide the arrow */
    ui_frame_service();
}
static void present(Ctx *c)
{
    pointer_invalidate(c->ptr);
    fb_swap(c->fb);
    pointer_paint(c->ptr, c->fb);
}

/* A modal with `n` buttons; returns the index pressed, cancel_idx on Esc/B.  `draw` paints the screen behind. */
static int ask(Ctx *c, const char *title, const char *text, int n, const char *const *lab, int cancel_idx)
{
    ModalDialog d;
    modal_dialog_init(&d, title, text, n);
    for (int i = 0; i < n; i++) modal_dialog_set_button(&d, i, lab[i], i == cancel_idx ? BTN_COLOR_INFO : BTN_COLOR_PRIMARY, COLOR_WHITE);
    modal_dialog_set_focus(&d, n > 1 && cancel_idx == n - 1 ? 0 : cancel_idx);
    modal_dialog_show(&d);
    bool touched = false;
    for (;;) {
        tick(c);
        if (!c->ts.pressed && !c->ts.held && !c->ts.released) touched = true;
        int a = modal_dialog_input(&d, &c->in, cancel_idx);
        if (a < 0) a = modal_dialog_update(&d, c->ts.x, c->ts.y, touched && (c->ts.pressed || c->ts.held), c->now);
        if (a >= 0) return a >= n ? cancel_idx : a;
        fb_clear(c->fb, COLOR_BG);
        modal_dialog_draw(&d, c->fb);
        present(c);
        usleep(16000);
    }
}
static void note(Ctx *c, const char *title, const char *text) { const char *l[1] = { "OK" }; ask(c, title, text, 1, l, 0); }

/* ---- the browser ---- */
/* Marked items (full paths, kept while browsing folders): SELECT adds them all; with none marked it adds the row. */
enum { MK_MAX = 32 };
static char g_mk[MK_MAX][FM_PATH_MAX];
static int g_nmk;
static int mk_find(const char *p) { for (int i = 0; i < g_nmk; i++) if (!strcmp(g_mk[i], p)) return i; return -1; }
static bool mk_toggle(const char *p)       /* false when the list is full */
{
    int i = mk_find(p);
    if (i >= 0) { memmove(g_mk[i], g_mk[i + 1], (size_t)(g_nmk - i - 1) * sizeof g_mk[0]); g_nmk--; return true; }
    if (g_nmk >= MK_MAX) return false;
    copy_str(g_mk[g_nmk++], sizeof g_mk[0], p);
    return true;
}
typedef struct { FmDir d; char path[FM_PATH_MAX]; int roots; char rootn[16][64]; int nroot; } Br;
static unsigned g_usb_sig;                    /* usb_disk_sig() when the roots were last built */
static uint32_t g_usb_next;                   /* next time to look at /dev while on the roots */
static int br_count(void *x) { Br *b = x; return (b->path[0] ? 1 : 0) + (b->roots ? b->nroot : b->d.n); }
static void br_row(void *x, int i, LvRow *o)
{
    static char det[48];
    Br *b = x;
    if (b->path[0]) { if (i == 0) { o->title = ".."; o->glyph = LV_GLYPH_UP; return; } i--; }
    if (b->roots) { o->title = b->rootn[i]; o->glyph = LV_GLYPH_FOLDER; return; }
    const FmEntry *e = &b->d.e[i];
    o->title = e->name;
    o->glyph = e->type == FM_T_DIR ? LV_GLYPH_FOLDER : LV_GLYPH_FILE;
    {
        char fp[FM_PATH_MAX];
        if (g_nmk && fm_path_join(b->path, e->name, fp, sizeof fp) && mk_find(fp) >= 0) o->glyph = LV_GLYPH_CHECKED;   /* marked */
    }
    fm_entry_detail(e, det, sizeof det);
    o->detail = det;
}
static void br_load(Br *b, ListView *lv, const char *path)
{
    char want[FM_PATH_MAX];
    copy_str(want, sizeof want, path);                /* `path` may be b->path itself: copy before it is overwritten */
    path = want;
    fm_dir_free(&b->d);
    b->d.n = 0; b->roots = 0;
    copy_str(b->path, sizeof b->path, path);
    if (!path[0]) {                                   /* the roots: plugged-in sticks, else home */
        UsbRoot usb[USB_ROOTS_MAX];                   /* asks for the mount: a stick nobody opened in Files is listed too */
        g_usb_sig = usb_disk_sig();                   /* before the mount: a node arriving during it is seen next */
        int nu = usb_roots_scan(usb, USB_ROOTS_MAX, NULL, 0, NULL);
        b->nroot = 0;
        for (int i = 0; i < nu && b->nroot < 16; i++) copy_str(b->rootn[b->nroot++], sizeof b->rootn[0], usb[i].path);
        if (!b->nroot) { snprintf(b->rootn[0], sizeof b->rootn[0], "%s", getenv("HOME") ? getenv("HOME") : "/"); b->nroot = 1; }
        b->roots = 1;
    } else if (fm_dir_read(path, FM_SORT_NAME, &b->d) != 0) b->d.n = 0;
    lv_reset(lv);
    lv_sync(lv);
}
/* The chosen item's full path (cursor row), or "" for ".." and an empty list. */
static bool br_cur(Br *b, int cur, char *out, size_t n, bool *dir)
{
    if (b->path[0]) { if (cur == 0) return false; cur--; }
    if (cur < 0) return false;
    if (b->roots) { if (cur >= b->nroot) return false; copy_str(out, n, b->rootn[cur]); *dir = true; return true; }
    if (cur >= b->d.n) return false;
    *dir = b->d.e[cur].type == FM_T_DIR;
    return fm_path_join(b->path, b->d.e[cur].name, out, n);
}

/* A mount root (or the roots view) is a whole stick, never one game: opening it stays allowed, marking it does not. */
static bool br_is_root(const Br *b, const char *p, bool dir) { return b->roots || (dir && !strncmp(p, "/media/usb", 10) && !strchr(p + 10, '/')); }
/* The list widget keeps no marks here: they are the path-keyed g_mk above, so they survive a change of folder.
 * list_view calls these for Space / Insert, Shift+arrows, Ctrl and Shift clicks (multi_keys); g_full says the 32 are used up. */
static bool g_full;
static bool br_is_marked(void *x, int row)
{
    char p[FM_PATH_MAX]; bool dir;
    return g_nmk && br_cur(x, row, p, sizeof p, &dir) && mk_find(p) >= 0;
}
static void br_set_mark(void *x, int row, bool on)
{
    char p[FM_PATH_MAX]; bool dir;
    if (!br_cur(x, row, p, sizeof p, &dir) || br_is_root(x, p, dir) || (mk_find(p) >= 0) == on) return;
    if (!mk_toggle(p)) g_full = true;
}

/* The top-bar title: the roots say what this is, a folder shows its path cut from the left (its end matters). */
static void bar_title(TopBar *bar, const Br *b)
{
    static char t[FM_PATH_MAX + 8];
    int maxw = SCREEN_SAFE_WIDTH - 330;
    if (b->roots || !b->path[0]) { bar->title = "ADD GAMES"; }
    else {
        snprintf(t, sizeof t, "%s", b->path);
        for (const char *s = b->path; text_measure_width(t, 2) > maxw && *s; s++) snprintf(t, sizeof t, "...%s", s);
        bar->title = t;
    }
    bar->title_color = COLOR_WHITE;
    bar->title_cut = true;
}

static int guess_for(const AddSys *s, int n, const char *path, bool dir)
{
    const char *base = fm_base(path);
    if (!dir) return add_guess_system(s, n, base);
    DIR *d = opendir(path);
    struct dirent *e;
    int g = -1;
    while (d && g < 0 && (e = readdir(d))) g = add_guess_system(s, n, e->d_name);
    if (d) closedir(d);
    return g;
}

/* The system chooser: a list of installed systems, prefilled; Enter/tap twice or OK picks.  Returns an index or -1. */
static const AddSys *g_ss; static int g_nss, g_pre = -1, g_cur = 0;
static int ss_n(void *x) { (void)x; return g_nss; }
static void ss_row(void *x, int i, LvRow *o)
{
    static char ex[48], ti[64];
    (void)x;
    o->title = g_ss[i].name;
    {                                                 /* the X marks the row under the cursor; "(SUGGESTED)" stays on the guessed row */
        o->glyph = add_chooser_marked(i, g_cur) ? LV_GLYPH_CHECKED : LV_GLYPH_BLANK;   /* the X is the cursor row; the guess only started it there */
        if (i == g_pre) { snprintf(ti, sizeof ti, "%.40s  (SUGGESTED)", g_ss[i].name); o->title = ti; }
    }
    snprintf(ex, sizeof ex, "%.40s%s", g_ss[i].exts, strlen(g_ss[i].exts) > 40 ? ".." : "");   /* a long list must not run over the name */
    o->detail = ex;
}
static int choose_system(Ctx *c, const AddSys *s, int n, int pre, const char *item)
{
    g_ss = s; g_nss = n; g_pre = pre >= 0 && pre < n ? pre : -1;
    ListView lv;
    int top = SCREEN_SAFE_TOP + fb_ui_pc(60), bot = SCREEN_SAFE_BOTTOM - fb_ui_pc(52);
    lv_init(&lv, (LvSource){ ss_n, ss_row, NULL }, (UiRect){ SCREEN_SAFE_LEFT + 8, top, SCREEN_SAFE_WIDTH - 16, bot - top }, fb_ui_pc(34));
    lv.active = true; lv.jump_activates = true;
    lv_sync(&lv);
    g_cur = add_chooser_start(pre, n);
    if (pre >= 0) lv_move_to(&lv, g_cur);
    UiRect ok = { SCREEN_SAFE_LEFT + 8, bot + fb_ui_pc(8), SCREEN_SAFE_WIDTH / 2 - 12, fb_ui_pc(40) };
    UiRect cn = { SCREEN_SAFE_LEFT + SCREEN_SAFE_WIDTH / 2 + 4, ok.y, ok.w, ok.h };
    int res = -2, focus = 0;                          /* focus 0 list, 1 OK, 2 CANCEL */
    int press = 0;
    while (res == -2) {
        tick(c);
        lv.active = focus == 0;
        LvEvent ev = lv_input(&lv, &c->ts, &c->in, c->now);
        const ButtonState *bt = c->in.buttons;
        g_cur = lv.cursor;                                /* the X follows the cursor */
        if (ev == LV_EV_ACTIVATE) res = lv.cursor;
        if (c->ts.pressed) press = (c->ts.x >= ok.x && c->ts.x < ok.x + ok.w && c->ts.y >= ok.y && c->ts.y < ok.y + ok.h) ? 1 :
                                   (c->ts.x >= cn.x && c->ts.x < cn.x + cn.w && c->ts.y >= cn.y && c->ts.y < cn.y + cn.h) ? 2 : 0;
        if (c->ts.released && press) {
            UiRect r = press == 1 ? ok : cn;
            if (c->ts.x >= r.x && c->ts.x < r.x + r.w && c->ts.y >= r.y && c->ts.y < r.y + r.h) res = press == 1 ? lv.cursor : -1;
            press = 0;
        }
        if (focus == 0 && bt[BTN_ID_DOWN].pressed && lv.cursor == lv.count - 1) focus = 1;
        else if (focus && bt[BTN_ID_UP].pressed) focus = 0;
        else if (focus && (bt[BTN_ID_LEFT].pressed || bt[BTN_ID_RIGHT].pressed)) focus = 3 - focus;
        else if (focus && (bt[BTN_ID_JUMP].pressed || bt[BTN_ID_ACTION].pressed)) res = focus == 1 ? lv.cursor : -1;
        if (bt[BTN_ID_BACK].pressed || bt[BTN_ID_PAUSE].pressed || bt[BTN_ID_CANCEL].pressed) res = -1;
        fb_clear(c->fb, COLOR_BG);
        char t[96];
        snprintf(t, sizeof t, "ADD %.40s TO:", item);
        fb_draw_text(c->fb, SCREEN_SAFE_LEFT + 8, SCREEN_SAFE_TOP + fb_ui_pc(24), t, COLOR_WHITE, fb_ui_text(2));
        lv_draw(c->fb, &lv, "NO SYSTEMS");
        fb_fill_rect(c->fb, ok.x, ok.y, ok.w, ok.h, RGB(40, 110, 60)); fb_fill_rect(c->fb, cn.x, cn.y, cn.w, cn.h, RGB(90, 60, 60));
        text_draw_centered(c->fb, ok.x + ok.w / 2, ok.y + ok.h / 2, "OK", COLOR_WHITE, fb_ui_text(2));
        text_draw_centered(c->fb, cn.x + cn.w / 2, cn.y + cn.h / 2, "CANCEL", COLOR_WHITE, fb_ui_text(2));
        if (focus == 1) ui_focus_ring(c->fb, ok.x, ok.y, ok.w, ok.h, 0, false);
        if (focus == 2) ui_focus_ring(c->fb, cn.x, cn.y, cn.w, cn.h, 0, false);
        present(c);
        usleep(16000);
    }
    lv_free(&lv);
    memset(&c->in, 0, sizeof c->in);
    return res;
}

/* Copy src (file or folder) into dstdir by a FmJob, with a progress dialog.  0 ok, -1 failed or cancelled. */
static void remove_tree(const char *path);

static int g_bi, g_bn;                           /* one progress across a batch: this file of that many */
static void progress_title(char *t, size_t n, const char *base) { if (g_bn > 1) snprintf(t, n, "%s %d OF %d", base, g_bi <= g_bn ? g_bi : g_bn, g_bn); else snprintf(t, n, "%s", base); }

static int copy_item(Ctx *c, const char *src, const char *dstdir, char *err, size_t en)
{
    char ttl[48];
    g_bi++;
    progress_title(ttl, sizeof ttl, "ADDING");
    char sdir[FM_PATH_MAX];
    fm_path_parent(src, sdir, sizeof sdir);
    const char *name = fm_base(src);
    const char *names[1] = { name };
    FmJob j;
    char made[FM_PATH_MAX];
    struct stat mst;
    bool fresh = fm_path_join(dstdir, name, made, sizeof made) && lstat(made, &mst) != 0;   /* only what this copy creates is removed again */
    if (fm_job_init(&j, FM_OP_COPY, sdir, dstdir, names, 1, err, en) != 0) return -1;
    ModalDialog d;
    modal_dialog_init(&d, ttl, "", 1);
    modal_dialog_set_button(&d, 0, "CANCEL", BTN_COLOR_INFO, COLOR_WHITE);
    modal_dialog_set_focus(&d, 0);
    modal_dialog_show(&d);
    d.keep_open = true;
    int rc = 0, pct = -1;
    for (;;) {
        tick(c);
        uint32_t t0 = get_time_ms();
        FmJobState st = FM_J_RUN;
        while (st == FM_J_RUN && get_time_ms() - t0 < 12) st = fm_job_step(&j, 262144);
        if (st == FM_J_CONFLICT) fm_job_decide(&j, FM_DECIDE_SKIP);
        else if (st == FM_J_ERROR) { snprintf(err, en, "%.60s", j.err_msg); fm_job_ack_error(&j, true); rc = -1; break; }
        else if (st == FM_J_DONE) break;
        else if (st == FM_J_CANCELLED) { rc = -1; snprintf(err, en, "CANCELLED"); break; }
        int a = modal_dialog_input(&d, &c->in, 0);
        if (a < 0) a = modal_dialog_update(&d, c->ts.x, c->ts.y, c->ts.pressed || c->ts.held, c->now);
        if (a >= 0) { fm_job_cancel(&j); continue; }
        char t[16], nm[96];
        fm_format_size(j.bytes_done, t, sizeof t);
        lv_fit(nm, sizeof nm, fm_base(fm_job_current(&j)), 380, 2);
        pct = fm_job_pct(&j, pct, false);
        modal_dialog_set_progress(&d, pct);
        char ps[8] = "";
        if (pct >= 0) snprintf(ps, sizeof ps, "%d%%  ", pct);
        if (j.files_total >= 0) snprintf(d.message, sizeof d.message, "%.70s\n%s%s  %d OF %d FILES", nm, ps, t, fm_progress_index(j.files_done, j.files_total, true), j.files_total);
        else snprintf(d.message, sizeof d.message, "%.70s\n%s  %d FILES", nm, t, j.files_done);
        fb_clear(c->fb, COLOR_BG);
        modal_dialog_draw(&d, c->fb);
        present(c);
    }
    fm_job_free(&j);
    if (rc != 0 && fresh) remove_tree(made);   /* a cancelled or failed copy leaves no half game behind */
    return rc;
}

/* An archive keeps the modes it was packed with (often 0600): make the unpacked library readable for every profile. */
static void share_readable(const char *dest)
{
    pid_t pid = fork();
    if (pid == 0) { execlp("chmod", "chmod", "-R", "u+rwX,go+rX", "--", dest, (char *)NULL); _exit(127); }
    if (pid > 0) { int st; while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { } }
}

static int unpack_item(Ctx *c, const char *src, const char *roms, char *err, size_t en)
{
    char dest[FM_PATH_MAX], dn[FM_NAME_MAX], sdir[FM_PATH_MAX];
    if (!fm_archive_dest_name(roms, fm_base(src), dn, sizeof dn) || !fm_path_join(roms, dn, dest, sizeof dest)) { snprintf(err, en, "BAD NAME"); return -1; }
    fm_path_parent(src, sdir, sizeof sdir);
    char ttl[48];
    g_bi++;
    progress_title(ttl, sizeof ttl, "UNPACKING");
    FmUnpack u;
    if (fmu_start(&u, src, fm_base(src), dest, sdir, fm_base(src)) != 0) { snprintf(err, en, "%.60s", u.err); return -1; }
    ModalDialog d;
    modal_dialog_init(&d, ttl, "", 1);
    modal_dialog_set_button(&d, 0, "CANCEL", BTN_COLOR_INFO, COLOR_WHITE);
    modal_dialog_set_focus(&d, 0);
    modal_dialog_show(&d);
    d.keep_open = true;
    for (;;) {
        tick(c);
        FmuState st = fmu_step(&u, c->now);
        if (st == FMU_DONE) { share_readable(dest); return 0; }
        if (st == FMU_FAIL) { snprintf(err, en, "%.60s", u.err); return -1; }
        int a = modal_dialog_input(&d, &c->in, 0);
        if (a < 0) a = modal_dialog_update(&d, c->ts.x, c->ts.y, c->ts.pressed || c->ts.held, c->now);
        if (a >= 0) { fmu_cancel(&u); snprintf(err, en, "CANCELLED"); return -1; }
        int pct = fmu_percent(&u);
        modal_dialog_set_progress(&d, pct);
        if (pct >= 0) snprintf(d.message, sizeof d.message, "%.60s\n%d%%  %d FILES", fm_base(src), pct, u.count);
        else snprintf(d.message, sizeof d.message, "%.60s\n%d FILES", fm_base(src), u.count);
        fb_clear(c->fb, COLOR_BG);
        modal_dialog_draw(&d, c->fb);
        present(c);
    }
}

/* Remove a file or folder tree (a replaced entry, or a staging folder).  Best effort. */
static void remove_tree(const char *path)
{
    char pd[FM_PATH_MAX], err[80];
    fm_path_parent(path, pd, sizeof pd);
    const char *dn[1] = { fm_base(path) };
    FmJob j;
    if (fm_job_init(&j, FM_OP_DELETE, pd, NULL, dn, 1, err, sizeof err) != 0) return;
    FmJobState st;
    do st = fm_job_step(&j, 1 << 30); while (st == FM_J_RUN);
    fm_job_free(&j);
}

/* Copy under a name that is free: FmJob copies under the source name, so copy into a fresh hidden staging
 * folder inside the target, then rename() the result to `uniq` (a name that does not exist, so nothing is
 * overwritten) and remove the staging folder. */
static int copy_as(Ctx *c, const char *src, const char *roms, const char *uniq, char *err, size_t en)
{
    char stg[FM_PATH_MAX], from[FM_PATH_MAX], to[FM_PATH_MAX];
    if (!fm_path_join(roms, ".add-XXXXXX", stg, sizeof stg) || !mkdtemp(stg)) { snprintf(err, en, "NO STAGING FOLDER"); return -1; }
    int rc = copy_item(c, src, stg, err, en);
    if (rc == 0) {
        if (!fm_path_join(stg, fm_base(src), from, sizeof from) || !fm_path_join(roms, uniq, to, sizeof to) ||
            access(to, F_OK) == 0 || rename(from, to) != 0) { snprintf(err, en, "COULD NOT RENAME"); rc = -1; }
    }
    remove_tree(stg);
    return rc;
}

/* The unpacked result sits in a staging folder inside the library: rename it into place (same file system). */
static int move_staged(const char *from, const char *roms, const char *name, char *err, size_t en)
{
    char to[FM_PATH_MAX];
    if (!fm_path_join(roms, name, to, sizeof to) || access(to, F_OK) == 0 || rename(from, to) != 0) { snprintf(err, en, "COULD NOT MOVE"); return -1; }
    return 0;
}

/* Files that travel with a game.  g_missing counts .m3u entries that could not be brought along. */
static int g_missing;

static bool is_file(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISREG(st.st_mode); }

/* Read a small text file whole (an .m3u: 64 KB at most).  NULL when unreadable. */
static char *slurp(const char *p)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    char *b = malloc(65537);
    if (!b) { fclose(f); return NULL; }
    size_t r = fread(b, 1, 65536, f);
    b[r] = 0;
    fclose(f);
    return b;
}

/* How many files an .m3u will bring along (the entries that exist beside it and are safe). */
static int m3u_extra(const char *src)
{
    char *t = slurp(src), sdir[FM_PATH_MAX], ln[FM_PATH_MAX], p[FM_PATH_MAX];
    int n = 0;
    if (!t) return 0;
    fm_path_parent(src, sdir, sizeof sdir);
    const char *q = t;
    while (add_m3u_next(&q, ln, sizeof ln))
        if (add_rel_safe(ln) && fm_path_join_rel(sdir, ln, p, sizeof p) && is_file(p)) n++;
    free(t);
    return n;
}

/* A data file whose reader needs a descriptor beside it (.mdf -> .mds): copy that descriptor into destdir. */
static void bring_sidecar(Ctx *c, const char *src, const char *destdir)
{
    char sc[FM_NAME_MAX], sdir[FM_PATH_MAX], from[FM_PATH_MAX], to[FM_PATH_MAX], err[80];
    if (!add_sidecar_name(fm_base(src), sc, sizeof sc)) return;
    fm_path_parent(src, sdir, sizeof sdir);
    if (!fm_path_join(sdir, sc, from, sizeof from) || !is_file(from) || !fm_path_join(destdir, sc, to, sizeof to)) { g_missing++; return; }
    if (access(to, F_OK) == 0) return;
    err[0] = 0;
    if (copy_item(c, from, destdir, err, sizeof err) != 0) g_missing++;
}

/* .cue / .gdi: copy the track files it names (resolved beside the source) into destdir.  A name with a path part,
 * a missing file or a failed copy is counted in g_missing, never fatal; a file already there is left alone. */
static void bring_refs(Ctx *c, const char *src, const char *destdir)
{
    const char *dt = strrchr(fm_base(src), '.');
    bring_sidecar(c, src, destdir);
    if (!dt || (strcasecmp(dt, ".cue") && strcasecmp(dt, ".gdi"))) return;
    int gdi = !strcasecmp(dt, ".gdi");
    char *t = slurp(src), sdir[FM_PATH_MAX], ref[FM_NAME_MAX], from[FM_PATH_MAX], to[FM_PATH_MAX], err[80];
    if (!t) return;
    fm_path_parent(src, sdir, sizeof sdir);
    const char *q = t;
    while (add_ref_next(&q, gdi, ref, sizeof ref)) {
        if (!add_ref_safe(ref) || !fm_path_join(sdir, ref, from, sizeof from) || !is_file(from)) { g_missing++; continue; }
        if (!fm_path_join(destdir, ref, to, sizeof to)) { g_missing++; continue; }
        if (access(to, F_OK) == 0) continue;
        err[0] = 0;
        if (copy_item(c, from, destdir, err, sizeof err) != 0) g_missing++;
    }
    free(t);
}

/* .m3u: copy every entry that exists beside it, keeping the relative layout so the list still resolves; an entry
 * that is missing, unsafe (absolute, "..") or fails to copy is counted in g_missing, never fatal.  An entry
 * already in the library is left alone. */
static void bring_m3u_files(Ctx *c, const char *src, const char *roms)
{
    char *t = slurp(src), sdir[FM_PATH_MAX], ln[FM_PATH_MAX], from[FM_PATH_MAX], to[FM_PATH_MAX], err[80];
    if (!t) return;
    fm_path_parent(src, sdir, sizeof sdir);
    const char *q = t;
    while (add_m3u_next(&q, ln, sizeof ln)) {
        if (!add_rel_safe(ln) || !fm_path_join_rel(sdir, ln, from, sizeof from) || !is_file(from)) { g_missing++; continue; }
        if (!fm_path_join_rel(roms, ln, to, sizeof to)) { g_missing++; continue; }
        if (access(to, F_OK) == 0) continue;
        char td[FM_PATH_MAX];
        fm_path_parent(to, td, sizeof td);
        if (arca_mkdirs(td) != 0 && access(td, F_OK) != 0) { g_missing++; continue; }
        err[0] = 0;
        if (copy_item(c, from, td, err, sizeof err) != 0) g_missing++;
        else bring_refs(c, from, td);
    }
    free(t);
}

/* A per-game options file beside the source ("<name>.opt", else "<name without extension>.opt") goes to
 * "<final name>.opt" in the library, where the frontend reads it. */
static void bring_opt(const char *src, const char *roms, const char *fin)
{
    char a[FM_NAME_MAX + 8], b[FM_NAME_MAX + 8], sdir[FM_PATH_MAX], sp[FM_PATH_MAX], tn[FM_NAME_MAX + 8], tp[FM_PATH_MAX];
    add_opt_sources(fm_base(src), a, sizeof a, b, sizeof b);
    fm_path_parent(src, sdir, sizeof sdir);
    const char *cand[2] = { a, b };
    add_opt_target(fin, tn, sizeof tn);
    if (!fm_path_join(roms, tn, tp, sizeof tp)) return;
    for (int i = 0; i < 2; i++) {
        if (!fm_path_join(sdir, cand[i], sp, sizeof sp) || !is_file(sp)) continue;
        FILE *in = fopen(sp, "rb"), *out = in ? fopen(tp, "wb") : NULL;
        if (out) {
            char buf[4096];
            size_t r;
            while ((r = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, r, out);
            fclose(out);
            chmod(tp, 0644);
        }
        if (in) fclose(in);
        return;
    }
}

/* One chosen item: duplicates, then copy or unpack; an .m3u brings its disc files, an .opt beside the item comes along.
 * 1 added, 2 already in the library (identical), 0 not added (message set).  fin = the name it has in the library. */
static int add_one(Ctx *c, const AddSys *sys, const char *src, bool dir, bool decided, char *msg, size_t mn, char *fin, size_t fn)
{
    if (fn) fin[0] = 0;
    const char *name = fm_base(src);
    char err[120] = "", uniq[FM_NAME_MAX] = "", clashp[FM_PATH_MAX] = "", sp[FM_PATH_MAX], key[300];
    (void)arca_mkdirs(sys->roms);
    bool arc = !dir && fm_archive_kind(name) != FM_ARC_NONE;
    bool unpack = arc && unpack_hint(sys->exts, name);
    if (!dir && !arc && unpack_hint(sys->exts, name)) { snprintf(msg, mn, "CANNOT UNPACK THAT HERE - UNZIP IT FIRST"); return 0; }
    bool moved = false;
    char stg[FM_PATH_MAX] = "";
    if (unpack) {          /* unpack aside, settle to what adding the content itself gives, then go through the checks below */
        char dn[FM_NAME_MAX], staged[FM_PATH_MAX];
        if (!fm_path_join(sys->roms, ".add-XXXXXX", stg, sizeof stg) || !mkdtemp(stg)) { stg[0] = 0; snprintf(msg, mn, "NO STAGING FOLDER"); return 0; }
        if (!fm_archive_dest_name(stg, name, dn, sizeof dn) || unpack_item(c, src, stg, err, sizeof err) != 0) {
            snprintf(msg, mn, "NOT ADDED: %.60s", err[0] ? err : "BAD NAME");
            remove_tree(stg);
            return 0;
        }
        static char sbuf[FM_PATH_MAX];
        dir = add_settle_unpacked(stg, dn, sys, staged, sizeof staged) == 0;
        snprintf(sbuf, sizeof sbuf, "%s", staged);
        src = sbuf; name = fm_base(sbuf); unpack = false; moved = true;
    }
    add_title_key(name, key, sizeof key);
    FmDir ex;
    memset(&ex, 0, sizeof ex);
    enum { CAP = 400 };
    const char *nm[CAP];
    int ident[CAP], n = 0, ret = 0;
    if (!unpack && fm_dir_read(sys->roms, FM_SORT_NAME, &ex) == 0) {
        for (int i = 0; i < ex.n && n < CAP; i++) {
            char p[FM_PATH_MAX], k[300];
            ident[n] = 0;
            add_title_key(ex.e[i].name, k, sizeof k);
            /* cheap first: only the same name or the same title key is compared (size, then content) */
            if ((!strcmp(ex.e[i].name, name) || (key[0] && !strcmp(k, key))) && fm_path_join(sys->roms, ex.e[i].name, p, sizeof p))
                ident[n] = add_path_same(src, p) == 1;
            nm[n++] = ex.e[i].name;
        }
    }
    int clash = -1;
    AddDecision dec = n ? add_decide(key, nm, ident, n, &clash) : ADD_GO;
    if (dec == ADD_SKIP_IDENTICAL) {
        for (int i = 0; i < n; i++) if (ident[i]) { copy_str(fin, fn, nm[i]); break; }
        snprintf(msg, mn, "ALREADY IN THE LIBRARY"); ret = 2; goto out;
    }
    bool replace = false, bundle = false;
    int sib = (n && dec == ADD_ASK_SAME_TITLE && !dir) ? add_disc_find_sibling(name, nm, n) : -1;   /* a sibling disc has the same extension: never the .bin of another disc's .cue */
    if (dec == ADD_ASK_SAME_TITLE && decided && add_bundle_fmt(sys, name) && !dir && sib >= 0) dec = ADD_GO;   /* the batch already asked about these discs */
    if (dec == ADD_ASK_SAME_TITLE && !decided && add_bundle_fmt(sys, name) && !dir && sib >= 0) {
        char t[160];
        snprintf(t, sizeof t, "%.50s\nLOOKS LIKE ANOTHER DISC OF\n%.50s", name, nm[sib]);
        const char *lab[3] = { "ONE ENTRY", "KEEP SEPARATE", "CANCEL" };
        int a = ask(c, "ONE ENTRY FOR ALL DISCS?", t, 3, lab, 2);
        if (a == 2) { snprintf(msg, mn, "CANCELLED"); goto out; }
        bundle = a == 0;
        dec = ADD_GO;                                     /* a sibling disc is no duplicate: add it as it is */
    }
    if (dec == ADD_ASK_SAME_TITLE) {
        char t[160];
        snprintf(t, sizeof t, "%.50s\nLOOKS LIKE THE SAME GAME AS\n%.50s", name, nm[clash]);
        const char *lab[3] = { "KEEP BOTH", "REPLACE OLD", "CANCEL" };
        int a = ask(c, "ALREADY THERE?", t, 3, lab, 2);
        if (a == 2) { snprintf(msg, mn, "CANCELLED"); goto out; }
        replace = a == 1;
        if (replace) fm_path_join(sys->roms, nm[clash], clashp, sizeof clashp);
    }
    if (!fm_path_join(sys->roms, name, sp, sizeof sp)) goto out;
    if (!unpack) {
        /* the exact name is taken (and not by the entry being replaced): KEEP BOTH under a free name */
        bool taken_by_old = replace && !strcmp(clashp, sp);
        if (access(sp, F_OK) == 0 && !taken_by_old) {
            add_unique_name(name, dir, nm, n, uniq, sizeof uniq);
            char up[FM_PATH_MAX];
            if (!strcmp(uniq, name) || !fm_path_join(sys->roms, uniq, up, sizeof up) || access(up, F_OK) == 0) {
                snprintf(msg, mn, "A DIFFERENT ITEM WITH THAT NAME EXISTS"); goto out;
            }
        }
    }
    if (clashp[0]) remove_tree(clashp);
    int rc = moved ? move_staged(src, sys->roms, uniq[0] ? uniq : name, err, sizeof err)
           : uniq[0] ? copy_as(c, src, sys->roms, uniq, err, sizeof err)
                     : copy_item(c, src, sys->roms, err, sizeof err);
    if (rc != 0) { snprintf(msg, mn, "NOT ADDED: %.60s", err); goto out; }
    const char *finname = uniq[0] ? uniq : name;
    if (!unpack) {
        if (!dir && !moved) {
            char ex3[8];
            const char *dt = strrchr(name, '.');
            snprintf(ex3, sizeof ex3, "%s", dt ? dt + 1 : "");
            if (!strcasecmp(ex3, "m3u")) bring_m3u_files(c, src, sys->roms);
            bring_refs(c, src, sys->roms);
            bring_opt(src, sys->roms, finname);
        }
        copy_str(fin, fn, finname);
    } else copy_str(fin, fn, name);
    const AddBundleFmt *bf = bundle ? add_bundle_fmt(sys, finname) : NULL;
    if (bf && !uniq[0]) {                                 /* one bundle entry (.m3u, or .uae on Amiga) over every disc of the game now in the library */
        const char *mem[MK_MAX];
        int md[MK_MAX], mg[MK_MAX], k = 0;
        k = add_disc_members(finname, nm, n, mem, MK_MAX);   /* same extension only: a .cue is not a sibling of another disc's .bin */
        char m3u[MK_MAX * (FM_NAME_MAX + 1) + 8192], tt[64], tn[FM_NAME_MAX], mp[FM_PATH_MAX];
        if (k >= 2 && add_disc_groups(mem, k, mg, md) > 0) {
            for (int i = 0; i < k; i++) mg[i] = mg[i] == 0 ? 0 : -1;
            add_disc_key(finname, tt, sizeof tt);
            snprintf(tn, sizeof tn, "%.200s.%s", tt, bf->ext);
            if (add_bundle_write(bf, sys->roms, mem, md, k, mg, 0, m3u, sizeof m3u, tt, 0) > 0 && fm_path_join(sys->roms, tn, mp, sizeof mp)) {
                FILE *f = fopen(mp, "wb");
                if (f) { fputs(m3u, f); fclose(f); chmod(mp, 0644); copy_str(fin, fn, tn); }
            }
        }
    }
    snprintf(msg, mn, "ADDED %.50s", uniq[0] ? uniq : name);
    ret = 1;
out:
    if (stg[0]) remove_tree(stg);
    fm_dir_free(&ex);
    return ret;
}

/* A batch: n chosen items (full paths).  One system chooser per group of items with the same guess (all items
 * when a system was preselected), the password once, then every item in turn: the duplicate dialog for each
 * conflicting one, one progress counter across the whole batch.  Items of a multi-disc game (names that differ
 * only by a disc marker) on a system that lists m3u get one question, ONE ENTRY FOR ALL DISCS?, default YES:
 * YES writes "<title>.m3u" listing the added discs in order, NO adds them as separate games.
 * Returns the number added; -1 when the password was refused or cancelled (msg set). */
typedef struct { char path[FM_PATH_MAX]; bool dir; int pick, grp, disc; bool done; } BItem;

static int add_batch(Ctx *c, Framebuffer *fb, TouchInput *touch, GamepadManager *gm, const AddSys *sys, int nsys,
                     int pre, BItem *it, int n, bool *authed, char *msg, size_t mn)
{
    int added = 0, same = 0, failed = 0;
    char last[120] = "";
    for (int i = 0; i < n; i++) it[i].pick = -2, it[i].grp = -1, it[i].done = false;
    for (int i = 0; i < n; i++) {                       /* system: asked once per group of equal guesses */
        if (it[i].pick != -2) continue;
        int g = pre >= 0 && pre < nsys ? pre : guess_for(sys, nsys, it[i].path, it[i].dir);
        char label[64];
        int cnt = 0;
        for (int j = i; j < n; j++) if (it[j].pick == -2 && (pre >= 0 || guess_for(sys, nsys, it[j].path, it[j].dir) == g)) cnt++;
        if (cnt > 1) snprintf(label, sizeof label, "%d ITEMS", cnt); else snprintf(label, sizeof label, "%.40s", fm_base(it[i].path));
        int si = choose_system(c, sys, nsys, g, label);
        for (int j = i; j < n; j++)
            if (it[j].pick == -2 && (pre >= 0 || guess_for(sys, nsys, it[j].path, it[j].dir) == g)) it[j].pick = si;   /* -1 = cancelled */
    }
    int todo = 0;
    for (int i = 0; i < n; i++) todo += it[i].pick >= 0;
    if (!todo) return 0;
    if (!*authed) {
        char out[64];
        PrivState ps = priv_call(fb, touch, gm, (const char *const[]){ "auth-check", "either", NULL }, NULL, 0, out, sizeof out);
        if (ps != PRIV_OK) { snprintf(msg, mn, ps == PRIV_CANCEL ? "CANCELLED" : "%s", priv_state_text(ps)); return -1; }
        *authed = true;
    }
    for (int s = 0; s < nsys; s++) {                    /* multi-disc games, per system that can hold a bundle (.m3u, .uae) */
        const char *nm[MK_MAX];
        int idx[MK_MAX], k = 0, grp[MK_MAX], disc[MK_MAX];
        for (int i = 0; i < n && k < MK_MAX; i++) {
            const char *b = fm_base(it[i].path), *dt = strrchr(b, '.');
            if (it[i].pick != s || it[i].dir || (dt && !strcasecmp(dt, ".m3u")) || !add_bundle_fmt(&sys[s], b)) continue;
            nm[k] = b; idx[k++] = i;
        }
        if (k < 2 || add_disc_groups(nm, k, grp, disc) == 0) continue;
        for (int a = 0; a < k; a++) {
            it[idx[a]].disc = disc[a];
            if (grp[a] < 0 || it[idx[a]].grp != -1) continue;
            char title[64], q[160];
            int members = 0;
            add_disc_key(nm[a], title, sizeof title);
            for (int b2 = 0; b2 < k; b2++) members += grp[b2] == grp[a];
            snprintf(q, sizeof q, "%.50s\n%d DISCS FOUND", title, members);
            const char *lab[3] = { "YES", "NO", "CANCEL" };
            int ans = ask(c, "ONE ENTRY FOR ALL DISCS?", q, 3, lab, 2);
            for (int b2 = 0; b2 < k; b2++) {
                if (grp[b2] != grp[a]) continue;
                if (ans == 0) it[idx[b2]].grp = idx[a];
                else if (ans == 2) it[idx[b2]].done = true, failed++;
                else it[idx[b2]].grp = -3;              /* NO: added separately */
            }
        }
    }
    g_bi = 0; g_bn = 0; g_missing = 0;
    for (int i = 0; i < n; i++) {
        if (it[i].pick < 0 || it[i].done) continue;
        const char *dt = strrchr(fm_base(it[i].path), '.');
        g_bn += 1 + (!it[i].dir && dt && !strcasecmp(dt, ".m3u") ? m3u_extra(it[i].path) : 0);
    }
    for (int i = 0; i < n; i++) {
        if (it[i].pick < 0 || it[i].done) continue;
        if (it[i].grp < 0) {                              /* a single item */
            char fin[FM_NAME_MAX];
            int r = add_one(c, &sys[it[i].pick], it[i].path, it[i].dir, it[i].grp == -3, msg, mn, fin, sizeof fin);
            if (r == 1) added++; else if (r == 2) same++; else failed++;
            copy_str(last, sizeof last, msg);
            it[i].done = true;
            continue;
        }
        int g = it[i].grp;                                /* a disc group: members in item order, then the list */
        char fins[MK_MAX][FM_NAME_MAX];
        const char *fp[MK_MAX];
        int md[MK_MAX], mg[MK_MAX], k = 0;
        for (int j = i; j < n && k < MK_MAX; j++) {
            if (it[j].grp != g || it[j].done) continue;
            it[j].done = true;
            int r = add_one(c, &sys[it[j].pick], it[j].path, false, true, msg, mn, fins[k], sizeof fins[k]);
            if (r == 1) added++; else if (r == 2) same++; else failed++;
            copy_str(last, sizeof last, msg);
            if (r) { fp[k] = fins[k]; md[k] = it[j].disc; mg[k] = 0; k++; }
        }
        if (k >= 2) {
            char m3u[MK_MAX * (FM_NAME_MAX + 1) + 8192], tt[64], tn[FM_NAME_MAX], mp[FM_PATH_MAX];
            const AddBundleFmt *bf = add_bundle_fmt(&sys[it[g].pick], fp[0]);
            add_disc_key(fm_base(it[g].path), tt, sizeof tt);
            snprintf(tn, sizeof tn, "%.200s.%s", tt, bf ? bf->ext : "m3u");
            if (bf && add_bundle_write(bf, sys[it[g].pick].roms, fp, md, k, mg, 0, m3u, sizeof m3u, tt, 0) > 0 && fm_path_join(sys[it[g].pick].roms, tn, mp, sizeof mp)) {
                FILE *f = fopen(mp, "wb");
                if (f) { fputs(m3u, f); fclose(f); chmod(mp, 0644); }
                else { failed++; snprintf(last, sizeof last, "COULD NOT WRITE %.40s", tn); }
            }
        }
    }
    if (n == 1) { if (g_missing) snprintf(msg + strlen(msg), mn - strlen(msg), "\n%d DISC FILE%s MISSING", g_missing, g_missing == 1 ? "" : "S"); return added; }
    snprintf(msg, mn, "ADDED %d OF %d", added, n);
    if (same) snprintf(msg + strlen(msg), mn - strlen(msg), "\n%d ALREADY THERE", same);
    if (failed) snprintf(msg + strlen(msg), mn - strlen(msg), "\n%d NOT ADDED: %.50s", failed, last);
    if (g_missing) snprintf(msg + strlen(msg), mn - strlen(msg), "\n%d DISC FILE%s MISSING", g_missing, g_missing == 1 ? "" : "S");
    return added;
}

int retro_add_run(Framebuffer *fb, TouchInput *touch, GamepadManager *gm, Pointer *ptr,
                  const AddSys *sys, int nsys, int preselect_sys, char *msg, size_t msgn)
{
    Ctx c = { .fb = fb, .touch = touch, .gm = gm, .ptr = ptr };
    memset(&c.in, 0, sizeof c.in);
    if (msgn) msg[0] = 0;
    if (nsys <= 0) return 0;
    TopBar bar;
    memset(&bar, 0, sizeof bar);
    top_bar_init(&bar, true, false);
    bar.title = "ADD GAMES";
    Br br;
    memset(&br, 0, sizeof br);
    ListView lv;
    lv_init(&lv, (LvSource){ br_count, br_row, &br }, (UiRect){ 0, 0, 10, 10 }, fb_ui_pc(34));
    lv.jump_activates = true;
    lv.multi_keys = true; lv.ext_is_marked = br_is_marked; lv.ext_set_mark = br_set_mark; lv.ext_ctx = &br;
    br_load(&br, &lv, "");
    int added = 0, press = 0, focus = 0;
    g_nmk = 0;
    bool authed = false, done = false;
    while (!done) {
        tick(&c);
        bar_title(&bar, &br);
        top_bar_layout(&bar);
        int top = bar.L.bottom + 6, bot = SCREEN_SAFE_BOTTOM - fb_ui_pc(66);
        lv.rect = (UiRect){ SCREEN_SAFE_LEFT + 8, top, SCREEN_SAFE_WIDTH - 16, bot - top };
        UiRect mark = { SCREEN_SAFE_LEFT + 8, bot + fb_ui_pc(20), (SCREEN_SAFE_WIDTH - 16) * 2 / 5 - 4, fb_ui_pc(40) };
        UiRect sel = { mark.x + mark.w + 8, mark.y, SCREEN_SAFE_WIDTH - 16 - mark.w - 8, mark.h };
        bool inside_sel = c.ts.x >= sel.x && c.ts.x < sel.x + sel.w && c.ts.y >= sel.y && c.ts.y < sel.y + sel.h;
        bool inside_mark = c.ts.x >= mark.x && c.ts.x < mark.x + mark.w && c.ts.y >= mark.y && c.ts.y < mark.y + mark.h;
        const ButtonState *bt = c.in.buttons;
        lv.active = focus == 0;
        if (c.ts.pressed) press = inside_sel ? 1 : inside_mark ? 2 : 0;
        TbHit bh = top_bar_touch(&bar, &c.ts);
        if (br.roots && (int32_t)(c.now - g_usb_next) >= 0) {   /* a stick plugged or pulled while the roots are shown */
            g_usb_next = c.now + 1000;
            if (usb_disk_sig() != g_usb_sig) br_load(&br, &lv, "");
        }
        lv.mark_skip = br.path[0] ? 1 : 0;                 /* ".." */
        LvEvent ev = lv_input(&lv, &c.ts, &c.in, c.now);
        bool do_mk = false, do_sel = false, do_open = ev == LV_EV_ACTIVATE;
        if (c.ts.released) { if (press == 1 && inside_sel) do_sel = true; if (press == 2 && inside_mark) do_mk = true; press = 0; }
        if (focus == 0 && bt[BTN_ID_DOWN].pressed && lv.cursor == lv.count - 1) focus = 1;
        else if (focus == 1 && bt[BTN_ID_UP].pressed) focus = 0;
        if (bt[BTN_ID_RIGHT].pressed) do_sel = true;       /* Right = SELECT the highlighted item */
        if (focus == 1 && (bt[BTN_ID_JUMP].pressed || bt[BTN_ID_ACTION].pressed)) do_sel = true, do_open = false;
        if (bh == TB_BACK || bt[BTN_ID_BACK].pressed || bt[BTN_ID_PAUSE].pressed || bt[BTN_ID_CANCEL].pressed) {
            done = true;
        }
        char cur[FM_PATH_MAX]; bool dir = false;
        bool have = br_cur(&br, lv.cursor, cur, sizeof cur, &dir);
        if (do_open && !done) {
            if (!have && br.path[0] && lv.cursor == 0) {   /* ".." */
                char up[FM_PATH_MAX];
                if (br.roots || !fm_path_parent(br.path, up, sizeof up) || !strcmp(br.path, "/")) br_load(&br, &lv, "");
                else br_load(&br, &lv, up);
            } else if (have && dir) br_load(&br, &lv, cur);
            else if (have) do_sel = true;
        }
        /* a mount root (or the roots view) is a whole stick, never one game: opening it stays allowed */
        bool is_root = have && br_is_root(&br, cur, dir);
        if ((do_mk || bt[BTN_ID_LEFT].pressed) && have && !is_root && !done) {     /* Left or the MARK button: (un)mark the row */
            lv_mark_set(&lv, lv.cursor, !lv_is_marked(&lv, lv.cursor));
            memset(&c.in, 0, sizeof c.in);
        }
        if (g_full) {
            g_full = false;
            note(&c, "TOO MANY", "MARK AT MOST 32 ITEMS, THEN SELECT");
            memset(&c.in, 0, sizeof c.in);
        }
        if (do_sel && is_root && !done) {
            note(&c, "NOT A GAME", "OPEN THE STICK AND PICK A GAME");
            memset(&c.in, 0, sizeof c.in);
            do_sel = false;
        }
        if (do_sel && !done && (g_nmk || have)) {
            BItem *it = calloc(MK_MAX, sizeof *it);
            int n = 0;
            if (it) {
                if (g_nmk) for (; n < g_nmk; n++) {
                    struct stat st;
                    copy_str(it[n].path, sizeof it[n].path, g_mk[n]);
                    it[n].dir = stat(g_mk[n], &st) == 0 && S_ISDIR(st.st_mode);
                } else { copy_str(it[0].path, sizeof it[0].path, cur); it[0].dir = dir; n = 1; }
                msg[0] = 0;
                int r = add_batch(&c, fb, touch, gm, sys, nsys, preselect_sys, it, n, &authed, msg, msgn);
                free(it);
                if (r < 0) { done = true; added = added ? added : -1; }
                else {
                    added += r;
                    if (msg[0]) note(&c, r ? "DONE" : "NOT ADDED", msg);
                    g_nmk = 0;
                    int keep = lv.cursor;
                    br_load(&br, &lv, br.roots ? "" : br.path);   /* stay in the folder, on the same row */
                    if (lv.count > 0) lv_move_to(&lv, keep < lv.count ? keep : lv.count - 1);
                }
            }
            memset(&c.in, 0, sizeof c.in);
        }
        fb_clear(fb, COLOR_BG);
        top_bar_draw(fb, &bar);
        lv_draw(fb, &lv, "EMPTY");
        text_draw_centered(fb, SCREEN_SAFE_LEFT + SCREEN_SAFE_WIDTH / 2, bot + fb_ui_pc(10), g_nmk ? "MARKED: PICK MORE (SPACE, LEFT OR MARK), THEN ADD MARKED (RIGHT)" : "SEVERAL GAMES: SPACE OR LEFT MARKS, SHIFT+ARROW A RANGE, THEN ADD MARKED   ENTER OPEN   RIGHT SELECT", RGB(160, 160, 170), fb_ui_text(1));
        fb_fill_rect(fb, mark.x, mark.y, mark.w, mark.h, RGB(60, 70, 110));
        text_draw_centered(fb, mark.x + mark.w / 2, mark.y + mark.h / 2, g_nmk ? "MARK / UNMARK" : "MARK (SEVERAL)", COLOR_WHITE, fb_ui_text(2));
        fb_fill_rect(fb, sel.x, sel.y, sel.w, sel.h, RGB(40, 110, 60));
        char slabel[48];
        if (g_nmk) snprintf(slabel, sizeof slabel, "ADD %d MARKED", g_nmk); else snprintf(slabel, sizeof slabel, "%s", have ? "SELECT" : "SELECT (CHOOSE A GAME)");
        text_draw_centered(fb, sel.x + sel.w / 2, sel.y + sel.h / 2, slabel, COLOR_WHITE, fb_ui_text(2));
        if (focus == 1) ui_focus_ring(fb, sel.x, sel.y, sel.w, sel.h, 0, false);
        present(&c);
        usleep(16000);
    }
    lv_free(&lv);
    fm_dir_free(&br.d);
    return added;
}
