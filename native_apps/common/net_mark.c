/* net_mark.c — see net_mark.h. */
#include "net_mark.h"
#include "control_panel/network_fmt.h"

#include <arpa/inet.h>
#include <errno.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <sys/socket.h>
#include <dirent.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define NET_MARK_CTRL_DIR "/var/run/wpa_supplicant"
#define NET_MARK_WIRED_MAX 4

TbNet net_mark_kind(const NetSample *s, uint32_t now_ms, uint32_t *busy_ms) {
    if (s->wired_up) {
        return TB_NET_WIRED_ON;
    }
    if (s->wifi && s->wifi_daemon) {
        if (s->wifi_state == WIFI_ST_COMPLETED && s->wifi_addr) {
            *busy_ms = now_ms;
            return TB_NET_WIFI_ON;
        }
        if (s->wifi_state >= WIFI_ST_SCANNING) {          /* SCANNING .. COMPLETED without an address */
            *busy_ms = now_ms;
            return TB_NET_WIFI_SEARCH;
        }
        if (*busy_ms && now_ms - *busy_ms < NET_MARK_HOLD_MS) {
            return TB_NET_WIFI_SEARCH;
        }
        return TB_NET_WIFI_OFF;
    }
    if (s->wifi) {
        *busy_ms = 0;
        return TB_NET_WIFI_OFF;
    }
    return s->wired ? TB_NET_WIRED_OFF : TB_NET_NONE;
}

/* The first line of sysdir/iface/attr, "" when unreadable. */
static void read_attr(const char *sysdir, const char *iface, const char *attr, char *out, size_t cap) {
    char path[512];
    out[0] = '\0';
    snprintf(path, sizeof(path), "%s/%s/%s", sysdir, iface, attr);
    FILE *f = fopen(path, "r");
    if (!f) {
        return;
    }
    if (!fgets(out, (int)cap, f)) {
        out[0] = '\0';
    }
    fclose(f);
    out[strcspn(out, "\n")] = '\0';
}

static bool has_child(const char *sysdir, const char *iface, const char *child) {
    char path[512];
    struct stat st;
    snprintf(path, sizeof(path), "%s/%s/%s", sysdir, iface, child);
    return stat(path, &st) == 0;
}

void net_mark_scan(const char *sysdir, NetSample *s, char *wifi_if, size_t cap) {
    char up[NET_MARK_WIRED_MAX][IFNAMSIZ];
    int n_up = 0;
    s->wired = s->wired_up = s->wifi = s->wifi_addr = false;
    wifi_if[0] = '\0';

    DIR *d = opendir(sysdir);
    if (!d) {
        return;
    }
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        const char *name = e->d_name;
        char v[16];
        if (name[0] == '.' || strlen(name) >= IFNAMSIZ) {
            continue;
        }
        if (has_child(sysdir, name, "wireless")) {
            s->wifi = true;
            if (strlen(name) < cap && (!wifi_if[0] || strcmp(name, wifi_if) < 0)) {
                strcpy(wifi_if, name);
            }
            continue;
        }
        read_attr(sysdir, name, "type", v, sizeof(v));
        if (!has_child(sysdir, name, "device") || strcmp(v, "1") != 0) {   /* a physical ARPHRD_ETHER */
            continue;
        }
        s->wired = true;
        read_attr(sysdir, name, "carrier", v, sizeof(v));
        if (strcmp(v, "1") == 0 && n_up < NET_MARK_WIRED_MAX) {
            strcpy(up[n_up++], name);
        }
    }
    closedir(d);
    if (n_up == 0 && !wifi_if[0]) {
        return;
    }

    struct ifaddrs *ifa0;
    if (getifaddrs(&ifa0) != 0) {
        return;
    }
    for (struct ifaddrs *ifa = ifa0; ifa; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) {
            continue;
        }
        uint32_t a = ntohl(((struct sockaddr_in *)ifa->ifa_addr)->sin_addr.s_addr);
        if (net_is_link_local(a) || (a >> 24) == 127) {
            continue;
        }
        if (wifi_if[0] && net_label_is_iface(ifa->ifa_name, wifi_if)) {
            s->wifi_addr = true;
        }
        for (int i = 0; i < n_up; i++) {
            if (net_label_is_iface(ifa->ifa_name, up[i])) {
                s->wired_up = true;
            }
        }
    }
    freeifaddrs(ifa0);
}

/* 1..4 from /proc/net/wireless; 4 when it cannot be read. */
static int read_bars(NetMark *m) {
    char buf[1024];
    int dbm, bars;
    size_t n = 0;
    FILE *f = fopen("/proc/net/wireless", "r");
    if (f) {
        n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
    }
    buf[n] = '\0';
    if (wifi_parse_proc_wireless(buf, m->wifi_if, &dbm) != 0) {
        if (!m->rssi_warned) {
            fprintf(stderr, "net_mark: no signal level for %s in /proc/net/wireless\n", m->wifi_if);
            m->rssi_warned = true;
        }
        return 4;
    }
    bars = wifi_signal_bars(dbm);
    return bars < 1 ? 1 : bars;
}

bool net_mark_event_wants_status(const char *ev) {
    static const char *const names[] = {
        "CTRL-EVENT-CONNECTED", "CTRL-EVENT-DISCONNECTED", "CTRL-EVENT-STATE-CHANGE",
        "CTRL-EVENT-SCAN-STARTED", "CTRL-EVENT-SCAN-RESULTS", "CTRL-EVENT-TERMINATING",
        "CTRL-EVENT-ASSOC-REJECT", "CTRL-EVENT-AUTH-REJECT", "CTRL-EVENT-SSID-TEMP-DISABLED",
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strncmp(ev, names[i], strlen(names[i])) == 0) {
            return true;
        }
    }
    return false;
}

/* A NETLINK_ROUTE socket on link and IPv4-address changes; -1 when unavailable. */
static int rt_open(void) {
    struct sockaddr_nl sa;
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (fd < 0) {
        return -1;
    }
    memset(&sa, 0, sizeof(sa));
    sa.nl_family = AF_NETLINK;
    sa.nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR;
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* True when anything was waiting; the content does not matter, the rescan reads the state. */
static bool rt_drain(int fd) {
    char buf[2048];
    bool any = false;
    while (recv(fd, buf, sizeof(buf), MSG_DONTWAIT) > 0) {
        any = true;
    }
    return any;
}

void net_mark_init(NetMark *m) {
    memset(m, 0, sizeof(*m));
    m->ctl.fd = -1;
    m->rt_fd = rt_open();
    m->rescan = true;
}

void net_mark_close(NetMark *m) {
    wifi_ctl_close_nb(&m->ctl);
    if (m->rt_fd >= 0) {
        close(m->rt_fd);
        m->rt_fd = -1;
    }
}

static void wifi_drop(NetMark *m, uint32_t now_ms) {
    wifi_ctl_close_nb(&m->ctl);
    m->s.wifi_daemon = false;
    m->s.wifi_state = WIFI_ST_UNKNOWN;
    m->pending = NM_NONE;
    m->reopen_ms = now_ms + NET_MARK_REOPEN_MS;
    m->have_reopen = true;
}

/* The wpa_supplicant conversation, one non-blocking step per tick. */
static void wifi_service(NetMark *m, uint32_t now_ms) {
    char r[2048];
    char ev[WIFI_CTL_EVENT_LEN];
    if (!m->s.wifi) {
        if (wifi_ctl_is_open(&m->ctl)) {
            wifi_drop(m, now_ms);
        }
        return;
    }
    if (!wifi_ctl_is_open(&m->ctl)) {
        char path[128];
        if (m->have_reopen && (int32_t)(now_ms - m->reopen_ms) < 0) {
            return;
        }
        m->have_reopen = true;
        m->reopen_ms = now_ms + NET_MARK_REOPEN_MS;
        snprintf(path, sizeof(path), "%s/%s", NET_MARK_CTRL_DIR, m->wifi_if);
        if (access(path, F_OK) != 0 || wifi_ctl_open(&m->ctl, NET_MARK_CTRL_DIR, m->wifi_if, NULL) != 0) {
            return;
        }
        if (wifi_ctl_send_nb(&m->ctl, "ATTACH") != 0) {
            wifi_drop(m, now_ms);
            return;
        }
        m->pending = NM_ATTACH;
        m->pending_ms = now_ms;
        return;
    }
    int n = wifi_ctl_reply_nb(&m->ctl, r, sizeof(r));
    if (n >= 0) {
        if (m->pending == NM_ATTACH && strncmp(r, "OK", 2) == 0) {
            m->ctl.attached = true;
            m->want_status = true;
        } else if (m->pending == NM_STATUS) {
            WifiStatus st;
            wifi_parse_status(r, &st);
            m->s.wifi_daemon = true;
            m->s.wifi_state = st.state;
            m->status_ms = now_ms + NET_MARK_STATUS_MS;
        }
        m->pending = NM_NONE;
    } else if (errno != EAGAIN && errno != EINTR) {
        wifi_drop(m, now_ms);                    /* daemon gone: ECONNREFUSED and the like */
        return;
    } else if (m->pending != NM_NONE && now_ms - m->pending_ms > NET_MARK_REPLY_MS) {
        m->pending = NM_NONE;                    /* a lost reply: ask again */
        m->want_status = true;
    }
    while (wifi_ctl_poll_event(&m->ctl, ev, sizeof(ev))) {
        if (strncmp(ev, "CTRL-EVENT-TERMINATING", 22) == 0) {
            wifi_drop(m, now_ms);
            return;
        }
        if (net_mark_event_wants_status(ev)) {
            m->want_status = true;
        }
    }
    if (m->pending == NM_NONE && m->ctl.attached &&
        (m->want_status || (int32_t)(now_ms - m->status_ms) >= 0)) {
        if (wifi_ctl_send_nb(&m->ctl, "STATUS") == 0) {
            m->pending = NM_STATUS;
            m->pending_ms = now_ms;
            m->want_status = false;
        } else if (errno != EAGAIN) {
            wifi_drop(m, now_ms);
        }
    }
    if (m->pending == NM_NONE && !m->ctl.attached && !m->s.wifi_daemon) {
        /* ATTACH was lost: start over */
        wifi_drop(m, now_ms);
    }
}

static void rescan(NetMark *m, uint32_t now_ms) {
    NetSample s;
    char ifn[sizeof(m->wifi_if)];
    memset(&s, 0, sizeof(s));
    net_mark_scan("/sys/class/net", &s, ifn, sizeof(ifn));
    s.wifi_daemon = m->s.wifi_daemon;
    s.wifi_state = m->s.wifi_state;
    if (strcmp(ifn, m->wifi_if) != 0) {
        wifi_drop(m, now_ms);
        m->have_reopen = false;
        s.wifi_daemon = false;
        s.wifi_state = WIFI_ST_UNKNOWN;
        strcpy(m->wifi_if, ifn);
    }
    m->s = s;
    m->scan_ms = now_ms + (m->rt_fd >= 0 ? NET_MARK_SCAN_SLOW_MS : NET_MARK_SCAN_POLL_MS);
}

bool net_mark_tick(NetMark *m, uint32_t now_ms) {
    TbNet k0 = m->kind;
    int l0 = m->lit;
    if (m->rt_fd >= 0 && rt_drain(m->rt_fd)) {
        m->rescan = true;
    }
    if (m->rescan || !m->scan_ms || (int32_t)(now_ms - m->scan_ms) >= 0) {
        m->rescan = false;
        rescan(m, now_ms);
    }
    wifi_service(m, now_ms);
    m->kind = net_mark_kind(&m->s, now_ms, &m->busy_ms);
    if (m->kind == TB_NET_WIFI_ON) {
        if (k0 != TB_NET_WIFI_ON || (int32_t)(now_ms - m->bars_ms) >= 0) {
            m->bars_ms = now_ms + NET_MARK_BARS_MS;
            m->bars = read_bars(m);
        }
    }
    if (m->kind == TB_NET_WIFI_SEARCH) {
        if (k0 != TB_NET_WIFI_SEARCH || (int32_t)(now_ms - m->step_ms) >= 0) {
            m->step_ms = now_ms + NET_MARK_STEP_MS;
            m->lit = k0 != TB_NET_WIFI_SEARCH ? 1 : m->lit % 4 + 1;
        }
    } else {
        m->lit = m->kind == TB_NET_WIFI_ON ? m->bars : 0;
    }
    return m->kind != k0 || m->lit != l0;
}
