/* Host-side regression for common/gamepad.c hot-plug: a pad that vanishes or appears must cost the main
 * loop no close() and no open(), and a pad that stays must keep its fd.
 *
 * The defect this guards: closing an evdev node waits for an RCU grace period (60-90 ms on a Pi 400,
 * measured) and a full input scan costs 80-154 ms there.  gamepad_tick() used to close every node and
 * scan from empty whenever /dev/input changed, and a read that said ENODEV closed its fd on the spot,
 * so a Bluetooth pad that dropped or reconnected froze an app's frame loop for a second or more.  The
 * closes and the scan now run on a helper thread (input_nodes.c) and held nodes are never reopened.
 * This test asserts WHICH THREAD called close() and open(), and how often; it cannot see the grace
 * period itself, which is a kernel cost measured on the device.
 *
 * The fakes: two evdev nodes, event7 and event8, each the read end of a non-blocking pipe.  open(),
 * ioctl(), read(), close(), opendir(), readdir() and closedir() are interposed, so input_scan.c and
 * input_node_sig() (both real) see them and nothing else.  A fake pad's read() says ENODEV once it is
 * marked gone.  Every other path is forwarded to the real syscall or answers as absent.
 *
 * Build (the CTEST_ROWS row in tests/run-all.sh):
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I common -o build/gamepad_hotplug_test \
 *     tests/gamepad_hotplug_test.c common/gamepad.c common/input_slots.c common/input_scan.c \
 *     common/input_nodes.c common/framebuffer.c common/fb_native.c common/board.c common/font.c \
 *     common/hardware.c common/config.c common/touch_input.c -lm -lpthread */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "gamepad.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define NFAKE 2
static const char *const fake_path[NFAKE] = { "/dev/input/event7", "/dev/input/event8" };
static const char *const fake_name[NFAKE] = { "event7", "event8" };

static pthread_mutex_t tmu = PTHREAD_MUTEX_INITIALIZER;   /* guards every counter below */
static pthread_t main_thread;
static bool in_main_phase;              /* counters for "off the main thread" only count while set */
static bool visible[NFAKE];             /* the node exists: open() and the /dev/input listing see it */
static bool gone[NFAKE];                /* its read() says ENODEV */
static int fake_fd[NFAKE] = { -1, -1 }; /* what open() hands out for it */
static int opens[NFAKE];                /* open() calls on its path */
static int closes_of[1024];             /* close() calls per fd number (fake fds only are counted) */
static bool is_fake_fd[1024];
static int main_closes, main_opens;     /* fake-node close()/open() made on the main thread during the main phase */

static int slot_of_fd(int fd) { for (int i = 0; i < NFAKE; i++) if (fd >= 0 && fd == fake_fd[i]) return i; return -1; }

ssize_t read(int fd, void *buf, size_t n)
{
    pthread_mutex_lock(&tmu);
    int s = slot_of_fd(fd);
    bool g = s >= 0 && gone[s];
    pthread_mutex_unlock(&tmu);
    if (g) { errno = ENODEV; return -1; }
    return syscall(SYS_read, fd, buf, n);
}
int close(int fd)
{
    pthread_mutex_lock(&tmu);
    if (fd >= 0 && fd < 1024 && is_fake_fd[fd]) {
        closes_of[fd]++;
        if (in_main_phase && pthread_equal(pthread_self(), main_thread)) main_closes++;
    }
    pthread_mutex_unlock(&tmu);
    return (int)syscall(SYS_close, fd);
}
int open(const char *path, int flags, ...)
{
    mode_t mode = 0;
    if (flags & O_CREAT) { va_list ap; va_start(ap, flags); mode = va_arg(ap, mode_t); va_end(ap); }
    for (int i = 0; i < NFAKE; i++) {
        if (strcmp(path, fake_path[i]) != 0) continue;
        pthread_mutex_lock(&tmu);
        bool on = visible[i];
        int fd = fake_fd[i];
        if (on) {
            opens[i]++;
            if (in_main_phase && pthread_equal(pthread_self(), main_thread)) main_opens++;
        }
        pthread_mutex_unlock(&tmu);
        if (!on) { errno = ENOENT; return -1; }
        return fd;
    }
    return (int)syscall(SYS_openat, AT_FDCWD, path, flags, mode);
}

static void bitset(void *buf, size_t n, int bit)
{
    unsigned char *b = buf;
    if ((size_t)bit / 8 < n) b[bit / 8] |= (unsigned char)(1u << (bit % 8));
}
int ioctl(int fd, unsigned long req, ...)
{
    va_list ap; va_start(ap, req); void *arg = va_arg(ap, void *); va_end(ap);
    pthread_mutex_lock(&tmu);
    int s = slot_of_fd(fd);
    pthread_mutex_unlock(&tmu);
    if (s < 0) return (int)syscall(SYS_ioctl, fd, req, arg);
    if (_IOC_TYPE(req) != 'E') { errno = ENOTTY; return -1; }
    unsigned nr = _IOC_NR(req);
    size_t n = _IOC_SIZE(req);
    if (nr == _IOC_NR(EVIOCGNAME(0))) { snprintf(arg, n, "Fake Test Pad %d", s); return 0; }
    if (nr == 0x20) { bitset(arg, n, EV_KEY); bitset(arg, n, EV_ABS); return 0; }
    if (nr == 0x20 + EV_KEY) { bitset(arg, n, BTN_SOUTH); return 0; }
    if (nr == 0x20 + EV_ABS) { bitset(arg, n, ABS_X); bitset(arg, n, ABS_Y); return 0; }
    if (nr >= 0x40 && nr < 0x40 + ABS_MAX + 1) {
        struct input_absinfo *ai = arg;
        memset(ai, 0, sizeof *ai); ai->minimum = 0; ai->maximum = 255;
        return 0;
    }
    errno = ENOTTY;
    return -1;
}

/* The /dev/input listing: one entry per visible fake node, with a fixed inode, so a change in who is
 * visible changes input_node_sig(). */
static char dir_tok;
static int dir_pos;
static struct dirent de;
DIR *opendir(const char *name)
{
    if (strcmp(name, "/dev/input") == 0) { dir_pos = 0; return (DIR *)&dir_tok; }
    errno = ENOENT;
    return NULL;
}
struct dirent *readdir(DIR *d)
{
    if ((void *)d != (void *)&dir_tok) return NULL;
    pthread_mutex_lock(&tmu);
    while (dir_pos < NFAKE && !visible[dir_pos]) dir_pos++;
    int i = dir_pos < NFAKE ? dir_pos++ : -1;
    pthread_mutex_unlock(&tmu);
    if (i < 0) return NULL;
    memset(&de, 0, sizeof de);
    de.d_ino = 4000 + (unsigned)i;
    snprintf(de.d_name, sizeof de.d_name, "%s", fake_name[i]);
    return &de;
}
int closedir(DIR *d) { return (void *)d == (void *)&dir_tok ? 0 : -1; }

static void nap_ms(long ms) { struct timespec ts = { 0, ms * 1000 * 1000 }; nanosleep(&ts, NULL); }
static int get(int *p) { pthread_mutex_lock(&tmu); int v = *p; pthread_mutex_unlock(&tmu); return v; }

/* Make node i exist on a fresh pipe; the read end is its fd. */
static void plug(int i)
{
    int f[2];
    if (pipe2(f, O_NONBLOCK) != 0) { perror("pipe2"); exit(2); }
    close(f[1]);                                 /* nothing writes: a read says EAGAIN or EOF, never blocks */
    pthread_mutex_lock(&tmu);
    fake_fd[i] = f[0]; is_fake_fd[f[0]] = true; closes_of[f[0]] = 0;
    gone[i] = false; visible[i] = true; opens[i] = 0;
    pthread_mutex_unlock(&tmu);
}
static void unplug(int i)
{
    pthread_mutex_lock(&tmu); gone[i] = true; visible[i] = false; pthread_mutex_unlock(&tmu);
}

static uint32_t clock_ms = 100000;
/* One frame of an app's loop: poll, then the hot-plug tick; time advances past the 1 s signature gate. */
static void frame(GamepadManager *gm)
{
    InputState st;
    memset(&st, 0, sizeof st);
    gamepad_poll(gm, &st, 0, 0, false);
    clock_ms += 1100;
    gamepad_tick(gm, clock_ms);
}

int main(void)
{
    main_thread = pthread_self();
    static GamepadManager gm;
    plug(0);
    int a0 = fake_fd[0];

    CHECK(gamepad_init(&gm) == 0, "gamepad_init failed");
    CHECK(gm.pad_fds[0] == a0, "the pad on event7 is opened by the first scan");
    pthread_mutex_lock(&tmu); in_main_phase = true; pthread_mutex_unlock(&tmu);

    /* (a) The pad vanishes: no close() and no open() on this thread, and its fd is closed once, later. */
    for (int i = 0; i < 3; i++) frame(&gm);      /* steady state first: no scan side effects */
    CHECK(get(&main_closes) == 0 && get(&main_opens) == 0, "a steady frame opened/closed a node on the main thread");
    unplug(0);
    for (int i = 0; i < 40 && get(&closes_of[a0]) < 1; i++) { frame(&gm); nap_ms(25); }
    CHECK(get(&closes_of[a0]) == 1, "the vanished pad's fd must be closed exactly once, got %d", get(&closes_of[a0]));
    for (int i = 0; i < 5; i++) { frame(&gm); nap_ms(10); }
    CHECK(get(&closes_of[a0]) == 1, "the vanished pad's fd closed again later: %d", get(&closes_of[a0]));
    CHECK(get(&main_closes) == 0, "the vanished pad was closed on the main loop thread (%d closes)", get(&main_closes));
    CHECK(get(&main_opens) == 0, "a node was opened on the main loop thread (%d opens)", get(&main_opens));
    CHECK(gm.pad_fds[0] != a0 || a0 < 0, "the vanished pad's fd is still in the pad array");

    /* The same pad comes back (a reconnect), on a new fd: adopted without the main thread opening it. */
    plug(0);
    int a1 = fake_fd[0];
    for (int i = 0; i < 60 && gm.pad_fds[0] != a1; i++) { frame(&gm); nap_ms(25); }
    CHECK(gm.pad_fds[0] == a1, "the reconnected pad is adopted by a later tick");
    CHECK(get(&opens[0]) == 1, "the reconnected pad was opened %d times", get(&opens[0]));
    CHECK(get(&main_opens) == 0, "the reconnect opened a node on the main loop thread (%d)", get(&main_opens));

    /* (b) A second pad appears: the first keeps its fd, no close, no reopen. */
    plug(1);
    int b0 = fake_fd[1];
    bool have_b = false;
    for (int i = 0; i < 60 && !have_b; i++) {
        frame(&gm); nap_ms(25);
        for (int p = 0; p < GAMEPAD_MAX_PADS; p++) if (gm.pad_fds[p] == b0) have_b = true;
    }
    CHECK(have_b, "the second pad is adopted");
    bool have_a = false;
    for (int p = 0; p < GAMEPAD_MAX_PADS; p++) if (gm.pad_fds[p] == a1) have_a = true;
    CHECK(have_a, "the first pad lost its fd when a second appeared");
    CHECK(get(&closes_of[a1]) == 0, "the surviving pad's fd was closed %d times", get(&closes_of[a1]));
    CHECK(get(&opens[0]) == 1, "the surviving pad was reopened (%d opens)", get(&opens[0]));
    CHECK(get(&main_closes) == 0 && get(&main_opens) == 0,
          "adding a pad closed/opened a node on the main thread (%d/%d)", get(&main_closes), get(&main_opens));

    /* (c) Shutdown: everything closed exactly once, the helper is gone (a second init/close pair works). */
    pthread_mutex_lock(&tmu); in_main_phase = false; pthread_mutex_unlock(&tmu);
    gamepad_close(&gm);
    CHECK(get(&closes_of[a1]) == 1, "pad on event7 closed %d times at shutdown", get(&closes_of[a1]));
    CHECK(get(&closes_of[b0]) == 1, "pad on event8 closed %d times at shutdown", get(&closes_of[b0]));
    CHECK(get(&closes_of[a0]) == 1, "the vanished fd closed %d times in total", get(&closes_of[a0]));
    CHECK(gm.pad_fds[0] == -1, "pad array not cleared by gamepad_close");

    plug(0);                                     /* an app relaunch: init, a frame, close */
    plug(1);
    CHECK(gamepad_init(&gm) == 0, "second gamepad_init failed");
    frame(&gm);
    gamepad_close(&gm);
    CHECK(get(&closes_of[fake_fd[0]]) == 1 && get(&closes_of[fake_fd[1]]) == 1,
          "the relaunch left a fd unclosed or closed it twice");

    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
