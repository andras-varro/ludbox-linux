/* usb_roots.h — the USB sticks that are mounted, listed one way for every app.
 *
 * Files, the Backup page, Wine Cellar Add program and Retro ADD all ask the same question
 * ("which sticks can I read?") and used to answer it four ways: two read the `usb-mount` verb's
 * output, one listed /media/usb* directory names (and never asked for a mount, so a stick nobody
 * had opened in Files showed empty), one read /proc/mounts without removing the duplicate lines a
 * recursive self-bind of /media leaves.  usb_roots_scan() is the one implementation: run the verb,
 * read /proc/mounts, keep /media/usbN only, once each.
 * Host test: tests/usb_roots_test.c.
 */
#ifndef USB_ROOTS_H
#define USB_ROOTS_H

#include <stdbool.h>
#include <stddef.h>

#define USB_ROOTS_MAX 16

typedef struct {
    char path[32];   /* "/media/usb0" */
    char name[16];   /* "usb0": callers build their own label from it ("USB usb0", "USB stick (usb0)") */
} UsbRoot;

/* One /proc/mounts line: a mount point that is exactly /media/usbN (digits only) -> true, filled in. */
bool usb_root_from_mounts_line(const char *line, UsbRoot *out);

/* Read a mounts file (/proc/mounts format): /media/usbN mount points only, each once (first occurrence
 * wins, in file order).  Returns the count, 0 for none or an unreadable file; at most max. */
int usb_roots_from_mounts(const char *mounts_path, UsbRoot *out, int max);

/* The real thing: runs the `usb-mount` verb through priv_run (best effort), then
 * usb_roots_from_mounts("/proc/mounts").  If verb_out is not NULL the verb's stdout is left there
 * (FAILED / UNSUPPORTED lines are how Files and the Backup page word a stick that cannot be read).
 * *helper (if not NULL) is false when the verb could not be run at all. */
int usb_roots_scan(UsbRoot *out, int max, char *verb_out, size_t verb_cap, bool *helper);

#endif
