/* update_parse.c — see update_parse.h. */
#include "update_parse.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct { const char *name; UpState s; const char *label; int pct; } T[] = {
    { "idle",        UP_IDLE,        "IDLE",        0 },
    { "checking",    UP_CHECKING,    "CHECKING",    10 },
    { "downloading", UP_DOWNLOADING, "DOWNLOADING", 35 },
    { "verifying",   UP_VERIFYING,   "VERIFYING",   55 },
    { "backing-up",  UP_BACKING_UP,  "BACKING UP",  70 },
    { "applying",    UP_APPLYING,    "APPLYING",    85 },
    { "rebooting",   UP_REBOOTING,   "REBOOTING",   100 },
    { "failed",      UP_FAILED,      "FAILED",      0 },
    { "done",        UP_DONE,        "DONE",        100 },
};
#define NT ((int)(sizeof T / sizeof T[0]))

static int yesno(const char *v) {
    if (strcmp(v, "yes") == 0) return 1;
    if (strcmp(v, "no") == 0) return 0;
    return -1;
}

static void clear(UpStatus *out) {
    memset(out, 0, sizeof *out);
    out->state = UP_UNKNOWN;
    out->available = -1;
    out->got = -1;
    out->total = -1;
}

bool up_parse_status(const char *text, UpStatus *out) {
    clear(out);
    if (!text) return false;
    bool have = false;
    const char *p = text;
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        char line[256];
        size_t adv = e ? n + 1 : n;
        if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, p, n);
        line[n] = '\0';
        while (n && line[n - 1] == '\r') line[--n] = '\0';
        p += adv;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *k = line, *v = eq + 1;
        if (strcmp(k, "state") == 0) {
            UpState s = UP_UNKNOWN;
            for (int i = 0; i < NT; i++) if (strcmp(v, T[i].name) == 0) s = T[i].s;
            out->state = s;
            have = (s != UP_UNKNOWN);
        } else if (strcmp(k, "message") == 0) {
            strncpy(out->message, v, UP_MSG_MAX - 1);
            out->message[UP_MSG_MAX - 1] = '\0';
        } else if (strcmp(k, "ts") == 0) {
            out->ts = strtol(v, NULL, 10);
        } else if (strcmp(k, "latest") == 0) {
            strncpy(out->latest, v, UP_LATEST_MAX - 1);
            out->latest[UP_LATEST_MAX - 1] = 0;
        } else if (strcmp(k, "got") == 0) {
            out->got = strtoll(v, NULL, 10);
        } else if (strcmp(k, "total") == 0) {
            out->total = strtoll(v, NULL, 10);
        } else if (strcmp(k, "available") == 0) {
            out->available = yesno(v);
        }
    }
    if (!have) clear(out);
    return have;
}

int up_parse_available(const char *text) {
    if (!text) return -1;
    const char *p = strstr(text, "available=");
    if (!p || (p != text && p[-1] != '\n' && p[-1] != ' ')) return -1;
    p += 10;
    if (strncmp(p, "yes", 3) == 0 && strchr(" \r\n", p[3]) != NULL) return 1;
    if (strncmp(p, "no", 2) == 0 && strchr(" \r\n", p[2]) != NULL) return 0;
    return -1;
}

bool up_state_active(UpState s) { return s >= UP_CHECKING && s <= UP_REBOOTING; }

const char *up_state_label(UpState s) {
    for (int i = 0; i < NT; i++) if (T[i].s == s) return T[i].label;
    return "UNKNOWN";
}

int up_state_percent(UpState s) {
    for (int i = 0; i < NT; i++) if (T[i].s == s) return T[i].pct;
    return 0;
}

int up_download_percent(const UpStatus *st) {
    if (!st || st->got < 0 || st->total <= 0) return -1;
    long long p = st->got * 100 / st->total;
    return p > 100 ? 100 : (int)p;
}

static bool pf_key(const char *line, const char *key, const char **val) {
    size_t n = strlen(key);
    if (strncmp(line, key, n) != 0 || line[n] != '=') return false;
    *val = line + n + 1;
    return true;
}

bool up_parse_preflight(const char *text, UpPreflight *out) {
    if (!out) return false;
    memset(out, 0, sizeof *out);
    out->shadow_ok = -1;
    if (!text) return false;
    bool have = false;
    for (const char *p = text; *p; ) {
        char line[96];
        size_t n = strcspn(p, "\n");
        size_t c = n < sizeof line - 1 ? n : sizeof line - 1;
        memcpy(line, p, c);
        line[c] = '\0';
        if (c && line[c - 1] == '\r') line[c - 1] = '\0';
        p += n;
        if (*p == '\n') p++;
        const char *v;
        if (pf_key(line, "size", &v)) { out->real = strcmp(v, "real") == 0; have = true; }
        else if (pf_key(line, "needed_mb", &v)) { out->needed_mb = strtol(v, NULL, 10); have = true; }
        else if (pf_key(line, "free_mb", &v)) { out->free_mb = strtol(v, NULL, 10); have = true; }
        else if (pf_key(line, "short_mb", &v)) { out->short_mb = strtol(v, NULL, 10); have = true; }
        else if (pf_key(line, "shadow_ok", &v)) { out->shadow_ok = yesno(v); have = true; }
        else if (pf_key(line, "noroll_needed_mb", &v)) { out->noroll_needed_mb = strtol(v, NULL, 10); have = true; }
        else if (pf_key(line, "noroll_short_mb", &v)) { out->noroll_short_mb = strtol(v, NULL, 10); have = true; }
    }
    if (!have) memset(out, 0, sizeof *out), out->shadow_ok = -1;
    return have;
}

UpPlan up_plan(const UpPreflight *p) {
    if (!p) return UP_PLAN_PROCEED;
    if (p->noroll_short_mb > 0) return UP_PLAN_BLOCK;
    if (p->shadow_ok == 0) return UP_PLAN_ASK_NOROLL;
    return UP_PLAN_PROCEED;
}

long up_plan_mb(const UpPreflight *p) {
    if (!p) return 0;
    return p->noroll_short_mb > 0 ? p->noroll_short_mb : p->short_mb;
}

void up_free_msg(char *buf, size_t len, long mb) {
    snprintf(buf, len, "FREE UP %ld MB STORAGE TO UPDATE", mb);
}

const char *up_bootloader_word(bool capable, bool answer_yes) {
    if (!capable) return "none";
    return answer_yes ? "yes" : "no";
}

bool up_apply_fail_text(const char *err, char *out, size_t len) {
    static const char pre[] = "arca-update: ";
    if (!err || !out || len == 0 || strncmp(err, pre, sizeof pre - 1) != 0) return false;
    const char *m = err + sizeof pre - 1;
    size_t n = strcspn(m, "\r\n");
    if ((n >= 15 && strncmp(m, "already running", 15) == 0) || (n >= 6 && strncmp(m, "locked", 6) == 0)) {
        snprintf(out, len, "ALREADY RUNNING");
        return true;
    }
    if (n == 0) return false;
    if (n >= len) n = len - 1;
    memcpy(out, m, n);
    out[n] = '\0';
    return true;
}
