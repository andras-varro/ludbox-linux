/* Host-side regression for the Wi-Fi page's wpa_supplicant control client
 * (control_panel/wifi_ctl.c).
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I. \
 *       -o build/wifi_ctl_test tests/wifi_ctl_test.c control_panel/wifi_ctl.c && ./build/wifi_ctl_test
 *
 * A forked fake daemon binds a datagram socket in a mkdtemp directory and
 * answers by command text (the real wpa_supplicant answers a datagram to the
 * sender's address).  Every command it receives is appended to a log file in
 * that directory, so the test can assert the exact bytes on the wire.
 *
 *   A  request/reply: PING, STATUS, ATTACH, ADD_NETWORK id, SET_NETWORK ok;
 *   B  the wire bytes: SET_NETWORK psk is quoted, ids are decimal, and a
 *      command with a newline is refused without being sent;
 *   C  a daemon that never answers: ETIMEDOUT within the clamp, even when
 *      the caller asks for 5 s;
 *   D  an unsolicited event ahead of a reply is queued, not returned as the
 *      reply, and wifi_ctl_poll_event() hands it back with "<3>" stripped;
 *      an event after the reply (SCAN, then SCAN-RESULTS) is found by poll;
 *   E  a late reply to a timed-out request does not answer the next one;
 *   F  a big reply (SCAN_RESULTS-sized) arrives whole; a small cap truncates
 *      and NUL-terminates;
 *   G  a missing socket: open fails ENOENT; a stale socket (daemon gone):
 *      open fails ECONNREFUSED, or a request on a live client does;
 *   H  close unlinks the client socket and the event queue is bounded;
 *   I  helper mode (not root): events from a fake `arca_priv wifi-events`, commands through a fake
 *      `wifi-ctl`, ATTACH answered locally, EOF of the events helper reads as a dead socket, and a
 *      ctrl folder the caller cannot search still opens through the helper.
 */
#define _GNU_SOURCE
#include "control_panel/wifi_ctl.h"
#include "common/priv_client.h"

#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#include <time.h>
#include <unistd.h>

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; \
    printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static char dir[128], sockpath[160], logpath[160];

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)(t.tv_sec % 100000) * 1000L + t.tv_nsec / 1000000L;
}

static void reply(int fd, struct sockaddr_un *to, socklen_t tl, const char *s, size_t n)
{
    sendto(fd, s, n, 0, (struct sockaddr *)to, tl);
}
#define REPLY(s) reply(fd, &from, fl, s, strlen(s))

static void daemon_main(int fd)
{
    char buf[1024];
    for (;;) {
        struct sockaddr_un from;
        socklen_t fl = sizeof from;
        ssize_t n = recvfrom(fd, buf, sizeof buf - 1, 0, (struct sockaddr *)&from, &fl);
        FILE *lf;
        if (n <= 0) continue;
        buf[n] = '\0';
        lf = fopen(logpath, "a");
        if (lf) { fprintf(lf, "%s\n", buf); fclose(lf); }
        if (!strcmp(buf, "QUIT")) _exit(0);
        else if (!strcmp(buf, "PING")) REPLY("PONG\n");
        else if (!strcmp(buf, "ATTACH")) REPLY("OK\n");
        else if (!strcmp(buf, "DETACH")) REPLY("OK\n");
        else if (!strcmp(buf, "STATUS")) REPLY("wpa_state=COMPLETED\nssid=Home\n");
        else if (!strcmp(buf, "ADD_NETWORK")) REPLY("3\n");
        else if (!strncmp(buf, "SET_NETWORK ", 12)) REPLY("OK\n");
        else if (!strcmp(buf, "SCAN")) {
            REPLY("OK\n");
            REPLY("<3>CTRL-EVENT-SCAN-STARTED ");
            REPLY("<3>CTRL-EVENT-SCAN-RESULTS ");
        } else if (!strcmp(buf, "EVENTFIRST")) {
            REPLY("<3>CTRL-EVENT-CONNECTED - Connection to aa:bb completed");
            REPLY("OK\n");
        } else if (!strcmp(buf, "FLOOD")) {
            int i;
            for (i = 0; i < 20; i++) {
                char e[64];
                snprintf(e, sizeof e, "<3>EV%d", i);
                REPLY(e);
            }
            REPLY("OK\n");
        } else if (!strcmp(buf, "LATE")) {
            usleep(300000);
            REPLY("OLD\n");
        } else if (!strcmp(buf, "BIG")) {
            static char big[6000];
            memset(big, 'x', sizeof big - 1);
            big[sizeof big - 2] = '\n';
            reply(fd, &from, fl, big, sizeof big - 1);
        }
        /* anything else (SILENT): no answer */
    }
}

static int logcount(const char *needle)
{
    char line[1024];
    int n = 0;
    FILE *f = fopen(logpath, "r");
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (!strcmp(line, needle)) n++;
    }
    fclose(f);
    return n;
}

static int count_arca_sockets(void)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0;
    if (!d) return -1;
    while ((e = readdir(d))) if (!strncmp(e->d_name, "arca-wifi-", 10)) n++;
    closedir(d);
    return n;
}


/* Helper mode (not root): events from `arca_priv wifi-events`, commands through `arca_priv wifi-ctl`.  The
 * helper is a shell script standing in for arca_priv. */
static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); }
    chmod(path, 0755);
}

static int wait_event(WifiCtl *c, char *ev, size_t cap)
{
    for (int i = 0; i < 100; i++) {
        if (wifi_ctl_poll_event(c, ev, cap)) return 1;
        usleep(20000);
    }
    return 0;
}

static void helper_mode_tests(void)
{
    char hd[128], fake[160], hlog[160], ctrl[160], sock[200], r[WIFI_CTL_REPLY_MAX], ev[300];
    WifiCtl c;
    const char *tmp = getenv("TMPDIR");
    int n;

    snprintf(hd, sizeof hd, "%s/wcht-XXXXXX", tmp ? tmp : "/tmp");
    if (!mkdtemp(hd)) { CHECK(0, "mkdtemp"); return; }
    snprintf(fake, sizeof fake, "%s/arca_priv", hd);
    snprintf(hlog, sizeof hlog, "%s/log", hd);
    snprintf(ctrl, sizeof ctrl, "%s/ctrl", hd);
    snprintf(sock, sizeof sock, "%s/wlan0", ctrl);
    mkdir(ctrl, 0755);
    setenv("WCHT_LOG", hlog, 1);
    write_file(fake,
        "#!/bin/sh\n"
        "case \"$1\" in\n"
        " wifi-events)\n"
        "  echo \"<3>CTRL-EVENT-SCAN-RESULTS\"; echo \"<3>CTRL-EVENT-CONNECTED\"\n"
        "  [ -n \"$WCHT_ONESHOT\" ] && exit 0\n"
        "  while sleep 1; do echo \"<4>tick\"; done ;;\n"
        " wifi-ctl)\n"
        "  read -r cmd; echo \"$2 $cmd\" >> \"$WCHT_LOG\"\n"
        "  case \"$cmd\" in\n"
        "   PING) echo PONG ;;\n"
        "   STATUS) printf 'wpa_state=COMPLETED\\nssid=x\\n' ;;\n"
        "   SET_NETWORK*) echo OK ;;\n"
        "   *) exit 2 ;;\n"
        "  esac ;;\n"
        "esac\n");
    wifi_ctl_set_mode(WIFI_CTL_HELPER);
    priv_client_set_helper_path(fake);

    n = wifi_ctl_open(&c, ctrl, "wlan0", NULL);
    CHECK(n == -1 && errno == ENOENT, "helper mode: no socket file -> ENOENT (rc=%d errno=%d)", n, errno);
    write_file(sock, "");
    CHECK(wifi_ctl_open(&c, ctrl, "wlan0", NULL) == 0 && wifi_ctl_is_open(&c), "helper mode: open");

    CHECK(wait_event(&c, ev, sizeof ev) && !strcmp(ev, "CTRL-EVENT-SCAN-RESULTS"), "first event from the helper, got '%s'", ev);
    CHECK(wifi_ctl_poll_event(&c, ev, sizeof ev) == 1 && !strcmp(ev, "CTRL-EVENT-CONNECTED"), "second event, got '%s'", ev);

    n = wifi_ctl_request(&c, "PING", r, sizeof r, 150);
    CHECK(n == 4 && !strcmp(r, "PONG"), "PING through wifi-ctl (n=%d '%s')", n, n > 0 ? r : "");
    n = wifi_ctl_status(&c, r, sizeof r);
    CHECK(n > 0 && strstr(r, "wpa_state=COMPLETED"), "STATUS through wifi-ctl");
    CHECK(wifi_ctl_set_network(&c, 0, "ssid", "\"abc\"") == 0, "SET_NETWORK accepted");
    n = wifi_ctl_request(&c, "BOGUS", r, sizeof r, 150);
    CHECK(n == -1, "refused command fails (n=%d)", n);
    CHECK(wifi_ctl_attach(&c) == 0 && c.attached, "ATTACH is answered locally");
    {
        char log[1024] = "";
        FILE *f = fopen(hlog, "r");
        if (f) { size_t k = fread(log, 1, sizeof log - 1, f); log[k] = 0; fclose(f); }
        CHECK(strstr(log, "wlan0 PING\n") && strstr(log, "wlan0 SET_NETWORK 0 ssid \"abc\"\n"), "wire text reached the helper: %s", log);
        CHECK(!strstr(log, "ATTACH"), "ATTACH never reaches wifi-ctl");
    }

    CHECK(wifi_ctl_send_nb(&c, "ATTACH") == 0, "send_nb ATTACH");
    n = wifi_ctl_reply_nb(&c, r, sizeof r);
    CHECK(n == 2 && !strcmp(r, "OK"), "reply_nb gives OK (n=%d)", n);
    n = wifi_ctl_reply_nb(&c, r, sizeof r);
    CHECK(n == -1 && errno == EAGAIN, "nothing pending -> EAGAIN");
    CHECK(wifi_ctl_send_nb(&c, "STATUS") == 0, "send_nb STATUS");
    n = wifi_ctl_reply_nb(&c, r, sizeof r);
    CHECK(n > 0 && strstr(r, "ssid=x"), "reply_nb gives the status text");
    wifi_ctl_close_nb(&c);
    CHECK(!wifi_ctl_is_open(&c), "closed");

    /* the events helper exits: EOF reads as a dead socket */
    setenv("WCHT_ONESHOT", "1", 1);
    CHECK(wifi_ctl_open(&c, ctrl, "wlan0", NULL) == 0, "reopen with a one-shot helper");
    CHECK(wait_event(&c, ev, sizeof ev), "event before EOF");
    for (int i = 0; i < 100 && !c.eof; i++) { wifi_ctl_poll_event(&c, ev, sizeof ev); usleep(20000); }
    n = wifi_ctl_send_nb(&c, "STATUS");
    CHECK(n == -1 && errno == ECONNREFUSED, "send_nb after EOF -> ECONNREFUSED (rc=%d errno=%d)", n, errno);
    n = wifi_ctl_reply_nb(&c, r, sizeof r);
    CHECK(n == -1 && errno == ECONNREFUSED, "reply_nb after EOF -> ECONNREFUSED");
    wifi_ctl_close(&c);
    unsetenv("WCHT_ONESHOT");

    /* a ctrl folder the caller cannot search (root's 0750 on the device): the helper still opens;
     * a root runner drops to nobody in the child, because access() ignores modes for root */
    {
        char locked[160], lsock[200];
        pid_t pid;
        int st = 0;

        snprintf(locked, sizeof locked, "%s/locked", hd);
        snprintf(lsock, sizeof lsock, "%s/wlan0", locked);
        mkdir(locked, 0755);
        write_file(lsock, "");
        chmod(locked, 0);
        chmod(hd, 0755);
        pid = fork();
        if (pid == 0) {
            WifiCtl lc;
            char lev[300] = "";
            if (geteuid() == 0 && (setgid(65534) != 0 || setuid(65534) != 0)) _exit(3);
            if (wifi_ctl_open(&lc, locked, "wlan0", NULL) != 0) _exit(1);
            if (!wait_event(&lc, lev, sizeof lev) || strcmp(lev, "CTRL-EVENT-SCAN-RESULTS")) _exit(2);
            wifi_ctl_close(&lc);
            _exit(0);
        }
        CHECK(pid > 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0,
              "helper mode: unsearchable ctrl folder opens through the helper (child exit %d)",
              WIFEXITED(st) ? WEXITSTATUS(st) : -1);
        chmod(locked, 0755); unlink(lsock); rmdir(locked);
    }

    wifi_ctl_set_mode(WIFI_CTL_DIRECT);
    priv_client_set_helper_path(NULL);
    unlink(sock); rmdir(ctrl); unlink(fake); unlink(hlog); rmdir(hd);
}

int main(void)
{
    WifiCtl c, c2;
    wifi_ctl_set_mode(WIFI_CTL_DIRECT);
    char r[WIFI_CTL_REPLY_MAX], ev[300];
    const char *tmp = getenv("TMPDIR");
    struct sockaddr_un a;
    pid_t pid;
    int fd, n, id, i;
    long t0, dt;

    snprintf(dir, sizeof dir, "%s/wifi_ctl_XXXXXX", tmp && *tmp ? tmp : "/tmp");
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 2; }
    snprintf(sockpath, sizeof sockpath, "%s/wlan0", dir);
    snprintf(logpath, sizeof logpath, "%s/wire.log", dir);

    /* G first half: nothing bound yet. */
    n = wifi_ctl_open(&c, dir, "wlan0", dir);
    CHECK(n == -1 && errno == ENOENT, "missing socket: rc=%d errno=%d", n, errno);
    CHECK(!wifi_ctl_is_open(&c), "failed open leaves the client closed");
    CHECK(count_arca_sockets() == 0, "failed open leaves no client socket behind");
    CHECK(wifi_ctl_request(&c, "PING", r, sizeof r, 100) == -1 && errno == EBADF,
          "request on a closed client is EBADF");

    fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    if (strlen(sockpath) >= sizeof a.sun_path) { fprintf(stderr, "TMPDIR too long\n"); return 2; }
    strcpy(a.sun_path, sockpath);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0) { perror("bind"); return 2; }
    pid = fork();
    if (pid == 0) { daemon_main(fd); _exit(0); }
    close(fd);

    CHECK(wifi_ctl_open(&c, dir, "wlan0", dir) == 0, "open against the fake daemon");
    CHECK(count_arca_sockets() == 1, "one client socket bound");

    /* A */
    CHECK(wifi_ctl_ping(&c) == 0, "PING -> PONG");
    n = wifi_ctl_status(&c, r, sizeof r);
    CHECK(n > 0 && strstr(r, "wpa_state=COMPLETED") && strstr(r, "ssid=Home"),
          "STATUS raw text returned (n=%d)", n);
    CHECK(wifi_ctl_attach(&c) == 0 && c.attached, "ATTACH");
    id = wifi_ctl_add_network(&c);
    CHECK(id == 3, "ADD_NETWORK id %d", id);

    /* B */
    CHECK(wifi_ctl_set_network(&c, id, "ssid", "486f6d65") == 0, "SET_NETWORK ssid");
    CHECK(wifi_ctl_set_psk(&c, id, "hunter2 pass") == 0, "SET_NETWORK psk");
    CHECK(logcount("SET_NETWORK 3 ssid 486f6d65") == 1, "ssid sent bare, hex");
    CHECK(logcount("SET_NETWORK 3 psk \"hunter2 pass\"") == 1, "psk sent quoted");
    CHECK(logcount("ADD_NETWORK") == 1 && logcount("ATTACH") == 1, "bare commands");
    CHECK(wifi_ctl_set_psk(&c, id, "bad\nline") == -1 && errno == EINVAL, "newline psk refused");
    CHECK(wifi_ctl_request(&c, "PING\nSAVE_CONFIG", r, sizeof r, 100) == -1 && errno == EINVAL,
          "newline in a command refused");
    CHECK(logcount("SAVE_CONFIG") == 0, "refused command never reached the daemon");

    /* C: silence; clamp holds even for a 5 s ask */
    t0 = now_ms();
    n = wifi_ctl_request(&c, "SILENT", r, sizeof r, 5000);
    dt = now_ms() - t0;
    CHECK(n == -1 && errno == ETIMEDOUT, "silent daemon: rc=%d errno=%d", n, errno);
    CHECK(dt >= 150 && dt <= 400, "timeout clamped to ~%d ms, took %ld ms", WIFI_CTL_MAX_TIMEOUT_MS, dt);
    t0 = now_ms();
    n = wifi_ctl_request(&c, "SILENT", r, sizeof r, 30);
    dt = now_ms() - t0;
    CHECK(n == -1 && errno == ETIMEDOUT && dt < 120, "short timeout honoured (%ld ms)", dt);
    CHECK(wifi_ctl_ping(&c) == 0, "client usable after a timeout");

    /* D: event before the reply */
    n = wifi_ctl_request(&c, "EVENTFIRST", r, sizeof r, 150);
    CHECK(n == 3 && !strcmp(r, "OK\n"), "event not returned as the reply (n=%d r=%.20s)", n, n > 0 ? r : "");
    CHECK(wifi_ctl_poll_event(&c, ev, sizeof ev) == 1 &&
          !strncmp(ev, "CTRL-EVENT-CONNECTED", 20), "queued event recovered, prefix stripped: %s", ev);
    CHECK(wifi_ctl_poll_event(&c, ev, sizeof ev) == 0, "no more events");
    /* fire-and-poll scan */
    CHECK(wifi_ctl_scan(&c) == 0, "SCAN -> OK");
    usleep(30000);
    {
        int started = 0, results = 0;
        while (wifi_ctl_poll_event(&c, ev, sizeof ev)) {
            if (!strncmp(ev, "CTRL-EVENT-SCAN-STARTED", 23)) started++;
            if (!strncmp(ev, "CTRL-EVENT-SCAN-RESULTS", 23)) results++;
        }
        CHECK(started == 1 && results == 1, "scan events polled (started=%d results=%d)", started, results);
    }
    /* queue bound: 20 events then a reply keeps the newest WIFI_CTL_EVENTQ */
    n = wifi_ctl_request(&c, "FLOOD", r, sizeof r, 150);
    CHECK(n == 3 && !strcmp(r, "OK\n"), "reply after a flood");
    for (i = 0; wifi_ctl_poll_event(&c, ev, sizeof ev); i++)
        if (i == 0) CHECK(!strcmp(ev, "EV12"), "oldest dropped, first kept is %s", ev);
    CHECK(i == WIFI_CTL_EVENTQ, "queue bounded at %d (got %d)", WIFI_CTL_EVENTQ, i);

    /* E: a late reply must not answer the next request */
    n = wifi_ctl_request(&c, "LATE", r, sizeof r, 50);
    CHECK(n == -1 && errno == ETIMEDOUT, "LATE times out");
    usleep(400000);                                  /* the OLD reply is now queued */
    n = wifi_ctl_request(&c, "PING", r, sizeof r, 150);
    CHECK(n > 0 && !strcmp(r, "PONG\n"), "stale reply dropped, got '%.10s'", n > 0 ? r : "");

    /* F */
    n = wifi_ctl_request(&c, "BIG", r, sizeof r, 150);
    CHECK(n == 5999 && r[n - 1] == '\n' && r[0] == 'x', "big reply whole (n=%d)", n);
    {
        char small[16];
        n = wifi_ctl_request(&c, "BIG", small, sizeof small, 150);
        CHECK(n == 15 && small[15] == '\0', "small cap truncates and terminates (n=%d)", n);
    }

    /* H (part): close unlinks and detaches */
    wifi_ctl_close(&c);
    CHECK(!wifi_ctl_is_open(&c) && count_arca_sockets() == 0, "close unlinks the client socket");
    CHECK(logcount("DETACH") == 1, "close detaches an attached client");

    /* G second half: daemon gone, socket file stale */
    CHECK(wifi_ctl_open(&c2, dir, "wlan0", dir) == 0, "reopen");
    {
        int s = socket(AF_UNIX, SOCK_DGRAM, 0);   /* second sender asks the daemon to quit */
        sendto(s, "QUIT", 4, 0, (struct sockaddr *)&a, sizeof a);
        close(s);
    }
    waitpid(pid, NULL, 0);
    n = wifi_ctl_request(&c2, "PING", r, sizeof r, 150);
    CHECK(n == -1 && errno == ECONNREFUSED, "live client, dead daemon: rc=%d errno=%d", n, errno);
    wifi_ctl_close(&c2);
    n = wifi_ctl_open(&c, dir, "wlan0", dir);
    CHECK(n == -1 && errno == ECONNREFUSED, "stale socket: rc=%d errno=%d", n, errno);
    CHECK(wifi_ctl_open(&c, dir, "a/b", dir) == -1 && errno == EINVAL, "iface with a slash refused");

    helper_mode_tests();
    unlink(sockpath);
    unlink(logpath);
    rmdir(dir);
    printf("wifi_ctl_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
