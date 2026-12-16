/* http_fetch.c - see http_fetch.h */
#include "http_fetch.h"
#include "http.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

static char g_progress[1024];

void http_fetch_set_progress_file(const char *path)
{
    if (path && strlen(path) < sizeof g_progress) strcpy(g_progress, path); else g_progress[0] = 0;
}

static void write_progress(long long got, long long total)
{
    char tmp[sizeof g_progress + 8];
    if (!g_progress[0]) return;
    snprintf(tmp, sizeof tmp, "%s.tmp", g_progress);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "%lld %lld\n", got, total);
    if (fclose(f) != 0 || rename(tmp, g_progress) != 0) unlink(tmp);
}

static void seterr(char *err, size_t n, const char *fmt, const char *a)
{
    if (err && n) snprintf(err, n, fmt, a ? a : "");
}

int http_fetch_parse_url(const char *url, char *host, size_t hostn, int *port, char *path, size_t pathn)
{
    if (!url || strncmp(url, "https://", 8) != 0) return -1;
    const char *p = url + 8, *e = p;
    while (*e && *e != '/' && *e != ':') {
        char c = *e;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return -1;
        e++;
    }
    size_t hl = (size_t)(e - p);
    if (hl == 0 || hl >= hostn) return -1;
    memcpy(host, p, hl); host[hl] = 0;
    *port = 443;
    if (*e == ':') {
        long v = 0; e++;
        if (*e < '0' || *e > '9') return -1;
        while (*e >= '0' && *e <= '9') { v = v * 10 + (*e - '0'); if (v > 65535) return -1; e++; }
        if (v < 1) return -1;
        *port = (int)v;
    }
    if (*e && *e != '/') return -1;
    const char *q = *e ? e : "/";
    for (const char *c = q; *c; c++) if ((unsigned char)*c <= ' ' || *c == 0x7f) return -1;   /* no header injection */
    if (strlen(q) >= pathn) return -1;
    strcpy(path, q);
    return 0;
}

static long long ms_now(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int fetch_core(const char *url, const char *out_path, long long min_free,
                       int total_timeout_ms, char *err, size_t errn, char *hop_urls, size_t hopn, long long *size_only)
{
    char cur[1200], host[256], path[1200];
    int port, hops = 0;
    long long t0 = ms_now();
    if (strlen(url) >= sizeof cur) { seterr(err, errn, "url too long%s", ""); return HTTP_FETCH_REFUSED; }
    strcpy(cur, url);

    if (hop_urls && hopn) hop_urls[0] = 0;
    for (;;) {
        if (hop_urls && hopn) {   /* every URL asked, in order, one per line: the redirect chain, so a caller can read a hop (GitHub names the release tag only in the first) */
            size_t u = strlen(hop_urls);
            snprintf(hop_urls + u, hopn - u, "%s\n", cur);
        }
        if (http_fetch_parse_url(cur, host, sizeof host, &port, path, sizeof path) != 0) {
            seterr(err, errn, "refusing a non-https or malformed url: %s", cur);
            return HTTP_FETCH_REFUSED;
        }
        HttpReq r;
        http_init(&r);
        http_begin(&r, host, port, true, "GET", path, "User-Agent: arca-update\r\n", NULL, 0, HTTP_STREAM, NULL, 0);
        r.timeout_ms = 15000;
        r.defer_chunked = true;      /* a 404 page is chunked: judge the status first, refuse chunked only on a 200 */
        HttpPoll pr;
        while ((pr = http_poll(&r)) == HTTP_PENDING) {
            if (total_timeout_ms > 0 && ms_now() - t0 > total_timeout_ms) { seterr(err, errn, "timed out%s", ""); http_end(&r); return HTTP_FETCH_NETWORK; }
            usleep(5000);
        }
        if (pr != HTTP_DONE) { seterr(err, errn, "%s", http_error(&r)); http_end(&r); return HTTP_FETCH_NETWORK; }
        int st = http_status(&r);

        if (st == 301 || st == 302 || st == 303 || st == 307 || st == 308) {
            char loc[sizeof r.head.location];
            memcpy(loc, r.head.location, sizeof loc);
            http_end(&r);
            if (++hops > HTTP_FETCH_MAX_HOPS) { seterr(err, errn, "too many redirects%s", ""); return HTTP_FETCH_REFUSED; }
            if (loc[0] == 0) { seterr(err, errn, "redirect without a usable Location%s", ""); return HTTP_FETCH_REFUSED; }
            if (strncmp(loc, "https://", 8) == 0) {
                strcpy(cur, loc);
            } else if (loc[0] == '/' && loc[1] != '/') {
                if (strlen(host) + strlen(loc) + 16 >= sizeof cur) { seterr(err, errn, "redirect too long%s", ""); return HTTP_FETCH_REFUSED; }
                int w = snprintf(cur, sizeof cur, "https://%s:%d%s", host, port, loc);
                if (w < 0 || (size_t)w >= sizeof cur) { seterr(err, errn, "redirect too long%s", ""); return HTTP_FETCH_REFUSED; }
            } else {
                seterr(err, errn, "refusing a redirect that is not https: %s", loc);   /* an http:// downgrade lands here */
                return HTTP_FETCH_REFUSED;
            }
            continue;
        }
        if (st != 200 && hop_urls && hopn) hop_urls[0] = 0;   /* the list is for a success only */
        if (st != 200) { char b[16]; snprintf(b, sizeof b, "%d", st); seterr(err, errn, "http status %s", b); http_end(&r); return HTTP_FETCH_STATUS; }

        if (r.head.chunked) { seterr(err, errn, "chunked body refused (no chunk decoder; none measured on release assets)%s", ""); http_end(&r); return HTTP_FETCH_REFUSED; }
        long long want = r.head.content_length;     /* -1 when unannounced */
        if (size_only) {   /* the size of the final resource, after the redirects: the headers are enough, the body is never read */
            http_end(&r);
            if (want < 0) { seterr(err, errn, "the server did not announce a size%s", ""); return HTTP_FETCH_STATUS; }
            *size_only = want;
            return HTTP_FETCH_OK;
        }
        struct statvfs sv;
        char dir[1200];
        strncpy(dir, out_path, sizeof dir - 1); dir[sizeof dir - 1] = 0;
        char *sl = strrchr(dir, '/');
        if (sl) { if (sl == dir) sl[1] = 0; else *sl = 0; } else strcpy(dir, ".");
        if (statvfs(dir, &sv) != 0) { seterr(err, errn, "cannot stat the output directory%s", ""); http_end(&r); return HTTP_FETCH_IO; }
        long long freeb = (long long)sv.f_bavail * (long long)sv.f_frsize;
        if (freeb < (want > 0 ? want : 0) + min_free) { seterr(err, errn, "not enough free space%s", ""); http_end(&r); return HTTP_FETCH_NO_SPACE; }

        int fd = http_take_fd(&r);
        http_end(&r);
        if (fd < 0) { seterr(err, errn, "no body stream%s", ""); return HTTP_FETCH_NETWORK; }
        int of = open(out_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (of < 0) { seterr(err, errn, "cannot create the output file%s", ""); http_stream_close(fd); return HTTP_FETCH_IO; }

        char buf[16384];
        long long got = 0, last_progress = ms_now(), last_report = last_progress;
        write_progress(0, want);
        int rc = HTTP_FETCH_OK;
        for (;;) {
            struct pollfd pf = { fd, POLLIN, 0 };
            poll(&pf, 1, 500);
            ssize_t n = http_stream_read(fd, buf, sizeof buf);
            if (n > 0) {
                last_progress = ms_now();
                if (write(of, buf, (size_t)n) != n) { seterr(err, errn, "write failed%s", ""); rc = HTTP_FETCH_IO; break; }
                got += n;
                if (ms_now() - last_report >= 500) { write_progress(got, want); last_report = ms_now(); }
                continue;
            }
            if (n == 0) break;                                   /* end of stream */
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                if (ms_now() - last_progress > 30000) { seterr(err, errn, "stalled%s", ""); rc = HTTP_FETCH_NETWORK; break; }
                if (total_timeout_ms > 0 && ms_now() - t0 > total_timeout_ms) { seterr(err, errn, "timed out%s", ""); rc = HTTP_FETCH_NETWORK; break; }
                continue;
            }
            seterr(err, errn, "read failed%s", ""); rc = HTTP_FETCH_NETWORK; break;
        }
        http_stream_close(fd);
        write_progress(got, want);
        if (rc == HTTP_FETCH_OK && want >= 0 && got != want) { seterr(err, errn, "short body%s", ""); rc = HTTP_FETCH_NETWORK; }
        if (rc == HTTP_FETCH_OK && fsync(of) != 0) { seterr(err, errn, "fsync failed%s", ""); rc = HTTP_FETCH_IO; }
        if (close(of) != 0 && rc == HTTP_FETCH_OK) { seterr(err, errn, "close failed%s", ""); rc = HTTP_FETCH_IO; }
        if (rc != HTTP_FETCH_OK) unlink(out_path);
        return rc;
    }
}

int http_fetch_file_ex(const char *url, const char *out_path, long long min_free,
                       int total_timeout_ms, char *err, size_t errn, char *hop_urls, size_t hopn)
{
    return fetch_core(url, out_path, min_free, total_timeout_ms, err, errn, hop_urls, hopn, NULL);
}

/* A plain GET (no Range, no HEAD: GitHub's object storage signs its URLs and a GET is what is measured to work) whose body is
 * abandoned once the headers of the final, post-redirect reply are in. */
int http_fetch_size(const char *url, int total_timeout_ms, char *err, size_t errn, long long *size)
{
    return fetch_core(url, NULL, 0, total_timeout_ms, err, errn, NULL, 0, size);
}

int http_fetch_file(const char *url, const char *out_path, long long min_free,
                    int total_timeout_ms, char *err, size_t errn)
{
    return http_fetch_file_ex(url, out_path, min_free, total_timeout_ms, err, errn, NULL, 0);
}
