/* Host regression for common/bt_mark.c: the state rule (bt_mark_kind), the uevent
 * filter, the /sys/class/bluetooth scan, and that a tick never waits.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I. -o build/bt_mark_test \
 *       tests/bt_mark_test.c common/bt_mark.c && ./build/bt_mark_test
 *
 * The fake sysdir is created in the current directory and removed at the end.  Its
 * connection naming (hciN:<handle>) is the 4.14 source's, not measured on the target.
 */
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "common/bt_mark.h"

static int checks, failures;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static long mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

static void test_kind(void)
{
    CHECK(bt_mark_kind(false, false, 0) == TB_BT_NONE);
    CHECK(bt_mark_kind(false, true, 3) == TB_BT_NONE);
    CHECK(bt_mark_kind(true, false, 0) == TB_BT_OFF);
    CHECK(bt_mark_kind(true, false, 2) == TB_BT_OFF);
    CHECK(bt_mark_kind(true, true, 0) == TB_BT_ON);
    CHECK(bt_mark_kind(true, true, 1) == TB_BT_CONNECTED);
    CHECK(bt_mark_kind(true, true, 5) == TB_BT_CONNECTED);
}

static bool ue(const char *lit, size_t len)
{
    return bt_mark_uevent_is_bluetooth(lit, len);
}

static void test_uevent(void)
{
    static const char good[] =
        "add@/devices/platform/soc/usb1/1-1/bluetooth/hci0\0ACTION=add\0"
        "DEVPATH=/devices/platform/soc/usb1/1-1/bluetooth/hci0\0SUBSYSTEM=bluetooth\0"
        "DEVTYPE=host\0SEQNUM=1234";
    static const char net[] = "add@/devices/virtual/net/x\0ACTION=add\0SUBSYSTEM=net\0SEQNUM=9";
    static const char longer[] = "add@/x\0SUBSYSTEM=bluetooth2\0";
    static const char prefixed[] = "add@/x\0XSUBSYSTEM=bluetooth\0";
    static const char last[] = "add@/x\0SUBSYSTEM=bluetooth";
    static const char sub[] = "add@/x\0DEVNAME=SUBSYSTEM=bluetooth\0";

    CHECK(ue(good, sizeof good - 1));
    CHECK(ue(last, sizeof last - 1));
    CHECK(!ue(net, sizeof net - 1));
    CHECK(!ue(longer, sizeof longer - 1));
    CHECK(!ue(prefixed, sizeof prefixed - 1));
    CHECK(!ue(sub, sizeof sub - 1));
    CHECK(!ue("", 0));
    CHECK(!ue("\0\0", 2));
    /* the text is cut before the item ends: not a match */
    CHECK(!ue(good, 10));
}

#define SYS "btmark-sys"

static void touch_dir(const char *p) { CHECK(mkdir(p, 0700) == 0); }

static void test_scan(void)
{
    int id = 99, conns = 99;

    CHECK(!bt_mark_scan("btmark-missing", &id, &conns) && id == -1 && conns == 0);

    touch_dir(SYS);
    id = 99; conns = 99;
    CHECK(!bt_mark_scan(SYS, &id, &conns) && id == -1 && conns == 0);

    touch_dir(SYS "/hcix");
    touch_dir(SYS "/rfkill1");
    CHECK(!bt_mark_scan(SYS, &id, &conns) && id == -1 && conns == 0);

    touch_dir(SYS "/hci0");
    touch_dir(SYS "/hci0:12");
    touch_dir(SYS "/hci0:13");
    CHECK(bt_mark_scan(SYS, &id, &conns) && id == 0 && conns == 2);

    /* lowest adapter wins */
    touch_dir(SYS "/hci1");
    CHECK(bt_mark_scan(SYS, &id, &conns) && id == 0);
    CHECK(rmdir(SYS "/hci0:12") == 0 && rmdir(SYS "/hci0:13") == 0 && rmdir(SYS "/hci0") == 0);
    CHECK(bt_mark_scan(SYS, &id, &conns) && id == 1 && conns == 0);

    CHECK(rmdir(SYS "/hci1") == 0 && rmdir(SYS "/hcix") == 0 && rmdir(SYS "/rfkill1") == 0);
    CHECK(rmdir(SYS) == 0);
}

static void test_never_waits(void)
{
    BtMark m;
    int sv[2];
    long t0;
    uint32_t later;
    static const char bt[] = "add@/x\0SUBSYSTEM=bluetooth";
    static const char other[] = "add@/x\0SUBSYSTEM=net";

    /* no event socket: the tick reads /sys and the HCI socket, which fail harmlessly here */
    memset(&m, 0, sizeof m);
    m.dev_id = -1;
    m.ev_fd = -1;
    m.si_fd = -1;
    t0 = mono_ms();
    bt_mark_tick(&m, 1000);
    bt_mark_tick(&m, 1000 + BT_MARK_POLL_MS);
    CHECK(mono_ms() - t0 < 500);
    CHECK(m.next_ms == 1000 + 2 * BT_MARK_POLL_MS);

    /* an event socket with nothing queued: the drain returns at once */
    CHECK(socketpair(AF_UNIX, SOCK_DGRAM, 0, sv) == 0);
    memset(&m, 0, sizeof m);
    m.dev_id = -1;
    m.ev_fd = sv[0];
    m.si_fd = -1;
    t0 = mono_ms();
    bt_mark_tick(&m, 5000);
    CHECK(m.next_ms == 5000 + BT_MARK_SLOW_MS);
    bt_mark_tick(&m, 5001);
    CHECK(mono_ms() - t0 < 500);
    CHECK(m.next_ms == 5000 + BT_MARK_SLOW_MS);

    /* an unrelated uevent does not rescan, a bluetooth one does */
    CHECK(send(sv[1], other, sizeof other - 1, 0) > 0);
    bt_mark_tick(&m, 5002);
    CHECK(m.next_ms == 5000 + BT_MARK_SLOW_MS);
    CHECK(send(sv[1], bt, sizeof bt - 1, 0) > 0);
    later = 5003;
    bt_mark_tick(&m, later);
    CHECK(m.next_ms == later + BT_MARK_SLOW_MS);
    CHECK(!m.rescan);
    close(sv[0]);
    close(sv[1]);
}

int main(void)
{
    test_kind();
    test_uevent();
    test_scan();
    test_never_waits();
    printf("bt_mark_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
