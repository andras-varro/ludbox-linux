/* winadd_page.c — the Wine Cellar's "Add program" page, opened only by
 * `control_panel --wine-add <lab dir>` (the Wine Cellar tile of that name), never from the
 * home grid.  Like --grid, leaving it exits the process so the launcher resumes and
 * re-scans its folder.
 *
 * Browse C: (the Wine account's drive_c) and each mounted USB stick, pick an .exe, name it on the
 * keyboard, then `arca_priv wine-add size` (winadd.sh as root) says what the copy needs and the operator picks what to
 * copy; `wine-add add` runs as a detached job behind a progress modal.  The script owns
 * every rule about what may be added; this page only asks it and shows its answer.  The
 * pure parts (entry filter, sort, parsers) are winadd_logic.c, host-tested.
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "cp_exec.h"
#include "../common/priv_client.h"
#include "../common/usb_roots.h"
#include "../common/wine_paths.h"
#include "winadd_logic.h"
#include "../common/common.h"
#include "../common/keyboard.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define STORAGE_CLI "/usr/sbin/arca-storage"
#define JOB_OUT     "/tmp/winadd-job.txt"
#define ROW_H       30
#define PATH_MAX_   512
#define ENT_MAX     400
#define ROOT_MAX    8
#define NAME_LEN    40

typedef struct { char name[128]; bool dir; } Ent;


enum { V_ROOT, V_DIR, V_JOB };
static int view;

static char roots[ROOT_MAX][PATH_MAX_], root_labels[ROOT_MAX][40];
static int  n_roots;
static char root_top[PATH_MAX_], cwd[PATH_MAX_];
static Ent  ents[ENT_MAX];
static int  n_ents;
static bool truncated;

static ListView lv;
static bool     lv_ready, prev_touch;
static UiRect   list_rect;
static int      hdr_y, text_y;

/* What the picked exe turned into: the name prompt, then the sizes, then the job. */
static char exe_path[PATH_MAX_], exe_name[NAME_LEN + 8], prog_name[NAME_LEN + 8];
static bool pick_pending;
static long long need_all, need_file, free_kb;
static bool      copy_needed;

static pid_t     job_pid;
static uint32_t  job_poll;
static ModalDialog dlg;
static bool      dlg_up;

void cp_winadd_set(const char *dir) {
    (void)dir;   /* the lab directory the tile passes is no longer read: the helper knows the lab, wine_paths the Wine home */
}

/* `wine-add size ...` through the helper: it runs winadd.sh as root and checks the program's place.  The
 * script's stdout lands in buf, the helper's one stderr line in err. */
static void script(char *buf, size_t n, const char *a, const char *b, const char *c, char *err, size_t en) {
    const char *argv[5] = { "wine-add", a, b, c, NULL };
    if (!c) argv[3] = NULL;
    buf[0] = '\0';
    if (priv_run(argv, NULL, 0, NULL, buf, n) != 0) {
        const char *e = priv_client_last_error();
        snprintf(err, en, "%s", e ? e : "");
        buf[0] = '\0';
    } else if (en) err[0] = '\0';
}

/* ---- the list ---- */
static int src_count(void *ctx) { (void)ctx; return view == V_ROOT ? n_roots : n_ents + 1; }

static void src_row(void *ctx, int i, LvRow *out) {
    (void)ctx;
    if (view == V_ROOT) {
        if (i < 0 || i >= n_roots) return;
        out->title = root_labels[i];
        out->glyph = LV_GLYPH_FOLDER;
        return;
    }
    if (i == 0) { out->title = ".. (UP ONE LEVEL)"; out->glyph = LV_GLYPH_UP; return; }
    if (i < 1 || i > n_ents) return;
    out->title = ents[i - 1].name;
    out->glyph = ents[i - 1].dir ? LV_GLYPH_FOLDER : LV_GLYPH_FILE;
}

static int ent_cmp(const void *a, const void *b) {
    const Ent *x = a, *y = b;
    WaEntry ex = { x->name, x->dir }, ey = { y->name, y->dir };
    return wa_entry_cmp(&ex, &ey);
}

static void list_reload(void) { if (lv_ready) lv_reset(&lv); }

/* C: belongs to the wine account and is private to it, so the page cannot open it: the helper lists it as that account. */
static void read_dir_c(const char *path) {
    static char out[ENT_MAX * 140];
    const char *const argv[] = { "wine-add", "ls", path, NULL };
    out[0] = '\0';
    if (priv_run(argv, NULL, 0, NULL, out, sizeof out) != 0) return;
    for (char *line = out, *nl; *line; line = nl ? nl + 1 : line + strlen(line)) {
        nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        char name[128];
        bool dir;
        if (!wa_parse_ls_line(line, name, sizeof name, &dir) || !wa_entry_visible(name, dir)) continue;
        if (n_ents >= ENT_MAX) { truncated = true; break; }
        snprintf(ents[n_ents].name, sizeof ents[0].name, "%s", name);
        ents[n_ents++].dir = dir;
    }
}

static void read_dir(const char *path) {
    n_ents = 0;
    truncated = false;
    if (wa_path_within(roots[0], path)) {
        read_dir_c(path);
        qsort(ents, (size_t)n_ents, sizeof ents[0], ent_cmp);
        return;
    }
    DIR *d = opendir(path);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char full[PATH_MAX_];
        struct stat sb;
        if (!wa_path_join(path, e->d_name, full, sizeof full) || strlen(e->d_name) >= sizeof ents[0].name) continue;
        if (stat(full, &sb) != 0) continue;       /* follows links: drive_c is a chain of them */
        bool dir = S_ISDIR(sb.st_mode);
        if (!dir && !S_ISREG(sb.st_mode)) continue;
        if (!wa_entry_visible(e->d_name, dir)) continue;
        if (n_ents >= ENT_MAX) { truncated = true; break; }
        snprintf(ents[n_ents].name, sizeof ents[0].name, "%.127s", e->d_name);
        ents[n_ents++].dir = dir;
    }
    if (d) closedir(d);
    qsort(ents, (size_t)n_ents, sizeof ents[0], ent_cmp);
}

static void scan_roots(void) {
    n_roots = 0;
    if (!wine_paths_drive_c(roots[0], sizeof roots[0])) roots[0][0] = '\0';
    snprintf(root_labels[0], sizeof root_labels[0], "C: drive");
    n_roots = 1;
    UsbRoot usb[USB_ROOTS_MAX];                            /* mounts the sticks (best effort), each listed once */
    int nu = usb_roots_scan(usb, USB_ROOTS_MAX, NULL, 0, NULL);
    for (int i = 0; i < nu && n_roots < ROOT_MAX; i++, n_roots++) {
        snprintf(roots[n_roots], sizeof roots[0], "%.31s", usb[i].path);
        snprintf(root_labels[n_roots], sizeof root_labels[0], "USB stick (%s)", usb[i].name);
    }
}

static void open_dir(const char *path) {
    snprintf(cwd, sizeof cwd, "%s", path);
    read_dir(path);
    view = V_DIR;
    list_reload();
}

static void go_up(void) {
    char up[PATH_MAX_];
    if (strcmp(cwd, root_top) == 0 || !wa_path_parent(cwd, up, sizeof up)) { view = V_ROOT; list_reload(); return; }
    open_dir(up);
}

/* ---- the job ---- */
static bool job_start(char *const argv[]) {
    pid_t p = fork();
    if (p < 0) return false;
    if (p == 0) {
        setsid();
        int fd = open(JOB_OUT, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        int nul = open("/dev/null", O_RDONLY);
        dup2(nul, 0);
        dup2(fd >= 0 ? fd : nul, 1);
        dup2(fd >= 0 ? fd : nul, 2);
        for (int i = 3; i < 1024; i++) close(i);
        execv(argv[0], argv);
        _exit(127);
    }
    job_pid = p;
    return true;
}

static void read_tail(char *buf, size_t n) {
    buf[0] = '\0';
    int fd = open(JOB_OUT, O_RDONLY);
    if (fd < 0) return;
    off_t sz = lseek(fd, 0, SEEK_END);
    lseek(fd, sz > (off_t)(n - 1) ? sz - (off_t)(n - 1) : 0, SEEK_SET);
    ssize_t r = read(fd, buf, n - 1);
    buf[r > 0 ? r : 0] = '\0';
    close(fd);
}

static void show_job(int pct, const char *msg) {
    if (!dlg_up) {
        modal_dialog_init(&dlg, "ADDING PROGRAM", "", 1);
        modal_dialog_set_buttonless(&dlg);
        modal_dialog_show(&dlg);
        dlg_up = true;
    }
    snprintf(dlg.message, sizeof dlg.message, "%s", msg);
    modal_dialog_set_progress(&dlg, pct);
}

static void start_add(bool file_only) {
    char *argv[8];
    wine_paths_add_argv(argv, file_only, exe_path, prog_name);
    if (!job_start(argv)) { cp_status("COULD NOT START", false); return; }
    view = V_JOB;
    job_poll = 0;
    show_job(-1, "STARTING");
}

static void job_end(bool ok) {
    char tail[4096], m[160];
    read_tail(tail, sizeof tail);
    dlg_up = false;
    modal_dialog_hide(&dlg);
    job_pid = 0;
    if (ok && wa_has_added(tail)) { cp_quit(); return; }    /* the launcher resumes and shows the tile */
    view = V_DIR;
    cp_status_keep(wa_last_error(tail, m, sizeof m) ? m : "FAILED", false);
}

/* True when something visible changed. */
static bool job_step(uint32_t now) {
    if (job_pid <= 0 || now - job_poll < 250) return false;
    job_poll = now;
    int ws = 0;
    if (waitpid(job_pid, &ws, WNOHANG) == job_pid) { job_end(WIFEXITED(ws) && WEXITSTATUS(ws) == 0); return true; }
    char tail[4096], msg[48];
    long long d, t;
    read_tail(tail, sizeof tail);
    if (wa_last_progress(tail, &d, &t)) {
        char a[16], b[16];
        cp_fmt_mb(a, sizeof a, d * 1024);
        cp_fmt_mb(b, sizeof b, t * 1024);
        snprintf(msg, sizeof msg, "%s OF %s MB", a, b);
        show_job((int)(d * 100 / t), msg);
    } else show_job(-1, "WORKING");
    return true;
}

/* ---- the pick, the sizes, the choice ---- */
static void on_pick(Config *cfg, int choice) {
    (void)cfg;
    if (!copy_needed) { if (choice == 0) start_add(false); return; }
    if (choice > 1) return;
    long long need = choice == 0 ? need_all : need_file;
    if (need > free_kb) { cp_status("NOT ENOUGH FREE SPACE", false); return; }
    start_add(choice == 1);
}

static void ask(void) {
    static const uint32_t cols[3] = { RGB(40, 130, 60), RGB(40, 90, 160), RGB(100, 100, 100) };
    static const char *const l1[] = { "ADD", "CANCEL" }, *const l2[] = { "COPY FOLDER", "COPY EXE ONLY", "CANCEL" };
    char msg[200], a[16], b[16], f[16];
    cp_fmt_mb(a, sizeof a, need_all * 1024);
    cp_fmt_mb(b, sizeof b, need_file * 1024);
    cp_fmt_mb(f, sizeof f, free_kb * 1024);
    if (!copy_needed) {
        snprintf(msg, sizeof msg, "%s\nIS ALREADY ON C:. ADD IT TO\nTHE WINE CELLAR?", prog_name);
        cp_choice("ADD PROGRAM", msg, 2, l1, cols, 0, 0, on_pick);
    } else {
        snprintf(msg, sizeof msg, "%s\nFOLDER %s MB, EXE ONLY %s MB\nFREE ON C: %s MB", prog_name, a, b, f);
        cp_choice("ADD PROGRAM", msg, 3, l2, cols, 260, 0, on_pick);
    }
}

static void winadd_run_fullscreen(Framebuffer *fb, TouchInput *touch) {
    if (!pick_pending) return;
    pick_pending = false;
    char buf[NAME_LEN + 8], out[160], err[256];
    wa_default_name(exe_name, buf, sizeof buf);
    if (keyboard_enter(fb, touch, cp_gamepad(), "PROGRAM NAME", buf, NAME_LEN, KB_LAYOUT_FULL) != KB_RESULT_OK) return;
    if (!buf[0]) { cp_status("NAME NEEDS LETTERS OR DIGITS", false); return; }
    snprintf(prog_name, sizeof prog_name, "%s", buf);
    long long ka, kf, fa, ff;
    bool ca, cf;
    script(out, sizeof out, "size", exe_path, NULL, err, sizeof err);
    if (!wa_parse_size(out, &ka, &fa, &ca)) {
        char m[160];
        cp_status_keep(wa_last_error(err, m, sizeof m) ? m : "COULD NOT READ SIZES", false);
        return;
    }
    need_all = ka; free_kb = fa; copy_needed = ca; need_file = ka;
    if (ca) {
        script(out, sizeof out, "size", "--file-only", exe_path, err, sizeof err);
        if (wa_parse_size(out, &kf, &ff, &cf)) need_file = kf;
    }
    ask();
}

/* ---- page ---- */
static void winadd_load(const Config *cfg) { (void)cfg; }

static void winadd_layout(void) {
    hdr_y = CONTENT_Y + CONTENT_TOP_GAP;
    text_y = hdr_y + 34;
    int top = text_y + 6, h = SCREEN_SAFE_BOTTOM - top - 2;
    list_rect = (UiRect){ CONTENT_LEFT, top, CONTENT_WIDTH - fb_ui_pc(LV_ARROW_COL), h < ROW_H ? ROW_H : h };
    if (lv_ready) lv_free(&lv);
    lv_ready = false;
    lv_init(&lv, (LvSource){ src_count, src_row, NULL }, list_rect, ROW_H);
    lv.page_arrows = true;
    lv.active = true;
    lv_ready = true;
    printf("control_panel: winadd stack list=%d+%d\n", list_rect.y, list_rect.h);
}

static void winadd_enter(void) {
    if (job_pid > 0) { view = V_JOB; return; }
    view = V_ROOT;
    pick_pending = false;
    scan_roots();
    list_reload();
}

static void winadd_draw(Framebuffer *fb) {
    char fit[160];
    draw_section_header(fb, hdr_y, "ADD PROGRAM");
    if (view == V_JOB) { modal_dialog_draw(&dlg, fb); return; }
    fit_value(view == V_ROOT ? "PICK WHERE THE PROGRAM IS" : cwd, CONTENT_LEFT, 1, fit, sizeof fit);
    fb_draw_text(fb, CONTENT_LEFT, text_y - 8, fit, COLOR_LABEL, 1);
    lv_sync(&lv);
    lv_draw(fb, &lv, "NOTHING HERE");
}

static bool winadd_back(void) {
    if (view == V_JOB) return true;               /* a copy runs to its end */
    if (view == V_DIR) { go_up(); return true; }
    return false;                                  /* the root view: leave the page, the process exits */
}

static bool winadd_locked(void) { return view == V_JOB; }
static bool winadd_busy(void) { return view == V_JOB; }

static void activate(int row) {
    if (view == V_ROOT) {
        if (row >= 0 && row < n_roots) { snprintf(root_top, sizeof root_top, "%s", roots[row]); open_dir(roots[row]); }
        return;
    }
    if (row == 0) { go_up(); return; }
    if (row < 1 || row > n_ents) return;
    const Ent *e = &ents[row - 1];
    char p[PATH_MAX_];
    if (!wa_path_join(cwd, e->name, p, sizeof p)) return;
    if (e->dir) { open_dir(p); return; }
    snprintf(exe_path, sizeof exe_path, "%s", p);
    snprintf(exe_name, sizeof exe_name, "%.*s", NAME_LEN + 4, e->name);
    pick_pending = true;
}

static CpPageResult winadd_input(Config *cfg, int tx, int ty, bool touching, uint32_t now) {
    (void)cfg;
    if (view == V_JOB) { prev_touch = touching; return job_step(now) ? CP_PAGE_REDRAW : CP_PAGE_IDLE; }
    TouchState ts = { tx, ty, touching && !prev_touch, !touching && prev_touch, touching };
    prev_touch = touching;
    int ev = lv_input(&lv, &ts, cp_list_keys(), now);
    if (ev == LV_EV_TAP || ev == LV_EV_ACTIVATE) {
        activate(lv.cursor);
        return pick_pending ? CP_PAGE_FULLSCREEN : CP_PAGE_REDRAW;
    }
    return ev != LV_EV_NONE ? CP_PAGE_REDRAW : CP_PAGE_IDLE;
}

static int winadd_focusables(UiRect *out, int max) {
    if (view == V_JOB || max < 1 || !lv_ready) return 0;
    out[0] = list_rect;
    return 1;
}

static ListView *winadd_list(int *idx) {
    if (view == V_JOB || !lv_ready) return NULL;
    *idx = 0;
    return &lv;
}

const CpPage cp_winadd_page = {
    .name           = "Add program",
    .icon           = NULL,
    .load           = winadd_load,
    .layout         = winadd_layout,
    .enter          = winadd_enter,
    .draw           = winadd_draw,
    .input          = winadd_input,
    .run_fullscreen = winadd_run_fullscreen,
    .busy           = winadd_busy,
    .focusables     = winadd_focusables,
    .list           = winadd_list,
    .back           = winadd_back,
    .locked         = winadd_locked,
};
