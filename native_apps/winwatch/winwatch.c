/*
 * winwatch - the watcher of one Wine session (windows_apps/win.sh starts it and stops it).
 *
 *   winwatch [<id>.pad]
 *
 * 1. Ends the session on a 2 s hold of the top-left touch corner or of both mouse buttons. A 2 s hold of a
 *    grabbed pad's Select+Start opens the Ctrl+Alt+Del screen instead (arca_cad: Esc returns, a second hold
 *    restarts the unit); the pads are let go while it is up. "Ends" is what Ctrl+Alt+Backspace does: Xorg is stopped, which winsession notices
 *    (it stops Wine) and win.sh then returns to the launcher. The unit is never rebooted.
 * 2. Unless the .pad file says pad_mouse=0, turns a game pad into a virtual mouse and keyboard (uinput):
 *    right stick pointer, triggers and sticks and buttons as keys, per the file (winwatch_core.h). The pad is
 *    grabbed then, so Wine does not read it a second time (X itself ignores pads, xorg-fbdev.conf).
 *
 * Event-driven: poll() blocks with no timeout; a timer runs only during an exit hold, while the right stick is
 * deflected, and for the 3 s after a request to stop Xorg. Devices come and go through inotify on /dev/input.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "winwatch_core.h"
#include "arca_cad/cad_pad.h"

#define MAXDEV 24
#define PTR_TICK_MS 10
#define KILL_GRACE_MS 3000

enum { SRC_BTN, SRC_HAT, SRC_STICK, SRC_COUNT };

typedef struct {
    int fd;
    char path[40];
    bool kbd, mouse, pad, touch;
    bool bl, br;                    /* held */
    bool touching;
    int tx, ty;
    int lo[ABS_CNT], hi[ABS_CNT];
    /* pad */
    WwSS ss;
    bool sel, start;
    bool trig[2];                    /* LT, RT */
    int dir[2], hat[2];              /* left stick, hat: x, y */
    int rpm[2];                      /* right stick permille */
    unsigned held[SRC_COUNT];        /* bit per WwAct */
} Dev;

static Dev devs[MAXDEV];
static WwCfg cfg;
static int uk = -1, um = -1;         /* uinput keyboard, mouse */
static unsigned char refc[KEY_MAX + 1];
static WwHold hold;
static CadPad padhold;                /* Select+Start: handed to the Ctrl+Alt+Del screen, not ended here */
static bool cad_wait;                 /* the screen was opened: the pads are let go until it is closed */
static uint32_t cad_t0;
static WwPtr ptr;
static uint32_t kill_at;
static bool kill_pending;

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)ts.tv_sec * 1000u + (uint32_t)(ts.tv_nsec / 1000000);
}

static void emit(int fd, int type, int code, int val)
{
    struct input_event e;
    memset(&e, 0, sizeof e);
    e.type = (unsigned short)type;
    e.code = (unsigned short)code;
    e.value = val;
    if (write(fd, &e, sizeof e) < 0)
        return;
}

static void out_key(int code, bool down)
{
    if (code <= 0 || code > KEY_MAX)
        return;
    int fd = ww_is_button(code) ? um : uk;
    if (fd < 0)
        return;
    if (down) {
        if (refc[code]++ != 0)
            return;
    } else {
        if (refc[code] == 0 || --refc[code] != 0)
            return;
    }
    emit(fd, EV_KEY, code, down);
    emit(fd, EV_SYN, SYN_REPORT, 0);
}

static void out_tap(int code)
{
    out_key(code, true);
    out_key(code, false);
}

static void act_set(Dev *d, int src, int act, bool on)
{
    unsigned bit = 1u << act, before = 0;
    for (int s = 0; s < SRC_COUNT; s++)
        before |= d->held[s];
    if (on)
        d->held[src] |= bit;
    else
        d->held[src] &= ~bit;
    unsigned after = 0;
    for (int s = 0; s < SRC_COUNT; s++)
        after |= d->held[s];
    if ((before ^ after) & bit)
        out_key(cfg.map[act], (after & bit) != 0);
}

static int uinput_dev(const char *name, bool keyboard)
{
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0)
        return -1;
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    for (int i = 0; i < ww_key_count(); i++)
        if (ww_is_button(ww_key_at(i)) != keyboard)
            ioctl(fd, UI_SET_KEYBIT, ww_key_at(i));
    if (!keyboard) {
        ioctl(fd, UI_SET_EVBIT, EV_REL);
        ioctl(fd, UI_SET_RELBIT, REL_X);
        ioctl(fd, UI_SET_RELBIT, REL_Y);
    }
    struct uinput_setup us;
    memset(&us, 0, sizeof us);
    us.id.bustype = BUS_VIRTUAL;
    us.id.vendor = 0x1209;
    us.id.product = keyboard ? 0x7701 : 0x7702;
    snprintf(us.name, sizeof us.name, "%s", name);
    if (ioctl(fd, UI_DEV_SETUP, &us) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

#define TEST(bits, n) (((bits)[(n) / 8] >> ((n) % 8)) & 1)

static void absrange(Dev *d, int code)
{
    struct input_absinfo ai;
    if (ioctl(d->fd, EVIOCGABS(code), &ai) == 0) {
        d->lo[code] = ai.minimum;
        d->hi[code] = ai.maximum;
    }
}

static void dev_open(const char *name)
{
    int i;
    for (i = 0; i < MAXDEV; i++)
        if (devs[i].fd > 0 && !strcmp(devs[i].path, name))
            return;
    for (i = 0; i < MAXDEV && devs[i].fd > 0; i++)
        ;
    if (i == MAXDEV)
        return;
    Dev *d = &devs[i];
    memset(d, 0, sizeof *d);
    snprintf(d->path, sizeof d->path, "%s", name);
    char full[300];
    snprintf(full, sizeof full, "/dev/input/%s", name);
    d->fd = open(full, O_RDWR | O_NONBLOCK);
    if (d->fd < 0)
        d->fd = open(full, O_RDONLY | O_NONBLOCK);
    if (d->fd < 0) {
        d->fd = 0;
        return;
    }
    char nm[64] = "";
    ioctl(d->fd, EVIOCGNAME(sizeof nm), nm);
    unsigned char ev[EV_MAX / 8 + 1] = {0}, key[KEY_MAX / 8 + 1] = {0}, rel[REL_MAX / 8 + 1] = {0},
                  abs_[ABS_MAX / 8 + 1] = {0};
    ioctl(d->fd, EVIOCGBIT(0, sizeof ev), ev);
    if (TEST(ev, EV_KEY))
        ioctl(d->fd, EVIOCGBIT(EV_KEY, sizeof key), key);
    if (TEST(ev, EV_REL))
        ioctl(d->fd, EVIOCGBIT(EV_REL, sizeof rel), rel);
    if (TEST(ev, EV_ABS))
        ioctl(d->fd, EVIOCGBIT(EV_ABS, sizeof abs_), abs_);
    d->kbd = TEST(key, KEY_A) && TEST(key, KEY_Z) && TEST(key, KEY_ENTER);
    d->mouse = TEST(ev, EV_REL) && TEST(rel, REL_X) && TEST(key, BTN_LEFT);
    bool xy = TEST(ev, EV_ABS) && TEST(abs_, ABS_X) && TEST(abs_, ABS_Y);
    d->pad = xy && (TEST(key, BTN_SOUTH) || TEST(key, BTN_TRIGGER)) && !TEST(key, BTN_TOUCH);
    d->touch = !d->pad && TEST(ev, EV_ABS) && (TEST(abs_, ABS_MT_POSITION_X) || (xy && TEST(key, BTN_TOUCH)));
    if (!strncmp(nm, "winwatch", 8) || !(d->kbd || d->mouse || d->pad || d->touch)) {
        close(d->fd);
        d->fd = 0;
        return;
    }
    if (d->touch) {
        int cx = TEST(abs_, ABS_MT_POSITION_X) ? ABS_MT_POSITION_X : ABS_X;
        int cy = TEST(abs_, ABS_MT_POSITION_X) ? ABS_MT_POSITION_Y : ABS_Y;
        absrange(d, cx);
        absrange(d, cy);
    }
    if (d->pad) {
        static const int axes[] = {ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_Z, ABS_RZ, ABS_HAT0X, ABS_HAT0Y};
        for (unsigned k = 0; k < sizeof axes / sizeof axes[0]; k++)
            if (TEST(abs_, axes[k]))
                absrange(d, axes[k]);
        if (cfg.pad_mouse && !cad_wait)
            ioctl(d->fd, EVIOCGRAB, 1);
    }
}

static void dev_close(Dev *d)
{
    for (int s = 0; s < SRC_COUNT; s++)
        for (int a = 0; a < WW_ACT_COUNT; a++)
            if (d->held[s] & (1u << a))
                act_set(d, s, a, false);
    close(d->fd);
    memset(d, 0, sizeof *d);
}

static void scan_dir(void)
{
    DIR *dir = opendir("/dev/input");
    struct dirent *e;
    if (!dir)
        return;
    while ((e = readdir(dir)))
        if (!strncmp(e->d_name, "event", 5))
            dev_open(e->d_name);
    closedir(dir);
}

/* Stop what Ctrl+Alt+Backspace stops: the session's Xorg. winsession then stops Wine, win.sh returns. */
static void xorg_signal(int sig)
{
    DIR *dir = opendir("/proc");
    struct dirent *e;
    if (!dir)
        return;
    while ((e = readdir(dir))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9')
            continue;
        char p[300], comm[32] = "";
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        FILE *f = fopen(p, "r");
        if (!f)
            continue;
        if (fgets(comm, sizeof comm, f) && !strcmp(comm, "Xorg\n"))
            kill((pid_t)atoi(e->d_name), sig);
        fclose(f);
    }
    closedir(dir);
}

static void end_session(uint32_t now)
{
    xorg_signal(SIGTERM);
    kill_pending = true;
    kill_at = now + KILL_GRACE_MS;
}

static void pad_axis(Dev *d, int code, int v)
{
    int lo = d->lo[code], hi = d->hi[code];
    switch (code) {
    case ABS_RX: d->rpm[0] = ww_axis_permille(v, lo, hi); break;
    case ABS_RY: d->rpm[1] = ww_axis_permille(v, lo, hi); break;
    case ABS_X:
    case ABS_Y: {
        int k = code == ABS_Y, dir = ww_stick_dir(ww_axis_permille(v, lo, hi), d->dir[k]);
        if (dir != d->dir[k]) {
            act_set(d, SRC_STICK, k ? WW_UP : WW_LEFT, dir < 0);
            act_set(d, SRC_STICK, k ? WW_DOWN : WW_RIGHT, dir > 0);
            d->dir[k] = dir;
        }
        break;
    }
    case ABS_HAT0X:
    case ABS_HAT0Y: {
        int k = code == ABS_HAT0Y, dir = v < 0 ? -1 : v > 0;
        d->hat[k] = dir;
        act_set(d, SRC_HAT, k ? WW_UP : WW_LEFT, dir < 0);
        act_set(d, SRC_HAT, k ? WW_DOWN : WW_RIGHT, dir > 0);
        break;
    }
    case ABS_Z:
    case ABS_RZ: {
        int k = code == ABS_RZ, pm = ww_trigger_permille(v, lo, hi);
        bool on = pm > (d->trig[k] ? 300 : 500);
        if (on != d->trig[k]) {
            d->trig[k] = on;
            act_set(d, SRC_BTN, k ? WW_RT : WW_LT, on);
        }
        break;
    }
    }
}

static void pad_key(Dev *d, int code, bool down)
{
    int act = -1;
    switch (code) {
    case BTN_SOUTH: act = WW_A; break;
    case BTN_EAST: act = WW_B; break;
    case BTN_NORTH: act = WW_X; break;
    case BTN_WEST: act = WW_Y; break;
    case BTN_TL: act = WW_LB; break;
    case BTN_TR: act = WW_RB; break;
    case BTN_TL2: act = WW_LT; break;
    case BTN_TR2: act = WW_RT; break;
    case BTN_THUMBL: act = WW_L3; break;
    case BTN_THUMBR: act = WW_R3; break;
    case BTN_DPAD_UP: act = WW_UP; break;
    case BTN_DPAD_DOWN: act = WW_DOWN; break;
    case BTN_DPAD_LEFT: act = WW_LEFT; break;
    case BTN_DPAD_RIGHT: act = WW_RIGHT; break;
    case BTN_SELECT:
    case BTN_START: {
        int which = code == BTN_START;
        if (which)
            d->start = down;
        else
            d->sel = down;
        if (ww_ss_event(&d->ss, which, down) && cfg.pad_mouse)
            out_tap(cfg.map[which ? WW_START : WW_SELECT]);
        return;
    }
    }
    if (act >= 0 && cfg.pad_mouse)
        act_set(d, SRC_BTN, act, down);
}

static void handle(Dev *d, const struct input_event *e)
{
    if (e->type == EV_KEY) {
        bool down = e->value != 0;
        if (e->value == 2)
            return;
        if (d->mouse && e->code == BTN_LEFT)
            d->bl = down;
        if (d->mouse && e->code == BTN_RIGHT)
            d->br = down;
        if (d->touch && e->code == BTN_TOUCH)
            d->touching = down;
        if (d->pad)
            pad_key(d, e->code, down);
    } else if (e->type == EV_ABS) {
        if (d->pad)
            pad_axis(d, e->code, e->value);
        if (d->touch) {
            if (e->code == ABS_X || e->code == ABS_MT_POSITION_X)
                d->tx = e->value;
            else if (e->code == ABS_Y || e->code == ABS_MT_POSITION_Y)
                d->ty = e->value;
            else if (e->code == ABS_MT_TRACKING_ID)
                d->touching = e->value >= 0;
        }
    }
}

static bool fb_size(int *w, int *h)
{
    FILE *f = fopen("/sys/class/graphics/fb0/virtual_size", "r");
    int n = f ? fscanf(f, "%d,%d", w, h) : 0;
    if (f)
        fclose(f);
    return n == 2 && *w > 0 && *h > 0;
}

/* The exit gestures held right now, over every device. */
static bool exit_cond(void)
{
    bool any = false;
    for (int i = 0; i < MAXDEV; i++) {
        Dev *d = &devs[i];
        if (d->fd <= 0)
            continue;
        if (d->mouse && d->bl && d->br)
            any = true;
        if (d->touch && d->touching) {
            int cx = d->hi[ABS_MT_POSITION_X] ? ABS_MT_POSITION_X : ABS_X;
            int cy = cx == ABS_X ? ABS_Y : ABS_MT_POSITION_Y, w, h;
            if (fb_size(&w, &h) &&
                ww_corner(d->tx, d->ty, d->lo[cx], d->hi[cx], d->lo[cy], d->hi[cy], w, h))
                any = true;
        }
    }
    return any;
}

/* The pad gesture, held right now on a pad winwatch has grabbed (an ungrabbed pad is arca_padcad's). */
static bool pad_chord(void)
{
    for (int i = 0; i < MAXDEV; i++)
        if (devs[i].fd > 0 && devs[i].pad && devs[i].sel && devs[i].start)
            return cfg.pad_mouse;
    return false;
}

static void cad_pids(bool *alive)
{
    FILE *f = fopen("/var/run/arca_cad.pid", "r");
    int pid = 0;
    *alive = f && fscanf(f, "%d", &pid) == 1 && pid > 0 && kill(pid, 0) == 0;
    if (f)
        fclose(f);
}

/* Hold fired: let the pads go (the screen grabs them for its B, A and second hold), start it, and watch for it ending. */
static void open_cad(uint32_t now)
{
    for (int i = 0; i < MAXDEV; i++)
        if (devs[i].fd > 0 && devs[i].pad)
            ioctl(devs[i].fd, EVIOCGRAB, 0);
    cad_wait = true;
    cad_t0 = now;
    if (fork() == 0) {
        setsid();
        execl("/usr/sbin/arca-ctrlaltdel", "arca-ctrlaltdel", (char *)NULL);
        _exit(127);
    }
}

/* The screen is gone: take the pads again, with the buttons as they are now. */
static void close_cad(void)
{
    cad_wait = false;
    for (int i = 0; i < MAXDEV; i++)
        if (devs[i].fd > 0 && devs[i].pad) {
            unsigned long b[(KEY_MAX + 8 * sizeof(long)) / (8 * sizeof(long))];
            memset(b, 0, sizeof b);
            ioctl(devs[i].fd, EVIOCGRAB, 1);
            ioctl(devs[i].fd, EVIOCGKEY(sizeof b), b);
            devs[i].sel = b[BTN_SELECT / (8 * sizeof(long))] >> (BTN_SELECT % (8 * sizeof(long))) & 1;
            devs[i].start = b[BTN_START / (8 * sizeof(long))] >> (BTN_START % (8 * sizeof(long))) & 1;
        }
    cadpad_init(&padhold, true);
}

static bool ptr_wanted(int *nx, int *ny)
{
    *nx = *ny = 0;
    for (int i = 0; i < MAXDEV; i++)
        if (devs[i].fd > 0 && devs[i].pad) {
            if (devs[i].rpm[0] > 0 ? devs[i].rpm[0] > WW_DEADZONE : -devs[i].rpm[0] > WW_DEADZONE)
                *nx = devs[i].rpm[0];
            if (devs[i].rpm[1] > 0 ? devs[i].rpm[1] > WW_DEADZONE : -devs[i].rpm[1] > WW_DEADZONE)
                *ny = devs[i].rpm[1];
        }
    return *nx || *ny;
}

int main(int argc, char **argv)
{
    ww_cfg_defaults(&cfg);
    if (argc > 1) {
        char buf[2048];
        FILE *f = fopen(argv[1], "r");
        if (f) {
            size_t n = fread(buf, 1, sizeof buf - 1, f);
            buf[n] = 0;
            fclose(f);
            ww_cfg_parse(&cfg, buf);
        }
    }
    if (cfg.pad_mouse) {
        uk = uinput_dev("winwatch pad keyboard", true);
        um = uinput_dev("winwatch pad mouse", false);
        if (uk < 0 || um < 0) {
            fprintf(stderr, "winwatch: no /dev/uinput, the pad stays as it is\n");
            cfg.pad_mouse = false;
        }
    }
    int in = inotify_init1(IN_NONBLOCK);
    if (in >= 0)
        inotify_add_watch(in, "/dev/input", IN_CREATE | IN_DELETE);
    cadpad_init(&padhold, false);
    scan_dir();

    uint32_t last_ptr = now_ms();
    for (;;) {
        uint32_t now = now_ms();
        int nx, ny, timeout = ww_hold_timeout(&hold, now);
        int pt = cadpad_timeout(&padhold, now);
        timeout = timeout < 0 || (pt >= 0 && pt < timeout) ? (pt >= 0 ? pt : timeout) : timeout;
        if (cad_wait)
            timeout = timeout < 0 || timeout > 500 ? 500 : timeout;
        bool moving = ptr_wanted(&nx, &ny);
        if (moving) {
            int t = (int)(PTR_TICK_MS - (uint32_t)(now - last_ptr));
            t = t < 0 ? 0 : t;
            timeout = timeout < 0 || t < timeout ? t : timeout;
        } else {
            last_ptr = now;
        }
        if (kill_pending) {
            int t = (int)(kill_at - now);
            t = t < 0 ? 0 : t;
            timeout = timeout < 0 || t < timeout ? t : timeout;
        }
        struct pollfd pf[MAXDEV + 1];
        Dev *map[MAXDEV + 1];
        int n = 0;
        pf[n].fd = in;
        pf[n].events = POLLIN;
        map[n++] = NULL;
        for (int i = 0; i < MAXDEV; i++)
            if (devs[i].fd > 0) {
                pf[n].fd = devs[i].fd;
                pf[n].events = POLLIN;
                map[n++] = &devs[i];
            }
        if (poll(pf, (nfds_t)n, timeout) < 0 && errno != EINTR)
            return 1;
        for (int k = 0; k < n; k++) {
            if (!(pf[k].revents & (POLLIN | POLLERR | POLLHUP)))
                continue;
            if (!map[k]) {
                char b[4096] __attribute__((aligned(8)));
                ssize_t len = read(in, b, sizeof b);
                for (ssize_t o = 0; len > 0 && o < len;) {
                    struct inotify_event *ie = (struct inotify_event *)(b + o);
                    if (ie->len && !strncmp(ie->name, "event", 5)) {
                        if (ie->mask & IN_CREATE)
                            dev_open(ie->name);
                        else
                            for (int i = 0; i < MAXDEV; i++)
                                if (devs[i].fd > 0 && !strcmp(devs[i].path, ie->name))
                                    dev_close(&devs[i]);
                    }
                    o += (ssize_t)(sizeof *ie + ie->len);
                }
                continue;
            }
            struct input_event ev[32];
            ssize_t len = read(map[k]->fd, ev, sizeof ev);
            if (len < 0 && errno != EAGAIN && errno != EINTR) {
                dev_close(map[k]);
                continue;
            }
            for (ssize_t j = 0; j < len / (ssize_t)sizeof ev[0]; j++)
                handle(map[k], &ev[j]);
        }
        now = now_ms();
        if (cad_wait) {
            bool up;
            cad_pids(&up);
            if (!up && (uint32_t)(now - cad_t0) >= 3000)
                close_cad();
        } else if (cadpad_update(&padhold, pad_chord(), now)) {
            open_cad(now);
        }
        if (ww_hold_update(&hold, exit_cond(), now))
            end_session(now);
        if (kill_pending && (int32_t)(now - kill_at) >= 0) {
            xorg_signal(SIGKILL);
            kill_pending = false;
        }
        if (moving && (uint32_t)(now - last_ptr) >= PTR_TICK_MS && ptr_wanted(&nx, &ny) && um >= 0) {
            int dx, dy;
            ww_ptr_step(&ptr, nx, ny, now - last_ptr, cfg.pointer_speed, &dx, &dy);
            last_ptr = now;
            if (dx || dy) {
                if (dx)
                    emit(um, EV_REL, REL_X, dx);
                if (dy)
                    emit(um, EV_REL, REL_Y, dy);
                emit(um, EV_SYN, SYN_REPORT, 0);
            }
        }
    }
}
