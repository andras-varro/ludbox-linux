/* bt_mark — what the top bar's Bluetooth mark shows, from the kernel alone (no
 * bluetoothctl, no D-Bus).  Nothing here ever waits: the state is re-read only after a
 * kobject uevent of the bluetooth subsystem arrived on a non-blocking netlink socket,
 * plus a slow fallback poll (powering an adapter up or down does not necessarily emit
 * such an event), or a fast poll when the socket could not be opened.
 *   adapter    an `hciN` entry in /sys/class/bluetooth
 *   powered    HCIGETDEVINFO on a raw HCI socket, the HCI_UP flag
 *   connected  `hciN:<handle>` entries there, one per ACL link (named in
 *              net/bluetooth/hci_sysfs.c of the 4.14 tree; not measured on the
 *              target kernel: a count of 0 only means the plain look). */
#ifndef BT_MARK_H
#define BT_MARK_H

#include "top_bar.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BT_MARK_SYSDIR      "/sys/class/bluetooth"
#define BT_MARK_SLOW_MS     15000   /* fallback re-read; the uevent is the trigger */
#define BT_MARK_POLL_MS      2000   /* re-read period when no uevent socket could be opened */

typedef struct {
    TbBt     kind;
    int      dev_id;                /* the adapter's N in hciN, -1 = none */
    int      ev_fd;                 /* NETLINK_KOBJECT_UEVENT, -1 = none */
    bool     rescan;
    uint32_t next_ms;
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
/* The adapters and links under sysdir.  *dev_id = the lowest hciN, -1 when none;
 * *connections = the `hciN:<handle>` entries.  True when an adapter exists. */
bool bt_mark_scan(const char *sysdir, int *dev_id, int *connections);
/* HCI_UP of adapter dev_id: 1 up, 0 down, -1 when it cannot be asked. */
int bt_mark_hci_up(int dev_id);

#endif
