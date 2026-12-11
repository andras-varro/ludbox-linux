/* wifi_logic.h — pure Wi-Fi helpers for the Control Panel's Wi-Fi page and for
 * wifi_country (the boot script's country reader).  libc only, no I/O except
 * the explicitly file-reading helpers at the bottom.
 *
 * Parses wpa_supplicant's ctrl-socket replies (SCAN_RESULTS, STATUS), decides
 * the security class of a scanned network, validates and encodes what the
 * config writer and the SET_NETWORK commands need, and maps an /etc/timezone
 * name to an ISO 3166 country code through zone.tab.
 *
 * Host test: tests/wifi_logic_test.c.
 */
#ifndef WIFI_LOGIC_H
#define WIFI_LOGIC_H

#include <stddef.h>

#define WIFI_SSID_MAX 32   /* 802.11 SSIDs are at most 32 octets */
#define WIFI_PSK_MIN 8
#define WIFI_PSK_MAX 63

typedef enum {
    WIFI_SEC_OPEN,
    WIFI_SEC_PSK,      /* WPA/WPA2-PSK, possibly mixed with SAE (transition) */
    WIFI_SEC_SAE,      /* WPA3-SAE only */
    WIFI_SEC_WEP,      /* unsupported in v1 */
    WIFI_SEC_EAP,      /* 802.1X, unsupported in v1 */
    WIFI_SEC_OTHER     /* a WPA/RSN flag set we do not recognise */
} WifiSec;

typedef struct {
    char ssid[WIFI_SSID_MAX + 1];  /* decoded octets, NUL-terminated, never empty */
    int signal_dbm;
    WifiSec sec;
} WifiNet;

typedef enum {
    WIFI_ST_UNKNOWN,       /* no wpa_state= line */
    WIFI_ST_DISCONNECTED,
    WIFI_ST_INACTIVE,      /* INACTIVE or INTERFACE_DISABLED */
    WIFI_ST_SCANNING,
    WIFI_ST_ASSOCIATING,   /* AUTHENTICATING, ASSOCIATING */
    WIFI_ST_ASSOCIATED,
    WIFI_ST_HANDSHAKE,     /* 4WAY_HANDSHAKE, GROUP_HANDSHAKE */
    WIFI_ST_COMPLETED
} WifiState;

typedef struct {
    WifiState state;
    char ssid[WIFI_SSID_MAX + 1];  /* empty when no ssid= line */
    char ip[16];                   /* empty when no ip_address= line */
} WifiStatus;

/* SCAN_RESULTS reply -> networks.  Rows are tab-separated
 * (bssid, frequency, signal, flags, ssid); the header, a row with the wrong
 * field count, and a hidden (empty-SSID) row are skipped.  One entry per SSID
 * keeps the strongest signal.  Output is ordered strongest first, at most
 * `max` entries; when more than `max` SSIDs appear, the weakest are dropped.
 * Returns the number written. */
int wifi_parse_scan(const char *text, WifiNet *out, int max);

/* Signal in dBm to 0..4 bars. */
int wifi_signal_bars(int dbm);

/* STATUS reply (key=value lines) -> state, ssid, ip. */
void wifi_parse_status(const char *text, WifiStatus *out);

/* Decode wpa_supplicant's \xNN escapes into octets.  Returns the octet count,
 * or -1 if the result does not fit `cap` (cap must leave room for a NUL at
 * out[len] only when the caller adds one; this function does not write one). */
int wifi_ssid_unescape(const char *src, size_t n, char *out, size_t cap);

/* SSID octets -> lowercase hex for SET_NETWORK ssid.  Writes NUL-terminated
 * hex into out.  Returns 0, or -1 if len is 0 or > 32 or out is too small. */
int wifi_ssid_hex(const char *ssid, size_t len, char *out, size_t cap);

/* 1 if pw is 8..63 printable ASCII (0x20..0x7e), else 0. */
int wifi_psk_valid(const char *pw);

/* Writes the PSK as a double-quoted wpa_supplicant string ("pw").  wpa_supplicant
 * strips only the outer quotes, so no escaping is applied and a quote inside pw
 * is kept.  Returns 0, or -1 if pw is not valid or out is too small. */
int wifi_psk_quote(const char *pw, char *out, size_t cap);

/* zone.tab text + zone name -> two-letter country code in out[0..1], NUL in
 * out[2].  "00" (world domain) when the zone is absent, is UTC or in the Etc/ zones, or its
 * country column is not two upper-case letters.  Returns 0 if a country was
 * found, -1 for the "00" fallback. */
int wifi_country_from_zone(const char *zone_tab, const char *tz, char out[3]);

/* First line of a timezone file, trimmed of blanks and CR/LF.  Returns 0, or -1
 * if the file cannot be read or the line is empty. */
int wifi_read_timezone(const char *path, char *out, size_t cap);

/* The boot-script entry point: timezone file + zone.tab file -> country.  Any
 * read failure gives "00". */
void wifi_country_for_files(const char *tzfile, const char *zonetab, char out[3]);

/* sysdir is /sys/class/net.  Chooses the lexicographically first entry that has
 * a "wireless" child (capability, not name).  Writes its name to out and
 * returns 1, or returns 0 when there is none. */
int wifi_find_iface(const char *sysdir, char *out, size_t cap);

/* /proc/net/wireless -> iface's signal level in dBm.  0, or -1 when the row is
 * missing or the level is not negative. */
int wifi_parse_proc_wireless(const char *text, const char *iface, int *dbm);


/* ── Page helpers ───────────────────────────────────────────────────────── */

#define WIFI_SAVED_MAX 16

typedef struct {
    int  id;                       /* wpa_supplicant network id */
    char ssid[WIFI_SSID_MAX + 1];  /* decoded; empty for a hidden/blank entry */
    int  current;                  /* flags column holds [CURRENT] */
} WifiSaved;

/* LIST_NETWORKS reply (header, then "id<TAB>ssid<TAB>bssid<TAB>flags") -> saved
 * networks, at most max.  A malformed row is skipped.  Returns the count. */
int wifi_parse_networks(const char *text, WifiSaved *out, int max);

/* 1 for the classes v1 can connect to (open, WPA/WPA2-PSK, WPA3-SAE). */
int wifi_sec_supported(WifiSec sec);

/* The SET_NETWORK key_mgmt value ("NONE", "WPA-PSK WPA-PSK-SHA256 SAE", "SAE") and
 * ieee80211w value (0 open, 1 PSK, 2 SAE) for a supported class; NULL / -1 else. */
const char *wifi_key_mgmt(WifiSec sec);
int wifi_ieee80211w(WifiSec sec);

/* The right-hand text of a list row: "<tag> <bars>/4", tag being CONNECTED,
 * UNSUPPORTED, SAVED, OPEN or empty (a secured, unsaved network). */
void wifi_row_detail(const WifiNet *n, int connected, int saved, char *out, size_t cap);

typedef enum {
    WIFI_EV_OTHER,
    WIFI_EV_SCAN_RESULTS,
    WIFI_EV_CONNECTED,
    WIFI_EV_WRONG_KEY,     /* CTRL-EVENT-SSID-TEMP-DISABLED ... reason=WRONG_KEY */
    WIFI_EV_DISCONNECTED
} WifiEvent;

/* Classifies one unsolicited message (priority prefix already stripped). */
WifiEvent wifi_event_kind(const char *ev);

#endif
