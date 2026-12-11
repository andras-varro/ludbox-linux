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

int bt_mark_hci_up(int dev_id) {
    struct bt_dev_info di;
    int fd = socket(BT_AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, BT_BTPROTO_HCI);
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

void bt_mark_init(BtMark *m) {
    memset(m, 0, sizeof(*m));
    m->dev_id = -1;
    m->ev_fd = ev_open();
    m->rescan = true;
}

void bt_mark_close(BtMark *m) {
    if (m->ev_fd >= 0) {
        close(m->ev_fd);
        m->ev_fd = -1;
    }
}

bool bt_mark_tick(BtMark *m, uint32_t now_ms) {
    TbBt k0 = m->kind;
    if (m->ev_fd >= 0 && ev_drain(m->ev_fd)) {
        m->rescan = true;
    }
    if (m->rescan || !m->next_ms || (int32_t)(now_ms - m->next_ms) >= 0) {
        int conns;
        bool present = bt_mark_scan(BT_MARK_SYSDIR, &m->dev_id, &conns);
        bool powered = present && bt_mark_hci_up(m->dev_id) == 1;
        m->kind = bt_mark_kind(present, powered, conns);
        m->rescan = false;
        m->next_ms = now_ms + (m->ev_fd >= 0 ? BT_MARK_SLOW_MS : BT_MARK_POLL_MS);
        if (!m->next_ms) {
            m->next_ms = 1;
        }
    }
    return m->kind != k0;
}
