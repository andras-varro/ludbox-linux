/* bt_mark.c — see bt_mark.h. */
#include "bt_mark.h"

#include <dirent.h>
#include <linux/netlink.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

/* The few BlueZ ABI values, defined here so the host gate needs no BlueZ headers.
 * Checked against bluez-install/usr/include/bluetooth/{bluetooth,hci}.h:
 * AF_BLUETOOTH 31, BTPROTO_HCI 1, HCIGETDEVINFO _IOR('H', 211, int), HCI_UP the
 * first of the device flags (bit 0), and struct hci_dev_info (packed bdaddr_t)
 * 92 bytes with `flags` at offset 16. */
#define BT_AF_BLUETOOTH   31
#define BT_BTPROTO_HCI    1
#define BT_HCIGETDEVINFO  _IOR('H', 211, int)
#define BT_HCI_UP_BIT     0
#define BT_SOL_HCI        0
#define BT_HCI_FILTER     2
#define BT_HCI_DEV_NONE   0xffff
#define BT_HCI_CHANNEL_RAW 0
#define BT_HCI_EVENT_PKT  4
#define BT_HCI_EV_STACK_INTERNAL 0xfd
#define BT_HCI_EV_SI_DEVICE 1
#define BT_HCI_DEV_REG    1         /* HCI_DEV_REG .. HCI_DEV_DOWN: 1..4 */
#define BT_HCI_DEV_DOWN   4

/* struct sockaddr_hci and struct hci_ufilter (16 bytes: the kernel's copy of the
 * option refuses less).  Read from net/bluetooth/hci_sock.c of the 7.3.4 tree. */
struct bt_sockaddr_hci {
    uint16_t family;
    uint16_t dev;
    uint16_t channel;
};
struct bt_hci_filter {
    uint32_t type_mask;
    uint32_t event_mask[2];
    uint16_t opcode;
};
typedef char bt_hci_filter_size_is_16[sizeof(struct bt_hci_filter) == 16 ? 1 : -1];

struct bt_dev_info {
    uint16_t dev_id;
    char     name[8];
    uint8_t  bdaddr[6];
    uint32_t flags;
    uint8_t  rest[72];              /* type .. stat; only `flags` is read */
} __attribute__((packed));
typedef char bt_dev_info_size_is_92[sizeof(struct bt_dev_info) == 92 ? 1 : -1];

TbBt bt_mark_kind(bool present, bool powered, int connections) {
    if (!present) {
        return TB_BT_NONE;
    }
    if (!powered) {
        return TB_BT_OFF;
    }
    return connections > 0 ? TB_BT_CONNECTED : TB_BT_ON;
}

bool bt_mark_uevent_is_bluetooth(const char *buf, size_t len) {
    static const char want[] = "SUBSYSTEM=bluetooth";
    size_t i = 0;
    while (i < len) {
        size_t n = strnlen(buf + i, len - i);
        if (n == sizeof(want) - 1 && memcmp(buf + i, want, n) == 0) {
            return true;
        }
        i += n + 1;
    }
    return false;
}

/* "hci<digits>" -> N, else -1; with `link`, "hci<digits>:<digits>" instead. */
static int parse_hci(const char *name, bool *link) {
    char *end;
    if (strncmp(name, "hci", 3) != 0 || name[3] < '0' || name[3] > '9') {
        return -1;
    }
    long n = strtol(name + 3, &end, 10);
    *link = false;
    if (*end == ':') {
        if (end[1] < '0' || end[1] > '9') {
            return -1;
        }
        strtol(end + 1, &end, 10);
        *link = true;
    }
    return *end == '\0' && n < 1000 ? (int)n : -1;
}

bool bt_mark_scan(const char *sysdir, int *dev_id, int *connections) {
    *dev_id = -1;
    *connections = 0;
    DIR *d = opendir(sysdir);
    if (!d) {
        return false;
    }
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        bool link;
        int n = parse_hci(e->d_name, &link);
        if (n < 0) {
            continue;
        }
        if (link) {
            (*connections)++;
        } else if (*dev_id < 0 || n < *dev_id) {
            *dev_id = n;
        }
    }
    closedir(d);
    return *dev_id >= 0;
}

bool bt_mark_si_is_device_event(const uint8_t *buf, size_t len) {
    /* packet type, event code, parameter length, then struct hci_ev_stack_internal
     * { __u16 type; data[] } whose data for BT_SI_DEVICE is { __u16 event; __u16 dev_id } */
    if (len < 9 || buf[0] != BT_HCI_EVENT_PKT || buf[1] != BT_HCI_EV_STACK_INTERNAL) {
        return false;
    }
    unsigned type = (unsigned)buf[3] | ((unsigned)buf[4] << 8);
    unsigned ev = (unsigned)buf[5] | ((unsigned)buf[6] << 8);
    return type == BT_HCI_EV_SI_DEVICE && ev >= BT_HCI_DEV_REG && ev <= BT_HCI_DEV_DOWN;
}

int bt_mark_hci_up(int si_fd, int dev_id) {
    struct bt_dev_info di;
    int fd = si_fd;
    if (fd >= 0) {
        memset(&di, 0, sizeof(di));
        di.dev_id = (uint16_t)dev_id;
        if (ioctl(fd, BT_HCIGETDEVINFO, &di) == 0) {
            return (di.flags >> BT_HCI_UP_BIT) & 1u ? 1 : 0;
        }
    }
    fd = socket(BT_AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, BT_BTPROTO_HCI);
    if (fd < 0) {
        return -1;
    }
    memset(&di, 0, sizeof(di));
    di.dev_id = (uint16_t)dev_id;
    int r = ioctl(fd, BT_HCIGETDEVINFO, &di);
    close(fd);
    if (r < 0) {
        return -1;
    }
    return (di.flags >> BT_HCI_UP_BIT) & 1u ? 1 : 0;
}

/* A kobject-uevent socket (group 1: the kernel's own); -1 when unavailable. */
static int ev_open(void) {
    struct sockaddr_nl sa;
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT);
    if (fd < 0) {
        return -1;
    }
    memset(&sa, 0, sizeof(sa));
    sa.nl_family = AF_NETLINK;
    sa.nl_groups = 1;
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* True when a bluetooth uevent was waiting; reads everything queued, never blocks. */
static bool ev_drain(int fd) {
    char buf[2048];
    bool any = false;
    ssize_t n;
    while ((n = recv(fd, buf, sizeof(buf), MSG_DONTWAIT)) > 0) {
        if (bt_mark_uevent_is_bluetooth(buf, (size_t)n)) {
            any = true;
        }
    }
    return any;
}

/* A raw HCI socket bound to no adapter, filtered to the stack-internal events (the
 * filter and the event reach a root process; the kernel masks them for others); -1
 * when unavailable. */
static int si_open(void) {
    struct bt_sockaddr_hci sa;
    struct bt_hci_filter flt;
    int fd = socket(BT_AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, BT_BTPROTO_HCI);
    if (fd < 0) {
        return -1;
    }
    memset(&sa, 0, sizeof(sa));
    sa.family = BT_AF_BLUETOOTH;
    sa.dev = BT_HCI_DEV_NONE;
    sa.channel = BT_HCI_CHANNEL_RAW;
    memset(&flt, 0, sizeof(flt));
    flt.type_mask = 1u << BT_HCI_EVENT_PKT;
    /* the kernel tests bit (event & HCI_FLT_EVENT_BITS 63): 0xfd is bit 61, word 1 bit 29 */
    flt.event_mask[(BT_HCI_EV_STACK_INTERNAL & 63) >> 5] = 1u << (BT_HCI_EV_STACK_INTERNAL & 31);
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0 ||
        setsockopt(fd, BT_SOL_HCI, BT_HCI_FILTER, &flt, sizeof(flt)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* True when a device event was waiting; reads everything queued, never blocks. */
static bool si_drain(int fd) {
    uint8_t buf[256];
    bool any = false;
    ssize_t n;
    while ((n = recv(fd, buf, sizeof(buf), MSG_DONTWAIT)) > 0) {
        if (bt_mark_si_is_device_event(buf, (size_t)n)) {
            any = true;
        }
    }
    return any;
}

void bt_mark_init(BtMark *m) {
    memset(m, 0, sizeof(*m));
    m->dev_id = -1;
    /* both sockets first, so a change between here and the first read is queued */
    m->ev_fd = ev_open();
    m->si_fd = si_open();
    m->rescan = true;
}

void bt_mark_close(BtMark *m) {
    if (m->ev_fd >= 0) {
        close(m->ev_fd);
        m->ev_fd = -1;
    }
    if (m->si_fd >= 0) {
        close(m->si_fd);
        m->si_fd = -1;
    }
}

/* The re-read period the open sockets leave uncovered; 0 = none. */
static uint32_t fallback_ms(const BtMark *m) {
    if (m->ev_fd < 0) {
        return BT_MARK_POLL_MS;
    }
    return m->si_fd < 0 ? BT_MARK_SLOW_MS : 0;
}

bool bt_mark_tick(BtMark *m, uint32_t now_ms) {
    TbBt k0 = m->kind;
    uint32_t fb = fallback_ms(m);
    bool ev = false;
    if (m->ev_fd >= 0 && ev_drain(m->ev_fd)) {
        ev = true;
    }
    if (m->si_fd >= 0 && si_drain(m->si_fd)) {
        ev = true;
    }
    if (ev) {
        /* An event says something changed, not that the change has finished: the
         * kernel can announce an adapter before its flags settle.  Read now and
         * twice more (+1 s, +3 s), then stop; a newer event restarts the count. */
        m->rescan = true;
        m->confirms = 2;
        m->confirm_ms = now_ms + BT_MARK_CONFIRM1_MS;
    } else if (m->confirms && (int32_t)(now_ms - m->confirm_ms) >= 0) {
        m->rescan = true;
        if (--m->confirms) {
            m->confirm_ms += BT_MARK_CONFIRM2_MS - BT_MARK_CONFIRM1_MS;
        }
    }
    if (m->rescan || (fb && (!m->next_ms || (int32_t)(now_ms - m->next_ms) >= 0))) {
        int conns;
        bool present = bt_mark_scan(BT_MARK_SYSDIR, &m->dev_id, &conns);
        bool powered = present && bt_mark_hci_up(m->si_fd, m->dev_id) == 1;
        m->kind = bt_mark_kind(present, powered, conns);
        m->rescan = false;
        m->next_ms = now_ms + fb;
        if (!m->next_ms) {
            m->next_ms = 1;
        }
    }
    return m->kind != k0;
}
