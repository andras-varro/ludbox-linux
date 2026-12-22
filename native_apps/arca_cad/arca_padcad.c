/*
 * arca_padcad - the pad's Ctrl+Alt+Del: Select and Start held for 2 s on any game pad run /usr/sbin/arca-ctrlaltdel,
 * the script init runs on the keyboard chord (it opens the Ctrl+Alt+Del screen, or reboots when it is already up).
 *
 * A root daemon started at boot by /etc/init.d/arca-padcad.  It never grabs a pad, so the app in front keeps every
 * button.  It sleeps in poll() on the pads and on an inotify watch of /dev/input (hot plug); the only timeouts are
 * the 2 s hold itself and, after a hold has fired, a 500 ms look at the buttons (the screen it opened grabs the
 * pad, which hides the release; EVIOCGKEY still answers).  While a Wine session's winwatch holds the grab, this
 * daemon sees nothing and winwatch makes the same call itself.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/wait.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#include "cad_pad.h"
#include "common/input_scan.h"

#define MAX_PADS 8
#define SCRIPT "/usr/sbin/arca-ctrlaltdel"

static volatile sig_atomic_t g_quit;
static void on_sig(int s) { (void)s; g_quit = 1; }

static uint32_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000u + (uint32_t)t.tv_nsec / 1000000u);
}

typedef struct { InputNode n[MAX_PADS]; bool sel[MAX_PADS], start[MAX_PADS]; int count; } Pads;

static bool level(int fd, int code)
{
    unsigned long bits[INPUT_SCAN_NLONGS(KEY_MAX + 1)];
    memset(bits, 0, sizeof bits);
    return ioctl(fd, EVIOCGKEY(sizeof bits), bits) >= 0 && input_caps_test(bits, code);
}

static void resync(Pads *p, int i)
{
    p->sel[i] = level(p->n[i].fd, BTN_SELECT);
    p->start[i] = level(p->n[i].fd, BTN_START);
}

static void rescan(Pads *p)
{
    const int cap[INPUT_KIND_COUNT] = { [INPUT_KIND_PAD] = MAX_PADS };
    int first = p->count;
    p->count = input_scan(p->n, p->count, MAX_PADS, cap);
    for (int i = first; i < p->count; i++) resync(p, i);
}

static void drop(Pads *p, int i)
{
    for (int j = i; j + 1 < p->count; j++) { p->sel[j] = p->sel[j + 1]; p->start[j] = p->start[j + 1]; }
    p->count = input_scan_drop(p->n, p->count, i);
}

static bool chord(const Pads *p)
{
    for (int i = 0; i < p->count; i++) if (p->sel[i] && p->start[i]) return true;
    return false;
}

static void run_script(void)
{
    pid_t c = fork();
    if (c == 0) {
        setsid();
        execl(SCRIPT, SCRIPT, (char *)NULL);
        _exit(127);
    }
    if (c < 0) syslog(LOG_ERR, "fork: %s", strerror(errno));
}

int main(void)
{
    openlog("arca-padcad", LOG_PID, LOG_DAEMON);
    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);
    signal(SIGCHLD, SIG_IGN);
    int ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (ino >= 0 && inotify_add_watch(ino, "/dev/input", IN_CREATE | IN_DELETE) < 0) {
        syslog(LOG_WARNING, "inotify /dev/input: %s", strerror(errno));
        close(ino);
        ino = -1;
    }
    Pads pads;
    memset(&pads, 0, sizeof pads);
    CadPad hold;
    cadpad_init(&hold, true);
    rescan(&pads);
    for (;;) {
        if (g_quit) break;
        struct pollfd pfd[MAX_PADS + 1];
        int pn = 0;
        for (int i = 0; i < pads.count; i++) { pfd[pn].fd = pads.n[i].fd; pfd[pn].events = POLLIN; pfd[pn].revents = 0; pn++; }
        int ni = -1;
        if (ino >= 0) { ni = pn; pfd[pn].fd = ino; pfd[pn].events = POLLIN; pfd[pn].revents = 0; pn++; }
        int to = cadpad_timeout(&hold, now_ms());
        if (cadpad_wait_release(&hold) && (to < 0 || to > 500)) to = 500;
        int r = poll(pfd, (nfds_t)pn, to);
        if (r < 0 && errno != EINTR) break;
        if (r > 0) {
            if (ni >= 0 && (pfd[ni].revents & POLLIN)) {
                char b[1024];
                while (read(ino, b, sizeof b) > 0) { }
                usleep(100000);   /* the node's permissions settle just after it appears */
                rescan(&pads);
                continue;   /* the fd table changed */
            }
            for (int i = pads.count - 1; i >= 0; i--) {
                if (pfd[i].revents & (POLLERR | POLLHUP | POLLNVAL)) { drop(&pads, i); continue; }
                if (!(pfd[i].revents & POLLIN)) continue;
                struct input_event ev[32];
                ssize_t n;
                while ((n = read(pads.n[i].fd, ev, sizeof ev)) > 0) {
                    for (size_t k = 0; k < (size_t)n / sizeof ev[0]; k++) {
                        if (ev[k].type != EV_KEY || ev[k].value == 2) continue;
                        int code = input_pad_key(pads.n[i].pad_layout, ev[k].code);
                        if (code == BTN_SELECT) pads.sel[i] = ev[k].value != 0;
                        else if (code == BTN_START) pads.start[i] = ev[k].value != 0;
                    }
                }
                if (n < 0 && errno != EAGAIN && errno != EINTR) drop(&pads, i);
            }
        } else if (cadpad_wait_release(&hold)) {
            for (int i = 0; i < pads.count; i++) resync(&pads, i);
        }
        if (cadpad_update(&hold, chord(&pads), now_ms())) {
            syslog(LOG_NOTICE, "Select+Start held: Ctrl+Alt+Del");
            run_script();
        }
    }
    return 0;
}
