/* bt_lst.c -- see bt_lst.h. */
#include "bt_lst.h"

#include <errno.h>
#include <ctype.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

/* BlueZ ABI values, defined here so the host gate needs no BlueZ headers (same as
 * bt_mark.c): AF_BLUETOOTH 31, BTPROTO_HCI 1, SOL_HCI 0, HCI_FILTER 2,
 * HCIGETCONNLIST _IOR('H', 212, int); struct hci_conn_list_req is {u16 dev_id; u16 conn_num;}
 * then 16-byte hci_conn_info {u16 handle; bdaddr[6]; u8 type; u8 out; u16 state; u32 mode}. */
#define BT_AF_BLUETOOTH   31
#define BT_BTPROTO_HCI    1
#define BT_SOL_HCI        0
#define BT_HCI_FILTER     2
#define BT_HCIGETCONNLIST _IOR('H', 212, int)
#define BT_ACL_LINK       1
#define BT_OP_READ_LST    0x0C36
#define BT_OP_WRITE_LST   0x0C37

struct bt_sockaddr_hci { unsigned short family, dev, channel; };
struct bt_hci_filter { uint32_t type_mask; uint32_t event_mask[2]; uint16_t opcode; };

void bt_lst_fmt_addr(const uint8_t b[6], char out[18]) {
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", b[5], b[4], b[3], b[2], b[1], b[0]);
}

size_t bt_lst_cmd(uint8_t out[8], uint16_t handle, uint16_t slots) {
    uint16_t op = slots ? BT_OP_WRITE_LST : BT_OP_READ_LST;
    out[0] = 1;
    out[1] = (uint8_t)(op & 0xff);
    out[2] = (uint8_t)(op >> 8);
    out[3] = slots ? 4 : 2;
    out[4] = (uint8_t)(handle & 0xff);
    out[5] = (uint8_t)(handle >> 8);
    out[6] = (uint8_t)(slots & 0xff);
    out[7] = (uint8_t)(slots >> 8);
    return slots ? 8 : 6;
}

bool bt_lst_parse_complete(const uint8_t *b, size_t n, bool write,
                           uint8_t *status, uint16_t *handle, uint16_t *timeout) {
    uint16_t op = write ? BT_OP_WRITE_LST : BT_OP_READ_LST;
    size_t need = write ? 9 : 11;
    /* 04 0E len ncmd opcode(2) status handle(2) [timeout(2)] */
    if (n < need || b[0] != 4 || b[1] != 0x0E || b[4] != (op & 0xff) || b[5] != (op >> 8)) {
        return false;
    }
    *status = b[6];
    *handle = (uint16_t)(b[7] | b[8] << 8);
    *timeout = write ? 0 : (uint16_t)(b[9] | b[10] << 8);
    return true;
}

bool bt_lst_parse_addr(const char *s, uint8_t b[6]) {
    if (!s || strlen(s) != 17) {
        return false;
    }
    for (int i = 0; i < 17; i++) {
        if (i % 3 == 2 ? s[i] != ':' : !isxdigit((unsigned char)s[i])) {
            return false;
        }
    }
    for (int i = 0; i < 6; i++) {
        b[5 - i] = (uint8_t)strtoul((char[3]){ s[i * 3], s[i * 3 + 1], 0 }, NULL, 16);
    }
    return true;
}

int bt_lst_find(const BtLstLink *links, int nlinks, const uint8_t bdaddr[6]) {
    for (int i = 0; i < nlinks; i++) {
        if (memcmp(links[i].bdaddr, bdaddr, 6) == 0) {
            return i;
        }
    }
    return -1;
}

/* ---- device side ---- */

static int list_links(int dev_id, BtLstLink *out, int max) {
    uint8_t q[4 + 16 * BT_LST_MAX_LINKS];
    int s = socket(BT_AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, BT_BTPROTO_HCI);
    if (s < 0) {
        return -1;
    }
    memset(q, 0, sizeof q);
    q[0] = (uint8_t)(dev_id & 0xff);
    q[1] = (uint8_t)(dev_id >> 8);
    q[2] = BT_LST_MAX_LINKS;
    int r = ioctl(s, BT_HCIGETCONNLIST, q);
    close(s);
    if (r < 0) {
        return -1;
    }
    int n = 0;
    for (int i = 0; i < q[2] && n < max; i++) {
        const uint8_t *e = q + 4 + 16 * i;
        if (e[8] != BT_ACL_LINK) {
            continue;
        }
        out[n].handle = (uint16_t)(e[0] | e[1] << 8);
        memcpy(out[n].bdaddr, e + 2, 6);
        n++;
    }
    return n;
}

/* Send one command on s and wait up to 1 s for its Command Complete. */
static bool hci_xfer(int s, uint16_t handle, uint16_t slots, uint16_t *timeout) {
    uint8_t p[8], b[64];
    size_t n = bt_lst_cmd(p, handle, slots);
    if (write(s, p, n) < 0) {
        return false;
    }
    for (int i = 0; i < 20; i++) {
        struct pollfd pf = { s, POLLIN, 0 };
        uint8_t st;
        uint16_t h;
        int pr = poll(&pf, 1, 1000);
        if (pr < 0 && errno == EINTR) continue;   /* interrupted by a signal: poll again */
        if (pr <= 0) {
            return false;
        }
        ssize_t r = read(s, b, sizeof b);
        if (r > 0 && bt_lst_parse_complete(b, (size_t)r, slots != 0, &st, &h, timeout) &&
            h == handle) {
            return st == 0;
        }
    }
    return false;
}

int bt_lst_apply(int dev_id, const uint8_t bdaddr[6]) {
    BtLstLink links[BT_LST_MAX_LINKS];
    int nl = list_links(dev_id, links, BT_LST_MAX_LINKS);
    if (nl < 0) {
        return BT_LST_ERROR;
    }
    int k = bt_lst_find(links, nl, bdaddr);
    if (k < 0) {
        return BT_LST_NOLINK;
    }
    int s = socket(BT_AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, BT_BTPROTO_HCI);
    struct bt_sockaddr_hci a = { BT_AF_BLUETOOTH, 0, 0 };
    struct bt_hci_filter f = { 0xffffffff, { 0xffffffff, 0xffffffff }, 0 };
    if (s < 0) {
        return BT_LST_ERROR;
    }
    a.dev = (unsigned short)dev_id;
    setsockopt(s, BT_SOL_HCI, BT_HCI_FILTER, &f, sizeof f);
    if (bind(s, (struct sockaddr *)&a, sizeof a) < 0) {
        close(s);
        return BT_LST_ERROR;
    }
    uint16_t h = links[k].handle, cur = 0, dummy = 0;
    int r = BT_LST_ERROR;
    if (hci_xfer(s, h, 0, &cur)) {
        if (cur == BT_LST_SLOTS) {
            r = BT_LST_SAME;
        } else if (hci_xfer(s, h, BT_LST_SLOTS, &dummy)) {
            r = BT_LST_SET;
        }
    }
    close(s);
    return r;
}
