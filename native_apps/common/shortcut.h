/* shortcut.h — "Add to home": a launcher tile that starts one game directly.  Header-only, no drawing.
 *
 * A shortcut is an ordinary .app manifest in the home grid's apps dir (hiding, order and the Apps page
 * apply to it unchanged) with two extra keys: shortcut=yes (the removable marker, tile_set_can_remove) and,
 * for a retro game, target=<ROM> (no ROM, no tile: app_manifest_load).  Its files, all named by one stem
 * `sc-<kind>-<8 hex of the seed>`: <stem>.app, <stem>.ppm (icon) and, for retro, <stem>.sh (wrapper).
 * The manifest is written LAST, by rename, so a half-written shortcut never shows as a tile.
 *
 *  Retro: exec = the wrapper, which runs `retro_picker "$1" "$2" --play <system id> <ROM>`; the picker
 *         starts that system's configured core on that file and returns to the grid on exit.
 *  Wine:  exec/args = the Wine Cellar tile's own (its start script); a game that is uninstalled loses its
 *         start script and so, by the manifest's runnable-exec rule, its shortcut tile.
 * Host test: tests/shortcut_test.c.
 */
#ifndef SHORTCUT_H
#define SHORTCUT_H

#include "tile_set.h"
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>

#define SHORTCUT_ICON_PX 96

/* sc-<kind>-<8 hex>: the same seed always gives the same stem, so adding twice overwrites. */
static inline void shortcut_stem(char *out, size_t cap, const char *kind, const char *seed) {
    uint32_t h = 5381;
    for (const char *p = seed; *p; p++) h = h * 33u + (unsigned char)*p;
    snprintf(out, cap, "sc-%s-%08x", kind, (unsigned)h);
}

static inline int shortcut__copy(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    if (!in) return -1;
    FILE *out = fopen(dst, "wb");
    if (!out) { fclose(in); return -1; }
    char buf[4096];
    size_t n;
    int rc = 0;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0)
        if (fwrite(buf, 1, n, out) != n) { rc = -1; break; }
    fclose(in);
    if (fclose(out) != 0) rc = -1;
    return rc;
}

/* Our own generic icon: the launcher's dark square holding a window (title bar, close box, a client area). */
static inline int shortcut__window_icon(const char *dst) {
    FILE *f = fopen(dst, "wb");
    if (!f) return -1;
    fprintf(f, "P6\n%d %d\n255\n", SHORTCUT_ICON_PX, SHORTCUT_ICON_PX);
    for (int y = 0; y < SHORTCUT_ICON_PX; y++)
        for (int x = 0; x < SHORTCUT_ICON_PX; x++) {
            unsigned char c[3] = { 24, 24, 24 };
            if (x >= 12 && x < 84 && y >= 16 && y < 80) {
                c[0] = 200; c[1] = 205; c[2] = 215;                        /* the window */
                if (y < 30) { c[0] = 40; c[1] = 90; c[2] = 170; }          /* title bar */
                if (y >= 30 && (x < 15 || x >= 81 || y >= 77)) { c[0] = 40; c[1] = 90; c[2] = 170; }   /* frame */
                if (y >= 20 && y < 26 && x >= 74 && x < 80) { c[0] = 210; c[1] = 70; c[2] = 60; }     /* close box */
            }
            fwrite(c, 1, 3, f);
        }
    return fclose(f) == 0 ? 0 : -1;
}

/* Writes one manifest atomically: temp file, then rename over <dir>/<stem>.app. */
static inline int shortcut__manifest(const char *dir, const char *stem, const char *text) {
    char tmp[640], fin[640];
    snprintf(tmp, sizeof tmp, "%s/.%s.tmp", dir, stem);
    snprintf(fin, sizeof fin, "%s/%s.app", dir, stem);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    int rc = fputs(text, f) < 0 ? -1 : 0;
    if (fclose(f) != 0) rc = -1;
    if (rc == 0 && rename(tmp, fin) != 0) rc = -1;
    if (rc != 0) unlink(tmp);
    return rc;
}

static inline bool shortcut__clean(const char *s) { return s && s[0] && !strchr(s, '\n') && !strchr(s, '\r'); }

/* The wrapper's single-quoted word: ' becomes '\''. */
static inline void shortcut__quote(FILE *f, const char *s) {
    fputc('\'', f);
    for (; *s; s++) { if (*s == '\'') fputs("'\\''", f); else fputc(*s, f); }
    fputc('\'', f);
}

/* A retro game: title `name`, system id and ROM path as the picker lists them, the picker binary, the
 * system's icon and the fallback icon (either may be missing; the generic one is the last resort).
 * stem_out receives the stem.  0 on success. */
static inline int shortcut_write_retro(const char *dir, const char *name, const char *sysid, const char *file,
                                       const char *picker, const char *icon_sys, const char *icon_fallback,
                                       char *stem_out, size_t stem_cap) {
    if (!shortcut__clean(name) || !shortcut__clean(sysid) || !shortcut__clean(file) || !shortcut__clean(picker)) return -1;
    char seed[900], stem[64], wrap[640], icon[640], text[1500];
    snprintf(seed, sizeof seed, "%s\t%s", sysid, file);
    shortcut_stem(stem, sizeof stem, "retro", seed);
    snprintf(wrap, sizeof wrap, "%s/%s.sh", dir, stem);
    snprintf(icon, sizeof icon, "%s/%s.ppm", dir, stem);
    if (!(icon_sys && shortcut__copy(icon_sys, icon) == 0) &&
        !(icon_fallback && shortcut__copy(icon_fallback, icon) == 0) && shortcut__window_icon(icon) != 0) return -1;
    FILE *f = fopen(wrap, "w");
    if (!f) return -1;
    fputs("#!/bin/sh\nexec ", f);
    shortcut__quote(f, picker);
    fputs(" \"$1\" \"$2\" --play ", f);
    shortcut__quote(f, sysid);
    fputc(' ', f);
    shortcut__quote(f, file);
    fputc('\n', f);
    if (fclose(f) != 0) return -1;
    chmod(wrap, 0755);
    snprintf(text, sizeof text, "name=%s\nexec=%s\nicon=%s\nshortcut=yes\ntarget=%s\n", name, wrap, icon, file);
    if (shortcut__manifest(dir, stem, text) != 0) return -1;
    if (stem_out) snprintf(stem_out, stem_cap, "%s", stem);
    return 0;
}

/* A Wine Cellar game: `src` is the tile's manifest, src_stem its stem, src_dir the folder it was scanned from.  The shortcut
 * runs the same exec and names that manifest as its target (winentries.sh regenerates it under the same stem on every folder
 * open, and removes it with the game), so the shortcut dies with the game. */
static inline int shortcut_write_wine(const char *dir, const AppManifest *src, const char *src_dir, const char *src_stem,
                                      char *stem_out, size_t stem_cap) {
    if (!shortcut__clean(src->name) || !shortcut__clean(src->exec_path) || !shortcut__clean(src_stem) || !shortcut__clean(src_dir)) return -1;
    char seed[400], stem[64], icon[640], text[1900];
    snprintf(seed, sizeof seed, "%s", src->exec_path);
    shortcut_stem(stem, sizeof stem, "wine", seed);
    snprintf(icon, sizeof icon, "%s/%s.ppm", dir, stem);
    if (!(src->icon_path[0] && shortcut__copy(src->icon_path, icon) == 0) && shortcut__window_icon(icon) != 0) return -1;
    const char *am = src->args == ARG_NONE ? "none" : src->args == ARG_FB ? "fb" : src->args == ARG_TOUCH ? "touch" : "fb,touch";
    snprintf(text, sizeof text, "name=%s\nexec=%s\nicon=%s\nargs=%s\n%sshortcut=yes\ntarget=%s/%s.app\n", src->name, src->exec_path, icon, am,
             src->cpu_max ? "cpu=max\n" : "", src_dir, src_stem);
    if (shortcut__manifest(dir, stem, text) != 0) return -1;
    if (stem_out) snprintf(stem_out, stem_cap, "%s", stem);
    return 0;
}

#endif
