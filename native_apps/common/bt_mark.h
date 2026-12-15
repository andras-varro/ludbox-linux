/* bt_mark — what the top bar's Bluetooth mark shows, from the kernel alone (no
 * bluetoothctl, no D-Bus).  Nothing here ever waits and nothing polls: the state is
 * re-read only after one of two non-blocking sockets delivered something, and then
 * twice more (BT_MARK_CONFIRM1_MS, BT_MARK_CONFIRM2_MS after it) in case the state
 * had not settled when the event arrived.
 *   uevent socket   a kobject uevent of the bluetooth subsystem: an adapter or an ACL
 *                   link appeared or went (the sysfs entries below)
 *   HCI socket      a raw HCI socket bound to no adapter (HCI_DEV_NONE) that receives
 *                   the kernel's stack-internal device events (registered,
 *                   unregistered, up, down) and nothing else.  It carries the power
 *                   changes, which emit no uevent.  It talks to the kernel only, so a
 *                   bluetoothd restart does not touch it, and it stays bound when the
 *                   adapter vanishes and comes back.
 * Only when a socket could not be opened does a re-read timer remain for the gap it
 * leaves (BT_MARK_SLOW_MS for a missing HCI socket, BT_MARK_POLL_MS for a missing
 * uevent socket).
 *   adapter    an `hciN` entry in /sys/class/bluetooth
 *   powered    HCIGETDEVINFO, the HCI_UP flag
 *   connected  `hciN:<handle>` entries there, one per ACL link (named in
 *              net/bluetooth/hci_sysfs.c). */
#ifndef BT_MARK_H
#define BT_MARK_H

#include "top_bar.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BT_MARK_SYSDIR      "/sys/class/bluetooth"
#define BT_MARK_SLOW_MS     15000   /* re-read period when the HCI socket could not be opened */
#define BT_MARK_POLL_MS      2000   /* re-read period when no uevent socket could be opened */
#define BT_MARK_HAS_SI_SOCKET 1     /* for a test that must also compile against a tree without it */
#define BT_MARK_CONFIRM1_MS  1000   /* after an event: one more read this long after it ... */
#define BT_MARK_CONFIRM2_MS  3000   /* ... and a last one this long after it, then none */

typedef struct {
    TbBt     kind;
    int      dev_id;                /* the adapter's N in hciN, -1 = none */
    int      ev_fd;                 /* NETLINK_KOBJECT_UEVENT, -1 = none */
    int      si_fd;                 /* raw HCI socket on HCI_DEV_NONE, -1 = none */
    bool     rescan;
    uint32_t next_ms;               /* the fallback re-read; unused when both sockets are open */
    uint8_t  confirms;              /* re-reads still owed after the last event (0 = none) */
    uint32_t confirm_ms;            /* when the next one is due */
} BtMark;

void bt_mark_init(BtMark *m);
/* Once per frame; never waits.  True when kind changed: copy it into the TopBar. */
bool bt_mark_tick(BtMark *m, uint32_t now_ms);
void bt_mark_close(BtMark *m);

/* Pure. */
TbBt bt_mark_kind(bool present, bool powered, int connections);
/* Pure.  True when the uevent text (NUL-separated "action@path", then KEY=VALUE
 * items) carries SUBSYSTEM=bluetooth. */
bool bt_mark_uevent_is_bluetooth(const char *buf, size_t len);
/* Pure.  True when buf is one HCI event packet (leading packet-type byte) of the
 * stack-internal device kind: registered, unregistered, up or down. */
bool bt_mark_si_is_device_event(const uint8_t *buf, size_t len);
/* The adapters and links under sysdir.  *dev_id = the lowest hciN, -1 when none;
 * *connections = the `hciN:<handle>` entries.  True when an adapter exists. */
bool bt_mark_scan(const char *sysdir, int *dev_id, int *connections);
/* HCI_UP of adapter dev_id: 1 up, 0 down, -1 when it cannot be asked.  Asks on
 * si_fd when that is >= 0 and falls back to a socket of its own. */
int bt_mark_hci_up(int si_fd, int dev_id);

#endif
