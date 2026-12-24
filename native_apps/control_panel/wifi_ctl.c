/* wifi_ctl.c — wpa_supplicant control-socket client.  See wifi_ctl.h. */
#define _GNU_SOURCE
#include "wifi_ctl.h"

#include "common/priv_client.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)(t.tv_sec % 1000000) * 1000L + t.tv_nsec / 1000000L;
}

static void wipe(void *p, size_t n)
{
    volatile unsigned char *v = p;
    while (n--) *v++ = 0;
}

static bool is_event(const char *s, size_t n)
{
    return n >= 3 && s[0] == '<' && s[1] >= '0' && s[1] <= '9' && s[2] == '>';
}

static void queue_event(WifiCtl *c, const char *msg, size_t n)
{
    int slot;
    if (c->ev_count == WIFI_CTL_EVENTQ) {   /* full: drop the oldest */
        c->ev_head = (c->ev_head + 1) % WIFI_CTL_EVENTQ;
        c->ev_count--;
    }
    slot = (c->ev_head + c->ev_count) % WIFI_CTL_EVENTQ;
    if (n > WIFI_CTL_EVENT_LEN - 1) n = WIFI_CTL_EVENT_LEN - 1;
    memcpy(c->events[slot], msg, n);
    c->events[slot][n] = '\0';
    c->ev_count++;
}

/* ---- helper mode: not root, so the control socket (root's) is reached through arca_priv ---- */

static int mode_force;

void wifi_ctl_set_mode(int mode) { mode_force = mode; }

static bool use_helper(void)
{
    if (mode_force == WIFI_CTL_DIRECT) return false;
    if (mode_force == WIFI_CTL_HELPER) return true;
    return geteuid() != 0;
}

/* Starts `arca_priv wifi-events <iface>` with its stdout on a non-blocking pipe.  Double fork: the helper's
 * waiter is the grandchild, so the caller has no zombie to reap and closing the pipe is all that ends it. */
static int helper_open(WifiCtl *c, const char *ctrl_dir, const char *iface)
{
    char path[160];
    int p[2], n;
    pid_t pid;

    n = snprintf(path, sizeof path, "%s/%s", ctrl_dir, iface);
    if (n < 0 || (size_t)n >= sizeof path) { errno = ENAMETOOLONG; return -1; }
    if (strlen(iface) >= sizeof c->iface) { errno = ENAMETOOLONG; return -1; }
    /* EACCES: the ctrl_interface folder is root's 0750, so only the helper can tell whether the socket exists. */
    if (access(path, F_OK) != 0 && errno != EACCES) { errno = ENOENT; return -1; }
    if (pipe2(p, O_CLOEXEC) < 0) return -1;
    pid = fork();
    if (pid < 0) { int e = errno; close(p[0]); close(p[1]); errno = e; return -1; }
    if (pid == 0) {
        pid_t g = fork();
        if (g == 0) {
            const char *const argv[] = { "wifi-events", iface, NULL };
            close(p[0]);
            setsid();
            priv_run_fds(argv, -1, p[1], NULL);
        }
        _exit(0);
    }
    close(p[1]);
    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) { }
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    c->fd = p[0];
    c->helper = true;
    c->pending_len = -1;
    snprintf(c->iface, sizeof c->iface, "%s", iface);
    return 0;
}

/* Reads what the events helper has written so far; each complete line becomes an event. */
static void helper_pump(WifiCtl *c)
{
    char buf[512];
    for (;;) {
        ssize_t n = read(c->fd, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n == 0 || (n < 0 && errno != EAGAIN)) { c->eof = true; return; }
        if (n < 0) return;
        for (ssize_t i = 0; i < n; i++) {
            if (buf[i] == '\n') {
                if (c->line_len > 0) queue_event(c, c->line, (size_t)c->line_len);
                c->line_len = 0;
            } else if (c->line_len < WIFI_CTL_EVENT_LEN - 1) {
                c->line[c->line_len++] = buf[i];
            }
        }
    }
}

/* One command through `arca_priv wifi-ctl <iface>`; the reply text, or -1 (ECONNREFUSED: no daemon / helper). */
static int helper_request(WifiCtl *c, const char *cmd, char *reply, size_t cap)
{
    const char *const argv[] = { "wifi-ctl", c->iface, NULL };
    static char out[WIFI_CTL_REPLY_MAX];
    size_t n;
    int rc = priv_run(argv, cmd, strlen(cmd), NULL, out, sizeof out);
    if (rc != 0) { errno = rc == 3 ? ECONNREFUSED : rc > 0 ? EINVAL : ECONNREFUSED; return -1; }
    n = strlen(out);
    while (n && (out[n - 1] == '\n' || out[n - 1] == '\r')) out[--n] = '\0';
    if (n > cap - 1) n = cap - 1;
    memcpy(reply, out, n);
    reply[n] = '\0';
    return (int)n;
}

int wifi_ctl_open(WifiCtl *c, const char *ctrl_dir, const char *iface,
                  const char *local_dir)
{
    static unsigned seq;
    struct sockaddr_un la, ra;
    int fd, n;

    memset(c, 0, sizeof *c);
    c->fd = -1;
    if (!ctrl_dir || !iface || !*iface || strchr(iface, '/')) { errno = EINVAL; return -1; }
    if (use_helper()) return helper_open(c, ctrl_dir, iface);
    memset(&la, 0, sizeof la);
    memset(&ra, 0, sizeof ra);
    la.sun_family = ra.sun_family = AF_UNIX;
    n = snprintf(ra.sun_path, sizeof ra.sun_path, "%s/%s", ctrl_dir, iface);
    if (n < 0 || (size_t)n >= sizeof ra.sun_path) { errno = ENAMETOOLONG; return -1; }
    n = snprintf(c->local, sizeof c->local, "%s/arca-wifi-%ld-%u",
                 local_dir ? local_dir : "/tmp", (long)getpid(), seq++);
    if (n < 0 || (size_t)n >= sizeof la.sun_path) { errno = ENAMETOOLONG; c->local[0] = 0; return -1; }
    memcpy(la.sun_path, c->local, (size_t)n + 1);

    fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) { c->local[0] = 0; return -1; }
    unlink(c->local);
    if (bind(fd, (struct sockaddr *)&la, sizeof la) < 0) {
        int e = errno; close(fd); c->local[0] = 0; errno = e; return -1;
    }
    chmod(c->local, 0600);
    if (connect(fd, (struct sockaddr *)&ra, sizeof ra) < 0) {
        int e = errno; close(fd); unlink(c->local); c->local[0] = 0; errno = e; return -1;
    }
    c->fd = fd;
    return 0;
}

void wifi_ctl_close(WifiCtl *c)
{
    if (c->fd >= 0 && c->helper) {
        close(c->fd);                    /* the events helper ends on its next write */
    } else if (c->fd >= 0) {
        if (c->attached) {
            char r[32];
            wifi_ctl_request(c, "DETACH", r, sizeof r, 50);
        }
        close(c->fd);
    }
    if (c->local[0]) unlink(c->local);
    c->fd = -1;
    c->attached = false;
    c->local[0] = 0;
    c->ev_head = c->ev_count = 0;
    c->helper = false;
    c->eof = false;
    c->line_len = 0;
    c->pending_len = -1;
}

bool wifi_ctl_is_open(const WifiCtl *c) { return c->fd >= 0; }

/* Read one datagram without waiting.  >=0 length, -1 nothing (EAGAIN) or error. */
static int recv_one(WifiCtl *c, char *buf, size_t cap)
{
    ssize_t n = recv(c->fd, buf, cap - 1, 0);
    if (n < 0) return -1;
    buf[n] = '\0';
    return (int)n;
}

int wifi_ctl_request(WifiCtl *c, const char *cmd, char *reply, size_t cap,
                     int timeout_ms)
{
    char cbuf[WIFI_CTL_CMD_MAX];
    char rbuf[WIFI_CTL_REPLY_MAX];
    size_t len;
    long deadline;
    int n, rc = -1;

    if (!c || c->fd < 0) { errno = EBADF; return -1; }
    if (!cmd || !reply || cap == 0) { errno = EINVAL; return -1; }
    len = strlen(cmd);
    if (len == 0 || len >= sizeof cbuf || strchr(cmd, '\n')) { errno = EINVAL; return -1; }
    if (timeout_ms < 0) timeout_ms = 0;
    if (timeout_ms > WIFI_CTL_MAX_TIMEOUT_MS) timeout_ms = WIFI_CTL_MAX_TIMEOUT_MS;

    if (c->helper) {      /* the helper bounds its own wait on the daemon */
        if (strcmp(cmd, "ATTACH") == 0) {   /* events already flow through wifi-events */
            snprintf(reply, cap, "OK");
            return (int)strlen(reply);
        }
        return helper_request(c, cmd, reply, cap);
    }

    /* A late reply to an earlier, timed-out request must not answer this one. */
    while ((n = recv_one(c, rbuf, sizeof rbuf)) >= 0)
        if (is_event(rbuf, (size_t)n)) queue_event(c, rbuf, (size_t)n);

    memcpy(cbuf, cmd, len);
    if (send(c->fd, cbuf, len, 0) < 0) {
        int e = errno;
        wipe(cbuf, sizeof cbuf);
        errno = e == EAGAIN ? ETIMEDOUT : e;
        return -1;
    }
    wipe(cbuf, sizeof cbuf);

    deadline = now_ms() + timeout_ms;
    for (;;) {
        struct pollfd p = { c->fd, POLLIN, 0 };
        long left = deadline - now_ms();
        if (left < 0) left = 0;
        if (poll(&p, 1, (int)left) < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (p.revents & POLLIN) {
            n = recv_one(c, rbuf, sizeof rbuf);
            if (n < 0) {
                if (errno == EAGAIN || errno == EINTR) continue;
                return -1;               /* e.g. ECONNREFUSED: daemon gone */
            }
            if (is_event(rbuf, (size_t)n)) { queue_event(c, rbuf, (size_t)n); continue; }
            if ((size_t)n > cap - 1) n = (int)(cap - 1);
            memcpy(reply, rbuf, (size_t)n);
            reply[n] = '\0';
            rc = n;
            break;
        }
        if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            char tmp[8];
            /* a pending ECONNREFUSED is reported by the next recv */
            if (recv(c->fd, tmp, sizeof tmp, 0) < 0 && errno != EAGAIN) return -1;
            continue;
        }
        if (now_ms() >= deadline) { errno = ETIMEDOUT; return -1; }
    }
    return rc;
}

int wifi_ctl_poll_event(WifiCtl *c, char *ev, size_t cap)
{
    char rbuf[WIFI_CTL_EVENT_LEN * 2];
    const char *src;
    int n;

    if (!c || c->fd < 0 || !ev || cap == 0) return 0;
    if (c->helper) {
        helper_pump(c);
        if (c->ev_count == 0) return 0;
    } else if (c->ev_count == 0) {
        for (;;) {
            n = recv_one(c, rbuf, sizeof rbuf);
            if (n < 0) return 0;
            if (is_event(rbuf, (size_t)n)) { queue_event(c, rbuf, (size_t)n); break; }
            /* a stray non-event datagram (late reply): drop it */
        }
    }
    src = c->events[c->ev_head];
    if (is_event(src, strlen(src))) src += 3;
    snprintf(ev, cap, "%s", src);
    c->ev_head = (c->ev_head + 1) % WIFI_CTL_EVENTQ;
    c->ev_count--;
    return 1;
}

static int req_ok(WifiCtl *c, const char *cmd)
{
    char r[64];
    int n = wifi_ctl_request(c, cmd, r, sizeof r, WIFI_CTL_TIMEOUT_MS);
    if (n < 0) return -1;
    return strncmp(r, "OK", 2) == 0 ? 0 : -1;
}

static int req_id(WifiCtl *c, const char *cmd, int id)
{
    char b[96];
    snprintf(b, sizeof b, "%s %d", cmd, id);
    return req_ok(c, b);
}

int wifi_ctl_attach(WifiCtl *c)
{
    if (req_ok(c, "ATTACH") < 0) return -1;
    c->attached = true;
    return 0;
}

int wifi_ctl_ping(WifiCtl *c)
{
    char r[32];
    if (wifi_ctl_request(c, "PING", r, sizeof r, WIFI_CTL_TIMEOUT_MS) < 0) return -1;
    return strncmp(r, "PONG", 4) == 0 ? 0 : -1;
}

int wifi_ctl_scan(WifiCtl *c) { return req_ok(c, "SCAN"); }

int wifi_ctl_scan_results(WifiCtl *c, char *r, size_t cap)
{ return wifi_ctl_request(c, "SCAN_RESULTS", r, cap, WIFI_CTL_MAX_TIMEOUT_MS); }

int wifi_ctl_status(WifiCtl *c, char *r, size_t cap)
{ return wifi_ctl_request(c, "STATUS", r, cap, WIFI_CTL_TIMEOUT_MS); }

int wifi_ctl_list_networks(WifiCtl *c, char *r, size_t cap)
{ return wifi_ctl_request(c, "LIST_NETWORKS", r, cap, WIFI_CTL_TIMEOUT_MS); }

int wifi_ctl_add_network(WifiCtl *c)
{
    char r[32];
    int id;
    if (wifi_ctl_request(c, "ADD_NETWORK", r, sizeof r, WIFI_CTL_TIMEOUT_MS) < 0) return -1;
    if (sscanf(r, "%d", &id) != 1 || id < 0) return -1;
    return id;
}

int wifi_ctl_set_network(WifiCtl *c, int id, const char *var, const char *value)
{
    char b[WIFI_CTL_CMD_MAX], r[64];
    int n, rc;
    if (!var || !value || id < 0) { errno = EINVAL; return -1; }
    n = snprintf(b, sizeof b, "SET_NETWORK %d %s %s", id, var, value);
    if (n < 0 || (size_t)n >= sizeof b) { wipe(b, sizeof b); errno = EINVAL; return -1; }
    rc = wifi_ctl_request(c, b, r, sizeof r, WIFI_CTL_TIMEOUT_MS);
    wipe(b, sizeof b);
    if (rc < 0) return -1;
    return strncmp(r, "OK", 2) == 0 ? 0 : -1;
}

int wifi_ctl_set_psk(WifiCtl *c, int id, const char *pw)
{
    char q[WIFI_CTL_CMD_MAX / 2];
    int n, rc;
    const char *p;
    if (!pw) { errno = EINVAL; return -1; }
    for (p = pw; *p; p++)
        if ((unsigned char)*p < 0x20 || *p == 0x7f) { errno = EINVAL; return -1; }
    n = snprintf(q, sizeof q, "\"%s\"", pw);
    if (n < 0 || (size_t)n >= sizeof q) { wipe(q, sizeof q); errno = EINVAL; return -1; }
    rc = wifi_ctl_set_network(c, id, "psk", q);
    wipe(q, sizeof q);
    return rc;
}

int wifi_ctl_enable_network(WifiCtl *c, int id) { return req_id(c, "ENABLE_NETWORK", id); }
int wifi_ctl_select_network(WifiCtl *c, int id) { return req_id(c, "SELECT_NETWORK", id); }
int wifi_ctl_remove_network(WifiCtl *c, int id) { return req_id(c, "REMOVE_NETWORK", id); }
int wifi_ctl_disconnect(WifiCtl *c)             { return req_ok(c, "DISCONNECT"); }
int wifi_ctl_save_config(WifiCtl *c)            { return req_ok(c, "SAVE_CONFIG"); }

int wifi_ctl_send_nb(WifiCtl *c, const char *cmd)
{
    size_t len;
    if (!c || c->fd < 0) { errno = EBADF; return -1; }
    len = cmd ? strlen(cmd) : 0;
    if (len == 0 || len >= WIFI_CTL_CMD_MAX || strchr(cmd, '\n')) { errno = EINVAL; return -1; }
    if (c->helper) {
        helper_pump(c);
        if (c->eof) { errno = ECONNREFUSED; return -1; }   /* the events helper is gone: reconnect */
        if (strcmp(cmd, "ATTACH") == 0) {
            memcpy(c->pending, "OK", 3);
            c->pending_len = 2;
            return 0;
        }
        c->pending_len = helper_request(c, cmd, c->pending, sizeof c->pending);
        if (c->pending_len < 0) { int e = errno; c->pending_len = -1; errno = e; return -1; }
        return 0;
    }
    return send(c->fd, cmd, len, MSG_DONTWAIT) < 0 ? -1 : 0;
}

int wifi_ctl_reply_nb(WifiCtl *c, char *reply, size_t cap)
{
    char rbuf[WIFI_CTL_REPLY_MAX];
    int n;
    if (!c || c->fd < 0) { errno = EBADF; return -1; }
    if (!reply || cap == 0) { errno = EINVAL; return -1; }
    if (c->helper) {
        helper_pump(c);
        if (c->pending_len >= 0) {
            n = c->pending_len;
            if ((size_t)n > cap - 1) n = (int)(cap - 1);
            memcpy(reply, c->pending, (size_t)n);
            reply[n] = '\0';
            c->pending_len = -1;
            return n;
        }
        errno = c->eof ? ECONNREFUSED : EAGAIN;
        return -1;
    }
    while ((n = recv_one(c, rbuf, sizeof rbuf)) >= 0) {
        if (is_event(rbuf, (size_t)n)) { queue_event(c, rbuf, (size_t)n); continue; }
        if ((size_t)n > cap - 1) n = (int)(cap - 1);
        memcpy(reply, rbuf, (size_t)n);
        reply[n] = '\0';
        return n;
    }
    return -1;                                   /* errno from recv: EAGAIN = nothing yet */
}

void wifi_ctl_close_nb(WifiCtl *c)
{
    if (c->fd >= 0 && c->attached && !c->helper)
        send(c->fd, "DETACH", 6, MSG_DONTWAIT);  /* the daemon drops a dead client anyway */
    c->attached = false;
    wifi_ctl_close(c);
}
