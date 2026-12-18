/* update_page.c — control_panel's Update page: check for and install a new image.
 *
 * Drives device-files/arca-update (the CLI, installed by provision): `check`
 * runs in a forked child that runs it through the privileged helper, its output read back through a
 * non-blocking pipe, so the render loop never waits on the network; `start`
 * returns at once and the run continues detached; `status` (a file read, fast)
 * is polled about once a second while a check or a run is active, never every
 * frame.  The text is parsed by update_parse.c (host-tested).  INSTALL runs `preflight` the same way, then asks
 * (rollback copy, backup) before `start`, because a finished run reboots the unit.  The page is shown only where
 * the CLI exists (CP_NEED_UPDATER).
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "../common/priv_client.h"
#include "update_parse.h"
#include "../common/board.h"
#include "../common/common.h"
#include "../common/product.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define POLL_MS     1000
#define BTN_H       56

static UpStatus st;
static int      avail = -1;           /* from the last check: -1 unknown */
static char     latest[UP_LATEST_MAX];   /* the tag from the last check; kept across status rewrites like avail */
static pid_t    chk_pid;              /* the running check child, 0 = none */
static int      chk_fd = -1;
static char     chk_out[384];
static bool     chk_pre;              /* the child runs `preflight` (the INSTALL flow), not `check` */
static size_t   chk_len;
static uint32_t last_poll;
static bool     poll_now;
static bool     was_failed;

static Button btn_check, btn_install;
static int    hdr_y, info_y, bar_y;
static int    btn_y;

static bool running(void) { return chk_pid > 0 || up_state_active(st.state); }

/* The modal: up while a run is between its download and its reboot, so the
 * page cannot be left under it (CpPage.locked).  It is driven only by what
 * `arca-update status` says, so a run started over SSH shows it too. */
enum { DLG_NONE, DLG_DOWNLOAD, DLG_CANCELLING, DLG_INSTALL };
static ModalDialog dlg;
static int  dlg_mode = DLG_NONE;
static bool cancelling;      /* CANCEL was taken: the CLI call is queued or running */
static bool cancel_req;      /* CANCEL, B or Esc pressed; input() acts on it next */
static bool cancel_run;      /* paint CANCELLING first, then call the CLI */

static bool modal_state(void) {
    return st.state == UP_DOWNLOADING || st.state == UP_VERIFYING ||
           st.state == UP_BACKING_UP  || st.state == UP_APPLYING;
}

static bool update_locked(void) { return modal_state(); }

/* Brings the dialog in step with st: re-inits only when its kind changes (a
 * re-init would drop the button's press state), else updates text and bar. */
static void sync_dialog(void) {
    int want = !modal_state() ? DLG_NONE
             : st.state != UP_DOWNLOADING ? DLG_INSTALL
             : cancelling ? DLG_CANCELLING : DLG_DOWNLOAD;
    if (want == DLG_NONE) {
        modal_dialog_hide(&dlg);
        dlg_mode = DLG_NONE;
        return;
    }
    if (want != dlg_mode) {
        if (want == DLG_DOWNLOAD) {
            modal_dialog_init(&dlg, "DOWNLOADING UPDATE", "", 1);
            modal_dialog_set_button(&dlg, 0, "CANCEL", RGB(160, 50, 50), COLOR_WHITE);
            modal_dialog_set_focus(&dlg, 0);
            dlg.keep_open = true;
        } else {
            modal_dialog_init(&dlg, want == DLG_INSTALL ? "INSTALLING UPDATE" : "DOWNLOADING UPDATE", "", 1);
            modal_dialog_set_buttonless(&dlg);
        }
        modal_dialog_show(&dlg);
        dlg_mode = want;
    }
    char big[16], tot[16];
    if (want == DLG_INSTALL) {
        snprintf(dlg.message, sizeof dlg.message, "%s\nDO NOT SWITCH OFF", up_state_label(st.state));
        modal_dialog_set_progress(&dlg, up_state_percent(st.state));
    } else {
        int pct = up_download_percent(&st);
        if (want == DLG_CANCELLING)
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
        modal_dialog_set_progress(&dlg, pct);
    }
}

/* B / Esc while the modal is up (CpPage.back): the same as CANCEL. */
static bool update_back(void) {
    if (!modal_state()) return false;
    if (dlg_mode == DLG_DOWNLOAD && !cancelling) cancel_req = true;
    return true;
}

static void poll_status(uint32_t now) {
    char out[512];
    const char *const argv[] = { "update", "status", NULL };
    last_poll = now;
    poll_now = false;
    out[0] = '\0';
    if (priv_run(argv, NULL, 0, NULL, out, sizeof out) < 0) return;
    UpStatus n;
    if (up_parse_status(out, &n)) {
        st = n;
        if (st.available >= 0) avail = st.available;
        if (n.latest[0]) snprintf(latest, sizeof latest, "%s", n.latest);
    }
}

static void setup_buttons(void) {
    int w = (CONTENT_WIDTH - 20) / 2;
    button_init_full(&btn_check, CONTENT_LEFT, btn_y, w, BTN_H,
                     st.state == UP_FAILED ? "RETRY CHECK" : "CHECK FOR UPDATE",
                     RGB(40, 90, 160), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    button_init_full(&btn_install, CONTENT_LEFT + w + 20, btn_y, w, BTN_H,
                     st.state == UP_FAILED ? "RETRY INSTALL" : "INSTALL UPDATE",
                     RGB(40, 130, 60), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    was_failed = (st.state == UP_FAILED);
}

static void update_load(const Config *cfg) { (void)cfg; }

static void update_layout(void) {
    hdr_y  = CONTENT_Y + CONTENT_TOP_GAP;
    info_y = hdr_y + 34;
    bar_y  = info_y + 5 * 28 + 8;   /* INSTALLED, LATEST, STATE, UPDATE AVAILABLE + the message row */
    btn_y  = SCREEN_SAFE_BOTTOM - BTN_H - 8;
    if (btn_y < bar_y + 40) btn_y = bar_y + 40;
    setup_buttons();
    printf("control_panel: update stack info=%d bar=%d buttons=%d\n", info_y, bar_y, btn_y);
}

static void update_enter(void) {
    memset(&st, 0, sizeof st);
    st.available = -1;
    avail = -1;
    latest[0] = 0;
    st.got = st.total = -1;
    cancelling = cancel_req = cancel_run = false;
    dlg_mode = DLG_NONE;
    modal_dialog_hide(&dlg);
    poll_status(get_time_ms());   /* now, so a run already going locks the page on the first frame */
    sync_dialog();
    setup_buttons();
}

static void update_leave(void) {
    if (chk_fd >= 0) { close(chk_fd); chk_fd = -1; }
    if (chk_pid > 0) { kill(chk_pid, SIGTERM); waitpid(chk_pid, NULL, 0); chk_pid = 0; }
}

/* st.message, word-wrapped from y down to bottom: a failure names its cause
 * after a long prefix ("download of <asset> failed: ... http status 404"), so
 * one fitted line cut off exactly the part that says what went wrong.  The
 * last line that fits is fitted with "..." when text remains. */
static void draw_message(Framebuffer *fb, int y, int bottom, uint32_t col, char *buf, size_t len) {
    const int step = 22;
    const char *p = st.message;
    while (*p && y + 16 <= bottom) {
        while (*p == ' ') p++;
        size_t n = 0, cut = 0;
        while (p[n]) {                       /* longest run of whole words that fits */
            size_t m = n;
            while (p[m] && p[m] != ' ') m++;
            if (m >= len) break;
            memcpy(buf, p, m); buf[m] = '\0';
            if (text_measure_width(buf, 2) > CONTENT_WIDTH) break;
            cut = n = m;
            if (p[n] == ' ') n++;
        }
        if (cut == 0) cut = n ? n : strlen(p);   /* one word wider than the row: fit_value cuts it */
        bool last = y + step + 16 > bottom;
        if (last && p[cut]) { fit_value(p, CONTENT_LEFT, 2, buf, len); p += strlen(p); }
        else {
            char word[160];
            snprintf(word, sizeof word, "%.*s", (int)cut, p);
            p += cut;
            fit_value(word, CONTENT_LEFT, 2, buf, len);   /* copies; cuts only a word wider than the row */
        }
        fb_draw_text(fb, CONTENT_LEFT, y, buf, col, 2);
        y += step;
    }
}

static void update_draw(Framebuffer *fb) {
    char line[160], fit[160];
    draw_section_header(fb, hdr_y, "SOFTWARE UPDATE");
    int y = info_y;
    snprintf(line, sizeof line, "%s %s", product_name(), product_version());
    y = draw_info_row(fb, y, "INSTALLED", line, COLOR_WHITE);
    y = draw_info_row(fb, y, "LATEST", latest[0] ? latest : "NOT CHECKED", COLOR_WHITE);
    const char *lab = chk_pid > 0 ? (chk_pre ? "CHECKING SPACE" : "CHECKING") : up_state_label(st.state);
    uint32_t col = st.state == UP_FAILED ? RGB(255, 90, 90) : COLOR_WHITE;
    y = draw_info_row(fb, y, "STATE", lab, col);
    const char *av = avail == 1 ? "YES" : avail == 0 ? "NO, UP TO DATE" : "NOT CHECKED";
    y = draw_info_row(fb, y, "UPDATE AVAILABLE", av, avail == 1 ? RGB(120, 255, 120) : COLOR_WHITE);
    uint32_t mcol = st.state == UP_FAILED ? RGB(255, 90, 90) : COLOR_LABEL;
    bool bar = up_state_active(st.state) || st.state == UP_DONE;
    draw_message(fb, y, bar ? bar_y : btn_y - 8, mcol, fit, sizeof fit);
    if (bar) {
        int pct = up_state_percent(st.state);
        int w = CONTENT_WIDTH;
        fb_fill_rect(fb, CONTENT_LEFT, bar_y, w, 18, RGB(50, 50, 60));
        fb_fill_rect(fb, CONTENT_LEFT, bar_y, w * pct / 100, 18, RGB(60, 170, 90));
    }
    btn_check.disabled = running();
    btn_install.disabled = running() || avail != 1;
    button_draw(fb, &btn_check);
    button_draw(fb, &btn_install);
    modal_dialog_draw(&dlg, fb);   /* nothing unless a run is between download and reboot */
}

/* ---- the INSTALL flow: preflight, then the questions, then `start` ---- */
static UpPreflight pf;
static bool        noroll;     /* the operator chose a final update, no rollback copy */

static const char *bl_word = "none";   /* the boot-loader answer for this run: none, yes or no */

static void start_run(void) {
    /* Installing is an admin verb: cp_priv() asks for the password.  The helper relays the updater's stderr, so
     * a refusal keeps its own line ("Free up N MB storage to update", already running). */
    const char *argv[6];
    int n = 0;
    argv[n++] = "update";
    argv[n++] = "apply";
    argv[n++] = bl_word;
    if (noroll) argv[n++] = "--no-rollback";
    argv[n] = NULL;
    if (!cp_priv(argv, NULL, 0, NULL, 0)) {
        char m[96];
        if (up_apply_fail_text(priv_client_last_error(), m, sizeof m)) cp_status_keep(m, false);
        poll_now = true;
        return;
    }
    poll_now = true;
}

/* Writing a boot loader has no undo short of re-flashing the card, so the question is asked before the
 * install and recorded; `keep` then follows the record.  Only a board whose updater can write one asks. */
static void on_bl_choice(Config *cfg, int choice) {
    (void)cfg;
    bl_word = up_bootloader_word(true, choice == 0);
    start_run();
}

static void ask_bootloader(void) {
    if (board_profile() != BOARD_RW20) { bl_word = up_bootloader_word(false, false); start_run(); return; }
    static const char *const labels[] = { "YES, WRITE IT", "NO, KEEP THE CURRENT ONE" };
    static const uint32_t colors[] = { RGB(160, 50, 50), RGB(40, 130, 60) };
    cp_choice("BOOT LOADER",
              "IF THIS UPDATE CARRIES A NEW\nBOOT LOADER, WRITE IT? IT CANNOT\nBE UNDONE WITHOUT RE-FLASHING.",
              2, labels, colors, 340, 1, on_bl_choice);
}

static void on_backup_choice(Config *cfg, int choice) {
    (void)cfg;
    if (choice == 1) cp_goto_page(&cp_backup_page);   /* BACK from it returns here */
    else ask_bootloader();                            /* 0 have one, 2 go without: both are --backup-done */
}

static void ask_backup(void) {
    static const char *const labels[] = { "I HAVE A BACKUP - UPDATE", "BACK UP NOW", "UPDATE WITHOUT A BACKUP" };
    static const uint32_t colors[] = { RGB(40, 130, 60), RGB(40, 90, 160), RGB(160, 50, 50) };
    cp_choice("BEFORE YOU UPDATE",
              board_profile() == BOARD_RPI4
                  ? "IT IS IMPORTANT TO HAVE A BACKUP\nOF YOUR SYSTEM BEFORE UPDATING.\nDID YOU MAKE ONE?\nEDITS TO CONFIG.TXT ARE LOST"
                  : "IT IS IMPORTANT TO HAVE A BACKUP\nOF YOUR SYSTEM BEFORE UPDATING.\nDID YOU MAKE ONE?",
              3, labels, colors, 340, 1, on_backup_choice);
}

static void show_free_msg(long mb) {
    char m[48];
    up_free_msg(m, sizeof m, mb);
    cp_status_keep(m, false);
}

static void on_noroll_choice(Config *cfg, int choice) {
    (void)cfg;
    if (choice == 0) { noroll = true; ask_backup(); }
    else show_free_msg(up_plan_mb(&pf));
}

/* The preflight answered (or could not): the first branch of the flow. */
static void after_preflight(void) {
    noroll = false;
    switch (up_plan(&pf)) {
    case UP_PLAN_BLOCK:
        show_free_msg(up_plan_mb(&pf));
        break;
    case UP_PLAN_ASK_NOROLL: {
        static const char *const labels[] = { "YES", "NO" };
        static const uint32_t colors[] = { RGB(160, 50, 50), RGB(100, 100, 100) };
        cp_choice("NO ROOM FOR ROLLBACK",
                  "NOT ENOUGH ROOM TO KEEP A\nROLLBACK COPY. UPDATE ANYWAY AS\nFINAL, WITH NO WAY BACK?",
                  2, labels, colors, 0, 1, on_noroll_choice);
        break;
    }
    default:
        ask_backup();
        break;
    }
}

static void spawn_cli(const char *verb, bool pre) {
    int p[2];
    if (pipe(p) != 0) { cp_status("CHECK FAILED TO START", false); return; }
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) { close(p[0]); close(p[1]); cp_status("CHECK FAILED TO START", false); return; }
    if (pid == 0) {
        char out[384];
        const char *const argv[] = { "update", verb, NULL };
        close(p[0]);
        out[0] = '\0';
        int rc = priv_run(argv, NULL, 0, NULL, out, sizeof out);
        if (rc == 0) { ssize_t r = write(p[1], out, strlen(out)); (void)r; }
        _exit(rc == 0 ? 0 : 1);
    }
    close(p[1]);
    fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_NONBLOCK);
    chk_pid = pid;
    chk_fd = p[0];
    chk_len = 0;
    chk_pre = pre;
    chk_out[0] = '\0';
    if (!pre) { avail = -1; latest[0] = 0; }
    poll_now = true;
}

static void start_check(void) { spawn_cli("check", false); }

/* INSTALL: the space check runs in the child, the page shows CHECKING SPACE. */
static void start_preflight(void) { spawn_cli("preflight", true); }

/* Reads the child's pipe; true when the check finished (result applied). */
static bool reap_check(uint32_t now) {
    if (chk_pid <= 0) return false;
    for (;;) {
        ssize_t r = read(chk_fd, chk_out + chk_len, sizeof chk_out - 1 - chk_len);
        if (r > 0) { chk_len += (size_t)r; chk_out[chk_len] = '\0'; if (chk_len < sizeof chk_out - 1) continue; }
        if (r < 0 && errno == EINTR) continue;
        break;
    }
    int status;
    if (waitpid(chk_pid, &status, WNOHANG) != chk_pid) return false;
    close(chk_fd);
    chk_fd = -1;
    chk_pid = 0;
    if (chk_pre) {          /* the INSTALL flow's space check: decide the next question */
        chk_pre = false;
        up_parse_preflight(chk_out, &pf);
        after_preflight();
        return true;
    }
    int a = up_parse_available(chk_out);
    if (a >= 0) avail = a;
    poll_status(now);   /* a failed check left state=failed and its message */
    return true;
}

static CpPageResult update_input(Config *cfg, int tx, int ty, bool touching, uint32_t now) {
    (void)cfg;
    CpPageResult act = CP_PAGE_IDLE;
    UpState was = st.state;
    char was_msg[UP_MSG_MAX];
    snprintf(was_msg, sizeof was_msg, "%s", st.message);
    int was_avail = avail;
    bool was_running = running();

    if (reap_check(now)) act = CP_PAGE_REDRAW;
    if (poll_now || (running() && now - last_poll >= POLL_MS)) poll_status(now);
    if (st.state != was || avail != was_avail || strcmp(was_msg, st.message) != 0 || running() != was_running)
        act = CP_PAGE_REDRAW;
    if ((st.state == UP_FAILED) != was_failed) { setup_buttons(); act = CP_PAGE_REDRAW; }

    if (!modal_state()) cancelling = cancel_req = cancel_run = false;
    int was_mode = dlg_mode;
    char was_dmsg[sizeof dlg.message];
    snprintf(was_dmsg, sizeof was_dmsg, "%s", dlg.message);
    int was_pct = dlg.progress_pct;
    sync_dialog();
    if (dlg_mode != was_mode || dlg.progress_pct != was_pct || strcmp(was_dmsg, dlg.message) != 0)
        act = CP_PAGE_REDRAW;
    if (modal_state()) {
        /* Under the modal only CANCEL takes input; the page's buttons sleep. */
        if (cancel_run) {            /* CANCELLING is on screen now: ask the CLI (it may block a few s) */
            const char *const argv[] = { "update", "cancel", NULL };
            int rc = priv_run(argv, NULL, 0, NULL, NULL, 0);
            cancel_run = false;
            poll_status(now);
            if (rc != 0 && st.state == UP_DOWNLOADING) cancelling = false;   /* it did not stop: allow another try */
            sync_dialog();
            return CP_PAGE_REDRAW;
        }
        if (dlg_mode == DLG_DOWNLOAD &&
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

    btn_check.disabled = running();
    btn_install.disabled = running() || avail != 1;
    if (button_update(&btn_check, tx, ty, touching, now)) { start_check(); act = CP_PAGE_REDRAW; }
    if (button_update(&btn_install, tx, ty, touching, now)) {
        start_preflight();      /* the dialogs follow its answer (after_preflight) */
        return CP_PAGE_REDRAW;
    }
    if (button_take_dirty()) act = CP_PAGE_REDRAW;
    return act;
}

static bool update_busy(void) { return poll_now || running(); }

static int update_focusables(UiRect *out, int max) {
    int n = 0;
    if (modal_state()) {             /* only CANCEL, and only while it exists */
        if (dlg_mode == DLG_DOWNLOAD) n = focus_add_button(out, n, max, &dlg.buttons[0]);
        return n;
    }
    n = focus_add_button(out, n, max, &btn_check);
    n = focus_add_button(out, n, max, &btn_install);
    return n;
}

const CpPage cp_update_page = {
    .name       = "Update",
    .icon       = "cp_update",
    .load       = update_load,
    .layout     = update_layout,
    .enter      = update_enter,
    .leave      = update_leave,
    .draw       = update_draw,
    .input      = update_input,
    .needs      = CP_NEED_UPDATER,
    .busy       = update_busy,
    .focusables = update_focusables,
    .back       = update_back,
    .locked     = update_locked,
};
