#include "retro_add.h"
#include "unpack_hint.h"
#include "../common/common.h"
#include "../common/arca_user.h"
#include "../common/list_view.h"
#include "../common/top_bar.h"
#include "../common/priv_ui.h"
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
typedef struct { FmDir d; char path[FM_PATH_MAX]; int roots; char rootn[16][64]; int nroot; } Br;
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
        DIR *d = opendir("/media");
        struct dirent *e;
        b->nroot = 0;
        while (d && (e = readdir(d)) && b->nroot < 16)
            if (!strncmp(e->d_name, "usb", 3)) snprintf(b->rootn[b->nroot++], sizeof b->rootn[0], "/media/%.50s", e->d_name);
        if (d) closedir(d);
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

static int copy_item(Ctx *c, const char *src, const char *dstdir, char *err, size_t en)
{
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
    modal_dialog_init(&d, "ADDING", "", 1);
    modal_dialog_set_button(&d, 0, "CANCEL", BTN_COLOR_INFO, COLOR_WHITE);
    modal_dialog_set_focus(&d, 0);
    modal_dialog_show(&d);
    d.keep_open = true;
    int rc = 0;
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
        if (j.files_total >= 0) snprintf(d.message, sizeof d.message, "%.70s\n%s  %d OF %d FILES", nm, t, fm_progress_index(j.files_done, j.files_total, true), j.files_total);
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
    FmUnpack u;
    if (fmu_start(&u, src, fm_base(src), dest, sdir, fm_base(src)) != 0) { snprintf(err, en, "%.60s", u.err); return -1; }
    ModalDialog d;
    modal_dialog_init(&d, "UNPACKING", "", 1);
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
        snprintf(d.message, sizeof d.message, "%.60s\n%d FILES", fm_base(src), u.count);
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

/* One chosen item: duplicates, then copy or unpack.  1 added, 0 not added (message set). */
static int add_one(Ctx *c, const AddSys *sys, const char *src, bool dir, char *msg, size_t mn)
{
    const char *name = fm_base(src);
    char err[120] = "", uniq[FM_NAME_MAX] = "", clashp[FM_PATH_MAX] = "", sp[FM_PATH_MAX], key[300];
    (void)arca_mkdirs(sys->roms);
    bool arc = !dir && fm_archive_kind(name) != FM_ARC_NONE;
    bool unpack = arc && unpack_hint(sys->exts, name);
    if (!dir && !arc && unpack_hint(sys->exts, name)) { snprintf(msg, mn, "CANNOT UNPACK THAT HERE - UNZIP IT FIRST"); return 0; }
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
    if (dec == ADD_SKIP_IDENTICAL) { snprintf(msg, mn, "ALREADY IN THE LIBRARY"); goto out; }
    bool replace = false;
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
    int rc = unpack ? unpack_item(c, src, sys->roms, err, sizeof err)
           : uniq[0] ? copy_as(c, src, sys->roms, uniq, err, sizeof err)
                     : copy_item(c, src, sys->roms, err, sizeof err);
    if (rc != 0) { snprintf(msg, mn, "NOT ADDED: %.60s", err); goto out; }
    snprintf(msg, mn, "ADDED %.50s", uniq[0] ? uniq : name);
    ret = 1;
out:
    fm_dir_free(&ex);
    return ret;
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
    br_load(&br, &lv, "");
    int added = 0, press = 0, focus = 0;
    bool authed = false, done = false;
    while (!done) {
        tick(&c);
        bar_title(&bar, &br);
        top_bar_layout(&bar);
        int top = bar.L.bottom + 6, bot = SCREEN_SAFE_BOTTOM - fb_ui_pc(66);
        lv.rect = (UiRect){ SCREEN_SAFE_LEFT + 8, top, SCREEN_SAFE_WIDTH - 16, bot - top };
        UiRect sel = { SCREEN_SAFE_LEFT + 8, bot + fb_ui_pc(20), SCREEN_SAFE_WIDTH - 16, fb_ui_pc(40) };
        bool inside_sel = c.ts.x >= sel.x && c.ts.x < sel.x + sel.w && c.ts.y >= sel.y && c.ts.y < sel.y + sel.h;
        const ButtonState *bt = c.in.buttons;
        lv.active = focus == 0;
        if (c.ts.pressed) press = inside_sel;
        TbHit bh = top_bar_touch(&bar, &c.ts);
        LvEvent ev = lv_input(&lv, &c.ts, &c.in, c.now);
        bool do_sel = false, do_open = ev == LV_EV_ACTIVATE;
        if (c.ts.released) { if (press && inside_sel) do_sel = true; press = 0; }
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
        bool is_root = have && (br.roots || (dir && !strncmp(cur, "/media/usb", 10) && !strchr(cur + 10, '/')));
        if (do_sel && is_root && !done) {
            note(&c, "NOT A GAME", "OPEN THE STICK AND PICK A GAME");
            memset(&c.in, 0, sizeof c.in);
            do_sel = false;
        }
        if (do_sel && have && !done) {
            const AddSys *pick = NULL;
            int g = preselect_sys >= 0 && preselect_sys < nsys ? preselect_sys : guess_for(sys, nsys, cur, dir);
            int si = choose_system(&c, sys, nsys, g, fm_base(cur));
            if (si >= 0) pick = &sys[si];
            if (pick) {
                if (!authed) {
                    char out[64];
                    PrivState ps = priv_call(fb, touch, gm, (const char *const[]){ "auth-check", "either", NULL }, NULL, 0, out, sizeof out);
                    if (ps == PRIV_OK) authed = true;
                    else { snprintf(msg, msgn, ps == PRIV_CANCEL ? "CANCELLED" : "%s", priv_state_text(ps)); done = true; added = added ? added : -1; }
                }
                if (authed) {
                    int r = add_one(&c, pick, cur, dir, msg, msgn);
                    added += r;
                    if (msg[0]) note(&c, r ? "DONE" : "NOT ADDED", msg);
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
        text_draw_centered(fb, SCREEN_SAFE_LEFT + SCREEN_SAFE_WIDTH / 2, bot + fb_ui_pc(10), "UP/DOWN MOVE   ENTER OPEN   RIGHT SELECT   ESC BACK", RGB(160, 160, 170), fb_ui_text(1));
        fb_fill_rect(fb, sel.x, sel.y, sel.w, sel.h, RGB(40, 110, 60));
        text_draw_centered(fb, sel.x + sel.w / 2, sel.y + sel.h / 2, have ? "SELECT" : "SELECT (CHOOSE A GAME OR FOLDER)", COLOR_WHITE, fb_ui_text(2));
        if (focus == 1) ui_focus_ring(fb, sel.x, sel.y, sel.w, sel.h, 0, false);
        present(&c);
        usleep(16000);
    }
    lv_free(&lv);
    fm_dir_free(&br.d);
    return added;
}
