/* Host-side regression for retro/retro_input.c: a pad that vanishes must not be closed on the main loop.
 *
 * The defect this guards: closing an evdev node waits for an RCU grace period (~60 ms on a Pi 400,
 * measured), and in_poll() closed the fd of a node whose read said ENODEV on the main loop thread: the
 * Bluetooth pad's reconnect stalled the frame loop for four frames and drained the audio ring.  The
 * close now belongs to a helper thread.  This test drops a node the way the frontend does (its read
 * fails with ENODEV) and asserts which thread called close() on the fd.  It cannot see the grace
 * period itself: that is a kernel cost, measured on the device.
 *
 * Build (WSL): gcc -Wall -Wextra -I common -I retro tests/retro_input_drop_test.c common/input_scan.c \
 *   common/input_slots.c -lpthread -o /tmp/retro_input_drop_test && /tmp/retro_input_drop_test */
#define _GNU_SOURCE
#include "../retro/retro_input.c"
#include <pthread.h>
#include <sys/syscall.h>
#include <time.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int vanishing_fd = -1;
static volatile int close_seen;
static pthread_t close_thread;

ssize_t read(int fd, void *buf, size_t n)
{
    if (fd == vanishing_fd) { errno = ENODEV; return -1; }
    return syscall(SYS_read, fd, buf, n);
}
int close(int fd)
{
    if (fd == vanishing_fd && fd >= 0) { close_thread = pthread_self(); close_seen = 1; }
    return (int)syscall(SYS_close, fd);
}

double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + t.tv_nsec / 1e9; }
bool hw_blank_note_activity(void) { return false; }
void hw_blank_keepalive(void) {}
int gamepad_pins_load(InputSlotTable *t, const char *path) { (void)t; (void)path; return 0; }
void gamepad_ident_of_fd(int fd, const char *path, InputIdent *id) { (void)fd; (void)path; memset(id, 0, sizeof *id); }
void (*in_kbd_cb)(bool, unsigned, uint32_t, uint16_t);

int main(void)
{
    in_open();                                   /* no /dev/input node a host test wants; starts the helper */
    int p[2];
    if (pipe(p) != 0) { perror("pipe"); return 2; }
    vanishing_fd = p[0];
    memset(&nodes[0], 0, sizeof nodes[0]);
    snprintf(nodes[0].path, sizeof nodes[0].path, "/dev/input/event99");
    nodes[0].fd = p[0]; nodes[0].kind = INPUT_KIND_PAD;
    nn = 1; pad_of[0] = 0; kport[0] = -1;

    in_poll();                                   /* the read says ENODEV: the node is dropped */
    CHECK(nn == 0, "the vanished node is forgotten at once, nn=%d", nn);
    for (int i = 0; i < 200 && !close_seen; i++) { struct timespec ts = { 0, 10 * 1000 * 1000 }; nanosleep(&ts, NULL); }
    CHECK(close_seen, "the fd of the vanished node was closed");
    CHECK(close_seen && !pthread_equal(close_thread, pthread_self()), "the close ran on the main loop thread");
    in_close();
    close(p[1]);
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
