/*
 * http_fetch_test.c - host regression for common/http_fetch.c (the update downloader).
 *
 * A throwaway CA and one leaf (tls-ok.test) are generated with the `openssl` CLI into a
 * mkdtemp directory outside the repo; a loopback TLS server answers per request path with
 * a redirect, a body or an error. Names resolve to 127.0.0.1 through a getaddrinfo stub.
 *
 * Cases: plain 200; absolute 302; relative 302; chain of 307 then 302; redirect loop
 * (refused after HTTP_FETCH_MAX_HOPS); redirect to http:// (refused, nothing written);
 * redirect to a host-less "//x" (refused); redirect with no Location; 404; short body
 * (file removed); not enough free space; untrusted server; url parser; a non-https start URL.
 *
 *   gcc -Wall -Wextra -Wno-unused-parameter -I common -fsanitize=undefined \
 *       -o build/http_fetch_test tests/http_fetch_test.c common/http_fetch.c common/http.c \
 *       -lssl -lcrypto && timeout 120 ./build/http_fetch_test
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <openssl/ssl.h>
#include "http.h"
#include "http_fetch.h"

static int g_checks, g_failed;
#define CHECK(c) do { g_checks++; if (!(c)) { g_failed++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

int getaddrinfo(const char *node, const char *svc, const struct addrinfo *hints, struct addrinfo **res)
{
    (void)node; (void)svc; (void)hints;
    struct addrinfo *ai = calloc(1, sizeof(*ai) + sizeof(struct sockaddr_in));
    if (!ai) return EAI_MEMORY;
    struct sockaddr_in *sa = (struct sockaddr_in *)(void *)(ai + 1);
    sa->sin_family = AF_INET;
    sa->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ai->ai_family = AF_INET; ai->ai_socktype = SOCK_STREAM;
    ai->ai_addrlen = sizeof(*sa); ai->ai_addr = (struct sockaddr *)(void *)sa;
    *res = ai;
    return 0;
}
void freeaddrinfo(struct addrinfo *ai) { free(ai); }

static char g_dir[256];
static int g_port;
static unsigned char g_payload[70000];

static void sh(const char *cmd) { if (system(cmd) != 0) { printf("FAIL setup: %s\n", cmd); g_failed++; } }

static void make_pki(void)
{
    char c[1500], p[300];
    snprintf(p, sizeof p, "%s/ca.cnf", g_dir);
    FILE *f = fopen(p, "w");
    fprintf(f, "[req]\ndistinguished_name=dn\nx509_extensions=v3\nprompt=no\n[dn]\nCN=x\n"
               "[v3]\nbasicConstraints=critical,CA:TRUE\nkeyUsage=keyCertSign\nsubjectKeyIdentifier=hash\n");
    fclose(f);
    snprintf(p, sizeof p, "%s/leaf.ext", g_dir);
    f = fopen(p, "w");
    fprintf(f, "basicConstraints=CA:FALSE\nkeyUsage=digitalSignature\nextendedKeyUsage=serverAuth\nsubjectAltName=DNS:tls-ok.test\n");
    fclose(f);
    snprintf(c, sizeof c, "cd '%s' && openssl req -x509 -newkey rsa:2048 -nodes -config ca.cnf -subj /CN=ca -days 2 "
        "-keyout ca.key -out ca.pem >/dev/null 2>&1 && openssl req -new -newkey rsa:2048 -nodes -subj /CN=leaf "
        "-keyout leaf.key -out leaf.csr >/dev/null 2>&1 && openssl x509 -req -in leaf.csr -CA ca.pem -CAkey ca.key "
        "-CAcreateserial -days 2 -extfile leaf.ext -out leaf.pem >/dev/null 2>&1", g_dir);
    sh(c);
}

static void put(SSL *ssl, const void *b, size_t n)
{
    const char *p = b;
    while (n > 0) { int k = SSL_write(ssl, p, (int)(n > 4096 ? 4096 : n)); if (k <= 0) return; p += k; n -= (size_t)k; }
}

static void redir(SSL *ssl, int code, const char *loc)
{
    char h[600];
    int n = snprintf(h, sizeof h, "HTTP/1.1 %d Found\r\nLocation: %s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", code, loc);
    put(ssl, h, (size_t)n);
}

static void reply(SSL *ssl, const char *path)
{
    char h[600];
    int n;
    if (!strcmp(path, "/body") || !strcmp(path, "/short")) {
        n = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n", sizeof g_payload);
        put(ssl, h, (size_t)n);
        put(ssl, g_payload, !strcmp(path, "/body") ? sizeof g_payload : 1000);
        return;
    }
    if (!strcmp(path, "/cnope")) {   /* GitHub's 404 page arrives chunked when the request carries no User-Agent/Accept */
        static const char c[] = "HTTP/1.1 404 Not Found\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n9\r\nNot Found\r\n0\r\n\r\n";
        put(ssl, c, sizeof c - 1); return;
    }
    if (!strcmp(path, "/c200")) {
        static const char c[] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n5\r\nhello\r\n0\r\n\r\n";
        put(ssl, c, sizeof c - 1); return;
    }
    if (!strcmp(path, "/credir")) {
        static const char c[] = "HTTP/1.1 302 Found\r\nLocation: /body\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n0\r\n\r\n";
        put(ssl, c, sizeof c - 1); return;
    }
    if (!strcmp(path, "/abs")) { char l[200]; snprintf(l, sizeof l, "https://tls-ok.test:%d/body", g_port); redir(ssl, 302, l); return; }
    if (!strcmp(path, "/rel")) { redir(ssl, 302, "/body"); return; }
    if (!strcmp(path, "/chain")) { redir(ssl, 307, "/rel"); return; }
    if (!strcmp(path, "/loop")) { redir(ssl, 302, "/loop"); return; }
    if (!strcmp(path, "/down")) { redir(ssl, 302, "http://tls-ok.test/body"); return; }
    if (!strcmp(path, "/nohost")) { redir(ssl, 302, "//evil.test/body"); return; }
    if (!strcmp(path, "/noloc")) n = snprintf(h, sizeof h, "HTTP/1.1 302 Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    else n = snprintf(h, sizeof h, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    put(ssl, h, (size_t)n);
}

static void serve_conn(int lfd, SSL_CTX *c)
{
    int fd = accept(lfd, NULL, NULL);
    if (fd < 0) return;
    SSL *ssl = SSL_new(c);
    SSL_set_fd(ssl, fd);
    if (SSL_accept(ssl) == 1) {
        char req[2048]; size_t have = 0;
        while (have < sizeof req - 1) {
            int k = SSL_read(ssl, req + have, (int)(sizeof req - 1 - have));
            if (k <= 0) break;
            have += (size_t)k; req[have] = 0;
            if (strstr(req, "\r\n\r\n")) break;
        }
        char path[300] = "";
        if (sscanf(req, "GET %299s", path) == 1) reply(ssl, path);
        SSL_shutdown(ssl);
    }
    SSL_free(ssl); close(fd);
}

static pid_t start_server(int *lfd_out)
{
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int one = 1; setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(lfd, (struct sockaddr *)&a, sizeof a) != 0 || listen(lfd, 8) != 0) { printf("FAIL bind\n"); exit(1); }
    socklen_t l = sizeof a; getsockname(lfd, (struct sockaddr *)&a, &l);
    g_port = ntohs(a.sin_port);
    *lfd_out = lfd;
    fflush(stdout);
    pid_t p = fork();
    if (p == 0) {
        alarm(100); signal(SIGPIPE, SIG_IGN);
        SSL_CTX *c = SSL_CTX_new(TLS_server_method());
        char f1[300], f2[300];
        snprintf(f1, sizeof f1, "%s/leaf.pem", g_dir); snprintf(f2, sizeof f2, "%s/leaf.key", g_dir);
        if (SSL_CTX_use_certificate_chain_file(c, f1) != 1 || SSL_CTX_use_PrivateKey_file(c, f2, SSL_FILETYPE_PEM) != 1) _exit(2);
        for (;;) serve_conn(lfd, c);
    }
    return p;
}

static int fetch(const char *path, const char *out, long long min_free, char *err, size_t en)
{
    char url[300];
    snprintf(url, sizeof url, "https://tls-ok.test:%d%s", g_port, path);
    unlink(out);
    return http_fetch_file(url, out, min_free, 20000, err, en);
}

static int exists(const char *p) { struct stat s; return stat(p, &s) == 0; }
static long fsize(const char *p) { struct stat s; return stat(p, &s) == 0 ? (long)s.st_size : -1; }

int main(void)
{
    unsigned x = 777;
    for (size_t i = 0; i < sizeof g_payload; i++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; g_payload[i] = (unsigned char)(x >> 9); }
    snprintf(g_dir, sizeof g_dir, "/tmp/hfetchXXXXXX");
    if (!mkdtemp(g_dir)) { printf("FAIL mkdtemp\n"); return 1; }
    make_pki();
    char ca[300], out[300], err[200];
    snprintf(ca, sizeof ca, "%s/ca.pem", g_dir);
    snprintf(out, sizeof out, "%s/out.bin", g_dir);
    http_tls_set_ca_file(ca);
    int lfd; pid_t srv = start_server(&lfd);

    CHECK(fetch("/body", out, 0, err, sizeof err) == HTTP_FETCH_OK && fsize(out) == (long)sizeof g_payload);
    CHECK(fetch("/abs", out, 0, err, sizeof err) == HTTP_FETCH_OK && fsize(out) == (long)sizeof g_payload);
    CHECK(fetch("/rel", out, 0, err, sizeof err) == HTTP_FETCH_OK && fsize(out) == (long)sizeof g_payload);
    CHECK(fetch("/chain", out, 0, err, sizeof err) == HTTP_FETCH_OK && fsize(out) == (long)sizeof g_payload);
    {   /* every URL requested, in order, one per line (the release tag is in a middle hop); empty on a failure */
        char url[300], fin[300] = "stale";
        snprintf(url, sizeof url, "https://tls-ok.test:%d/chain", g_port);
        CHECK(http_fetch_file_ex(url, out, 0, 20000, err, sizeof err, fin, sizeof fin) == HTTP_FETCH_OK
              && strncmp(fin, url, strlen(url)) == 0 && fin[strlen(url)] == '\n'
              && strstr(fin, "/body\n") && strstr(fin, "/body\n") > strstr(fin, "/chain\n")
              && fin[strlen(fin) - 1] == '\n');
        snprintf(url, sizeof url, "https://tls-ok.test:%d/nope", g_port);
        CHECK(http_fetch_file_ex(url, out, 0, 20000, err, sizeof err, fin, sizeof fin) == HTTP_FETCH_STATUS && fin[0] == 0);
    }
    {   /* the size query: the announced length of the final resource after the redirects, no file written */
        char url[300];
        long long sz = -7;
        snprintf(url, sizeof url, "https://tls-ok.test:%d/chain", g_port);
        CHECK(http_fetch_size(url, 20000, err, sizeof err, &sz) == HTTP_FETCH_OK && sz == (long long)sizeof g_payload);
        snprintf(url, sizeof url, "https://tls-ok.test:%d/nope", g_port);
        sz = -7;
        CHECK(http_fetch_size(url, 20000, err, sizeof err, &sz) == HTTP_FETCH_STATUS && sz == -7);
        snprintf(url, sizeof url, "https://tls-ok.test:%d/loop", g_port);
        CHECK(http_fetch_size(url, 20000, err, sizeof err, &sz) == HTTP_FETCH_REFUSED && sz == -7);
        CHECK(http_fetch_size("http://tls-ok.test/body", 5000, err, sizeof err, &sz) == HTTP_FETCH_REFUSED);
    }
    {   /* the bytes are the bytes */
        FILE *f = fopen(out, "rb");
        unsigned char *b = malloc(sizeof g_payload);
        size_t n = f ? fread(b, 1, sizeof g_payload, f) : 0;
        CHECK(n == sizeof g_payload && memcmp(b, g_payload, n) == 0);
        free(b);
        if (f) fclose(f);
    }
    CHECK(fetch("/loop", out, 0, err, sizeof err) == HTTP_FETCH_REFUSED && !exists(out));
    CHECK(fetch("/down", out, 0, err, sizeof err) == HTTP_FETCH_REFUSED && !exists(out));
    CHECK(fetch("/nohost", out, 0, err, sizeof err) == HTTP_FETCH_REFUSED && !exists(out));
    CHECK(fetch("/noloc", out, 0, err, sizeof err) == HTTP_FETCH_REFUSED && !exists(out));
    CHECK(fetch("/nope", out, 0, err, sizeof err) == HTTP_FETCH_STATUS && !exists(out));
    CHECK(fetch("/cnope", out, 0, err, sizeof err) == HTTP_FETCH_STATUS && strstr(err, "404") && !exists(out));   /* chunked 404 is a status, never a chunked error */
    CHECK(fetch("/c200", out, 0, err, sizeof err) == HTTP_FETCH_REFUSED && strstr(err, "chunked") && !exists(out));
    CHECK(fetch("/credir", out, 0, err, sizeof err) == HTTP_FETCH_OK && fsize(out) == (long)sizeof g_payload);   /* a chunked redirect is still followed */
    CHECK(fetch("/short", out, 0, err, sizeof err) == HTTP_FETCH_NETWORK && !exists(out));
    CHECK(fetch("/body", out, 1LL << 50, err, sizeof err) == HTTP_FETCH_NO_SPACE && !exists(out));

    {   /* byte progress: "<got> <total>" in the named file, absent unless asked for */
        char prog[320], tmp[330], line[64] = "";
        snprintf(prog, sizeof prog, "%s/progress", g_dir);
        snprintf(tmp, sizeof tmp, "%s.tmp", prog);
        unlink(prog);
        CHECK(fetch("/body", out, 0, err, sizeof err) == HTTP_FETCH_OK && !exists(prog));   /* control: no path given, no file */
        http_fetch_set_progress_file(prog);
        CHECK(fetch("/body", out, 0, err, sizeof err) == HTTP_FETCH_OK && exists(prog) && !exists(tmp));
        FILE *pf = fopen(prog, "r");
        if (pf) { if (!fgets(line, sizeof line, pf)) line[0] = 0; fclose(pf); }
        char want[64];
        snprintf(want, sizeof want, "%zu %zu\n", sizeof g_payload, sizeof g_payload);
        CHECK(strcmp(line, want) == 0);
        unlink(prog);
        CHECK(fetch("/rel", out, 0, err, sizeof err) == HTTP_FETCH_OK && exists(prog));   /* a redirect hop does not stop it */
        unlink(prog);
        http_fetch_set_progress_file(NULL);
        CHECK(fetch("/body", out, 0, err, sizeof err) == HTTP_FETCH_OK && !exists(prog));   /* NULL turns it off again */
        unlink(out);
    }

    /* a start URL that is not https is refused before any connection */
    CHECK(http_fetch_file("http://tls-ok.test/body", out, 0, 5000, err, sizeof err) == HTTP_FETCH_REFUSED && !exists(out));
    {   /* untrusted server: a CA file that is not the issuer fails the handshake */
        char bad[300];
        snprintf(bad, sizeof bad, "%s/leaf.pem", g_dir);
        http_tls_set_ca_file(bad);
        CHECK(fetch("/body", out, 0, err, sizeof err) == HTTP_FETCH_NETWORK && !exists(out));
        http_tls_set_ca_file(ca);
    }

    char h[64], p[64];
    int port;
    CHECK(http_fetch_parse_url("https://a.b-c.example/x/y?z=1", h, sizeof h, &port, p, sizeof p) == 0 && !strcmp(h, "a.b-c.example") && port == 443 && !strcmp(p, "/x/y?z=1"));
    CHECK(http_fetch_parse_url("https://h:8443", h, sizeof h, &port, p, sizeof p) == 0 && port == 8443 && !strcmp(p, "/"));
    CHECK(http_fetch_parse_url("https://h:99999/", h, sizeof h, &port, p, sizeof p) != 0);
    CHECK(http_fetch_parse_url("https://h/a b", h, sizeof h, &port, p, sizeof p) != 0);
    CHECK(http_fetch_parse_url("https://h/a\r\nX: y", h, sizeof h, &port, p, sizeof p) != 0);
    CHECK(http_fetch_parse_url("https://u@h/", h, sizeof h, &port, p, sizeof p) != 0);
    CHECK(http_fetch_parse_url("ftp://h/", h, sizeof h, &port, p, sizeof p) != 0);

    kill(srv, SIGTERM); waitpid(srv, NULL, 0); close(lfd);
    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);
    if (system(cmd)) {}
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
