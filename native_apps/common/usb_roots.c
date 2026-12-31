/* usb_roots.c — see usb_roots.h. */
#include "usb_roots.h"
#include "priv_client.h"

#include <stdio.h>
#include <string.h>

bool usb_root_from_mounts_line(const char *line, UsbRoot *out) {
    const char *sp = strchr(line, ' ');
    if (!sp) return false;
    sp++;
    const char *end = strchr(sp, ' ');
    if (!end || strncmp(sp, "/media/usb", 10) != 0) return false;
    size_t len = (size_t)(end - sp);
    if (len == 10 || len >= sizeof out->path) return false;
    for (size_t i = 10; i < len; i++)
        if (sp[i] < '0' || sp[i] > '9') return false;      /* usb0, usb12; not usb0/sub, not usbx */
    memcpy(out->path, sp, len);
    out->path[len] = '\0';
    snprintf(out->name, sizeof out->name, "%s", out->path + 7);
    return true;
}

int usb_roots_from_mounts(const char *mounts_path, UsbRoot *out, int max) {
    FILE *f = fopen(mounts_path, "r");
    char line[512];
    int n = 0;
    while (f && fgets(line, sizeof line, f) && n < max) {
        UsbRoot r;
        if (!usb_root_from_mounts_line(line, &r)) continue;
        bool dup = false;
        for (int i = 0; i < n; i++)
            if (!strcmp(out[i].path, r.path)) dup = true;  /* a shadowed or re-bound copy of the same mount */
        if (!dup) out[n++] = r;
    }
    if (f) fclose(f);
    return n;
}

int usb_roots_scan(UsbRoot *out, int max, char *verb_out, size_t verb_cap, bool *helper) {
    static char local[4096];
    char *buf = verb_out ? verb_out : local;
    size_t cap = verb_out ? verb_cap : sizeof local;
    const char *const argv[] = { "usb-mount", NULL };
    if (cap) buf[0] = '\0';
    int rc = priv_run(argv, NULL, 0, NULL, buf, cap);
    if (helper) *helper = rc >= 0;
    return usb_roots_from_mounts("/proc/mounts", out, max);
}
