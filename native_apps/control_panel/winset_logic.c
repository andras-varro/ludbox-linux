/* winset_logic.c — see winset_logic.h. */
#include "winset_logic.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char *const screens[WS_SCREEN_COUNT] = { "AUTO", "640x480", "800x600", "1024x768", "1280x768", "FULL SCREEN" };
/* What <stem>.size holds (windows_apps/win.sh reads it): the size, or "full" for the unit's own size. */
static const char *const screen_tok[WS_SCREEN_COUNT] = { "", "640x480", "800x600", "1024x768", "1280x768", "full" };

bool ws_stem_valid(const char *s) {
    if (!s || !*s) return false;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '-')) return false;
    return true;
}

const char *ws_screen_label(int i) { return i >= 0 && i < WS_SCREEN_COUNT ? screens[i] : NULL; }

bool ws_screen_text(int i, char *out, size_t n) {
    if (i < 1 || i >= WS_SCREEN_COUNT) return false;
    return (size_t)snprintf(out, n, "%s\n", screen_tok[i]) < n;
}

int ws_screen_parse(const char *text) {
    if (!text) return 0;
    for (int i = 1; i < WS_SCREEN_COUNT; i++) {
        size_t l = strlen(screen_tok[i]);
        if (!strncmp(text, screen_tok[i], l) && (text[l] == '\0' || (text[l] == '\n' && text[l + 1] == '\0'))) return i;
    }
    return 0;
}

/* One line (no newline) as winwatch reads it: `key=value`, key and value trimmed, a line
 * whose first non-blank character is '#' is a comment.  True when it is a pad_mouse line;
 * *val is 0 or 1 for a valid value, -1 for a bad one (winwatch ignores that line). */
static bool pad_line(const char *line, size_t n, int *val) {
    char b[96];
    if (n >= sizeof b) return false;               /* winwatch skips a line this long */
    memcpy(b, line, n);
    b[n] = 0;
    char *eq = strchr(b, '=');
    if (!eq || b[strspn(b, " \t")] == '#') return false;
    *eq = 0;
    char *k = b + strspn(b, " \t");
    char *ke = k + strlen(k);
    while (ke > k && strchr(" \t\r", ke[-1])) *--ke = 0;
    for (char *p = k; *p; p++) *p = (char)tolower((unsigned char)*p);
    if (strcmp(k, "pad_mouse")) return false;
    char *v = eq + 1 + strspn(eq + 1, " \t");
    char *ve = v + strlen(v);
    while (ve > v && strchr(" \t\r", ve[-1])) *--ve = 0;
    *val = !strcmp(v, "0") ? 0 : !strcmp(v, "1") ? 1 : -1;
    return true;
}

bool ws_pad_mouse(const char *text) {
    bool on = true;
    while (text && *text) {
        size_t n = strcspn(text, "\n");
        int v;
        if (pad_line(text, n, &v) && v >= 0) on = v == 1;
        text += n + (text[n] == '\n');
    }
    return on;
}

bool ws_pad_set(const char *text, bool on, char *out, size_t n) {
    size_t o = 0;
    bool other = false;
    while (text && *text) {
        size_t l = strcspn(text, "\n");
        int v;
        if (!pad_line(text, l, &v)) {
            if (o + l + 1 >= n) return false;
            memcpy(out + o, text, l);
            o += l;
            out[o++] = '\n';
            other = true;
        }
        text += l + (text[l] == '\n');
    }
    out[o] = 0;
    if (on && !other) return n > 0;                 /* the default, and nothing else to keep */
    int w = snprintf(out + o, n - o, "pad_mouse=%d\n", on ? 1 : 0);
    return w > 0 && (size_t)w < n - o;
}

bool ws_path(const char *dir, const char *stem, const char *ext, char *out, size_t n) {
    if (!dir || !ws_stem_valid(stem)) return false;
    int w = snprintf(out, n, "%s/%s.%s", dir, stem, ext);
    return w > 0 && (size_t)w < n;
}

static bool slurp(const char *path, char *buf, size_t n) {
    FILE *f = fopen(path, "r");
    if (!f) return false;
    size_t r = fread(buf, 1, n - 1, f);
    buf[r] = 0;
    fclose(f);
    return true;
}

/* Temp file + rename, so a power cut leaves the old file or the new one. */
static bool write_file(const char *path, const char *text) {
    char tmp[600];
    if ((size_t)snprintf(tmp, sizeof tmp, "%s.tmp", path) >= sizeof tmp) return false;
    FILE *f = fopen(tmp, "w");
    if (!f) return false;
    bool ok = fputs(text, f) >= 0;
    ok = fclose(f) == 0 && ok;
    if (!ok || rename(tmp, path) != 0) { unlink(tmp); return false; }
    return true;
}

int ws_read_screen(const char *dir, const char *stem) {
    char p[512], b[64];
    if (!ws_path(dir, stem, "size", p, sizeof p) || !slurp(p, b, sizeof b)) return 0;
    int c = ws_screen_parse(b);
    if (c) return c;
    const char *s = b;                               /* a valid size the list lacks: no row (-1) */
    int d1 = 0, d2 = 0;
    while (*s >= '0' && *s <= '9') s++, d1++;
    if (!d1 || *s++ != 'x') return 0;
    while (*s >= '0' && *s <= '9') s++, d2++;
    return d2 && (!*s || !strcmp(s, "\n")) ? -1 : 0;
}

bool ws_write_screen(const char *dir, const char *stem, int choice) {
    char p[512], t[32];
    if (choice < 0 || choice >= WS_SCREEN_COUNT || !ws_path(dir, stem, "size", p, sizeof p)) return false;
    if (choice == 0) return unlink(p) == 0 || access(p, F_OK) != 0;
    return ws_screen_text(choice, t, sizeof t) && write_file(p, t);
}

bool ws_read_pad(const char *dir, const char *stem) {
    char p[512], b[4096];
    if (!ws_path(dir, stem, "pad", p, sizeof p) || !slurp(p, b, sizeof b)) return true;
    return ws_pad_mouse(b);
}

bool ws_write_pad(const char *dir, const char *stem, bool on) {
    char p[512], b[4096] = "", o[4200];
    if (!ws_path(dir, stem, "pad", p, sizeof p)) return false;
    (void)slurp(p, b, sizeof b);
    if (!ws_pad_set(b, on, o, sizeof o)) return false;
    if (!o[0]) return unlink(p) == 0 || access(p, F_OK) != 0;
    return write_file(p, o);
}

static const char *const ver_tok[WS_VER_COUNT] = { NULL, "win95", "win98", "winme", "win2k", "winxp", "win7", "win10" };
static const char *const ver_lab[WS_VER_COUNT] = { NULL, "95", "98", "ME", "2000", "XP", "7", "10" };

const char *ws_ver_label(int i) { return i >= 1 && i < WS_VER_COUNT ? ver_lab[i] : NULL; }
const char *ws_ver_token(int i) { return i >= 1 && i < WS_VER_COUNT ? ver_tok[i] : NULL; }

int ws_ver_parse(const char *text) {
    if (!text) return 0;
    for (int i = 1; i < WS_VER_COUNT; i++) {
        size_t l = strlen(ver_tok[i]);
        if (!strncmp(text, ver_tok[i], l) && (text[l] == '\0' || (text[l] == '\n' && text[l + 1] == '\0'))) return i;
    }
    return 0;
}

void ws_common_label(const char *reg, char *out, size_t n) {
    char val[24] = "";
    bool in = false;
    while (reg && *reg) {
        size_t l = strcspn(reg, "\n");
        if (*reg == '[') in = !strncmp(reg, "[Software\\\\Wine] ", 17);
        else if (in && l > 12 && !strncmp(reg, "\"Version\"=\"", 11) && reg[l - 1] == '"' && l - 12 < sizeof val) {
            memcpy(val, reg + 11, l - 12);
            val[l - 12] = 0;
        }
        reg += l + (reg[l] == '\n');
    }
    int i = ws_ver_parse(val);
    if (!*val) i = WS_VER_COUNT - 1;
    if (i) { snprintf(out, n, "%s", ver_lab[i]); return; }
    snprintf(out, n, "%s", val);
    for (char *p = out; *p; p++) *p = (char)toupper((unsigned char)*p);
}

bool ws_common_label_file(const char *path, char *out, size_t n) {
    static char b[65536];                            /* a prefix's user.reg is tens of KB */
    if (!slurp(path, b, sizeof b)) return false;
    ws_common_label(b, out, n);
    return true;
}

int ws_read_ver(const char *dir, const char *stem) {
    char p[512], b[32];
    if (!ws_path(dir, stem, "winver", p, sizeof p) || !slurp(p, b, sizeof b)) return 0;
    return ws_ver_parse(b);
}

bool ws_write_ver(const char *dir, const char *stem, int choice) {
    char p[512], t[32];
    if (choice < 0 || choice >= WS_VER_COUNT || !ws_path(dir, stem, "winver", p, sizeof p)) return false;
    if (choice == 0) return unlink(p) == 0 || access(p, F_OK) != 0;
    snprintf(t, sizeof t, "%s\n", ver_tok[choice]);
    return write_file(p, t);
}

/* <stem>.audio: FAST SOUND MIXING.  On = the one line winsession.sh looks for; anything else is off. */
bool ws_read_audio(const char *dir, const char *stem) {
    char p[512], b[64];
    if (!ws_path(dir, stem, "audio", p, sizeof p) || !slurp(p, b, sizeof b)) return false;
    return !strcmp(b, "resampler=linear\n");
}

bool ws_write_audio(const char *dir, const char *stem, bool on) {
    char p[512];
    if (!ws_path(dir, stem, "audio", p, sizeof p)) return false;
    if (!on) return unlink(p) == 0 || access(p, F_OK) != 0;
    return write_file(p, "resampler=linear\n");
}
