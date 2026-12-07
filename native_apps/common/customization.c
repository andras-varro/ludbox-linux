/*
 * customization.c — see customization.h.
 */
#include "customization.h"
#include "product.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CONF_MAX 8192            /* a file of a few keys; a larger one is refused for rewrite */

/* The file at path into buf (NUL-terminated).  Returns its length; 0 for a
 * missing file; -1 for any other failure or a file that does not fit. */
static int slurp(const char *path, char *buf, size_t cap) {
    FILE *f = path ? fopen(path, "rb") : NULL;
    if (!f) return (path && errno == ENOENT) ? 0 : -1;
    size_t n = fread(buf, 1, cap - 1, f);
    int over = fgetc(f) != EOF;
    int err = ferror(f);
    fclose(f);
    if (err || over) return -1;
    buf[n] = '\0';
    return (int)n;
}

static int has_ctl(const char *s) {
    for (; *s; s++)
        if ((unsigned char)*s < 0x20 || (unsigned char)*s == 0x7f) return 1;
    return 0;
}

/* Does the line at p (ending at e, exclusive) start exactly with "key="? */
static int line_is_key(const char *p, const char *e, const char *key) {
    size_t kl = strlen(key);
    return (size_t)(e - p) > kl && strncmp(p, key, kl) == 0 && p[kl] == '=';
}

/* The value text of one line into out: after '=', trailing blanks / CR removed,
 * leading blanks removed, one pair of matching quotes stripped, blanks inside
 * the quotes trimmed again.  Returns the length (may be 0). */
static size_t line_value(const char *p, const char *e, const char *key, char *out, size_t cap) {
    p += strlen(key) + 1;
    while (e > p && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) e--;
    while (p < e && (*p == ' ' || *p == '\t')) p++;
    if (e - p >= 2 && (*p == '"' || *p == '\'') && e[-1] == *p) { p++; e--; }
    while (e > p && (e[-1] == ' ' || e[-1] == '\t')) e--;
    while (p < e && (*p == ' ' || *p == '\t')) p++;
    size_t n = (size_t)(e - p);
    if (n > cap - 1) n = cap - 1;
    memcpy(out, p, n);
    out[n] = '\0';
    return n;
}

/* The first line for `key`: its usable value into out.  1 when there is one. */
static int read_key(const char *path, const char *key, char *out, size_t cap) {
    static char buf[CONF_MAX];
    int len = slurp(path, buf, sizeof(buf));
    if (len <= 0) return 0;
    const char *p = buf;
    while (*p) {
        const char *e = strchr(p, '\n');
        const char *next = e ? e + 1 : p + strlen(p);
        if (!e) e = p + strlen(p);
        if (line_is_key(p, e, key)) {
            size_t n = line_value(p, e, key, out, cap);
            return n > 0 && !has_ctl(out);          /* the first line decides */
        }
        p = next;
    }
    return 0;
}

const char *customization_launcher_title_from(const char *path) {
    static char title[CUSTOM_TITLE_MAX + 1];
    char v[CUSTOM_TITLE_MAX + 1];

    if (read_key(path, CUSTOM_KEY_TITLE, v, sizeof(v)))
        snprintf(title, sizeof(title), "%s", v);
    else
        snprintf(title, sizeof(title), "%.*s", CUSTOM_TITLE_MAX, product_name());
    return title;
}

const char *customization_launcher_title(void) {
    return customization_launcher_title_from(CUSTOM_CONF_PATH);
}

int customization_title_is_set_in(const char *path) {
    char v[CUSTOM_TITLE_MAX + 1];
    return read_key(path, CUSTOM_KEY_TITLE, v, sizeof(v));
}

static int key_ok(const char *k) {
    if (!k || !*k) return 0;
    for (; *k; k++)
        if (*k == '=' || *k == ' ' || *k == '\t' || (unsigned char)*k < 0x20 || (unsigned char)*k == 0x7f)
            return 0;
    return 1;
}

static int mkparent(const char *path) {
    char dir[256];
    snprintf(dir, sizeof(dir), "%s", path);
    char *s = strrchr(dir, '/');
    if (!s || s == dir) return 0;
    *s = '\0';
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) return -1;
    return 0;
}

int customization_write_key_in(const char *path, const char *key, const char *value) {
    static char in[CONF_MAX], out[CONF_MAX + 512];
    if (!path || !key_ok(key)) return CUSTOM_ERR_CHARS;
    if (value && (has_ctl(value) || strchr(value, '\n'))) return CUSTOM_ERR_CHARS;
    if (value && strlen(key) + strlen(value) + 2 > 512) return CUSTOM_ERR_LONG;

    int len = slurp(path, in, sizeof(in));
    if (len < 0) return CUSTOM_ERR_IO;

    size_t o = 0;
    int placed = 0;
    const char *p = in;
    while (*p) {
        const char *e = strchr(p, '\n');
        const char *next = e ? e + 1 : p + strlen(p);
        if (!e) e = p + strlen(p);
        int mine = line_is_key(p, e, key);
        if (mine && (placed || !value)) { p = next; continue; }     /* a repeat, or removal */
        if (mine) {
            o += (size_t)snprintf(out + o, sizeof(out) - o, "%s=%s\n", key, value);
            placed = 1;
        } else {
            size_t n = (size_t)(e - p);
            memcpy(out + o, p, n);
            o += n;
            out[o++] = '\n';                  /* also ends an unterminated last line */
        }
        p = next;
    }
    if (value && !placed) o += (size_t)snprintf(out + o, sizeof(out) - o, "%s=%s\n", key, value);

    if (mkparent(path) != 0) return CUSTOM_ERR_IO;
    char tmp[300];
    snprintf(tmp, sizeof(tmp), "%s.tmp%d", path, (int)getpid());
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return CUSTOM_ERR_IO;
    size_t done = 0;
    while (done < o) {
        ssize_t w = write(fd, out + done, o - done);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) { close(fd); unlink(tmp); return CUSTOM_ERR_IO; }
        done += (size_t)w;
    }
    if (fsync(fd) != 0 || close(fd) != 0 || rename(tmp, path) != 0) { unlink(tmp); return CUSTOM_ERR_IO; }
    return CUSTOM_OK;
}

int customization_set_title_in(const char *path, const char *value) {
    char v[CUSTOM_TITLE_MAX + 2];
    const char *s = value ? value : "";
    const char *e = s + strlen(s);
    while (e > s && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) e--;
    while (s < e && (*s == ' ' || *s == '\t')) s++;
    size_t n = (size_t)(e - s);
    if (n > CUSTOM_TITLE_MAX) return CUSTOM_ERR_LONG;
    memcpy(v, s, n);
    v[n] = '\0';
    if (has_ctl(v)) return CUSTOM_ERR_CHARS;
    return customization_write_key_in(path, CUSTOM_KEY_TITLE, n ? v : NULL);
}

int customization_set_title(const char *value) {
    return customization_set_title_in(CUSTOM_CONF_PATH, value);
}

int customization_clear_title_in(const char *path) {
    return customization_write_key_in(path, CUSTOM_KEY_TITLE, NULL);
}

int customization_clear_title(void) {
    return customization_clear_title_in(CUSTOM_CONF_PATH);
}
