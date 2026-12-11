/* net_mark.c — see net_mark.h. */
#include "net_mark.h"
#include "control_panel/network_fmt.h"

#include <arpa/inet.h>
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

void net_mark_init(NetMark *m) {
    memset(m, 0, sizeof(*m));
    m->ctl.fd = -1;
}

void net_mark_close(NetMark *m) {
    wifi_ctl_close(&m->ctl);
}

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

static void sample(NetMark *m, uint32_t now_ms) {
    NetSample s;
    char ifn[sizeof(m->wifi_if)];
    memset(&s, 0, sizeof(s));
    net_mark_scan("/sys/class/net", &s, ifn, sizeof(ifn));
    if (strcmp(ifn, m->wifi_if) != 0) {
        wifi_ctl_close(&m->ctl);
        strcpy(m->wifi_if, ifn);
    }
    if (s.wifi && !wifi_ctl_is_open(&m->ctl)) {
        char path[128];
        snprintf(path, sizeof(path), "%s/%s", NET_MARK_CTRL_DIR, m->wifi_if);
        if (access(path, F_OK) == 0) {
            wifi_ctl_open(&m->ctl, NET_MARK_CTRL_DIR, m->wifi_if, NULL);
        }
    }
    if (wifi_ctl_is_open(&m->ctl)) {
        char r[2048];
        if (wifi_ctl_request(&m->ctl, "STATUS", r, sizeof(r), 50) >= 0) {
            WifiStatus st;
            wifi_parse_status(r, &st);
            s.wifi_daemon = true;
            s.wifi_state = st.state;
        } else {
            wifi_ctl_close(&m->ctl);                 /* reopened on the next sample */
        }
    }
    m->kind = net_mark_kind(&s, now_ms, &m->busy_ms);
    if (m->kind == TB_NET_WIFI_ON) {
        m->bars = read_bars(m);
    }
}

bool net_mark_tick(NetMark *m, uint32_t now_ms) {
    TbNet k0 = m->kind;
    int l0 = m->lit;
    if (!m->next_ms || (int32_t)(now_ms - m->next_ms) >= 0) {
        m->next_ms = now_ms + NET_MARK_SAMPLE_MS;
        if (!m->next_ms) {
            m->next_ms = 1;
        }
        sample(m, now_ms);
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
