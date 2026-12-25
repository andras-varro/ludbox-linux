/* arca_cad: the Ctrl+Alt+Del screen.  Started detached, as root, by /usr/sbin/arca-ctrlaltdel over whatever is on
 * /dev/fb0 (the app may be hung or already stopped, so nothing here depends on it).  It freezes the user's processes,
 * paints a text screen, grabs the input devices and waits for Esc (resume), Enter (close the foreground app or Wine
 * session) or a second Ctrl+Alt+Del (reboot).  Selection logic: cad_proc.c; keys: cad_keys.c; stats: sysmon/mon_stats.c. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>
#include "arca_priv/arca_priv_verbs.h"
#include "cad_keys.h"
#include "cad_pad.h"
#include "cad_proc.h"
#include "common/arca_user.h"
#include "common/fb_attach.h"
#include "common/font.h"
#include "common/hardware.h"
#include "common/input_scan.h"
#include "common/omap_plane.h"
#include "common/product.h"
#include "sysmon/mon_stats.h"

#define PIDFILE "/var/run/arca_cad.pid"
#define LOCKFILE "/var/run/arca_cad.lock"
#define MAX_FROZEN 512
#define MAX_NODES 24
#define BLUE 0x0000AA
#define WHITE 0xFFFFFF
#define GREY 0xAAAAAA

static volatile sig_atomic_t g_quit;
static void on_sig(int s) { (void)s; g_quit = 1; }

/* Everything stopped so far, readable from a fatal-signal handler: a crash must never leave the unit frozen. */
static int g_frozen[MAX_FROZEN];
static volatile sig_atomic_t g_nfrozen;
static void on_fatal(int s)
{
    for (int i = 0; i < g_nfrozen; i++) kill(g_frozen[i], SIGCONT);
    signal(s, SIG_DFL);
    raise(s);
}

static void sleep_ms(int ms) { struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L }; nanosleep(&t, NULL); }
static uint32_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000u + (uint32_t)t.tv_nsec / 1000000u); }

static void signal_all(const int *pids, int n, int sig) { for (int i = 0; i < n; i++) kill(pids[i], sig); }

static void draw_screen(FbAttach *a, const char *app, const char *enter_text, const char *stats_in, int stats_n, int stats_len)
{
    Framebuffer *fb = &a->fb;
    int W = (int)fb->width, H = (int)fb->height;
    int sc = H / 240; if (sc < 1) sc = 1;
    int cw = FONT_ADVANCE * sc, lh = (FONT_ROWS + 4) * sc;
    int bz_t = screen_bezel_top, bz_b = screen_bezel_bottom, bz_l = screen_bezel_left, bz_r = screen_bezel_right;
    if (bz_t < 0 || bz_t > H / 8) bz_t = 0;
    if (bz_b < 0 || bz_b > H / 8) bz_b = 0;
    if (bz_l < 0 || bz_l > W / 8) bz_l = 0;
    if (bz_r < 0 || bz_r > W / 8) bz_r = 0;
    int x0 = bz_l, y0 = bz_t, vw = W - bz_l - bz_r;
    fb_fill_rect(fb, 0, 0, W, H, BLUE);
    fb_fill_rect(fb, x0, y0, vw, lh + 2 * sc, GREY);
    const char *title = product_name();
    int tw = (int)strlen(title) * cw;
    fb_draw_text(fb, x0 + (vw - tw) / 2, y0 + sc + 2 * sc, title, BLUE, sc);
    int x = x0 + 3 * cw, y = y0 + lh * 3;
    char line[160];
    snprintf(line, sizeof line, "%s has been paused.", app);
    fb_draw_text(fb, x, y, line, WHITE, sc); y += lh * 2;
    fb_draw_text(fb, x, y, "Esc            return to it, unchanged", WHITE, sc); y += lh;
    snprintf(line, sizeof line, "Enter          %s", enter_text);
    fb_draw_text(fb, x, y, line, WHITE, sc); y += lh;
    fb_draw_text(fb, x, y, "Ctrl+Alt+Del   restart the unit", WHITE, sc); y += lh;
    fb_draw_text(fb, x, y, "Pad: B Esc, A Enter, Select+Start 2 s restart", GREY, sc); y += lh * 2;
    for (int i = 0; i < stats_n; i++) { fb_draw_text(fb, x, y, stats_in + (size_t)i * stats_len, WHITE, sc); y += lh; }
    fb_attach_present(a);
}

typedef struct { InputNode n[MAX_NODES]; int count; int ts_fd; } Inputs;

static int scan_inputs(Inputs *in, int first_new, int grab)
{
    const int cap[INPUT_KIND_COUNT] = { [INPUT_KIND_KEYBOARD] = 8, [INPUT_KIND_MOUSE] = 8, [INPUT_KIND_PAD] = 8 };
    in->count = input_scan(in->n, in->count, MAX_NODES, cap);
    if (grab)
        for (int i = first_new; i < in->count; i++)
            if (ioctl(in->n[i].fd, EVIOCGRAB, 1) < 0 && errno != EBUSY)
                syslog(LOG_WARNING, "grab %s: %s", in->n[i].path, strerror(errno));
    return in->count;
}

static void level_of(int fd, int code, int *v, int bit)
{
    unsigned long bits[INPUT_SCAN_NLONGS(KEY_MAX + 1)];
    memset(bits, 0, sizeof bits);
    if (ioctl(fd, EVIOCGKEY(sizeof bits), bits) >= 0 && input_caps_test(bits, code)) *v |= bit;
}

/* Phase 1: wait (non-grabbing) up to 3 s for Ctrl, Alt and Del to be up on every keyboard. */
static void wait_keys_up(Inputs *in, CadKeys *k)
{
    int ctrl = 0, alt = 0, del = 0;
    for (int t = 0; t < 150; t++) {
        ctrl = alt = del = 0;
        for (int i = 0; i < in->count; i++) {
            if (in->n[i].kind != INPUT_KIND_KEYBOARD && !in->n[i].keys) continue;
            level_of(in->n[i].fd, KEY_LEFTCTRL, &ctrl, 1); level_of(in->n[i].fd, KEY_RIGHTCTRL, &ctrl, 2);
            level_of(in->n[i].fd, KEY_LEFTALT, &alt, 1);   level_of(in->n[i].fd, KEY_RIGHTALT, &alt, 2);
            level_of(in->n[i].fd, KEY_DELETE, &del, 1);
        }
        if (!ctrl && !alt && !del) break;
        sleep_ms(20);
    }
    cad_keys_levels(k, ctrl, alt, del);
}

static int g_sel, g_start;   /* pad Select / Start held: the second Select+Start hold reboots */

static CadAction handle_events(InputNode *n, CadKeys *k)
{
    struct input_event ev[16];
    InputSynDrop sd = { false, false };
    CadAction act = CAD_NONE;
    ssize_t r;
    while ((r = read(n->fd, ev, sizeof ev)) > 0) {
        for (size_t i = 0; i < (size_t)r / sizeof ev[0]; i++) {
            if (input_syn_drop_skip(&sd, &ev[i])) continue;
            int code = ev[i].code;
            if (n->kind == INPUT_KIND_PAD) code = input_pad_key(n->pad_layout, code);
            if (ev[i].type == EV_KEY && ev[i].value != 2 && n->kind == INPUT_KIND_PAD) {
                if (code == BTN_SELECT) g_sel = ev[i].value;
                else if (code == BTN_START) g_start = ev[i].value;
            }
            CadAction a = cad_keys_feed(k, ev[i].type, code, ev[i].value);
            if (a != CAD_NONE && act == CAD_NONE) act = a;
        }
    }
    if (sd.resync) {   /* events were lost: take the levels the kernel still holds */
        static const int codes[] = { KEY_LEFTCTRL, KEY_RIGHTCTRL, KEY_LEFTALT, KEY_RIGHTALT, KEY_DELETE };
        for (size_t c = 0; c < sizeof codes / sizeof codes[0]; c++) {
            int v = 0; level_of(n->fd, codes[c], &v, 1);
            if (!v) cad_keys_feed(k, EV_KEY, codes[c], 0);
            else if (codes[c] != KEY_DELETE) cad_keys_feed(k, EV_KEY, codes[c], 1);
        }
    }
    return act;
}

/* Releasing a grab while the deciding key (Esc, Enter, a pad button) is still held hands the app
 * that key's release without its press, and on a real keyboard its autorepeat too (gamepad.c takes
 * any non-zero value as down).  Measured on a Pi 400: Brick Breaker opened its pause dialog after
 * Esc 4 of 4 times, 0 of 3 with this wait.  Wait (3 s cap) until no key or button on any grabbed
 * node is down, then drain what arrived meanwhile, so the app sees nothing. */
static void wait_all_up(Inputs *in)
{
    for (int t = 0; t < 150; t++) {
        int down = 0;
        for (int i = 0; i < in->count && !down; i++) {
            unsigned char b[KEY_MAX / 8 + 1];
            memset(b, 0, sizeof b);
            if (ioctl(in->n[i].fd, EVIOCGKEY(sizeof b), b) < 0) continue;
            for (size_t j = 0; j < sizeof b; j++) if (b[j]) { down = 1; break; }
        }
        if (!down) break;
        sleep_ms(20);
    }
    struct input_event ev[16];
    for (int i = 0; i < in->count; i++) while (read(in->n[i].fd, ev, sizeof ev) > 0) { }
}

static void ungrab_all(Inputs *in)
{
    wait_all_up(in);
    for (int i = 0; i < in->count; i++) ioctl(in->n[i].fd, EVIOCGRAB, 0);
    if (in->ts_fd >= 0) { ioctl(in->ts_fd, EVIOCGRAB, 0); close(in->ts_fd); in->ts_fd = -1; }
}

/* Black out the screen: what the next owner of the plane inherits for the moment before it paints. */
static void blank_screen(FbAttach *a)
{
    fb_fill_rect(&a->fb, 0, 0, (int)a->fb.width, (int)a->fb.height, 0);
    fb_attach_present(a);
}

/* An Xorg session (modesetting on KMS) keeps its own buffer on the plane and is not told that the Ctrl+Alt+Del screen
 * took the plane for the fbdev emulation, so after the resume it still shows the emulation.  Switching each output off
 * and on again at its current mode makes the server commit its buffer (measured on a Pi 400; a VT switch hangs and
 * DPMS off/on does nothing).  Capped at 15 s; a failure leaves the picture as it is. */
static void wine_repaint(void)
{
    pid_t p = fork();
    if (p < 0) return;
    if (p == 0) {
        setsid();
        execl(ARCA_WINE_LAB "/run.sh", "run.sh",
              "export DISPLAY=:0; xrandr | awk '/ connected/{o=$1} /\\*/{print o, $1}' | while read o m; do xrandr --output $o --off; xrandr --output $o --mode $m; done",
              (char *)NULL);
        _exit(127);
    }
    for (int t = 0; t < 150; t++) {
        int st;
        if (waitpid(p, &st, WNOHANG) != 0) return;
        sleep_ms(100);
    }
    kill(-p, SIGKILL);
    waitpid(p, NULL, 0);
}

static int gone(const CadProc *procs_now, int n, int pid)
{
    for (int i = 0; i < n; i++) if (procs_now[i].pid == pid) return procs_now[i].state == 'Z';
    return 1;
}

int main(void)
{
    static CadProc procs[CAD_MAX_PROCS], now[CAD_MAX_PROCS];
    static Inputs in;
    static FbAttach fba;
    static OmapPlane plane;
    int *frozen = g_frozen, targets[MAX_FROZEN];

    openlog("arca_cad", LOG_PID, LOG_DAEMON);
    if (geteuid() != 0) { fprintf(stderr, "arca_cad: must run as root\n"); syslog(LOG_ERR, "refused: not root"); return 1; }
    /* One instance: a key-repeat can start a second copy before the first has written its pidfile.  The lock is
     * held until exit (the descriptor is never closed); the pidfile's mtime is the moment the screen came up. */
    int lock_fd = open(LOCKFILE, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (lock_fd >= 0 && flock(lock_fd, LOCK_EX | LOCK_NB) < 0 && errno == EWOULDBLOCK) {
        syslog(LOG_NOTICE, "another arca_cad is running: exiting");
        return 0;
    }
    FILE *pf = fopen(PIDFILE, "w");
    if (pf) { fprintf(pf, "%d\n", (int)getpid()); fclose(pf); }
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = on_sig;
    sigaction(SIGTERM, &sa, NULL); sigaction(SIGINT, &sa, NULL); sigaction(SIGHUP, &sa, NULL);
    sa.sa_handler = on_fatal;
    sigaction(SIGSEGV, &sa, NULL); sigaction(SIGBUS, &sa, NULL); sigaction(SIGILL, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL); sigaction(SIGABRT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    /* 1. freeze */
    /* getpwnam returns one static buffer: read the first uid before the second lookup overwrites it */
    struct passwd *up = arca_user_pw();
    long user_uid = up ? (long)up->pw_uid : CAD_UID_NONE;
    struct passwd *wp = getpwnam(ARCA_WINE_USER);
    long wine_uid = wp ? (long)wp->pw_uid : CAD_UID_NONE;
    int np = cad_proc_list("/proc", procs, CAD_MAX_PROCS);
    int nf = cad_freeze_set(procs, np, user_uid, wine_uid, (int)getpid(), frozen, MAX_FROZEN);
    g_nfrozen = nf;
    signal_all(frozen, nf, SIGSTOP);
    /* a process that forked between the scan and its parent's SIGSTOP has a child nothing stopped: scan again until
     * nothing new turns up (bounded) */
    for (int pass = 0; pass < 4; pass++) {
        int added = 0, tmp[MAX_FROZEN];
        np = cad_proc_list("/proc", procs, CAD_MAX_PROCS);
        int nt2 = cad_freeze_set(procs, np, user_uid, wine_uid, (int)getpid(), tmp, MAX_FROZEN);
        for (int i = 0; i < nt2 && nf < MAX_FROZEN; i++) {
            int seen = 0;
            for (int j = 0; j < nf; j++) if (frozen[j] == tmp[i]) { seen = 1; break; }
            if (seen) continue;
            frozen[nf++] = tmp[i]; g_nfrozen = nf; kill(tmp[i], SIGSTOP); added++;
        }
        if (!added) break;
    }
    syslog(LOG_NOTICE, "froze %d processes", nf);

    /* what to call the app, what Enter will do */
    int wine = cad_has_comm(procs, np, "Xorg");
    CadTargetMode mode = CAD_TARGET_USER; int main_pid = 0;
    int nt = (user_uid == CAD_UID_NONE) ? 0 : cad_enter_targets(procs, np, user_uid, (int)getpid(), &mode, &main_pid, targets, MAX_FROZEN);
    char app[128] = "The app", exe[256] = "";
    int launcher_front = 0;
    for (int i = 0; i < np; i++) if (procs[i].pid == main_pid) snprintf(exe, sizeof exe, "%s", procs[i].exe);
    if (wine) snprintf(app, sizeof app, "The Windows session");
    else if (exe[0]) {
        cad_app_name("/opt/arca/apps", exe, app, sizeof app);
        launcher_front = !strcmp(exe, CAD_LAUNCHER_EXE);
    }
    const char *enter_text = wine ? "close the Windows session" : launcher_front ? "restart the launcher"
                           : mode == CAD_TARGET_USER ? "close it (it starts again)" : "close it and go back to the launcher";

    /* 2. screen */
    fb_load_bezel();
    int have_fb = fb_attach_open(&fba, "/dev/fb0") == 0;
    int bl_raised = 0, taken = 0;   /* taken: the fbdev emulation was put on the plane over a KMS app */
    omap_plane_open(&plane, "/dev/fb1");
    if (have_fb) {
        fb_attach_snapshot(&fba);
        fb_attach_unblank(&fba);
        char so[192];
        if (fb_attach_scanout(so, sizeof so) == 0) syslog(LOG_NOTICE, "scanout before: %s", so);
        taken = fb_attach_take_scanout(&fba) > 0;
        if (taken && fb_attach_scanout(so, sizeof so) == 0) syslog(LOG_NOTICE, "scanout after taking it: %s", so);
        if (hw_backlight_present() && hw_get_backlight() == 0) { hw_set_backlight_raw(100); bl_raised = 1; }
        omap_plane_save_hide(&plane);
        char stats[8][96]; int ns;
        MonStats st;
        if (mon_stats_load(MON_RING_PATH, &st) == 0) ns = mon_stats_format(&st, &stats[0][0], 8, 96);
        else { snprintf(stats[0], 96, "ArcaMon is not running"); ns = 1; }
        draw_screen(&fba, app, enter_text, &stats[0][0], ns, 96);
    } else syslog(LOG_ERR, "no framebuffer: waiting for keys without a screen");

    /* 3. input */
    CadKeys keys; cad_keys_init(&keys);
    in.ts_fd = -1;
    scan_inputs(&in, 0, 0);
    wait_keys_up(&in, &keys);
    scan_inputs(&in, 0, 1);   /* already-held nodes are skipped; grab those the first scan kept */
    for (int i = 0; i < in.count; i++) ioctl(in.n[i].fd, EVIOCGRAB, 1);
    in.ts_fd = open("/dev/input/touchscreen0", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (in.ts_fd >= 0) ioctl(in.ts_fd, EVIOCGRAB, 1);
    for (int i = 0; i < in.count; i++) handle_events(&in.n[i], &keys);   /* queued since phase 1: levels only */

    CadAction act = CAD_NONE;
    CadPad padhold; cadpad_init(&padhold, true);   /* the hold that opened the screen may still be down */
    for (int i = 0; i < in.count; i++) if (in.n[i].kind == INPUT_KIND_PAD) { level_of(in.n[i].fd, BTN_SELECT, &g_sel, 1); level_of(in.n[i].fd, BTN_START, &g_start, 1); }
    if (!have_fb && in.count == 0) { syslog(LOG_ERR, "no screen and no keyboard: resuming"); act = CAD_ESC; }
    unsigned long sig = input_node_sig();
    while (!g_quit && act != CAD_ESC && act != CAD_ENTER && act != CAD_REBOOT) {
        struct pollfd pfd[MAX_NODES + 1]; int pn = 0;
        for (int i = 0; i < in.count; i++) { pfd[pn].fd = in.n[i].fd; pfd[pn].events = POLLIN; pn++; }
        if (in.ts_fd >= 0) { pfd[pn].fd = in.ts_fd; pfd[pn].events = POLLIN; pn++; }
        int tmo = cadpad_timeout(&padhold, now_ms());
        int r = poll(pfd, pn, tmo >= 0 && tmo < 1000 ? tmo : 1000);
        if (r > 0) {
            for (int i = 0; i < in.count && act == CAD_NONE; i++)
                if (pfd[i].revents & (POLLIN | POLLERR | POLLHUP)) {
                    if (pfd[i].revents & (POLLERR | POLLHUP)) { in.count = input_scan_drop(in.n, in.count, i); break; }
                    act = handle_events(&in.n[i], &keys);
                }
            if (in.ts_fd >= 0 && (pfd[pn - 1].revents & POLLIN)) { char buf[512]; while (read(in.ts_fd, buf, sizeof buf) > 0) { } }
        }
        if (cadpad_update(&padhold, g_sel && g_start, now_ms())) act = CAD_REBOOT;   /* a second Select+Start hold */
        unsigned long s2 = input_node_sig();
        if (s2 != sig) { sig = s2; int first = in.count; scan_inputs(&in, first, 1); }
    }
    if (g_quit && act == CAD_NONE) act = CAD_ESC;

    /* 4. act */
    if (act == CAD_REBOOT) {
        syslog(LOG_NOTICE, "second Ctrl+Alt+Del: rebooting");
        ungrab_all(&in);
        execl("/sbin/reboot", "reboot", (char *)NULL);
        syslog(LOG_ERR, "exec /sbin/reboot: %s: resuming instead", strerror(errno));
        act = CAD_ESC;   /* never leave the unit frozen and ungrabbed: take the Esc path below */
    }
    if (act == CAD_ENTER) {
        if (wine) {
            syslog(LOG_NOTICE, "Enter: closing the Windows session");
            signal_all(frozen, nf, SIGCONT);
            int xp[16], nx = 0;
            for (int i = 0; i < np && nx < 16; i++) if (!strcmp(procs[i].comm, "Xorg")) xp[nx++] = procs[i].pid;
            signal_all(xp, nx, SIGTERM);
            for (int t = 0; t < 30; t++) {
                int nn = cad_proc_list("/proc", now, CAD_MAX_PROCS), alive = 0;
                for (int i = 0; i < nx; i++) if (!gone(now, nn, xp[i])) alive = 1;
                if (!alive) break;
                sleep_ms(100);
            }
            signal_all(xp, nx, SIGKILL);
        } else {
            syslog(LOG_NOTICE, "Enter: closing %d processes (%s)", nt, mode == CAD_TARGET_TREE ? "launcher subtree" : "all user processes");
            signal_all(targets, nt, SIGTERM);
            signal_all(frozen, nf, SIGCONT);
            for (int t = 0; t < 20; t++) {
                int nn = cad_proc_list("/proc", now, CAD_MAX_PROCS), alive = 0;
                for (int i = 0; i < nt; i++) if (!gone(now, nn, targets[i])) alive = 1;
                if (!alive) break;
                sleep_ms(100);
            }
            signal_all(targets, nt, SIGKILL);
        }
        if (have_fb) blank_screen(&fba);   /* no stale blue screen while the next app starts */
        ungrab_all(&in);   /* the fb snapshot is NOT restored (the launcher repaints) and the overlay plane stays hidden */
    } else {
        syslog(LOG_NOTICE, "Esc: resuming %d processes", nf);
        if (have_fb) { if (taken) blank_screen(&fba); else fb_attach_restore(&fba); }   /* the snapshot is the emulation's old text, not the app's picture: a KMS app re-puts its own */
        omap_plane_restore(&plane);
        if (bl_raised) hw_set_backlight_raw(0);
        ungrab_all(&in);
        signal_all(frozen, nf, SIGCONT);
        if (wine && taken) wine_repaint();
        char so[192];   /* the resumed app re-puts its own buffer on SIGCONT (KMS only) */
        if (have_fb && fb_attach_scanout(so, sizeof so) == 0) { sleep_ms(300); fb_attach_scanout(so, sizeof so); syslog(LOG_NOTICE, "scanout after resume: %s", so); }
    }
    if (have_fb) fb_attach_close(&fba);
    omap_plane_close(&plane);
    unlink(PIDFILE);
    closelog();
    return 0;
}
