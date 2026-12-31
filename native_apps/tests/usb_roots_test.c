/* Host regression for common/usb_roots.c, the one USB-stick lister.
 *
 *   cd native_apps && gcc -Wall -Wextra -I. -o build/usb_roots_test \
 *       tests/usb_roots_test.c common/usb_roots.c && ./build/usb_roots_test
 *
 * A  one /proc/mounts line -> a root (the cases wa_usb_from_mounts_line carried);
 * B  a file that has each /media/usbN twice plus a `/dev/root /media` line (what the self-rbind in
 *    windows_apps/run.sh left on a Pi 400) lists each stick once, in file order;
 * C  usb_roots_scan() asks for the mount (the `usb-mount` verb) before it reads.
 * It cannot see a real /proc/mounts or the helper: that needs a device.
 */
#include "common/usb_roots.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static const char *last_verb;
static int verb_calls;
int priv_run(const char *const argv[], const void *in, size_t in_len, const char *password, char *out, size_t out_cap) {
    (void)in; (void)in_len; (void)password;
    last_verb = argv[0];
    verb_calls++;
    if (out && out_cap) snprintf(out, out_cap, "ALREADY /media/usb0 /dev/sda1\n");
    return 0;
}

static const char *FIX =
    "/dev/root / ext4 rw,relatime 0 0\n"
    "/dev/sda1 /media/usb0 vfat rw,relatime 0 0\n"
    "/dev/sdb1 /media/usb1 exfat rw 0 0\n"
    "/dev/root /media ext4 rw,relatime 0 0\n"
    "/dev/sda1 /media/usb0 vfat rw,relatime 0 0\n"
    "/dev/sdb1 /media/usb1 exfat rw 0 0\n"
    "/dev/sda1 /media/usb0/sub vfat rw 0 0\n";

int main(void) {
    UsbRoot r, rs[USB_ROOTS_MAX];
    char path[160];

    /* A */
    CHECK(usb_root_from_mounts_line("/dev/sda1 /media/usb4 vfat rw,relatime 0 0", &r) && !strcmp(r.path, "/media/usb4") && !strcmp(r.name, "usb4"));
    CHECK(usb_root_from_mounts_line("/dev/sdb1 /media/usb0 exfat rw 0 0\n", &r) && !strcmp(r.path, "/media/usb0"));
    CHECK(!usb_root_from_mounts_line("/dev/sda1 /media/usb4/sub vfat rw 0 0", &r));
    CHECK(!usb_root_from_mounts_line("/dev/mmcblk0p3 / ext4 rw 0 0", &r));
    CHECK(!usb_root_from_mounts_line("/dev/sda1 /media/usb vfat rw 0 0", &r));
    CHECK(!usb_root_from_mounts_line("/dev/sda1 /media/usbx vfat rw 0 0", &r));
    CHECK(!usb_root_from_mounts_line("/dev/sda1 /media/cdrom vfat rw 0 0", &r));
    CHECK(!usb_root_from_mounts_line("/dev/root /media ext4 rw 0 0", &r));

    /* B */
    snprintf(path, sizeof path, "usb_roots_test_%d.mounts", (int)getpid());
    FILE *f = fopen(path, "w");
    if (f) { fputs(FIX, f); fclose(f); }
    int n = usb_roots_from_mounts(path, rs, USB_ROOTS_MAX);
    CHECK(n == 2);
    CHECK(n >= 1 && !strcmp(rs[0].path, "/media/usb0"));
    CHECK(n >= 2 && !strcmp(rs[1].path, "/media/usb1"));
    CHECK(usb_roots_from_mounts(path, rs, 1) == 1);
    remove(path);
    CHECK(usb_roots_from_mounts("/nonexistent/mounts", rs, USB_ROOTS_MAX) == 0);

    /* C */
    char vo[128];
    bool helper = false;
    n = usb_roots_scan(rs, USB_ROOTS_MAX, vo, sizeof vo, &helper);
    CHECK(verb_calls == 1 && last_verb && !strcmp(last_verb, "usb-mount"));
    CHECK(helper && !strncmp(vo, "ALREADY ", 8));
    (void)n;   /* the real /proc/mounts of the host: only the call is asserted */

    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
