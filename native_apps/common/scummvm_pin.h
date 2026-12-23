/* scummvm_pin.h — a ScummVM game pinned to the launcher's home screen.  Header-only, pure file work, no drawing.
 *
 * The pin is an ordinary shortcut (shortcut.h): <dir>/sc-scummvm-<8 hex of the target>.app plus its wrapper .sh and
 * icon .ppm, all in the profile's launcher apps dir (arca_plauncher_path("apps")).  The pin is the state: the file
 * exists or it does not; nothing is kept in scummvm.ini.  The wrapper runs `scummvm <target>` with ARCA_SVM_DIRECT=1,
 * which makes the game's end (Return to Launcher included) quit ScummVM, so the boot loop shows the launcher (arca-pin.patch, base/main.cpp).
 *
 * The manifest's target= is `scummvm:<target>`, not a file: app_manifest_target_gone asks scummvm_pin_target_in_ini
 * whether that [target] section is still in the account's scummvm.ini, so a game removed in ScummVM (in
 * another profile, say) leaves a pin the launcher offers to remove.
 * Written by scummvm-arca/backend-files/arca-pin.cpp (the ScummVM side); host test: tests/scummvm_pin_test.c.
 */
#ifndef SCUMMVM_PIN_H
#define SCUMMVM_PIN_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "arca_user.h"

#define SCUMMVM_PIN_PREFIX "scummvm:"
#define SCUMMVM_PIN_ICON_PX 96

/* The current profile's launcher apps dir, created when missing (arca_plauncher_path("apps") falls back to the account's
 * dir while the profile's does not exist, which would put the pin in every profile's launcher).  0, or -1. */
static inline int scummvm_pin_dir(char *out, size_t cap) {
    if (arca_profile_join(out, cap, arca_profile_id(), ".config/arca/launcher/apps") != 0) return -1;
    return arca_mkdirs(out);
}

/* ScummVM target names are letters, digits, '-', '_' and '.'; the wrapper quotes nothing else. */
static inline bool scummvm_pin_target_ok(const char *t) {
    if (!t || !t[0] || strlen(t) > 100) return false;
    for (; *t; t++) {
        char c = *t;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')) return false;
    }
    return true;
}

/* sc-scummvm-<8 hex>: the same target always gives the same stem. */
static inline void scummvm_pin_stem(char *out, size_t cap, const char *target) {
    uint32_t h = 5381;
    for (const char *p = target; *p; p++) h = h * 33u + (unsigned char)*p;
    snprintf(out, cap, "sc-scummvm-%08x", (unsigned)h);
}

static inline void scummvm_pin__path(char *out, size_t cap, const char *dir, const char *target, const char *ext) {
    char stem[48];
    scummvm_pin_stem(stem, sizeof stem, target);
    snprintf(out, cap, "%s/%s.%s", dir, stem, ext);
}

/* The manifest text; -1 when it does not fit or a field is not one clean line. */
static inline int scummvm_pin_manifest_text(char *out, size_t cap, const char *title, const char *wrapper, const char *icon, const char *target) {
    if (!title || !title[0] || strpbrk(title, "\r\n") || !scummvm_pin_target_ok(target)) return -1;
    int n = snprintf(out, cap, "name=%.63s\nexec=%s\nicon=%s\nargs=none\nshortcut=yes\ntarget=" SCUMMVM_PIN_PREFIX "%s\n", title, wrapper, icon, target);
    return (n < 0 || (size_t)n >= cap) ? -1 : 0;
}

/* The wrapper script text. */
static inline int scummvm_pin_wrapper_text(char *out, size_t cap, const char *scummvm, const char *target) {
    if (!scummvm_pin_target_ok(target) || strchr(scummvm, '\'')) return -1;
    int n = snprintf(out, cap, "#!/bin/sh\nexport ARCA_SVM_DIRECT=1\nexec '%s' '%s'\n", scummvm, target);
    return (n < 0 || (size_t)n >= cap) ? -1 : 0;
}

static inline int scummvm_pin__put(const char *path, const void *data, size_t len, mode_t mode) {
    char tmp[720];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    int rc = fwrite(data, 1, len, f) == len ? 0 : -1;
    if (fclose(f) != 0) rc = -1;
    if (rc == 0) chmod(tmp, mode);
    if (rc == 0 && rename(tmp, path) != 0) rc = -1;
    if (rc != 0) unlink(tmp);
    return rc;
}

/* Copies src to dst (0 on success). */
static inline int scummvm_pin__copy(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    if (!in) return -1;
    char *buf = (char *)malloc(1 << 20);
    size_t n = buf ? fread(buf, 1, 1 << 20, in) : 0;
    fclose(in);
    int rc = (n > 0 && n < (1 << 20)) ? scummvm_pin__put(dst, buf, n, 0644) : -1;
    free(buf);
    return rc;
}

/* A P6 PPM of SCUMMVM_PIN_ICON_PX squared from `rgb` (w*h*3 bytes). */
static inline int scummvm_pin_write_ppm(const char *path, const unsigned char *rgb, int w, int h) {
    char head[40];
    int hl = snprintf(head, sizeof head, "P6\n%d %d\n255\n", w, h);
    size_t body = (size_t)w * h * 3;
    unsigned char *all = (unsigned char *)malloc((size_t)hl + body);
    if (!all) return -1;
    memcpy(all, head, (size_t)hl);
    memcpy(all + hl, rgb, body);
    int rc = scummvm_pin__put(path, all, (size_t)hl + body, 0644);
    free(all);
    return rc;
}

/* Writes the pin: wrapper, icon, then the manifest LAST (a half-written pin never shows as a tile).  The icon is `rgb`
 * (w*h*3, may be NULL) else a copy of fallback_ppm.  0 on success; on failure nothing is left behind. */
static inline int scummvm_pin_write(const char *dir, const char *target, const char *title, const char *scummvm,
                                    const unsigned char *rgb, int w, int h, const char *fallback_ppm) {
    char wrap[700], icon[700], app[700], wt[600], mt[1500];
    if (!scummvm_pin_target_ok(target)) return -1;
    scummvm_pin__path(wrap, sizeof wrap, dir, target, "sh");
    scummvm_pin__path(icon, sizeof icon, dir, target, "ppm");
    scummvm_pin__path(app, sizeof app, dir, target, "app");
    if (scummvm_pin_wrapper_text(wt, sizeof wt, scummvm, target) != 0) return -1;
    if (scummvm_pin_manifest_text(mt, sizeof mt, title, wrap, icon, target) != 0) return -1;
    int rc = scummvm_pin__put(wrap, wt, strlen(wt), 0755);
    if (rc == 0) {
        if (rgb && w > 0 && h > 0) rc = scummvm_pin_write_ppm(icon, rgb, w, h);
        else rc = fallback_ppm ? scummvm_pin__copy(fallback_ppm, icon) : -1;
    }
    if (rc == 0) rc = scummvm_pin__put(app, mt, strlen(mt), 0644);
    if (rc != 0) { unlink(wrap); unlink(icon); unlink(app); }
    return rc;
}

static inline bool scummvm_pin_exists(const char *dir, const char *target) {
    char app[700];
    scummvm_pin__path(app, sizeof app, dir, target, "app");
    return access(app, F_OK) == 0;
}

/* Removes the pin's three files; 0 when the manifest is gone afterwards (also when there was none). */
static inline int scummvm_pin_remove(const char *dir, const char *target) {
    char p[700];
    static const char *const ext[] = { "app", "sh", "ppm" };
    for (int i = 0; i < 3; i++) {
        scummvm_pin__path(p, sizeof p, dir, target, ext[i]);
        unlink(p);
    }
    return scummvm_pin_exists(dir, target) ? -1 : 0;
}

/* True when scummvm.ini at `ini` has a "[target]" section line. */
static inline bool scummvm_pin_target_in_ini(const char *ini, const char *target) {
    FILE *f = fopen(ini, "r");
    if (!f) return false;
    char want[140], line[512];
    snprintf(want, sizeof want, "[%s]", target);
    bool found = false;
    while (!found && fgets(line, sizeof line, f)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r' || line[l - 1] == ' ')) line[--l] = '\0';
        found = strcmp(line, want) == 0;
    }
    fclose(f);
    return found;
}

/* A manifest target= that names a pin: the ScummVM target after the prefix, else NULL. */
static inline const char *scummvm_pin_target_of(const char *manifest_target) {
    return strncmp(manifest_target, SCUMMVM_PIN_PREFIX, sizeof SCUMMVM_PIN_PREFIX - 1) == 0 ? manifest_target + sizeof SCUMMVM_PIN_PREFIX - 1 : NULL;
}

#endif
