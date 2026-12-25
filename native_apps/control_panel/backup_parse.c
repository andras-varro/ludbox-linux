/* backup_parse.c — see backup_parse.h. */
#include "backup_parse.h"

#include <stdio.h>
#include <string.h>

bool bk_name_ok(const char *s) {
    if (!s || !*s || s[0] == '-' || s[0] == '.') return false;
    for (; *s; s++) {
        char c = *s;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return false;
    }
    return true;
}

/* line starts with kw followed by one space; *rest is what follows. */
static bool keyword(const char *line, const char *kw, const char **rest) {
    size_t n = strlen(kw);
    if (!line || strncmp(line, kw, n) != 0 || line[n] != ' ') return false;
    *rest = line + n + 1;
    return true;
}

static void trim_eol(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ')) s[--n] = '\0';
}

/* One word of *p into out (n bytes); false when empty or too long.  Skips
 * leading spaces, leaves *p after the word. */
static bool word(const char **p, char *out, size_t n) {
    const char *s = *p;
    while (*s == ' ') s++;
    const char *e = s;
    while (*e && *e != ' ' && *e != '\n' && *e != '\r') e++;
    if (e == s || (size_t)(e - s) >= n) return false;
    memcpy(out, s, (size_t)(e - s));
    out[e - s] = '\0';
    *p = e;
    return true;
}

/* "<key>=yes|no" as the next word. */
static bool flag(const char **p, const char *key, bool *out) {
    char w[24];
    if (!word(p, w, sizeof w)) return false;
    size_t k = strlen(key);
    if (strncmp(w, key, k) != 0 || w[k] != '=') return false;
    if (!strcmp(w + k + 1, "yes")) *out = true;
    else if (!strcmp(w + k + 1, "no")) *out = false;
    else return false;
    return true;
}

bool bk_parse_item(const char *line, BkItem *out) {
    const char *p;
    BkItem it;
    memset(&it, 0, sizeof it);
    if (!keyword(line, "item", &p)) return false;
    if (!word(&p, it.id, sizeof it.id) || !bk_name_ok(it.id)) return false;
    if (!flag(&p, "unit", &it.unit) || !flag(&p, "secret", &it.secret) ||
        !flag(&p, "reboot", &it.reboot)) return false;
    /* default=no is optional (the engine prints it only for such items), so a
     * name that begins with some other word is not mistaken for it. */
    const char *q = p;
    char w[24];
    if (word(&q, w, sizeof w) && !strncmp(w, "default=", 8)) {
        bool on;
        if (!flag(&p, "default", &on)) return false;
        it.off_by_default = !on;
    }
    while (*p == ' ') p++;
    strncpy(it.name, p, sizeof it.name - 1);
    trim_eol(it.name);
    if (!it.name[0]) snprintf(it.name, sizeof it.name, "%s", it.id);   /* never an empty row */
    *out = it;
    return true;
}

bool bk_parse_archive(const char *line, char *out, size_t n) {
    const char *p;
    if (!keyword(line, "archive", &p)) return false;
    char w[BK_FILE_MAX];
    if (!word(&p, w, sizeof w) || !bk_name_ok(w) || strlen(w) >= n) return false;
    strcpy(out, w);
    return true;
}

static bool kv(const char **p, const char *key, char *out, size_t n) {
    char w[BK_HOST_MAX + 16];
    if (!word(p, w, sizeof w)) return false;
    size_t k = strlen(key);
    if (strncmp(w, key, k) != 0 || w[k] != '=' || strlen(w + k + 1) >= n) return false;
    strcpy(out, w + k + 1);
    return true;
}

bool bk_parse_info(const char *line, char *host, size_t hn, char *version, size_t vn,
                   char *date, size_t dn) {
    const char *p;
    if (!keyword(line, "info", &p)) return false;
    return kv(&p, "host", host, hn) && kv(&p, "version", version, vn) &&
           kv(&p, "date", date, dn);
}

static bool one_id(const char *line, const char *kw, char *id, size_t n) {
    const char *p;
    char w[BK_ID_MAX];
    if (!keyword(line, kw, &p) || !word(&p, w, sizeof w) || !bk_name_ok(w) || strlen(w) >= n)
        return false;
    strcpy(id, w);
    return true;
}

bool bk_parse_unknown(const char *line, char *id, size_t n)  { return one_id(line, "unknown", id, n); }
bool bk_parse_imported(const char *line, char *id, size_t n) { return one_id(line, "imported", id, n); }

bool bk_parse_done(const char *line, bool *reboot) {
    const char *p;
    if (!keyword(line, "done", &p)) return false;
    return flag(&p, "reboot", reboot);
}

bool bk_parse_files(const char *line, int *copied, int *skipped) {
    int c, u, s;
    if (sscanf(line, "files copied=%d unchanged=%d skipped=%d", &c, &u, &s) != 3) return false;
    *copied = c;
    *skipped = s;
    return true;
}

bool bk_last_error(const char *out, char *msg, size_t n) {
    const char *found = NULL;
    for (const char *l = out; l && *l; ) {
        if (!strncmp(l, "error ", 6)) found = l + 6;
        const char *nl = strchr(l, '\n');
        l = nl ? nl + 1 : NULL;
    }
    if (!found || n == 0) return false;
    size_t i = 0;
    while (found[i] && found[i] != '\n' && found[i] != '\r' && i < n - 1) { msg[i] = found[i]; i++; }
    msg[i] = '\0';
    return true;
}

bool bk_start_marked(const BkItem *it, bool foreign, bool exporting) {
    if (it->secret) return false;
    if (it->unit && foreign) return false;
    if (it->off_by_default && exporting) return false;
    return true;
}

bool bk_parse_note(const char *line, char *id, size_t idn, char *note, size_t nn) {
    const char *p;
    char i[BK_ID_MAX];
    if (!nn || !keyword(line, "note", &p)) return false;
    if (!word(&p, i, sizeof i) || !bk_name_ok(i) || strlen(i) >= idn) return false;
    while (*p == ' ') p++;
    char t[BK_NOTE_MAX];
    strncpy(t, p, sizeof t - 1);
    t[sizeof t - 1] = '\0';
    trim_eol(t);
    if (!t[0]) return false;
    strcpy(id, i);
    strncpy(note, t, nn - 1);
    note[nn - 1] = '\0';
    return true;
}

bool bk_parse_system(const char *line, char *id, size_t n) {
    const char *p;
    if (!keyword(line, "system", &p)) return false;
    char w[BK_ID_MAX];
    if (!word(&p, w, sizeof w) || !bk_name_ok(w) || !strcmp(w, "skipped") || strlen(w) >= n) return false;
    strcpy(id, w);
    return true;
}

bool bk_parse_system_files(const char *line) {
    const char *p;
    char w[BK_ID_MAX];
    if (!keyword(line, "system", &p) || !word(&p, w, sizeof w) || strcmp(w, "skipped") == 0) return false;
    return word(&p, w, sizeof w) && strcmp(w, "files") == 0;
}

/* Reads up to max further ids from p; returns the count, or -1 when a word is bad or there are more. */
static int id_words(const char *p, char ids[][BK_ID_MAX], int max) {
    int k = 0;
    char w[BK_ID_MAX];
    for (;;) {
        const char *q = p;
        while (*q == ' ') q++;
        if (!*q || *q == '\n' || *q == '\r') return k;
        if (!word(&p, w, sizeof w) || !bk_name_ok(w) || k >= max) return -1;
        if (ids) strcpy(ids[k], w);
        k++;
    }
}

int bk_parse_systemtar(const char *line, char *file, size_t fn, char ids[][BK_ID_MAX]) {
    const char *p;
    if (!keyword(line, "systemtar", &p)) return 0;
    char w[BK_FILE_MAX + 64];
    if (!word(&p, w, sizeof w) || w[0] != '/' || strlen(w) >= fn) return 0;
    for (const char *s = w; (s = strstr(s, "..")); s += 2)
        if ((s == w || s[-1] == '/') && (s[2] == '\0' || s[2] == '/')) return 0;
    int k = id_words(p, ids, BK_SYS_IDS);
    if (k <= 0) return 0;
    strcpy(file, w);
    return k;
}

int bk_parse_system_skipped(const char *line) {
    const char *p;
    if (!keyword(line, "system", &p)) return 0;
    char w[BK_ID_MAX];
    if (!word(&p, w, sizeof w) || strcmp(w, "skipped")) return 0;
    int k = id_words(p, NULL, 1 << 20);
    return k > 0 ? k : 0;
}

BkTick bk_tick_auth(const BkItem *it, bool marking, bool authed, bool root_set) {
    if (!marking || !it->secret || authed) return BK_TICK_FREE;
    return root_set ? BK_TICK_ASK : BK_TICK_NO_ROOT;
}
