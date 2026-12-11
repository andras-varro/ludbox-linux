/* wifi_logic.c — pure Wi-Fi helpers; see wifi_logic.h.  libc only. */
#include "wifi_logic.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int wifi_ssid_unescape(const char *src, size_t n, char *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; i < n; ) {
        char c = src[i];
        if (c == '\\' && n - i >= 4 && src[i + 1] == 'x' &&
            hexval(src[i + 2]) >= 0 && hexval(src[i + 3]) >= 0) {
            c = (char)(hexval(src[i + 2]) * 16 + hexval(src[i + 3]));
            i += 4;
        } else {
            i++;
        }
        if (o >= cap) return -1;
        out[o++] = c;
    }
    return (int)o;
}

int wifi_ssid_hex(const char *ssid, size_t len, char *out, size_t cap)
{
    static const char dig[] = "0123456789abcdef";
    if (len == 0 || len > WIFI_SSID_MAX || cap < len * 2 + 1) return -1;
    for (size_t i = 0; i < len; i++) {
        unsigned char b = (unsigned char)ssid[i];
        out[2 * i] = dig[b >> 4];
        out[2 * i + 1] = dig[b & 15];
    }
    out[len * 2] = 0;
    return 0;
}

int wifi_psk_valid(const char *pw)
{
    if (!pw) return 0;
    size_t n = strlen(pw);
    if (n < WIFI_PSK_MIN || n > WIFI_PSK_MAX) return 0;
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)pw[i] < 0x20 || (unsigned char)pw[i] > 0x7e) return 0;
    return 1;
}

int wifi_psk_quote(const char *pw, char *out, size_t cap)
{
    if (!wifi_psk_valid(pw)) return -1;
    size_t n = strlen(pw);
    if (cap < n + 3) return -1;
    out[0] = '"';
    memcpy(out + 1, pw, n);
    out[n + 1] = '"';
    out[n + 2] = 0;
    return 0;
}

int wifi_signal_bars(int dbm)
{
    if (dbm >= -55) return 4;
    if (dbm >= -67) return 3;
    if (dbm >= -77) return 2;
    if (dbm >= -85) return 1;
    return 0;
}

static WifiSec classify(const char *flags)
{
    int psk = strstr(flags, "PSK") != NULL;
    int sae = strstr(flags, "SAE") != NULL;
    if (strstr(flags, "EAP") != NULL) return WIFI_SEC_EAP;
    if (psk) return WIFI_SEC_PSK;           /* PSK, alone or mixed with SAE */
    if (sae) return WIFI_SEC_SAE;
    if (strstr(flags, "WEP") != NULL) return WIFI_SEC_WEP;
    if (strstr(flags, "WPA") != NULL || strstr(flags, "RSN") != NULL ||
        strstr(flags, "OWE") != NULL)
        return WIFI_SEC_OTHER;
    return WIFI_SEC_OPEN;
}

int wifi_parse_scan(const char *text, WifiNet *out, int max)
{
    int cnt = 0;
    if (!text || !out || max <= 0) return 0;
    const char *p = text;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t ll = eol ? (size_t)(eol - p) : strlen(p);
        const char *next = eol ? eol + 1 : p + ll;
        if (ll && p[ll - 1] == '\r') ll--;

        /* split into exactly five tab-separated fields (the header has none) */
        const char *f[5];
        size_t fl[5];
        int nf = 0, bad = 0;
        const char *s = p, *end = p + ll;
        for (;;) {
            const char *t = memchr(s, '\t', (size_t)(end - s));
            if (nf >= 5) { bad = 1; break; }
            f[nf] = s;
            fl[nf] = (size_t)((t ? t : end) - s);
            nf++;
            if (!t) break;
            s = t + 1;
        }
        p = next;
        if (bad || nf != 5 || fl[4] == 0) continue;

        char num[16], flags[128];
        size_t k = fl[2] < sizeof num - 1 ? fl[2] : sizeof num - 1;
        memcpy(num, f[2], k); num[k] = 0;
        k = fl[3] < sizeof flags - 1 ? fl[3] : sizeof flags - 1;
        memcpy(flags, f[3], k); flags[k] = 0;

        WifiNet n;
        int len = wifi_ssid_unescape(f[4], fl[4], n.ssid, WIFI_SSID_MAX);
        if (len <= 0) continue;
        n.ssid[len] = 0;
        n.signal_dbm = atoi(num);
        n.sec = classify(flags);

        int dup = -1;
        for (int i = 0; i < cnt; i++)
            if (strcmp(out[i].ssid, n.ssid) == 0) { dup = i; break; }
        if (dup >= 0) {
            if (n.signal_dbm > out[dup].signal_dbm) out[dup] = n;
        } else if (cnt < max) {
            out[cnt++] = n;
        } else {
            int w = 0;                      /* weakest kept entry */
            for (int i = 1; i < cnt; i++)
                if (out[i].signal_dbm < out[w].signal_dbm) w = i;
            if (n.signal_dbm > out[w].signal_dbm) out[w] = n;
        }
    }
    /* insertion sort, strongest first (stable) */
    for (int i = 1; i < cnt; i++) {
        WifiNet t = out[i];
        int j = i - 1;
        while (j >= 0 && out[j].signal_dbm < t.signal_dbm) { out[j + 1] = out[j]; j--; }
        out[j + 1] = t;
    }
    return cnt;
}

void wifi_parse_status(const char *text, WifiStatus *out)
{
    out->state = WIFI_ST_UNKNOWN;
    out->ssid[0] = 0;
    out->ip[0] = 0;
    if (!text) return;
    const char *p = text;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t ll = eol ? (size_t)(eol - p) : strlen(p);
        const char *next = eol ? eol + 1 : p + ll;
        if (ll && p[ll - 1] == '\r') ll--;
        if (ll > 10 && strncmp(p, "wpa_state=", 10) == 0) {
            char v[24];
            size_t k = ll - 10 < sizeof v - 1 ? ll - 10 : sizeof v - 1;
            memcpy(v, p + 10, k); v[k] = 0;
            if (!strcmp(v, "COMPLETED")) out->state = WIFI_ST_COMPLETED;
            else if (!strcmp(v, "DISCONNECTED")) out->state = WIFI_ST_DISCONNECTED;
            else if (!strcmp(v, "INACTIVE") || !strcmp(v, "INTERFACE_DISABLED"))
                out->state = WIFI_ST_INACTIVE;
            else if (!strcmp(v, "SCANNING")) out->state = WIFI_ST_SCANNING;
            else if (!strcmp(v, "AUTHENTICATING") || !strcmp(v, "ASSOCIATING"))
                out->state = WIFI_ST_ASSOCIATING;
            else if (!strcmp(v, "ASSOCIATED")) out->state = WIFI_ST_ASSOCIATED;
            else if (!strcmp(v, "4WAY_HANDSHAKE") || !strcmp(v, "GROUP_HANDSHAKE"))
                out->state = WIFI_ST_HANDSHAKE;
        } else if (ll > 5 && strncmp(p, "ssid=", 5) == 0) {
            int n = wifi_ssid_unescape(p + 5, ll - 5, out->ssid, WIFI_SSID_MAX);
            out->ssid[n > 0 ? n : 0] = 0;
        } else if (ll > 11 && strncmp(p, "ip_address=", 11) == 0) {
            size_t k = ll - 11 < sizeof out->ip - 1 ? ll - 11 : sizeof out->ip - 1;
            memcpy(out->ip, p + 11, k); out->ip[k] = 0;
        }
        p = next;
    }
}

int wifi_country_from_zone(const char *zone_tab, const char *tz, char out[3])
{
    strcpy(out, "00");
    if (!zone_tab || !tz || !*tz || !strcmp(tz, "UTC") || !strncmp(tz, "Etc/", 4))
        return -1;
    size_t tl = strlen(tz);
    const char *p = zone_tab;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t ll = eol ? (size_t)(eol - p) : strlen(p);
        const char *line = p;
        p = eol ? eol + 1 : p + ll;
        if (ll && line[ll - 1] == '\r') ll--;
        if (!ll || line[0] == '#') continue;
        const char *t1 = memchr(line, '\t', ll);
        if (!t1) continue;
        const char *t2 = memchr(t1 + 1, '\t', ll - (size_t)(t1 + 1 - line));
        if (!t2) continue;
        const char *z = t2 + 1;
        size_t zl = ll - (size_t)(z - line);
        const char *t3 = memchr(z, '\t', zl);
        if (t3) zl = (size_t)(t3 - z);
        if (zl != tl || memcmp(z, tz, tl) != 0) continue;
        if (t1 - line != 2 || line[0] < 'A' || line[0] > 'Z' ||
            line[1] < 'A' || line[1] > 'Z')
            return -1;
        out[0] = line[0]; out[1] = line[1]; out[2] = 0;
        return 0;
    }
    return -1;
}

int wifi_read_timezone(const char *path, char *out, size_t cap)
{
    FILE *f = fopen(path, "r");
    char line[256];
    if (!f) return -1;
    char *r = fgets(line, sizeof line, f);
    fclose(f);
    if (!r) return -1;
    char *s = line;
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) n--;
    if (n == 0 || n >= cap) return -1;
    memcpy(out, s, n);
    out[n] = 0;
    return 0;
}

void wifi_country_for_files(const char *tzfile, const char *zonetab, char out[3])
{
    strcpy(out, "00");
    char tz[128];
    if (wifi_read_timezone(tzfile, tz, sizeof tz) != 0) return;
    FILE *f = fopen(zonetab, "r");
    if (!f) return;
    size_t cap = 1 << 16, len = 0;
    char *buf = malloc(cap + 1);
    if (!buf) { fclose(f); return; }
    size_t r;
    while ((r = fread(buf + len, 1, cap - len, f)) > 0) {
        len += r;
        if (len == cap) {
            char *nb;
            if (cap >= (1u << 22) || !(nb = realloc(buf, cap * 2 + 1))) break;
            buf = nb;
            cap *= 2;
        }
    }
    fclose(f);
    buf[len] = 0;
    wifi_country_from_zone(buf, tz, out);
    free(buf);
}

int wifi_find_iface(const char *sysdir, char *out, size_t cap)
{
    DIR *d = opendir(sysdir);
    char best[64] = "";
    struct dirent *e;
    if (!d) return 0;
    while ((e = readdir(d)) != NULL) {
        char path[512];
        struct stat st;
        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof best) continue;
        snprintf(path, sizeof path, "%s/%s/wireless", sysdir, e->d_name);
        if (stat(path, &st) != 0) continue;
        if (!best[0] || strcmp(e->d_name, best) < 0) strcpy(best, e->d_name);
    }
    closedir(d);
    if (!best[0] || strlen(best) >= cap) return 0;
    strcpy(out, best);
    return 1;
}

/* A row: " wlan0: 0000   58.  -52.  -256 ..." (status, link, level, noise). */
int wifi_parse_proc_wireless(const char *text, const char *iface, int *dbm)
{
    size_t n = strlen(iface);
    for (const char *p = text; p && *p; ) {
        const char *nl = strchr(p, '\n');
        while (*p == ' ') p++;
        if (strncmp(p, iface, n) == 0 && p[n] == ':') {
            char *e;
            p += n + 1;
            strtol(p, &e, 16);
            if (e == p) return -1;
            p = e;
            strtol(p, &e, 10);
            if (e == p) return -1;
            p = *e == '.' ? e + 1 : e;
            long lv = strtol(p, &e, 10);
            if (e == p || lv >= 0) return -1;
            *dbm = (int)lv;
            return 0;
        }
        p = nl ? nl + 1 : NULL;
    }
    return -1;
}

/* ── Page helpers ───────────────────────────────────────────────────────── */

int wifi_parse_networks(const char *text, WifiSaved *out, int max)
{
    int n = 0;
    const char *p = text;
    int first = 1;
    while (*p && n < max) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        const char *next = e ? e + 1 : p + len;
        if (first) { first = 0; p = next; continue; }     /* the header line */
        char line[512];
        if (len >= sizeof line) len = sizeof line - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        p = next;
        char *f[4];
        int nf = 0;
        char *q = line;
        while (nf < 4) {
            f[nf++] = q;
            q = strchr(q, '\t');
            if (!q) break;
            *q++ = '\0';
        }
        if (nf < 2) continue;
        char *end;
        long id = strtol(f[0], &end, 10);
        if (end == f[0] || *end || id < 0) continue;
        WifiSaved *s = &out[n];
        s->id = (int)id;
        int o = wifi_ssid_unescape(f[1], strlen(f[1]), s->ssid, WIFI_SSID_MAX);
        if (o < 0) continue;
        s->ssid[o] = '\0';
        s->current = nf >= 4 && strstr(f[3], "[CURRENT]") != NULL;
        n++;
    }
    return n;
}

int wifi_sec_supported(WifiSec sec)
{
    return sec == WIFI_SEC_OPEN || sec == WIFI_SEC_PSK || sec == WIFI_SEC_SAE;
}

const char *wifi_key_mgmt(WifiSec sec)
{
    switch (sec) {
    case WIFI_SEC_OPEN: return "NONE";
    case WIFI_SEC_PSK:  return "WPA-PSK WPA-PSK-SHA256 SAE";
    case WIFI_SEC_SAE:  return "SAE";
    default:            return NULL;
    }
}

int wifi_ieee80211w(WifiSec sec)
{
    switch (sec) {
    case WIFI_SEC_OPEN: return 0;
    case WIFI_SEC_PSK:  return 1;
    case WIFI_SEC_SAE:  return 2;
    default:            return -1;
    }
}

void wifi_row_detail(const WifiNet *n, int connected, int saved, char *out, size_t cap)
{
    const char *tag = connected ? "CONNECTED"
                    : !wifi_sec_supported(n->sec) ? "UNSUPPORTED"
                    : saved ? "SAVED"
                    : n->sec == WIFI_SEC_OPEN ? "OPEN" : "";
    snprintf(out, cap, "%s%s%d/4", tag, tag[0] ? " " : "", wifi_signal_bars(n->signal_dbm));
}

WifiEvent wifi_event_kind(const char *ev)
{
    if (!strncmp(ev, "CTRL-EVENT-SCAN-RESULTS", 23)) return WIFI_EV_SCAN_RESULTS;
    if (!strncmp(ev, "CTRL-EVENT-CONNECTED", 20)) return WIFI_EV_CONNECTED;
    if (!strncmp(ev, "CTRL-EVENT-SSID-TEMP-DISABLED", 29) && strstr(ev, "reason=WRONG_KEY"))
        return WIFI_EV_WRONG_KEY;
    if (!strncmp(ev, "CTRL-EVENT-DISCONNECTED", 23)) return WIFI_EV_DISCONNECTED;
    return WIFI_EV_OTHER;
}
