/* net_mark — what the top bar's network mark shows.  Nothing here ever waits: the
 * wpa_supplicant conversation is non-blocking and event-driven (ATTACH once, STATUS
 * after an event or on a slow fallback), cable and address changes arrive on an
 * rtnetlink socket, and the interface scan re-runs only when one did.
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

#define NET_MARK_STATUS_MS      8000   /* fallback STATUS if an event was missed */
#define NET_MARK_SCAN_SLOW_MS  30000   /* fallback interface rescan (netlink is the trigger) */
#define NET_MARK_SCAN_POLL_MS   1000   /* rescan period when no netlink socket could be opened */
#define NET_MARK_REOPEN_MS      5000   /* between attempts to reach a missing daemon */
#define NET_MARK_REPLY_MS       3000   /* an outstanding command this old is forgotten */
#define NET_MARK_BARS_MS        5000   /* /proc/net/wireless, only while connected */
#define NET_MARK_STEP_MS     500    /* the searching animation */
#define NET_MARK_HOLD_MS   15000    /* a gap between scans still shows searching */

typedef struct {
    bool      wired, wired_up;      /* a cable interface; one connected */
    bool      wifi, wifi_daemon;    /* a wireless interface; wpa_supplicant answers */
    WifiState wifi_state;
    bool      wifi_addr;            /* a routable IPv4 address on it */
} NetSample;

typedef enum { NM_NONE = 0, NM_ATTACH, NM_STATUS } NetMarkPending;

typedef struct {
    TbNet    kind;
    int      lit;
    int      bars;
    char     wifi_if[32];
    WifiCtl  ctl;
    NetSample s;                    /* the last scan, plus the daemon's last STATUS */
    int      rt_fd;                 /* rtnetlink, -1 = none */
    NetMarkPending pending;         /* the one outstanding wpa command */
    bool     rescan, want_status, have_reopen;
    uint32_t scan_ms, status_ms, pending_ms, reopen_ms, bars_ms;
    uint32_t step_ms, busy_ms;
    bool     rssi_warned;
} NetMark;

void net_mark_init(NetMark *m);
/* Once per frame; never waits.  True when kind or lit changed: copy them into the TopBar. */
bool net_mark_tick(NetMark *m, uint32_t now_ms);
void net_mark_close(NetMark *m);
/* Pure.  True for a wpa_supplicant event after which STATUS is worth asking. */
bool net_mark_event_wants_status(const char *ev);

static inline bool net_mark_is_wifi(TbNet k) { return k >= TB_NET_WIFI_OFF; }

/* Pure.  *busy_ms: when Wi-Fi was last busy or connected, 0 = never. */
TbNet net_mark_kind(const NetSample *s, uint32_t now_ms, uint32_t *busy_ms);
/* The interfaces under sysdir (/sys/class/net) and their addresses; the Wi-Fi
 * interface's name to wifi_if, "" when none.  Leaves the wpa fields alone. */
void net_mark_scan(const char *sysdir, NetSample *s, char *wifi_if, size_t cap);

#endif
