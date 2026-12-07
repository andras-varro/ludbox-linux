/* update_page.c — control_panel's Update page: check for and install a new image.
 *
 * Drives device-files/arca-update (the CLI, installed by provision): `check`
 * runs in a forked child that cp_exec()s it, its output read back through a
 * non-blocking pipe, so the render loop never waits on the network; `start`
 * returns at once and the run continues detached; `status` (a file read, fast)
 * is polled about once a second while a check or a run is active, never every
 * frame.  The text is parsed by update_parse.c (host-tested).  INSTALL asks
 * first, because a finished run reboots the unit.  The page is shown only where
 * the CLI exists (CP_NEED_UPDATER).
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "cp_exec.h"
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

#define UPDATE_CLI  "/usr/sbin/arca-update"
#define POLL_MS     1000
#define BTN_H       56

static UpStatus st;
static int      avail = -1;           /* from the last check: -1 unknown */
static char     latest[UP_LATEST_MAX];   /* the tag from the last check; kept across status rewrites like avail */
static pid_t    chk_pid;              /* the running check child, 0 = none */
static int      chk_fd = -1;
static char     chk_out[256];
static size_t   chk_len;
static uint32_t last_poll;
static bool     poll_now;
static bool     was_failed;

static Button btn_check, btn_install;
static int    hdr_y, info_y, bar_y;
static int    btn_y;

static bool running(void) { return chk_pid > 0 || up_state_active(st.state); }

static void poll_status(uint32_t now) {
    char out[512];
    char *argv[] = { (char *)UPDATE_CLI, (char *)"status", NULL };
    last_poll = now;
    poll_now = false;
    out[0] = '\0';
    if (cp_exec(argv, NULL, out, sizeof out, NULL, 0) < 0) return;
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
    poll_now = true;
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
    const char *lab = chk_pid > 0 ? "CHECKING" : up_state_label(st.state);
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
}

static void confirmed_install(Config *cfg) {
    (void)cfg;
    char *argv[] = { (char *)UPDATE_CLI, (char *)"start", NULL };
    int rc = cp_exec(argv, NULL, NULL, 0, NULL, 0);
    if (rc == 4) cp_status("ALREADY RUNNING", false);
    else if (rc != 0) cp_status("COULD NOT START UPDATE", false);
    poll_now = true;
}

static void start_check(void) {
    int p[2];
    if (pipe(p) != 0) { cp_status("CHECK FAILED TO START", false); return; }
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) { close(p[0]); close(p[1]); cp_status("CHECK FAILED TO START", false); return; }
    if (pid == 0) {
        char out[256];
        char *argv[] = { (char *)UPDATE_CLI, (char *)"check", NULL };
        close(p[0]);
        out[0] = '\0';
        int rc = cp_exec(argv, NULL, out, sizeof out, NULL, 0);
        if (rc == 0) { ssize_t r = write(p[1], out, strlen(out)); (void)r; }
        _exit(rc == 0 ? 0 : 1);
    }
    close(p[1]);
    fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_NONBLOCK);
    chk_pid = pid;
    chk_fd = p[0];
    chk_len = 0;
    chk_out[0] = '\0';
    avail = -1;
    latest[0] = 0;
    poll_now = true;
}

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

    btn_check.disabled = running();
    btn_install.disabled = running() || avail != 1;
    if (button_update(&btn_check, tx, ty, touching, now)) { start_check(); act = CP_PAGE_REDRAW; }
    if (button_update(&btn_install, tx, ty, touching, now)) {
        /* Pi: an update that carries a kernel installs the image's config.txt whole */
        cp_confirm("INSTALL UPDATE",
                   board_profile() == BOARD_RPI4 ? "THE UNIT RESTARTS WHEN DONE\nEDITS TO CONFIG.TXT ARE LOST"
                                                 : "THE UNIT RESTARTS\nWHEN IT IS DONE",
                   "INSTALL", confirmed_install);
        return CP_PAGE_IDLE;
    }
    if (button_take_dirty()) act = CP_PAGE_REDRAW;
    return act;
}

static bool update_busy(void) { return poll_now || running(); }

static int update_focusables(UiRect *out, int max) {
    int n = 0;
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
};
