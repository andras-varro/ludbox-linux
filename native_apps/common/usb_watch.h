/* usb_watch.h — has a USB disk appeared, gone or changed?  One readdir of /dev
 * and a size read per disk node, no fork, cheap enough for once a second.  Shared by file_manager and control_panel's
 * Backup page, which both mount (`arca-storage mount`) only when it changes.
 * usb_is_disk_name() is pure; host test tests/usb_watch_test.c.
 */
#ifndef USB_WATCH_H
#define USB_WATCH_H

#include <stdbool.h>

/* Is this a /dev entry that is a USB/SCSI disk or one of its partitions:
 * "sd" + 1-2 letters + optional digits ("sda", "sdb2")?  Not "sd", "sda1x",
 * "sdcard", "mmcblk0". */
bool usb_is_disk_name(const char *name);

/* A number for the disk nodes in /dev and their sizes: 0 = none, and it
 * changes when one appears, goes, is replaced by another, or changes size
 * (a card taken out of or put into a reader slot whose node stays). */
unsigned usb_disk_sig(void);

/* usb_disk_sig() over another /dev and /sys/class/block (host tests). */
unsigned usb_disk_sig_at(const char *devdir, const char *sysblock);

#endif
