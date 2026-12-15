/* Host-side regression for retro/retro_input.c: a pad that vanishes must not be closed on the main loop,
 * and a pad that appears must be opened by the scan helper, not by the main loop.
 *
 * The defect this guards: closing an evdev node waits for an RCU grace period (~60 ms on a Pi 400,
 * measured), and in_poll() closed the fd of a node whose read said ENODEV on the main loop thread: the
 * Bluetooth pad's reconnect stalled the frame loop for four frames and drained the audio ring.  The
 * close now belongs to a helper thread.  This test drops a node the way the frontend does (its read
 * fails with ENODEV) and asserts which thread called close() on the fd, and that exactly one close ran.
 * It cannot see the grace period itself: that is a kernel cost, measured on the device.
 *
 * Scan path: a fake /dev/input/event7 gamepad is made visible through interposed open(), ioctl(),
 * opendir(), readdir() and closedir() (input_scan.c and input_node_sig() use exactly these).  The
 * asserts are that the pad is adopted by a later in_poll() and that its open() ran off the main thread.
 * Every other path answers as if absent (ENOENT, or no /dev/input listing).
 *
 * Build (WSL): gcc -Wall -Wextra -I common -I retro tests/retro_input_drop_test.c common/input_scan.c \
 *   common/input_slots.c -lpthread -o /tmp/retro_input_drop_test && /tmp/retro_input_drop_test */
#define _GNU_SOURCE
#include "../retro/retro_input.c"
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define FAKE_PATH "/dev/input/event7"

/* Shared between the main thread and the helper: every access goes through tmu. */
static pthread_mutex_t tmu = PTHREAD_MUTEX_INITIALIZER;
static int vanishing_fd = -1;
static int close_count;                 /* closes of the vanishing fd */
static pthread_t close_thread;          /* the thread that made the last of them */
static bool fake_on;                    /* the fake pad is visible to open() and the /dev/input listing */
static int fake_open_count;             /* open()s of FAKE_PATH while fake_on */
static pthread_t fake_open_thread;

static int fake_fd = -1;                /* read end of a non-blocking pipe standing in for the pad (set before in_open) */
static pthread_t main_thread;
static char fake_dir_tok;               /* the DIR* that opendir("/dev/input") returns while the pad is visible */
static bool fake_listed;
static struct dirent fake_de;

static int count_of(int *p) { pthread_mutex_lock(&tmu); int v = *p; pthread_mutex_unlock(&tmu); return v; }
static bool on_of(void) { pthread_mutex_lock(&tmu); bool v = fake_on; pthread_mutex_unlock(&tmu); return v; }
static void set_on(bool v) { pthread_mutex_lock(&tmu); fake_on = v; pthread_mutex_unlock(&tmu); }

ssize_t read(int fd, void *buf, size_t n)
{
    if (fd == vanishing_fd) { errno = ENODEV; return -1; }
    return syscall(SYS_read, fd, buf, n);
}
int close(int fd)
{
    if (fd >= 0 && fd == vanishing_fd) {
        pthread_mutex_lock(&tmu); close_count++; close_thread = pthread_self(); pthread_mutex_unlock(&tmu);
    }
    return (int)syscall(SYS_close, fd);
}
int open(const char *path, int flags, ...)
{
    if (strcmp(path, FAKE_PATH) == 0) {
        pthread_mutex_lock(&tmu);
        bool on = fake_on;
        if (on) { fake_open_count++; fake_open_thread = pthread_self(); }
        pthread_mutex_unlock(&tmu);
        if (!on) { errno = ENOENT; return -1; }
        return fake_fd;
    }
    return (int)syscall(SYS_openat, AT_FDCWD, path, flags, 0);
}

static void bitset(void *buf, size_t n, int bit)
{
    unsigned char *b = buf;
    if ((size_t)bit / 8 < n) b[bit / 8] |= (unsigned char)(1u << (bit % 8));
}
/* The fake pad: EV_KEY + EV_ABS, ABS_X and ABS_Y, BTN_SOUTH, a name, and an absinfo range on every axis. */
int ioctl(int fd, unsigned long req, ...)
{
    va_list ap; va_start(ap, req); void *arg = va_arg(ap, void *); va_end(ap);
    if (fd < 0 || fd != fake_fd) return (int)syscall(SYS_ioctl, fd, req, arg);
    if (_IOC_TYPE(req) != 'E') { errno = ENOTTY; return -1; }
    unsigned nr = _IOC_NR(req);
    size_t n = _IOC_SIZE(req);
    if (nr == _IOC_NR(EVIOCGNAME(0))) { snprintf(arg, n, "Fake Test Pad"); return 0; }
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

/* input_node_sig() lists /dev/input: while the pad is visible, one entry, event7.  Otherwise no listing. */
DIR *opendir(const char *name)
{
    if (strcmp(name, "/dev/input") == 0 && on_of()) { fake_listed = false; return (DIR *)&fake_dir_tok; }
    errno = ENOENT;
    return NULL;
}
struct dirent *readdir(DIR *d)
{
    if ((void *)d != (void *)&fake_dir_tok || fake_listed) return NULL;
    fake_listed = true;
    memset(&fake_de, 0, sizeof fake_de);
    fake_de.d_ino = 4242;
    snprintf(fake_de.d_name, sizeof fake_de.d_name, "event7");
    return &fake_de;
}
int closedir(DIR *d) { return (void *)d == (void *)&fake_dir_tok ? 0 : -1; }

double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + t.tv_nsec / 1e9; }
bool hw_blank_note_activity(void) { return false; }
void hw_blank_keepalive(void) {}
int gamepad_pins_load(InputSlotTable *t, const char *path) { (void)t; (void)path; return 0; }
void gamepad_ident_of_fd(int fd, const char *path, InputIdent *id) { (void)fd; (void)path; memset(id, 0, sizeof *id); }
void (*in_kbd_cb)(bool, unsigned, uint32_t, uint16_t);

static void nap_ms(long ms) { struct timespec ts = { 0, ms * 1000 * 1000 }; nanosleep(&ts, NULL); }

int main(void)
{
    main_thread = pthread_self();
    int p[2], f[2];
    if (pipe(p) != 0 || pipe2(f, O_NONBLOCK) != 0) { perror("pipe"); return 2; }
    fake_fd = f[0];
    in_open();                                   /* no /dev/input node a host test wants; starts the helper */

    /* 1. A node that vanishes: forgotten at once, its fd closed exactly once, and not on this thread. */
    vanishing_fd = p[0];
    memset(&nodes[0], 0, sizeof nodes[0]);
    snprintf(nodes[0].path, sizeof nodes[0].path, "/dev/input/event99");
    nodes[0].fd = p[0]; nodes[0].kind = INPUT_KIND_PAD;
    nn = 1; pad_of[0] = 0; kport[0] = -1;

    in_poll();                                   /* the read says ENODEV: the node is dropped */
    CHECK(nn == 0, "the vanished node is forgotten at once, nn=%d", nn);
    for (int i = 0; i < 200 && count_of(&close_count) < 1; i++) nap_ms(10);
    CHECK(count_of(&close_count) >= 1, "the fd of the vanished node was closed");
    pthread_mutex_lock(&tmu);
    bool off_main = !pthread_equal(close_thread, main_thread);
    pthread_mutex_unlock(&tmu);
    CHECK(off_main, "the close ran on the main loop thread");

    /* 2. A pad that appears: adopted by a later in_poll(), and its open() ran on the helper, not the main loop. */
    set_on(true);
    bool adopted = false;
    for (int i = 0; i < 200 && !adopted; i++) {  /* 2 s bound; the signature gate checks once a second */
        in_poll();
        adopted = nn == 1 && nodes[0].kind == INPUT_KIND_PAD && nodes[0].fd == fake_fd;
        if (!adopted) nap_ms(10);
    }
    CHECK(adopted, "the appearing pad is adopted by a later in_poll (nn=%d)", nn);
    CHECK(count_of(&fake_open_count) >= 1, "the scan opened the appearing pad");
    pthread_mutex_lock(&tmu);
    bool scan_off_main = fake_open_count >= 1 && !pthread_equal(fake_open_thread, main_thread);
    pthread_mutex_unlock(&tmu);
    CHECK(scan_off_main, "the scan's open() of the new pad ran on the main loop thread");

    /* 3. Shutdown: the vanished fd is still closed exactly once. */
    in_close();
    CHECK(count_of(&close_count) == 1, "the vanished fd was closed exactly once, got %d", count_of(&close_count));
    close(p[1]);
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
