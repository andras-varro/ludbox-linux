/* usb_watch.c — see usb_watch.h. */
#include "usb_watch.h"

#include <dirent.h>
#include <stddef.h>
#include <stdio.h>

bool usb_is_disk_name(const char *name) {
    if (!name || name[0] != 's' || name[1] != 'd') return false;
    const char *p = name + 2;
    int letters = 0;
    while (*p >= 'a' && *p <= 'z') { p++; letters++; }
    if (letters < 1 || letters > 2) return false;
    while (*p >= '0' && *p <= '9') p++;
    return *p == '\0';
}

/* A node's size in 512-byte sectors from sysblock/<name>/size, 0 when absent.
 * A card reader keeps its node names when a card is swapped (and keeps a
 * partition node while it is still mounted), but the disk's size drops to 0
 * while the slot is empty and is the new card's afterwards: the size is what
 * makes a swap visible to a caller that mounts only on a change. */
static unsigned long long node_size(const char *sysblock, const char *name) {
    char path[160];
    if (snprintf(path, sizeof path, "%s/%s/size", sysblock, name) >= (int)sizeof path) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    unsigned long long n = 0;
    if (fscanf(f, "%llu", &n) != 1) n = 0;
    fclose(f);
    return n;
}

unsigned usb_disk_sig_at(const char *devdir, const char *sysblock) {
    DIR *d = opendir(devdir);
    if (!d) return 0;
    unsigned sig = 0;
    for (struct dirent *e; (e = readdir(d)) != NULL; ) {
        if (!usb_is_disk_name(e->d_name)) continue;
        unsigned h = 5381;
        for (const char *p = e->d_name; *p; p++) h = h * 33 + (unsigned char)*p;
        unsigned long long sz = node_size(sysblock, e->d_name);
        h = h * 33 + (unsigned)(sz & 0xffffffffu);
        h = h * 33 + (unsigned)(sz >> 32);
        sig += h | 1;          /* a sum: the directory order does not matter */
    }
    closedir(d);
    return sig;
}

unsigned usb_disk_sig(void) {
    return usb_disk_sig_at("/dev", "/sys/class/block");
}
