/*
 * http_fetch.h - download one https URL to a file, following a bounded number of redirects.
 *
 * Sits on common/http.c (so TLS verification is always on and is redone for every hop's host).
 * GitHub answers releases/latest/download/... with a 302 to another host, so a plain GET is
 * not enough. Rules: https only, at most HTTP_FETCH_MAX_HOPS redirects, never to http://,
 * a relative Location stays on the same host. Blocking; for a tool, not a frame loop.
 */
#ifndef HTTP_FETCH_H
#define HTTP_FETCH_H
#include <stddef.h>

#define HTTP_FETCH_MAX_HOPS 5

enum {
    HTTP_FETCH_OK        = 0,
    HTTP_FETCH_NETWORK   = -1,  /* connect, TLS, timeout or a short read */
    HTTP_FETCH_REFUSED   = -2,  /* a URL or redirect this module will not follow */
    HTTP_FETCH_NO_SPACE  = -3,  /* less than the file plus the margin is free */
    HTTP_FETCH_STATUS    = -4,  /* the final reply was not 200 */
    HTTP_FETCH_IO        = -5   /* cannot write the output */
};

/* Download `url` to `out_path`; a partial file is unlinked on failure. `min_free` bytes must
 * remain free beyond the announced size. `err` receives a one-line reason. Returns an
 * HTTP_FETCH_* code. */
int http_fetch_file(const char *url, const char *out_path, long long min_free,
                    int total_timeout_ms, char *err, size_t errn);

/* As http_fetch_file, and on success `hop_urls` receives every URL requested, in order, one per
 * line: the start URL, then each redirect target (empty on a failure; NULL/0 to not ask). A caller
 * can read the release tag out of a hop: GitHub redirects releases/latest/download/<name> to
 * releases/download/<tag>/<name>, and that to an asset host whose URL carries no tag (measured). */
int http_fetch_file_ex(const char *url, const char *out_path, long long min_free,
                       int total_timeout_ms, char *err, size_t errn, char *hop_urls, size_t hopn);

/* The byte size the final resource announces (Content-Length of the reply after the redirects), without downloading the body.
 * Same redirect, https-only and error rules as http_fetch_file. HTTP_FETCH_STATUS when no size is announced. */
int http_fetch_size(const char *url, int total_timeout_ms, char *err, size_t errn, long long *size);

/* Optional byte-progress file for the next downloads in this process: while the body streams,
 * one line "<got> <total>" (total -1 when unannounced) is rewritten atomically (tmp + rename) at most
 * every 500 ms and once at the end. NULL or "" turns it off (the default). The file is not removed here. */
void http_fetch_set_progress_file(const char *path);

/* Pure, exposed for tests: split "https://host[:port]/path". 0 on success. */
int http_fetch_parse_url(const char *url, char *host, size_t hostn, int *port, char *path, size_t pathn);
#endif
