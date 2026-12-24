#include "kms_probe.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KMS_NAME_LEN 64
#define KMS_SCAN_MAX 32

static int name_cmp(const void *a, const void *b) {
    return strcmp((const char *)a, (const char *)b);
}

/* Length of the "cardN" prefix of a "cardN-HDMI-..." entry, else 0. */
static int hdmi_card_len(const char *s) {
    if (strncmp(s, "card", 4) != 0 || s[4] < '0' || s[4] > '9') {
        return 0;
    }
    const char *p = s + 4;
    while (*p >= '0' && *p <= '9') {
        p++;
    }
    if (strncmp(p, "-HDMI-", 6) != 0) {
        return 0;
    }
    return (int)(p - s);
}

/* The card*-HDMI-* entries of the first such card, sorted by name. */
static int hdmi_entries(const char *sysroot, char names[][KMS_NAME_LEN], int max) {
    char dir[256];
    snprintf(dir, sizeof dir, "%s/sys/class/drm", sysroot ? sysroot : "");
    DIR *d = opendir(dir);
    if (!d) {
        return 0;
    }
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && n < max) {
        size_t len = strlen(e->d_name);
        if (hdmi_card_len(e->d_name) == 0 || len >= KMS_NAME_LEN) {
            continue;
        }
        memcpy(names[n++], e->d_name, len + 1);
    }
    closedir(d);
    qsort(names, (size_t)n, KMS_NAME_LEN, name_cmp);
    int keep = 0;
    for (int i = 0; i < n; i++) {
        int cl = hdmi_card_len(names[0]);
        if (hdmi_card_len(names[i]) == cl && strncmp(names[i], names[0], (size_t)cl) == 0) {
            memmove(names[keep++], names[i], KMS_NAME_LEN);
        }
    }
    return keep;
}

static int entry_connected(const char *sysroot, const char *entry) {
    char path[320], line[32] = "";
    snprintf(path, sizeof path, "%s/sys/class/drm/%s/status", sysroot ? sysroot : "", entry);
    FILE *f = fopen(path, "r");
    if (!f) {
        return 0;
    }
    if (!fgets(line, sizeof line, f)) {
        line[0] = '\0';
    }
    fclose(f);
    line[strcspn(line, "\r\n")] = '\0';
    return strcmp(line, "connected") == 0;
}

int kms_probe(const char *sysroot, const char *want, char *card, int card_len,
              char *conn, int conn_len) {
    char names[KMS_SCAN_MAX][KMS_NAME_LEN];
    int n = hdmi_entries(sysroot, names, KMS_SCAN_MAX);
    if (n == 0) {
        return -1;
    }
    int pick = -1;
    if (want && *want && strcmp(want, "auto") != 0) {
        for (int i = 0; i < n && pick < 0; i++) {
            const char *suffix = names[i] + hdmi_card_len(names[i]) + 1;
            if (strcmp(suffix, want) == 0 && entry_connected(sysroot, names[i])) {
                pick = i;
            }
        }
    }
    for (int i = 0; i < n && pick < 0; i++) {
        if (entry_connected(sysroot, names[i])) {
            pick = i;
        }
    }
    if (pick < 0) {
        pick = 0;
    }
    int cl = hdmi_card_len(names[pick]);
    int a = snprintf(card, (size_t)card_len, "/dev/dri/%.*s", cl, names[pick]);
    int b = snprintf(conn, (size_t)conn_len, "%s/sys/class/drm/%s", sysroot ? sysroot : "", names[pick]);
    if (a < 0 || a >= card_len || b < 0 || b >= conn_len) {
        return -1;
    }
    return 0;
}

int kms_connectors_read(const char *sysroot, KmsConn *out, int max) {
    char names[KMS_SCAN_MAX][KMS_NAME_LEN];
    int n = hdmi_entries(sysroot, names, KMS_SCAN_MAX);
    int count = 0;
    for (int i = 0; i < n && count < max; i++) {
        const char *suffix = names[i] + hdmi_card_len(names[i]) + 1;
        if (strlen(suffix) >= sizeof(out[count].name)) {
            continue;
        }
        snprintf(out[count].name, sizeof(out[count].name), "%s", suffix);
        out[count].connected = entry_connected(sysroot, names[i]);
        count++;
    }
    return count;
}

/* "WxH" with positive integers and nothing else. */
static int parse_size(const char *s, KmsSize *out) {
    long v[2] = { 0, 0 };
    for (int k = 0; k < 2; k++) {
        if (*s < '0' || *s > '9') {
            return -1;
        }
        while (*s >= '0' && *s <= '9') {
            v[k] = v[k] * 10 + (*s++ - '0');
            if (v[k] > 65535) {
                return -1;
            }
        }
        if (k == 0 && *s++ != 'x') {
            return -1;
        }
    }
    if (*s != '\0' || v[0] <= 0 || v[1] <= 0) {
        return -1;
    }
    out->w = (int)v[0];
    out->h = (int)v[1];
    return 0;
}

int kms_mode_parse(const char *s, KmsSize *out) {
    if (!s || !out) {
        return -1;
    }
    if (strcmp(s, "auto") == 0) {
        out->w = out->h = 0;
        return 0;
    }
    return parse_size(s, out);
}

int kms_modes_read(const char *conn, KmsSize *out, int max) {
    char path[320], line[64];
    snprintf(path, sizeof path, "%s/modes", conn);
    FILE *f = fopen(path, "r");
    if (!f) {
        return 0;
    }
    int n = 0;
    while (n < max && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        KmsSize m;
        if (parse_size(line, &m) != 0) {
            continue;
        }
        int seen = 0;
        for (int i = 0; i < n; i++) {
            if (out[i].w == m.w && out[i].h == m.h) {
                seen = 1;
            }
        }
        if (!seen) {
            out[n++] = m;
        }
    }
    fclose(f);
    return n;
}

void kms_fit_rect(int sw, int sh, int mw, int mh, int fill, int *x, int *y, int *w, int *h) {
    *x = 0;
    *y = 0;
    *w = mw;
    *h = mh;
    if (fill || sw <= 0 || sh <= 0 || mw <= 0 || mh <= 0) {
        return;
    }
    if ((long long)sw * mh >= (long long)sh * mw) {
        *h = (int)((long long)mw * sh / sw) & ~1;
    } else {
        *w = (int)((long long)mh * sw / sh) & ~1;
    }
    *x = ((mw - *w) / 2) & ~1;
    *y = ((mh - *h) / 2) & ~1;
}

int kms_fbdev_emulated(const char *fix_id) {
    static const char sfx[] = "drmfb";
    size_t n = fix_id ? strlen(fix_id) : 0, s = sizeof sfx - 1;
    return n > s && strcmp(fix_id + n - s, sfx) == 0;
}

int kms_resume_action(int master, int same_pid, int has_buf, int busy) {
    if (!master || !same_pid || !has_buf) {
        return KMS_RESUME_SKIP;
    }
    return busy ? KMS_RESUME_DEFER : KMS_RESUME_NOW;
}
