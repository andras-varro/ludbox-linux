/* Host-side regression: bt_ping, the clients' request to the Bluetooth watcher when a Bluetooth pad
 * that was in use goes silent while another device delivers input (common/input_scan.h).
 *
 * Proves the pure decision (BtPingState, driven with explicit timestamps): a request needs a BT pad
 * heard in the last 120 s that has been quiet 4 s or more; one request per silence; at most one per
 * 30 s; a pad that switched off is not a hang; the 49-day millisecond wrap.  And the process-wide
 * entry: with no BT pad heard, bt_ping_input(false) reads no clock and opens nothing (the RW20 and
 * every pad-less session pay nothing); the transport never blocks and fails quietly with no watcher.
 *
 * Build (this line is the CTEST_ROWS row in tests/run-all.sh):
 *   cd native_apps && gcc -Wall -Wextra -I common -Wl,--wrap=clock_gettime -Wl,--wrap=open \
 *       -o build/bt_ping_test tests/bt_ping_test.c common/input_scan.c
 */
#define _GNU_SOURCE
#include "input_scan.h"
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int clock_reads, fifo_opens;
int __real_open(const char *path, int flags, ...);
int __real_clock_gettime(clockid_t id, struct timespec *ts);
int __wrap_clock_gettime(clockid_t id, struct timespec *ts) { clock_reads++; return __real_clock_gettime(id, ts); }
int __wrap_open(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) { va_list ap; va_start(ap, flags); mode = (mode_t)va_arg(ap, int); va_end(ap); }
    if (strcmp(path, BT_PING_FIFO) == 0) fifo_opens++;
    return __real_open(path, flags, mode);
}

static int passed, failed;
#define CHECK(c, msg) do { if (c) passed++; else { failed++; printf("FAIL: %s\n", msg); } } while (0)

int main(void) {
    BtPingState s;

    /* Quiet exactly long enough, then not: 3999 ms is no request, 4000 is. */
    memset(&s, 0, sizeof s);
    bt_ping_note_pad(&s, 1000);
    CHECK(!bt_ping_note_other(&s, 1000 + BT_PING_SILENT_MS - 1), "3999 ms quiet: no request");
    CHECK(bt_ping_note_other(&s, 1000 + BT_PING_SILENT_MS), "4000 ms quiet: request");
    /* One per silence */
    CHECK(!bt_ping_note_other(&s, 1000 + BT_PING_SILENT_MS + 500), "same silence: no second request");
    /* The pad speaks again, then goes quiet again: re-armed, but the 30 s gap holds it back */
    bt_ping_note_pad(&s, 6000);
    CHECK(!bt_ping_note_other(&s, 11000), "re-armed inside the 30 s gap: no request");
    bt_ping_note_pad(&s, 20000);
    CHECK(bt_ping_note_other(&s, 1000 + BT_PING_SILENT_MS + BT_PING_GAP_MS), "past the 30 s gap: request");

    /* The 120 s window: a pad idle longer than that was not being used */
    memset(&s, 0, sizeof s);
    bt_ping_note_pad(&s, 1000);
    CHECK(!bt_ping_note_other(&s, 1000 + BT_PING_ACTIVE_MS + 1), "pad idle over 120 s: no request");
    CHECK(!bt_ping_note_other(&s, 1000 + BT_PING_SILENT_MS + 10), "and that silence is spent");
    memset(&s, 0, sizeof s);
    bt_ping_note_pad(&s, 1000);
    CHECK(bt_ping_note_other(&s, 1000 + BT_PING_ACTIVE_MS), "exactly 120 s: still in the window");

    /* A pad that went away is not a hang */
    memset(&s, 0, sizeof s);
    bt_ping_note_pad(&s, 1000);
    bt_ping_note_gone(&s);
    CHECK(!bt_ping_note_other(&s, 10000), "pad gone: no request");

    /* Never heard a BT pad: nothing */
    memset(&s, 0, sizeof s);
    CHECK(!bt_ping_note_other(&s, 50000), "no BT pad heard: no request");

    /* The 32-bit millisecond clock wrapping between the pad's event and the other's */
    memset(&s, 0, sizeof s);
    bt_ping_note_pad(&s, 0xFFFFFFFFu - 1000u);
    CHECK(bt_ping_note_other(&s, 5000u), "across the 49-day wrap: 6 s quiet, request");

    /* Process-wide entry with no BT pad heard: no clock read, no fifo open */
    clock_reads = fifo_opens = 0;
    for (int i = 0; i < 100; i++) bt_ping_input(false);
    CHECK(clock_reads == 0, "no BT pad: bt_ping_input(false) reads no clock");
    CHECK(fifo_opens == 0, "no BT pad: nothing opened");

    /* With a BT pad just heard: reads the clock, quiet < 4 s: still no request */
    bt_ping_input(true);
    bt_ping_input(false);
    CHECK(clock_reads >= 1, "BT pad heard: other input reads the clock");
    CHECK(fifo_opens == 0, "pad quiet under 4 s: no request");
    bt_ping_pad_gone();

    /* Transport: no watcher (no such fifo) fails quietly; a fifo with a reader gets the line */
    CHECK(!bt_ping_request("/nonexistent-dir/probe.fifo"), "no fifo: false, no exception");
    char dir[] = "/tmp/bt_ping_XXXXXX";
    if (!mkdtemp(dir)) { printf("FAIL: mkdtemp\n"); return 1; }
    char path[128]; snprintf(path, sizeof path, "%s/probe.fifo", dir);
    CHECK(mkfifo(path, 0600) == 0, "mkfifo");
    CHECK(!bt_ping_request(path), "fifo with no reader: ENXIO, false, no block");
    int rd = __real_open(path, O_RDONLY | O_NONBLOCK);
    CHECK(rd >= 0, "reader open");
    CHECK(bt_ping_request(path), "fifo with a reader: written");
    char buf[64] = "";
    ssize_t n = read(rd, buf, sizeof buf - 1);
    CHECK(n > 0 && strcmp(buf, BT_PING_LINE) == 0, "the line is exactly BT_PING_LINE");
    close(rd); unlink(path); rmdir(dir);

    printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
