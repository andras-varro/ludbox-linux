/* wifi_ctl.h — the Wi-Fi page's one channel to wpa_supplicant.
 *
 * wpa_supplicant's control interface is an AF_UNIX SOCK_DGRAM socket
 * (<ctrl_dir>/<iface>).  A client binds its own socket, connects it to the
 * daemon's and exchanges one datagram per command and per reply.  Going
 * through the socket (not wpa_cli) keeps the PSK out of every argv and costs
 * no fork per poll.
 *
 * Nothing here parses a reply: the text goes back raw, and wifi_logic.c
 * owns the parsing.  Nothing blocks longer than WIFI_CTL_MAX_TIMEOUT_MS, the
 * Control Panel being single-threaded.  SCAN is fire-and-poll: the "SCAN"
 * reply is just "OK"; the finished list arrives as the unsolicited event
 * CTRL-EVENT-SCAN-RESULTS (see wifi_ctl_poll_event), after which the page
 * asks for SCAN_RESULTS.
 *
 * Unsolicited messages begin "<N>" (a priority digit).  A reply never does,
 * so wifi_ctl_request() queues the former (WIFI_CTL_EVENTQ, oldest dropped
 * when full) and returns the first datagram that is not one.  A reply that
 * missed its timeout is dropped before the next request is sent.
 *
 * The PSK is only ever in the command buffer, which is wiped before return.
 * No function here logs a command or a reply.
 */
#ifndef WIFI_CTL_H
#define WIFI_CTL_H

#include <stdbool.h>
#include <stddef.h>

#define WIFI_CTL_MAX_TIMEOUT_MS 200   /* upper clamp on every call */
#define WIFI_CTL_TIMEOUT_MS     150   /* what the convenience calls use */
#define WIFI_CTL_REPLY_MAX      8192  /* a SCAN_RESULTS reply must fit */
#define WIFI_CTL_EVENTQ         8
#define WIFI_CTL_EVENT_LEN      256
#define WIFI_CTL_CMD_MAX        512

typedef struct {
    int  fd;                       /* -1 when closed; in helper mode the events pipe */
    bool attached;
    char local[108];               /* our bound path, unlinked on close */
    char events[WIFI_CTL_EVENTQ][WIFI_CTL_EVENT_LEN];
    int  ev_head, ev_count;
    char iface[16];                /* helper mode: the interface name */
    bool helper;                   /* not root: commands via arca_priv wifi-ctl, events via wifi-events */
    bool eof;                      /* helper mode: the events helper is gone */
    int  line_len;                 /* helper mode: partial event line in line[] */
    char line[WIFI_CTL_EVENT_LEN];
    int  pending_len;              /* helper mode: reply to the last send_nb, -1 none */
    char pending[WIFI_CTL_REPLY_MAX];
} WifiCtl;

/* Which path a client takes: WIFI_CTL_AUTO (the default) goes direct when root and through the arca_priv helper
 * otherwise; the other two force one (host tests run unprivileged and need the direct path). */
enum { WIFI_CTL_AUTO = 0, WIFI_CTL_DIRECT, WIFI_CTL_HELPER };
void wifi_ctl_set_mode(int mode);

/* Bind a client socket under local_dir (NULL = "/tmp") and connect to
 * <ctrl_dir>/<iface>.  0 on success; -1 with errno (ENOENT when the daemon
 * is not running, ECONNREFUSED when its socket is stale). */
int  wifi_ctl_open(WifiCtl *c, const char *ctrl_dir, const char *iface,
                   const char *local_dir);
void wifi_ctl_close(WifiCtl *c);
bool wifi_ctl_is_open(const WifiCtl *c);

/* Never-waiting variants, for a caller that runs inside a frame loop.
 *
 * wifi_ctl_send_nb(): one datagram out with MSG_DONTWAIT.  0, or -1 with errno
 * (EAGAIN when the daemon's queue is full, ECONNREFUSED / ENOENT when it is gone).
 * wifi_ctl_reply_nb(): reads every datagram pending right now; events go to the
 * queue (as in wifi_ctl_request) and the first datagram that is not one is the
 * reply.  Returns its length (NUL-terminated, truncated to cap-1), or -1 with
 * errno EAGAIN when no reply has arrived yet, anything else when the socket is
 * dead.  The caller keeps track of which command is outstanding.
 * wifi_ctl_close_nb(): wifi_ctl_close() without waiting for DETACH's reply. */
int  wifi_ctl_send_nb(WifiCtl *c, const char *cmd);
int  wifi_ctl_reply_nb(WifiCtl *c, char *reply, size_t cap);
void wifi_ctl_close_nb(WifiCtl *c);

/* One request/reply.  cmd must be at most WIFI_CTL_CMD_MAX-1 bytes with no
 * newline.  Returns the reply length (reply is NUL-terminated, truncated to
 * cap-1), or -1 with errno ETIMEDOUT / ECONNREFUSED / EINVAL / EBADF.
 * timeout_ms is clamped to 0..WIFI_CTL_MAX_TIMEOUT_MS. */
int  wifi_ctl_request(WifiCtl *c, const char *cmd, char *reply, size_t cap,
                      int timeout_ms);

/* Non-blocking: pops the oldest queued event, or reads one pending
 * datagram.  Returns 1 and fills ev (priority prefix stripped), else 0. */
int  wifi_ctl_poll_event(WifiCtl *c, char *ev, size_t cap);

/* Convenience wrappers.  Those with a reply buffer return its length or -1;
 * the "ok" ones return 0 when the daemon answered OK, else -1. */
int  wifi_ctl_attach(WifiCtl *c);
int  wifi_ctl_ping(WifiCtl *c);                       /* 0 on PONG */
int  wifi_ctl_scan(WifiCtl *c);                       /* fire; poll for the event */
int  wifi_ctl_scan_results(WifiCtl *c, char *r, size_t cap);
int  wifi_ctl_status(WifiCtl *c, char *r, size_t cap);
int  wifi_ctl_list_networks(WifiCtl *c, char *r, size_t cap);
int  wifi_ctl_add_network(WifiCtl *c);                /* id >= 0, or -1 */
int  wifi_ctl_set_network(WifiCtl *c, int id, const char *var, const char *value);
int  wifi_ctl_set_psk(WifiCtl *c, int id, const char *passphrase); /* quotes it */
int  wifi_ctl_enable_network(WifiCtl *c, int id);
int  wifi_ctl_select_network(WifiCtl *c, int id);
int  wifi_ctl_remove_network(WifiCtl *c, int id);
int  wifi_ctl_disconnect(WifiCtl *c);
int  wifi_ctl_save_config(WifiCtl *c);

#endif
