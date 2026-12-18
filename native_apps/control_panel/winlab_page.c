/* winlab_page.c — control_panel's Wine Cellar page: install, update, reset or
 * remove the optional Windows-programs lab (Wine + box86), and manage its bottles.
 *
 * Install/update/reset/remove go through `/usr/sbin/arca-update component
 * status|start|cancel ... winlab`: `start` detaches, the run's state lives in the backend,
 * the page polls `status` about once a second while one is active and re-reads it on
 * every entry.  While one is active a modal (progress, CANCEL while downloading) covers
 * the page and the page is locked (CpPage.locked): it cannot be left.  Parsed by
 * winlab_parse.c (host-tested).
 *
 * Bottles go through `/usr/sbin/arca-winlab bottle ...`.  The slow ones (new, copy,
 * import) and the list itself (it sizes every bottle) run as one detached job whose
 * output goes to JOB_OUT; the page polls waitpid and the last `arca-winlab:`
 * line as progress, and shows only the working panel meanwhile, so nothing else can
 * be started.  The job state is file-static and survives leaving the page, so coming
 * back shows the run still going.  Switch and delete are quick and run in place.
 * Names are typed on the on-screen keyboard from run_fullscreen().
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "cp_exec.h"
#include "winlab_parse.h"
#include "../common/common.h"
#include "../common/keyboard.h"

#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define UPDATE_CLI "/usr/sbin/arca-update"
#define WINLAB_CLI "/usr/sbin/arca-winlab"
#define JOB_OUT    "/tmp/winlab-job.txt"
#define POLL_MS    1000
#define BTN_H      44
#define BTN_GAP    6
#define BTN_MAX    10
#define ROW_H      30
#define IMP_MAX    16

#define LOSS_NOTE  "PROGRAMS ON C: AND THEIR SAVES\nARE DELETED. THE INSTALLER\nFOLDER (D:) IS KEPT."
#define CLEAR_NOTE "THE PROGRAMS AND SAVES IN\nTHE ACTIVE BOTTLE ARE DELETED.\nTAKES ABOUT A MINUTE."
#define BACKUP_NOTE "ONLY BOTTLES IN THE WINE CELLAR ARE BACKED UP."

static WlStatus st;
static bool     known, polled, poll_now;
static uint32_t last_poll;

enum { V_MAIN, V_IMPORT };
static int view;

/* Bottles and the list over them (or over the import folders). */
static WlBottle bottles[WL_BOTTLES_MAX];
static int      nb;
static bool     listed;                 /* a list job was started since enter */
static char     imp_path[IMP_MAX][200], imp_label[IMP_MAX][WL_NAME_MAX + 1];
static int      n_imp;
static ListView lv;
static bool     lv_ready, prev_touch;
static UiRect   list_rect;
static char     detail_buf[8][24];
static int      row_i;

/* The detached bottle job. */
enum { J_NONE, J_LIST, J_NEW, J_COPY, J_IMPORT, J_CLEAR };
static pid_t    job_pid;
static int      job_kind;
static char     job_msg[WL_MSG_MAX];
static uint32_t job_poll;

/* What input() queued for run_fullscreen(), and the target of a confirm. */
enum { E_NONE, E_NEW, E_COPY, E_IMPORT, E_TILES };
static int  entry;
static char target[WL_NAME_MAX + 1];
static char import_dir[200];

static Button btn[BTN_MAX];
static int    btn_act[BTN_MAX], nbtn;
static int    hdr_y, text_y, list_y, list_h, btn_top;
static int    layout_key = -1;

enum { A_INSTALL, A_UPDATE, A_RESET, A_REMOVE, A_SWITCH, A_NEW, A_COPY, A_IMPORT, A_DELETE,
       A_IMP_GO, A_IMP_CANCEL, A_TILES };

static bool probed, probe_ok = true;

static bool read_status(WlStatus *out) {
    char text[768];
    char *argv[] = { (char *)UPDATE_CLI, (char *)"component", (char *)"status", (char *)"winlab", NULL };
    text[0] = '\0';
    if (cp_exec(argv, NULL, text, sizeof text, NULL, 0) != 0) { wl_parse_status(NULL, out); return false; }
    return wl_parse_status(text, out);
}

bool cp_winlab_supported(void) {
    if (!probed) {
        WlStatus s;
        probed = true;
        probe_ok = !(read_status(&s) && s.board == WL_BOARD_UNSUPPORTED);
    }
    return probe_ok;
}

static bool busy_state(void) { return known && wl_state_active(st.state); }
static bool job_working(void) { return job_pid > 0 && job_kind != J_LIST; }
static bool shows_bottles(void) { return known && st.installed && !busy_state() && !job_working(); }

/* The modal: up while a component run is anywhere between its download and its end,
 * so the page cannot be left under it (CpPage.locked).  Driven only by what
 * `arca-update component status winlab` says, so a run started elsewhere shows it too.
 * The state -> dialog mapping is wl_dialog_for() (host-tested). */
static ModalDialog dlg;
static WlDialog dlg_mode = WL_DLG_NONE;
static bool cancelling;      /* CANCEL was taken: the CLI call is queued or running */
static bool cancel_req;      /* CANCEL, B or Esc pressed; input() acts on it next */
static bool cancel_run;      /* paint CANCELLING first, then call the CLI */

static bool modal_state(void) { return known && wl_dialog_for(st.state, false) != WL_DLG_NONE; }
static bool winlab_locked(void) { return modal_state(); }

/* Brings the dialog in step with st: re-inits only when its kind changes (a
 * re-init would drop the button's press state), else updates text and bar. */
static void sync_dialog(void) {
    WlDialog want = modal_state() ? wl_dialog_for(st.state, cancelling) : WL_DLG_NONE;
    if (want == WL_DLG_NONE) {
        modal_dialog_hide(&dlg);
        dlg_mode = WL_DLG_NONE;
        return;
    }
    if (want != dlg_mode) {
        if (want == WL_DLG_DOWNLOAD) {
            modal_dialog_init(&dlg, "DOWNLOADING WINE CELLAR", "", 1);
            modal_dialog_set_button(&dlg, 0, "CANCEL", RGB(160, 50, 50), COLOR_WHITE);
            modal_dialog_set_focus(&dlg, 0);
            dlg.keep_open = true;
        } else {
            modal_dialog_init(&dlg, want == WL_DLG_INSTALL ? "WINE CELLAR" : "DOWNLOADING WINE CELLAR", "", 1);
            modal_dialog_set_buttonless(&dlg);
        }
        modal_dialog_show(&dlg);
        dlg_mode = want;
    }
    if (want == WL_DLG_INSTALL) {
        snprintf(dlg.message, sizeof dlg.message, "%s\nDO NOT SWITCH OFF", wl_state_label(st.state));
        modal_dialog_set_progress(&dlg, st.percent);
        return;
    }
    char big[16], tot[16];
    if (want == WL_DLG_CANCELLING)
        snprintf(dlg.message, sizeof dlg.message, "CANCELLING...");
    else if (st.got < 0)
        snprintf(dlg.message, sizeof dlg.message, "STARTING");
    else {
        cp_fmt_mb(big, sizeof big, st.got);
        if (st.total > 0) {
            cp_fmt_mb(tot, sizeof tot, st.total);
            snprintf(dlg.message, sizeof dlg.message, "%s OF %s MB", big, tot);
        } else {
            snprintf(dlg.message, sizeof dlg.message, "%s MB", big);
        }
    }
    modal_dialog_set_progress(&dlg, wl_download_percent(&st));
}

static void poll_status(uint32_t now) {
    last_poll = now;
    poll_now = false;
    known = read_status(&st);
    polled = true;
}

static int active_index(void) {
    for (int i = 0; i < nb; i++) if (bottles[i].active) return i;
    return -1;
}

/* ---- the list ---- */
static int src_count(void *ctx) { (void)ctx; return view == V_IMPORT ? n_imp : nb; }

static void src_row(void *ctx, int i, LvRow *out) {
    (void)ctx;
    int slot = row_i++ & 7;
    out->glyph = LV_GLYPH_BLANK;
    if (view == V_IMPORT) {
        if (i >= 0 && i < n_imp) out->title = imp_label[i];
        return;
    }
    if (i < 0 || i >= nb) return;
    char mb[16];
    wl_format_mb(bottles[i].kb, mb, sizeof mb);
    snprintf(detail_buf[slot], sizeof detail_buf[slot], "%s%s", bottles[i].active ? "ACTIVE  " : "", mb);
    out->title = bottles[i].name;
    out->detail = detail_buf[slot];
}

static void list_reload(void) {
    if (!lv_ready) return;
    lv_reset(&lv);
    if (view == V_MAIN && active_index() >= 0) lv_move_to(&lv, active_index());
}

/* ---- the detached job ---- */
static void read_tail(char *buf, size_t n) {
    buf[0] = '\0';
    int fd = open(JOB_OUT, O_RDONLY);
    if (fd < 0) return;
    off_t sz = lseek(fd, 0, SEEK_END);
    off_t from = sz > (off_t)(n - 1) ? sz - (off_t)(n - 1) : 0;
    lseek(fd, from, SEEK_SET);
    ssize_t r = read(fd, buf, n - 1);
    buf[r > 0 ? r : 0] = '\0';
    close(fd);
}

static bool job_start(int kind, char *const argv[]) {
    if (job_pid > 0) return false;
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
    job_kind = kind;
    job_msg[0] = '\0';
    job_poll = 0;
    return true;
}

static void list_job(void) {
    char *argv[] = { (char *)WINLAB_CLI, (char *)"bottle", (char *)"list", NULL };
    listed = true;
    job_start(J_LIST, argv);
}

/* True when something visible changed. */
static bool job_step(void) {
    if (job_pid <= 0) return false;
    char tail[8192], m[WL_MSG_MAX];
    bool changed = false;
    read_tail(tail, sizeof tail);
    if (wl_last_message(tail, m, sizeof m) && strcmp(m, job_msg) != 0) { strcpy(job_msg, m); changed = true; }
    int ws = 0;
    if (waitpid(job_pid, &ws, WNOHANG) != job_pid) return changed;
    int kind = job_kind;
    bool ok = WIFEXITED(ws) && WEXITSTATUS(ws) == 0;
    job_pid = 0;
    if (kind == J_LIST) {
        if (ok) nb = wl_parse_bottles(tail, bottles, WL_BOTTLES_MAX);
        list_reload();
    } else {
        cp_status_keep(ok ? "DONE" : (m[0] ? m : "FAILED"), ok);
        list_job();
    }
    return true;
}

/* Quick actions (switch, delete) in place; the CLI's own message on failure. */
static void run_sync(const char *verb, const char *name) {
    char err[512], out[512];
    char *argv[] = { (char *)WINLAB_CLI, (char *)"bottle", (char *)verb, (char *)name, NULL };
    int rc = cp_exec(argv, NULL, out, sizeof out, err, sizeof err);
    char m[WL_MSG_MAX];
    if (rc != 0) cp_status_keep(wl_last_message(err, m, sizeof m) ? m : "FAILED", false);
    else cp_status("DONE", true);
    list_job();
}

static void start_bottle_job(int kind, const char *a, const char *b, const char *c) {
    char *argv[6] = { (char *)WINLAB_CLI, (char *)"bottle", (char *)a, (char *)b, (char *)c, NULL };
    if (!job_start(kind, argv)) cp_status("COULD NOT START", false);
    else if (kind == J_NEW) cp_status("EMPTY BOTTLE: ABOUT A MINUTE, ABOUT 0.6 GB", true);
}

/* ---- import folders on a USB stick ---- */
static bool has_prefix(const char *dir) {
    char p[256];
    struct stat s;
    snprintf(p, sizeof p, "%s/prefix/drive_c", dir);
    return stat(p, &s) == 0 && S_ISDIR(s.st_mode);
}

static void add_import(const char *dir, const char *label) {
    if (n_imp >= IMP_MAX || !has_prefix(dir)) return;
    snprintf(imp_path[n_imp], sizeof imp_path[0], "%s", dir);
    snprintf(imp_label[n_imp], sizeof imp_label[0], "%s", label);
    n_imp++;
}

/* The one listing of mounted sticks: /media/usb*, calling fn(root, name) for each. */
static void each_usb_root(void (*fn)(const char *root, const char *name)) {
    DIR *m = opendir("/media");
    struct dirent *e;
    while (m && (e = readdir(m))) {
        if (strncmp(e->d_name, "usb", 3) != 0) continue;
        char root[272];
        snprintf(root, sizeof root, "/media/%s", e->d_name);
        fn(root, e->d_name);
    }
    if (m) closedir(m);
}

static void scan_root(const char *root, const char *name) {
    add_import(root, name);
    DIR *d = opendir(root);
    struct dirent *f;
    while (d && (f = readdir(d))) {
        if (f->d_name[0] == '.' || strlen(root) + strlen(f->d_name) + 2 > sizeof imp_path[0]) continue;
        char sub[544];
        snprintf(sub, sizeof sub, "%s/%s", root, f->d_name);
        add_import(sub, f->d_name);
    }
    if (d) closedir(d);
}

static void scan_imports(void) {
    n_imp = 0;
    each_usb_root(scan_root);
}

/* A stick that holds the Wine Cellar asset with both signatures: its root, else "". */
static char stick_dir[272];

static void find_asset(const char *root, const char *name) {
    (void)name;
    if (stick_dir[0]) return;
    DIR *d = opendir(root);
    struct dirent *f;
    while (d && (f = readdir(d))) {
        char a[560], s1[570], s2[570];
        struct stat sb;
        if (!wl_is_stick_asset(f->d_name)) continue;
        snprintf(a, sizeof a, "%s/%s", root, f->d_name);
        snprintf(s1, sizeof s1, "%s.sig", a);
        snprintf(s2, sizeof s2, "%s.sig2", a);
        if (stat(a, &sb) == 0 && stat(s1, &sb) == 0 && stat(s2, &sb) == 0) { snprintf(stick_dir, sizeof stick_dir, "%s", root); break; }
    }
    if (d) closedir(d);
}

/* ---- buttons ---- */
static int mode_key(void) {
    if (!known) return 0;
    if (busy_state()) return 1;
    if (job_working()) return 6;
    if (!st.installed) return st.state == WL_FAILED ? 3 : 2;
    if (view == V_IMPORT) return 7;
    return st.update ? 4 : 5;
}


/* The Wine Cellar's launcher folder: the lab directory (WINLAB, as every windows_apps script reads it)
 * + /root/ludbox/apps.  Its absence means the Wine Cellar has never opened a folder, so no TILES button. */
#define WINLAB_DEFAULT "/home/root/winlab"
static bool tiles_dir(char *dir, size_t n, char *list, size_t ln) {
    const char *lab = getenv("WINLAB");
    struct stat sb;
    snprintf(dir, n, "%s/root/ludbox/apps", lab && lab[0] == '/' ? lab : WINLAB_DEFAULT);
    snprintf(list, ln, "%s/hidden_apps.list", dir);
    return stat(dir, &sb) == 0 && S_ISDIR(sb.st_mode);
}

/* TILES...: the Apps page of the folder grid, as the tile menu's SHOW/HIDE... runs it, in a child. */
static void run_tiles_page(Framebuffer *fb, TouchInput *touch) {
    char dir[300], list[320];
    if (!tiles_dir(dir, sizeof dir, list, sizeof list)) { cp_status("NO WINE CELLAR TILES YET", false); return; }
    fb_clear(fb, COLOR_BLACK);
    fb_swap(fb);
    pid_t pid = fork();
    if (pid < 0) { cp_status("FORK FAILED", false); return; }
    if (pid == 0) {
        execl("/opt/games/control_panel", "control_panel", "apps", "--grid", dir, list, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    fb_set_bpp(FB_DEVICE, 32);
    touch_drain_events(touch);
}
typedef struct { int act; const char *label; uint32_t col; bool span; } BtnDef;

static void setup_buttons(void) {
    static const uint32_t green = RGB(40, 130, 60), blue = RGB(40, 90, 160), red = RGB(150, 50, 50), grey = RGB(70, 70, 90);
    int key = mode_key(), n = 0, cols = CONTENT_WIDTH >= 600 ? 3 : 2;
    BtnDef r[BTN_MAX];
    if (key == 2 || key == 3) { r[n++] = (BtnDef){ A_INSTALL, key == 3 ? "RETRY INSTALL" : "INSTALL", green, false }; cols = 1; }
    if (key == 4 || key == 5) {
        r[n++] = (BtnDef){ A_SWITCH, "SWITCH", blue, false };
        r[n++] = (BtnDef){ A_NEW, "NEW", green, false };
        r[n++] = (BtnDef){ A_COPY, "SAVE COPY", blue, false };
        r[n++] = (BtnDef){ A_IMPORT, "IMPORT", blue, false };
        r[n++] = (BtnDef){ A_DELETE, "DELETE", red, false };
        r[n++] = (BtnDef){ A_RESET, "CLEAR THIS BOTTLE", red, true };
        if (key == 4) r[n++] = (BtnDef){ A_UPDATE, "UPDATE", green, false };
        r[n++] = (BtnDef){ A_REMOVE, "REMOVE", grey, false };
        { char d[300], l[320]; if (tiles_dir(d, sizeof d, l, sizeof l)) r[n++] = (BtnDef){ A_TILES, "TILES...", blue, false }; }
    }
    if (key == 7) {
        r[n++] = (BtnDef){ A_IMP_GO, "IMPORT", green, false };
        r[n++] = (BtnDef){ A_IMP_CANCEL, "CANCEL", grey, false };
        cols = 2;
    }
    int pos[BTN_MAX][3], row = 0, col = 0;          /* row, col, width in columns */
    for (int i = 0; i < n; i++) {
        int span = r[i].span && cols == 2 ? 2 : 1;
        if (col + span > cols) { row++; col = 0; }
        pos[i][0] = row; pos[i][1] = col; pos[i][2] = span;
        col += span;
        if (col >= cols) { row++; col = 0; }
    }
    int rows = n ? pos[n - 1][0] + 1 : 0;
    btn_top = SCREEN_SAFE_BOTTOM - rows * (BTN_H + BTN_GAP) - 2;
    int cw = (CONTENT_WIDTH - (cols - 1) * BTN_GAP) / cols;
    for (int i = 0; i < n; i++) {
        int w = cw * pos[i][2] + BTN_GAP * (pos[i][2] - 1);
        button_init_full(&btn[i], CONTENT_LEFT + pos[i][1] * (cw + BTN_GAP), btn_top + pos[i][0] * (BTN_H + BTN_GAP),
                         w, BTN_H, r[i].label, r[i].col, COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
        btn_act[i] = r[i].act;
    }
    nbtn = n;
    layout_key = key;
    list_y = text_y + 38;
    list_h = btn_top - 6 - list_y;
    if (list_h < ROW_H) list_h = ROW_H;
    list_rect = (UiRect){ CONTENT_LEFT, list_y, CONTENT_WIDTH - fb_ui_pc(LV_ARROW_COL), list_h };
    if (lv_ready) lv.rect = list_rect;
}

/* Greys what the selection cannot take. */
static void refresh_enabled(void) {
    int cur = lv_ready ? lv.cursor : -1;
    bool sel = view == V_MAIN && cur >= 0 && cur < nb;
    bool has_active = active_index() >= 0;
    for (int i = 0; i < nbtn; i++) {
        bool dis = false;
        switch (btn_act[i]) {
        case A_SWITCH: dis = !sel || bottles[cur].active; break;
        case A_DELETE: dis = !sel || bottles[cur].active; break;
        case A_COPY: case A_RESET: dis = !has_active; break;
        case A_IMP_GO: dis = cur < 0 || cur >= n_imp; break;
        default: break;
        }
        if (job_pid > 0 && btn_act[i] != A_IMP_CANCEL && btn_act[i] != A_REMOVE) dis = true;
        btn[i].disabled = dis;
    }
}

static void winlab_load(const Config *cfg) { (void)cfg; }

static void winlab_layout(void) {
    hdr_y  = CONTENT_Y + CONTENT_TOP_GAP;
    text_y = hdr_y + 34;
    setup_buttons();
    if (lv_ready) lv_free(&lv);
    lv_ready = false;
    lv_init(&lv, (LvSource){ src_count, src_row, NULL }, list_rect, ROW_H);
    lv.jump_activates = true;
    lv.page_arrows = true;
    lv.active = true;
    lv_ready = true;
    list_reload();
    printf("control_panel: winlab stack text=%d list=%d+%d buttons=%d\n", text_y, list_y, list_h, btn_top);
}

static void winlab_enter(void) {
    memset(&st, 0, sizeof st);
    st.percent = -1;
    st.got = st.total = -1;
    known = false;
    polled = false;
    listed = false;
    cancelling = cancel_req = cancel_run = false;
    dlg_mode = WL_DLG_NONE;
    modal_dialog_hide(&dlg);
    poll_status(get_time_ms());   /* now, so a run already going locks the page on the first frame */
    sync_dialog();
    view = V_MAIN;
    entry = E_NONE;
    setup_buttons();
}


/* ---- drawing ---- */
static int draw_wrapped(Framebuffer *fb, const char *text, int y, int bottom, uint32_t col) {
    const int step = 22;
    char buf[160], fit[160];
    const char *p = text;
    while (*p && y + 16 <= bottom) {
        while (*p == ' ') p++;
        if (!*p) break;
        size_t n = 0, cut = 0;
        while (p[n]) {
            size_t m = n;
            while (p[m] && p[m] != ' ') m++;
            if (m >= sizeof buf) break;
            memcpy(buf, p, m); buf[m] = '\0';
            if (text_measure_width(buf, 2) > CONTENT_WIDTH) break;
            cut = n = m;
            if (p[n] == ' ') n++;
        }
        if (cut == 0) cut = n ? n : strlen(p);
        if (cut >= sizeof buf) cut = sizeof buf - 1;
        bool last = y + step + 16 > bottom;
        if (last && p[cut]) { fit_value(p, CONTENT_LEFT, 2, fit, sizeof fit); p += strlen(p); }
        else {
            snprintf(buf, sizeof buf, "%.*s", (int)cut, p);
            p += cut;
            fit_value(buf, CONTENT_LEFT, 2, fit, sizeof fit);
        }
        fb_draw_text(fb, CONTENT_LEFT, y, fit, col, 2);
        y += step;
    }
    return y;
}

static const char *job_label(void) {
    switch (job_kind) {
    case J_NEW: return "MAKING A NEW BOTTLE";
    case J_COPY: return "SAVING A COPY";
    case J_IMPORT: return "IMPORTING A BOTTLE";
    case J_CLEAR: return "CLEARING THE BOTTLE";
    default: return "READING BOTTLES";
    }
}

static void winlab_draw(Framebuffer *fb) {
    char line[160], sid[16];
    int bottom = btn_top - 8;
    draw_section_header(fb, hdr_y, "WINE CELLAR");
    int y = text_y;
    if (!polled) { fb_draw_text(fb, CONTENT_LEFT, y, "READING STATUS...", COLOR_LABEL, 2); return; }
    if (!known) { draw_wrapped(fb, "NOT AVAILABLE IN THIS VERSION", y, bottom, COLOR_LABEL); return; }
    if (st.board == WL_BOARD_UNTESTED && !shows_bottles())
        y = draw_wrapped(fb, "UNTESTED ON THIS MODEL. IT MAY NOT WORK.", y, bottom, RGB(255, 190, 80)) + 6;
    if (job_working()) {
        y = draw_info_row(fb, y, "WORKING", job_label(), COLOR_WHITE);
        if (job_msg[0]) y = draw_wrapped(fb, job_msg, y, SCREEN_SAFE_BOTTOM, COLOR_LABEL);
        if (job_kind == J_NEW)
            draw_wrapped(fb, "ABOUT A MINUTE AND ABOUT 0.6 GB.", y + 4, SCREEN_SAFE_BOTTOM, COLOR_LABEL);
        else
            draw_wrapped(fb, "THIS CAN TAKE A WHILE. YOU CAN LEAVE THIS PAGE.", y + 4, SCREEN_SAFE_BOTTOM, COLOR_LABEL);
        return;
    }
    if (busy_state()) {
        /* The modal carries the progress; this is only what shows around it. */
        y = draw_info_row(fb, y, "WORKING", wl_state_label(st.state), COLOR_WHITE);
        if (st.message[0]) draw_wrapped(fb, st.message, y, SCREEN_SAFE_BOTTOM, COLOR_LABEL);
        modal_dialog_draw(&dlg, fb);
        return;
    }
    if (st.installed) {
        char fit[160];
        int ai = active_index();
        wl_short_id(st.id, sid, sizeof sid);
        if (view == V_IMPORT) snprintf(line, sizeof line, "PICK A FOLDER ON THE USB STICK");
        else snprintf(line, sizeof line, "ACTIVE: %s", ai >= 0 ? bottles[ai].name : (job_pid > 0 ? "..." : "NONE"));
        fit_value(line, CONTENT_LEFT, 2, fit, sizeof fit);
        fb_draw_text(fb, CONTENT_LEFT, y, fit, COLOR_WHITE, 2);
        fb_draw_text(fb, CONTENT_LEFT, y + 24, BACKUP_NOTE, RGB(255, 190, 80), 1);
        lv_sync(&lv);
        lv_draw(fb, &lv, job_pid > 0 ? "READING..." : view == V_IMPORT ? "NO BOTTLE FOLDERS FOUND" : "NO BOTTLES");
    } else {
        y = draw_wrapped(fb, "RUNS WINDOWS 9X-ERA PROGRAMS. DOWNLOAD ABOUT 0.45 GB, ABOUT 1.7 GB ON THE CARD. "
                             "PREPARING THE C: DRIVE TAKES ABOUT A MINUTE AFTER THE DOWNLOAD.",
                         y, bottom, COLOR_LABEL);
        if (st.state == WL_FAILED)
            draw_wrapped(fb, st.message[0] ? st.message : "FAILED", y + 6, bottom, RGB(255, 90, 90));
    }
    for (int i = 0; i < nbtn; i++) button_draw(fb, &btn[i]);
}

/* ---- actions ---- */
static void start_action(const char *verb) {
    char *argv[8] = { (char *)UPDATE_CLI, (char *)"component", (char *)"start", (char *)verb, (char *)"winlab", NULL };
    stick_dir[0] = '\0';
    if (strcmp(verb, "install") == 0) {      /* a stick that holds the signed asset beats the network */
        each_usb_root(find_asset);
        if (stick_dir[0]) { argv[5] = (char *)"--from"; argv[6] = stick_dir; argv[7] = NULL; }
    }
    int rc = cp_exec(argv, NULL, NULL, 0, NULL, 0);
    if (rc != 0) cp_status(rc == 4 ? "ALREADY RUNNING" : "COULD NOT START", false);
    poll_now = true;
}

static void confirmed_reset(Config *cfg)  { (void)cfg; start_action("reset"); }
static void confirmed_remove(Config *cfg) { (void)cfg; start_action("remove"); }
static void confirmed_delete(Config *cfg) { (void)cfg; run_sync("delete", target); }

/* BACK (cp_page.h CpPage.back): the bottle picker closes as its CANCEL does. */
static bool winlab_back(void) {
    if (modal_state()) {             /* B / Esc under the modal: the same as CANCEL */
        if (dlg_mode == WL_DLG_DOWNLOAD && !cancelling) cancel_req = true;
        return true;
    }
    if (view != V_IMPORT) return false;
    view = V_MAIN;
    list_reload();
    return true;
}

static CpPageResult winlab_input(Config *cfg, int tx, int ty, bool touching, uint32_t now) {
    (void)cfg;
    CpPageResult act = CP_PAGE_IDLE;
    WlStatus was = st;
    bool was_known = known, was_polled = polled;

    if (poll_now || (busy_state() && now - last_poll >= POLL_MS)) poll_status(now);
    if (job_pid > 0 && now - job_poll >= 500) { job_poll = now; if (job_step()) act = CP_PAGE_REDRAW; }
    if (shows_bottles() && !listed && job_pid == 0) { list_job(); act = CP_PAGE_REDRAW; }
    if (known != was_known || polled != was_polled || st.state != was.state || st.installed != was.installed ||
        st.update != was.update || st.board != was.board || st.percent != was.percent ||
        strcmp(st.message, was.message) != 0 || strcmp(st.id, was.id) != 0)
        act = CP_PAGE_REDRAW;
    if (mode_key() != layout_key) { setup_buttons(); act = CP_PAGE_REDRAW; }

    if (!modal_state()) cancelling = cancel_req = cancel_run = false;
    {
        WlDialog was_mode = dlg_mode;
        char was_dmsg[sizeof dlg.message];
        snprintf(was_dmsg, sizeof was_dmsg, "%s", dlg.message);
        int was_pct = dlg.progress_pct;
        sync_dialog();
        if (dlg_mode != was_mode || dlg.progress_pct != was_pct || strcmp(was_dmsg, dlg.message) != 0)
            act = CP_PAGE_REDRAW;
    }
    if (modal_state()) {
        /* Under the modal only CANCEL takes input; the page's buttons and list sleep. */
        prev_touch = touching;
        if (cancel_run) {            /* CANCELLING is on screen now: ask the CLI (it may block a few s) */
            char *argv[] = { (char *)UPDATE_CLI, (char *)"component", (char *)"cancel", (char *)"winlab", NULL };
            int rc = cp_exec(argv, NULL, NULL, 0, NULL, 0);
            cancel_run = false;
            poll_status(now);
            if (rc != 0 && st.state == WL_DOWNLOADING) cancelling = false;   /* it did not stop: allow another try */
            sync_dialog();
            return CP_PAGE_REDRAW;
        }
        if (dlg_mode == WL_DLG_DOWNLOAD &&
            modal_dialog_update(&dlg, tx, ty, touching, now) == MODAL_ACTION_BTN0)
            cancel_req = true;
        if (cancel_req && !cancelling) {
            cancel_req = false;
            cancelling = true;
            cancel_run = true;
            sync_dialog();
            return CP_PAGE_REDRAW;
        }
        cancel_req = false;
        if (button_take_dirty()) act = CP_PAGE_REDRAW;
        return act;
    }

    if (shows_bottles() && lv_ready) {
        TouchState ts = { tx, ty, touching && !prev_touch, !touching && prev_touch, touching };
        prev_touch = touching;
        if (lv_input(&lv, &ts, cp_list_keys(), now) != LV_EV_NONE) act = CP_PAGE_REDRAW;
    } else prev_touch = touching;
    if (shows_bottles()) refresh_enabled();

    int cur = lv_ready ? lv.cursor : -1;
    for (int i = 0; i < nbtn; i++) {
        if (!button_update(&btn[i], tx, ty, touching, now)) continue;
        switch (btn_act[i]) {
        case A_INSTALL:
        case A_UPDATE: start_action("install"); break;
        case A_RESET: cp_confirm("CLEAR THIS BOTTLE", CLEAR_NOTE, "CLEAR", confirmed_reset); return CP_PAGE_IDLE;
        case A_REMOVE: cp_confirm("REMOVE", LOSS_NOTE, "REMOVE", confirmed_remove); return CP_PAGE_IDLE;
        case A_SWITCH:
            if (cur >= 0 && cur < nb) run_sync("switch", bottles[cur].name);
            break;
        case A_DELETE:
            if (cur >= 0 && cur < nb) {
                snprintf(target, sizeof target, "%s", bottles[cur].name);
                cp_confirm("DELETE BOTTLE", "THE SELECTED BOTTLE AND ALL ITS\nPROGRAMS ARE DELETED.", "DELETE", confirmed_delete);
                return CP_PAGE_IDLE;
            }
            break;
        case A_NEW: entry = E_NEW; return CP_PAGE_FULLSCREEN;
        case A_TILES: entry = E_TILES; return CP_PAGE_FULLSCREEN;
        case A_COPY: entry = E_COPY; return CP_PAGE_FULLSCREEN;
        case A_IMPORT:
            scan_imports();
            if (n_imp == 0) { cp_notice("NO BOTTLES FOUND", "PUT A USB STICK IN WITH A FOLDER\nTHAT HOLDS prefix/drive_c."); return CP_PAGE_IDLE; }
            view = V_IMPORT;
            list_reload();
            break;
        case A_IMP_GO:
            if (cur >= 0 && cur < n_imp) {
                snprintf(import_dir, sizeof import_dir, "%s", imp_path[cur]);
                entry = E_IMPORT;
                return CP_PAGE_FULLSCREEN;
            }
            break;
        case A_IMP_CANCEL: view = V_MAIN; list_reload(); break;
        }
        act = CP_PAGE_REDRAW;
    }
    if (button_take_dirty()) act = CP_PAGE_REDRAW;
    return act;
}

/* The name prompt, then the job.  A name the CLI would refuse never reaches it. */
static void winlab_run_fullscreen(Framebuffer *fb, TouchInput *touch) {
    char buf[WL_NAME_MAX + 8] = "", name[WL_NAME_MAX + 1];
    int what = entry, ai = active_index();
    entry = E_NONE;
    if (what == E_TILES) { run_tiles_page(fb, touch); return; }
    if (what == E_COPY && ai >= 0) { char t[64]; snprintf(t, sizeof t, "%s 2", bottles[ai].name); wl_name_clean(t, buf, sizeof buf); }
    if (what == E_IMPORT) {
        const char *b = strrchr(import_dir, '/');
        wl_name_clean(b ? b + 1 : import_dir, buf, sizeof buf);
    }
    if (keyboard_enter(fb, touch, cp_gamepad(), what == E_NEW ? "NEW BOTTLE NAME" : what == E_COPY ? "NAME OF THE COPY" : "NAME OF THE IMPORT",
                       buf, WL_NAME_MAX, KB_LAYOUT_FULL) != KB_RESULT_OK) return;
    wl_name_clean(buf, name, sizeof name);
    if (!name[0]) { cp_status("NAME NEEDS LETTERS OR DIGITS", false); return; }
    for (int i = 0; i < nb; i++) if (strcmp(bottles[i].name, name) == 0) { cp_status("A BOTTLE HAS THAT NAME", false); return; }
    if (what == E_NEW) start_bottle_job(J_NEW, "new", name, NULL);
    else if (what == E_COPY && ai >= 0) start_bottle_job(J_COPY, "copy", bottles[ai].name, name);
    else if (what == E_IMPORT) { start_bottle_job(J_IMPORT, "import", import_dir, name); view = V_MAIN; }
}

static bool winlab_busy(void) { return poll_now || busy_state() || job_pid > 0; }

static int winlab_focusables(UiRect *out, int max) {
    int n = 0;
    if (modal_state()) {             /* only CANCEL, and only while it exists */
        if (dlg_mode == WL_DLG_DOWNLOAD) n = focus_add_button(out, n, max, &dlg.buttons[0]);
        return n;
    }
    if (shows_bottles() && lv_ready && lv.count > 0 && max > 0) out[n++] = list_rect;
    for (int i = 0; i < nbtn; i++) n = focus_add_button(out, n, max, &btn[i]);
    return n;
}

static ListView *winlab_list(int *idx) {
    if (!shows_bottles() || !lv_ready || lv.count <= 0) return NULL;
    *idx = 0;
    return &lv;
}

/* Tab / RB panes: the bottle list, then the buttons under it (cp_pane.h).  A modal shows no list. */
static int winlab_pane_split(void) {
    int idx;
    return !modal_state() && winlab_list(&idx) ? 1 : 0;
}

const CpPage cp_winlab_page = {
    .pane_split     = winlab_pane_split,
    .name           = "Wine Cellar",
    .icon           = "cp_winlab",
    .load           = winlab_load,
    .layout         = winlab_layout,
    .enter          = winlab_enter,
    .draw           = winlab_draw,
    .input          = winlab_input,
    .run_fullscreen = winlab_run_fullscreen,
    .needs          = CP_NEED_UPDATER | CP_NEED_WINLAB,
    .busy           = winlab_busy,
    .focusables     = winlab_focusables,
    .list           = winlab_list,
    .back           = winlab_back,
    .locked         = winlab_locked,
};
