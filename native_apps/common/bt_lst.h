/* bt_lst.h -- a short link supervision timeout for one Bluetooth link, set by address.
 *
 * Why: the controller's default is 20 s.  When a pad's battery is pulled the chip keeps
 * retrying the dead link for that long and starves the A2DP stream of a headset sharing the
 * radio (measured on a Pi 400: several audible breakups in a minute; at 2 s, one).  The value
 * is per connection, so every reconnect must be set again, and it must not touch the audio
 * link (a headset needs the long one), so a global main.conf LinkSupervisionTimeout is wrong.
 *
 * Which links is not decided here: device-files/bluetooth runs arca_btlst <address> when
 * BlueZ reports a device with an Input1 interface connected.
 */
#ifndef BT_LST_H
#define BT_LST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BT_LST_SLOTS     3200       /* 2 s, in 0.625 ms slots */
#define BT_LST_MAX_LINKS 8

typedef struct {
    uint16_t handle;
    uint8_t  bdaddr[6];             /* as the kernel reports it: least significant byte first */
} BtLstLink;

/* Result of bt_lst_apply(). */
enum { BT_LST_SET = 0, BT_LST_SAME = 1, BT_LST_NOLINK = 2, BT_LST_ERROR = 3 };

/* "AA:BB:CC:DD:EE:FF" (upper case) from the little-endian bdaddr. */
void bt_lst_fmt_addr(const uint8_t bdaddr[6], char out[18]);
/* Pure.  "AA:BB:CC:DD:EE:FF" (either case, exactly this form) to the little-endian bdaddr.
 * False when s is not an address. */
bool bt_lst_parse_addr(const char *s, uint8_t bdaddr[6]);
/* Pure.  The 8-byte HCI command packet (type 1, opcode, length, handle[, timeout]):
 * Write_Link_Supervision_Timeout (0x0C37) when slots > 0, Read (0x0C36) when 0.
 * Returns the length, 6 or 8. */
size_t bt_lst_cmd(uint8_t out[8], uint16_t handle, uint16_t slots);
/* Pure.  True when buf is the Command Complete of the read (write false) or write command
 * (write true); *status and *handle and *timeout are filled (timeout 0 for a write). */
bool bt_lst_parse_complete(const uint8_t *buf, size_t n, bool write,
                           uint8_t *status, uint16_t *handle, uint16_t *timeout);
/* Pure.  Index of the link in links[] whose address is bdaddr, or -1. */
int bt_lst_find(const BtLstLink *links, int nlinks, const uint8_t bdaddr[6]);

/* Device side (not host-tested): on adapter dev_id, find the ACL link of bdaddr, read its
 * timeout and write BT_LST_SLOTS if it differs.  Returns a BT_LST_* code. */
int bt_lst_apply(int dev_id, const uint8_t bdaddr[6]);

#endif
