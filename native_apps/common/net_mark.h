/* net_mark — what the top bar's network mark shows, sampled once a second.
 * A link counts as connected with carrier (Wi-Fi: wpa_supplicant COMPLETED) and a
 * routable IPv4 address; a connected cable wins over Wi-Fi. */
#ifndef NET_MARK_H
#define NET_MARK_H

#include "top_bar.h"
#include "control_panel/wifi_ctl.h"
#include "control_panel/wifi_logic.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NET_MARK_SAMPLE_MS  1000
#define NET_MARK_STEP_MS     500    /* the searching animation */
#define NET_MARK_HOLD_MS   15000    /* a gap between scans still shows searching */

typedef struct {
    bool      wired, wired_up;      /* a cable interface; one connected */
    bool      wifi, wifi_daemon;    /* a wireless interface; wpa_supplicant answers */
    WifiState wifi_state;
    bool      wifi_addr;            /* a routable IPv4 address on it */
} NetSample;

typedef struct {
    TbNet    kind;
    int      lit;
    int      bars;
    char     wifi_if[32];
    WifiCtl  ctl;
    uint32_t next_ms, step_ms, busy_ms;
    bool     rssi_warned;
} NetMark;

void net_mark_init(NetMark *m);
/* Once per frame.  True when kind or lit changed: copy them into the TopBar. */
bool net_mark_tick(NetMark *m, uint32_t now_ms);
void net_mark_close(NetMark *m);

static inline bool net_mark_is_wifi(TbNet k) { return k >= TB_NET_WIFI_OFF; }

/* Pure.  *busy_ms: when Wi-Fi was last busy or connected, 0 = never. */
TbNet net_mark_kind(const NetSample *s, uint32_t now_ms, uint32_t *busy_ms);
/* The interfaces under sysdir (/sys/class/net) and their addresses; the Wi-Fi
 * interface's name to wifi_if, "" when none.  Leaves the wpa fields alone. */
void net_mark_scan(const char *sysdir, NetSample *s, char *wifi_if, size_t cap);

#endif
