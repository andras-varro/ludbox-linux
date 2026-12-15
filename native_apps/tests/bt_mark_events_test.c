/* Host regression for common/bt_mark.c as a whole watcher: fake kernel event bytes in,
 * the mark's state out, and a count of every syscall the watcher makes that could cost
 * the system something (HCI sockets opened, HCIGETDEVINFO asked, /sys scanned).
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I. \
 *       -Wl,--wrap=socket -Wl,--wrap=bind -Wl,--wrap=setsockopt -Wl,--wrap=ioctl \
 *       -Wl,--wrap=opendir -o build/bt_mark_events_test \
 *       tests/bt_mark_events_test.c common/bt_mark.c && ./build/bt_mark_events_test
 *
 * The linker wraps stand in for the kernel: socket() for AF_NETLINK and AF_BLUETOOTH
 * returns one end of a unix datagram pair (the test writes the other end), bind and
 * setsockopt on those are recorded and accepted, the HCIGETDEVINFO ioctl answers from
 * g_up, and the /sys/class/bluetooth directory is a fake under the current directory
 * (removed at the end).  The event byte layouts are those of net/bluetooth/hci_sock.c
 * (hci_si_event); that the real kernel delivers them is not something a host can see.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common/bt_mark.h"

static int checks, failures;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

#define FAKE_SYS "btmark-ev-sys"
#define MAXFAKE 256

/* ---- the fake kernel ---- */
static int g_up;                    /* HCI_UP of the adapter */
static int g_bt_fail, g_nl_fail;    /* make the HCI bind / the uevent socket() fail */
static int n_bt_socket, n_nl_socket, n_ioctl, n_scan;
static int g_fake[MAXFAKE], g_nfake;
static int g_bt_peer = -1, g_nl_peer = -1;
static int g_bound_dev = -1, g_bound_chan = -1, g_bound_fd = -1;
static unsigned g_flt_type, g_flt_ev0, g_flt_ev1;
static int g_flt_set;
static int g_ioctl_fd = -1;

#ifdef BT_MARK_HAS_SI_SOCKET
#define SIFD(m) ((m).si_fd)
#else
#define SIFD(m) (-2)           /* a tree without the HCI socket: every check on it fails */
#endif

static int is_fake(int fd)
{
    for (int i = 0; i < g_nfake; i++) {
        if (g_fake[i] == fd) {
            return 1;
        }
    }
    return 0;
}

int __real_socket(int, int, int);
int __real_bind(int, const struct sockaddr *, socklen_t);
int __real_setsockopt(int, int, int, const void *, socklen_t);
DIR *__real_opendir(const char *);

int __wrap_socket(int domain, int type, int proto)
{
    int sv[2];
    if (domain != AF_NETLINK && domain != AF_BLUETOOTH) {
        return __real_socket(domain, type, proto);
    }
    if (domain == AF_BLUETOOTH) {
        n_bt_socket++;
    } else {
        n_nl_socket++;
        if (g_nl_fail) {
            errno = EPERM;
            return -1;
        }
    }
    if (socketpair(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sv) != 0) {
        return -1;
    }
    if (g_nfake < MAXFAKE) {
        g_fake[g_nfake++] = sv[0];
    }
    if (domain == AF_BLUETOOTH) {
        if (g_bt_peer >= 0) {
            close(g_bt_peer);   /* a probe socket from an earlier read is long closed */
        }
        g_bt_peer = sv[1];
    } else {
        if (g_nl_peer >= 0) {
            close(g_nl_peer);
        }
        g_nl_peer = sv[1];
    }
    return sv[0];
}

int __wrap_bind(int fd, const struct sockaddr *a, socklen_t len)
{
    if (!is_fake(fd)) {
        return __real_bind(fd, a, len);
    }
    if (len >= 6 && a->sa_family == AF_BLUETOOTH) {
        const unsigned short *w = (const unsigned short *)a;
        if (g_bt_fail) {            /* the HCI socket cannot be bound: no event socket, probes still work */
            errno = EPERM;
            return -1;
        }
        g_bound_fd = fd;
        g_bound_dev = w[1];
        g_bound_chan = w[2];
    }
    return 0;
}

int __wrap_setsockopt(int fd, int level, int name, const void *v, socklen_t len)
{
    if (!is_fake(fd)) {
        return __real_setsockopt(fd, level, name, v, len);
    }
    if (level == 0 && name == 2 && len >= 16) {     /* SOL_HCI, HCI_FILTER */
        const unsigned *u = v;
        g_flt_type = u[0];
        g_flt_ev0 = u[1];
        g_flt_ev1 = u[2];
        g_flt_set = 1;
    }
    return 0;
}

int __wrap_ioctl(int fd, unsigned long req, ...)
{
    va_list ap;
    va_start(ap, req);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    if (req != (unsigned long)_IOR('H', 211, int)) {
        errno = ENOTTY;
        return -1;
    }
    n_ioctl++;
    g_ioctl_fd = fd;
    unsigned char *di = arg;
    unsigned flags = g_up ? 1u : 0u;
    memcpy(di + 16, &flags, 4);
    return 0;
}

DIR *__wrap_opendir(const char *p)
{
    if (strcmp(p, BT_MARK_SYSDIR) == 0) {
        n_scan++;
        return __real_opendir(FAKE_SYS);
    }
    return __real_opendir(p);
}

/* ---- helpers ---- */
static void send_si(unsigned ev, unsigned dev)
{
    unsigned char p[9] = { 0x04, 0xfd, 6, 1, 0, 0, 0, 0, 0 };
    p[5] = (unsigned char)ev;
    p[7] = (unsigned char)dev;
    (void)send(g_bt_peer, p, sizeof p, MSG_NOSIGNAL);
}

static void send_uevent(const char *subsys)
{
    char b[128];
    int n = snprintf(b, sizeof b, "add@/x%cACTION=add%cSUBSYSTEM=%s", 0, 0, subsys);
    (void)send(g_nl_peer, b, (size_t)n, MSG_NOSIGNAL);
}

static void mk(const char *n)
{
    char p[128];
    snprintf(p, sizeof p, FAKE_SYS "/%s", n);
    mkdir(p, 0700);
}

static void rm(const char *n)
{
    char p[128];
    snprintf(p, sizeof p, FAKE_SYS "/%s", n);
    rmdir(p);
}

static void reset(void)
{
    for (int i = 0; i < g_nfake; i++) {
        close(g_fake[i]);
    }
    g_nfake = 0;
    if (g_bt_peer >= 0) { close(g_bt_peer); g_bt_peer = -1; }
    if (g_nl_peer >= 0) { close(g_nl_peer); g_nl_peer = -1; }
    g_bt_fail = g_nl_fail = 0;
    n_bt_socket = n_nl_socket = n_ioctl = n_scan = 0;
    g_bound_dev = g_bound_chan = g_bound_fd = -1;
    g_flt_set = 0;
    g_ioctl_fd = -1;
    g_up = 0;
}

/* ---- cases ---- */
static void test_sockets_opened(void)
{
    BtMark m;
    reset();
    mk("hci0");
    g_up = 1;
    bt_mark_init(&m);
    CHECK(m.ev_fd >= 0);
    CHECK(SIFD(m) >= 0);                    /* an HCI socket is held for the events */
    CHECK(g_bound_dev == 0xffff && g_bound_chan == 0);   /* HCI_DEV_NONE, raw channel */
    CHECK(g_flt_set && g_flt_type == (1u << 4));         /* event packets only */
    CHECK(g_flt_ev0 == 0 && g_flt_ev1 == (1u << 29));    /* event 0xfd = bit 61, only it */
    CHECK(bt_mark_tick(&m, 1000) && m.kind == TB_BT_ON);
    int sfd = SIFD(m), efd = m.ev_fd;
    CHECK(g_ioctl_fd == SIFD(m));           /* the read reuses that socket */
    bt_mark_close(&m);
    CHECK(SIFD(m) == -1 && m.ev_fd == -1);
    CHECK(fcntl(sfd, F_GETFD) == -1 && fcntl(efd, F_GETFD) == -1);
    rm("hci0");
}

static void test_power_and_presence(void)
{
    BtMark m;
    reset();
    mk("hci0");
    g_up = 1;
    bt_mark_init(&m);
    bt_mark_tick(&m, 1000);
    CHECK(m.kind == TB_BT_ON);

    g_up = 0;                               /* power off */
    send_si(4, 0);
    CHECK(bt_mark_tick(&m, 1016) && m.kind == TB_BT_OFF);
    g_up = 1;                               /* power on */
    send_si(3, 0);
    CHECK(bt_mark_tick(&m, 1032) && m.kind == TB_BT_ON);

    mk("hci0:12");                          /* a link: the uevent path */
    send_uevent("bluetooth");
    CHECK(bt_mark_tick(&m, 1048) && m.kind == TB_BT_CONNECTED);
    rm("hci0:12");
    send_uevent("bluetooth");
    CHECK(bt_mark_tick(&m, 1064) && m.kind == TB_BT_ON);

    rm("hci0");                             /* the adapter vanishes ... */
    send_si(2, 0);
    CHECK(bt_mark_tick(&m, 1080) && m.kind == TB_BT_NONE);
    int fd = SIFD(m);
    mk("hci0");                             /* ... and comes back powered down */
    g_up = 0;
    send_si(1, 0);
    CHECK(bt_mark_tick(&m, 1096) && m.kind == TB_BT_OFF);
    CHECK(SIFD(m) == fd);                   /* the same socket throughout */
    g_up = 1;
    send_si(3, 0);
    CHECK(bt_mark_tick(&m, 1112) && m.kind == TB_BT_ON);
    bt_mark_close(&m);
    rm("hci0");
}

static void test_no_adapter_at_start(void)
{
    BtMark m;
    reset();
    bt_mark_init(&m);
    bt_mark_tick(&m, 500);
    CHECK(m.kind == TB_BT_NONE && n_ioctl == 0);
    g_up = 0;
    mk("hci0");
    send_si(1, 0);
    CHECK(bt_mark_tick(&m, 516) && m.kind == TB_BT_OFF);
    bt_mark_close(&m);
    rm("hci0");
}

static void test_noise_ignored(void)
{
    BtMark m;
    unsigned char other[9] = { 0x04, 0xfd, 6, 2, 0, 3, 0, 0, 0 };     /* a different SI type */
    unsigned char cmd[9] = { 0x04, 0x0e, 6, 1, 0, 3, 0, 0, 0 };       /* another event code */
    unsigned char bad[9] = { 0x04, 0xfd, 6, 1, 0, 9, 0, 0, 0 };       /* not REG..DOWN */
    reset();
    mk("hci0");
    g_up = 1;
    bt_mark_init(&m);
    bt_mark_tick(&m, 1000);
    int base = n_ioctl;
    (void)send(g_bt_peer, other, sizeof other, MSG_NOSIGNAL);
    (void)send(g_bt_peer, cmd, sizeof cmd, MSG_NOSIGNAL);
    (void)send(g_bt_peer, bad, sizeof bad, MSG_NOSIGNAL);
    (void)send(g_bt_peer, other, 4, MSG_NOSIGNAL);
    send_uevent("net");
    bt_mark_tick(&m, 1016);
    CHECK(n_ioctl == base);
    bt_mark_close(&m);
    rm("hci0");
}

static void test_no_periodic_reread(void)
{
    BtMark m;
    reset();
    mk("hci0");
    g_up = 1;
    bt_mark_init(&m);
    /* ten minutes of 16 ms frames with nothing happening */
    for (uint32_t t = 1000; t < 1000 + 600000; t += 16) {
        bt_mark_tick(&m, t);
    }
    CHECK(m.kind == TB_BT_ON);
    printf("idle 10 min: %d HCI sockets opened, %d HCIGETDEVINFO, %d /sys scans\n",
           n_bt_socket, n_ioctl, n_scan);
    CHECK(n_bt_socket == 1);                /* the one held socket, never a probe per read */
    CHECK(n_ioctl == 1);                    /* the first read only */
    CHECK(n_scan == 1);
    bt_mark_close(&m);
    rm("hci0");
}

static void test_fallbacks(void)
{
    BtMark m;
    reset();
    mk("hci0");
    g_up = 1;
    g_bt_fail = 1;                          /* no HCI socket: the slow re-read remains */
    bt_mark_init(&m);
    CHECK(SIFD(m) == -1 && m.ev_fd >= 0);
    bt_mark_tick(&m, 1000);
    CHECK(m.kind == TB_BT_ON);
    g_up = 0;
    bt_mark_tick(&m, 1000 + BT_MARK_SLOW_MS - 1);
    CHECK(m.kind == TB_BT_ON);
    CHECK(bt_mark_tick(&m, 1000 + BT_MARK_SLOW_MS) && m.kind == TB_BT_OFF);
    bt_mark_close(&m);

    reset();
    g_nl_fail = 1;                          /* no uevent socket: the fast re-read */
    g_up = 1;
    bt_mark_init(&m);
    CHECK(m.ev_fd == -1 && SIFD(m) >= 0);
    bt_mark_tick(&m, 1000);
    mk("hci0:7");
    CHECK(bt_mark_tick(&m, 1000 + BT_MARK_POLL_MS) && m.kind == TB_BT_CONNECTED);
    bt_mark_close(&m);
    rm("hci0:7");

    reset();
    g_nl_fail = g_bt_fail = 1;              /* neither */
    g_up = 1;
    bt_mark_init(&m);
    bt_mark_tick(&m, 1000);
    CHECK(m.kind == TB_BT_ON);              /* hci0 still present from the case above */
    bt_mark_close(&m);
    rm("hci0");
}

static void test_rapid_toggles(void)
{
    BtMark m;
    reset();
    mk("hci0");
    g_up = 1;
    bt_mark_init(&m);
    bt_mark_tick(&m, 1000);
    uint32_t t = 1000;
    /* 50 toggles, a frame between each: every step is followed */
    for (int i = 0; i < 50; i++) {
        g_up = !g_up;
        send_si(g_up ? 3 : 4, 0);
        t += 16;
        bt_mark_tick(&m, t);
        CHECK(m.kind == (g_up ? TB_BT_ON : TB_BT_OFF));
    }
    CHECK(g_up == 1 && m.kind == TB_BT_ON);
    /* 50 toggles inside one frame: the events queue, the last state wins */
    for (int i = 0; i < 51; i++) {
        g_up = !g_up;
        send_si(g_up ? 3 : 4, 0);
    }
    t += 16;
    bt_mark_tick(&m, t);
    CHECK(g_up == 0 && m.kind == TB_BT_OFF);
    bt_mark_close(&m);
    rm("hci0");
}

static void test_late_settle(void)
{
    BtMark m;
    reset();
    mk("hci0");
    g_up = 0;
    bt_mark_init(&m);
    bt_mark_tick(&m, 1000);
    CHECK(m.kind == TB_BT_OFF);
    /* the order that stuck the mark: the event arrives while the flags still read
     * DOWN, the adapter comes up a moment later and no further event follows */
    send_si(1, 0);
    bt_mark_tick(&m, 2000);
    CHECK(m.kind == TB_BT_OFF);
    g_up = 1;
    bt_mark_tick(&m, 2500);
    CHECK(m.kind == TB_BT_OFF);             /* before the first confirm is due */
    CHECK(bt_mark_tick(&m, 3100) && m.kind == TB_BT_ON);
    /* a second case: it settles after the first confirm, before the second */
    send_si(1, 0);
    g_up = 0;
    bt_mark_tick(&m, 10000);
    CHECK(m.kind == TB_BT_OFF);
    bt_mark_tick(&m, 11100);                /* first confirm: still down */
    g_up = 1;
    CHECK(bt_mark_tick(&m, 13100) && m.kind == TB_BT_ON);
    /* and then it stops: no read for ten minutes */
    int base = n_scan;
    for (uint32_t t = 13200; t < 13200 + 600000; t += 16) {
        bt_mark_tick(&m, t);
    }
    CHECK(n_scan == base);
    bt_mark_close(&m);
    rm("hci0");
}

int main(void)
{
    mkdir(FAKE_SYS, 0700);
    test_sockets_opened();
    test_power_and_presence();
    test_no_adapter_at_start();
    test_noise_ignored();
    test_no_periodic_reread();
    test_fallbacks();
    test_rapid_toggles();
    test_late_settle();
    reset();
    rmdir(FAKE_SYS);
    printf("bt_mark_events_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
