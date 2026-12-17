/* Host regression for common/usb_watch.c, the /dev disk-node watcher shared by
 * file_manager and the Backup page.
 *
 *   cd native_apps && gcc -Wall -Wextra -I. -o build/usb_watch_test \
 *       tests/usb_watch_test.c common/usb_watch.c && ./build/usb_watch_test
 *
 * A  which /dev names count as a disk;
 * B  the signature is stable between two reads;
 * C  over a fake /dev and /sys/class/block: a node appearing changes it, and so
 *    does a size change under unchanged names (a card swapped in a reader slot).
 * It cannot see the kernel update a size: that needs a device.
 */
#include "common/usb_watch.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static char root[64];

static void put(const char *rel, const char *text) {
    char p[160];
    snprintf(p, sizeof p, "%s/%s", root, rel);
    FILE *f = fopen(p, "w");
    if (f) { fputs(text, f); fclose(f); }
}

static void dir(const char *rel) {
    char p[160];
    snprintf(p, sizeof p, "%s/%s", root, rel);
    mkdir(p, 0755);
}

static unsigned sig(void) {
    char d[96], s[96];
    snprintf(d, sizeof d, "%s/dev", root);
    snprintf(s, sizeof s, "%s/sys", root);
    return usb_disk_sig_at(d, s);
}

int main(void) {
    /* A */
    CHECK(usb_is_disk_name("sda") && usb_is_disk_name("sda1") && usb_is_disk_name("sdb12"));
    CHECK(usb_is_disk_name("sdaa"));
    CHECK(!usb_is_disk_name("sd") && !usb_is_disk_name("sd1") && !usb_is_disk_name("sda1x"));
    CHECK(!usb_is_disk_name("sdcard") && !usb_is_disk_name("mmcblk0") && !usb_is_disk_name("") && !usb_is_disk_name(NULL));
    /* B */
    CHECK(usb_disk_sig() == usb_disk_sig());
    /* C */
    snprintf(root, sizeof root, "/tmp/usb_watch_test.%d", (int)getpid());
    mkdir(root, 0755);
    dir("dev"); dir("sys"); dir("sys/sdb"); dir("sys/sdb1");
    CHECK(sig() == 0);                                /* C1 no disk node */
    put("dev/sdb", ""); put("sys/sdb/size", "7733248\n");
    put("dev/mmcblk0", "");
    unsigned s1 = sig();
    CHECK(s1 != 0);                                   /* C2 a disk appears */
    put("dev/sdb1", ""); put("sys/sdb1/size", "7731200\n");
    unsigned s2 = sig();
    CHECK(s2 != s1);                                  /* C3 a partition appears */
    CHECK(sig() == s2);                               /* C4 stable */
    put("sys/sdb/size", "0\n");
    unsigned s3 = sig();
    CHECK(s3 != s2);                                  /* C5 card out, names kept */
    put("sys/sdb/size", "62521344\n");
    CHECK(sig() != s3 && sig() != s2);                /* C6 another card in */
    char cmd[96];
    snprintf(cmd, sizeof cmd, "rm -rf %s", root);
    if (system(cmd) != 0) printf("note: could not remove %s\n", root);
    printf("usb_watch_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
