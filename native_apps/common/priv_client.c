/* priv_client.c - see priv_client.h. */
#define _GNU_SOURCE
#include "priv_client.h"
#include "config.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static const char *helper_path = "/opt/games/arca_priv";
static int registered;
static char last_err[160];

const char *priv_client_last_error(void) { return last_err; }

const char *priv_client_helper_path(void) { return helper_path; }

void priv_client_set_helper_path(const char *path) { helper_path = path && *path ? path : "/opt/games/arca_priv"; }

static void wipe(void *p, size_t n) { volatile char *v = p; while (n--) *v++ = 0; }

int priv_run(const char *const argv[], const void *in, size_t in_len, const char *password, char *out, size_t out_cap) {
    int inp[2], pwp[2], outp[2], errp[2];
    const char *av[16];
    size_t n = 0;
    if (!argv || !argv[0]) return -1;
    av[n++] = helper_path;
    for (size_t i = 0; argv[i] && n < 15; i++) av[n++] = argv[i];
    av[n] = NULL;
    if (out && out_cap) out[0] = '\0';
    last_err[0] = '\0';
    if (pipe2(inp, O_CLOEXEC) || pipe2(pwp, O_CLOEXEC) || pipe2(outp, O_CLOEXEC) || pipe2(errp, O_CLOEXEC)) return -1;
    sigset_t block, old;
    sigemptyset(&block);
    sigaddset(&block, SIGPIPE);
    sigprocmask(SIG_BLOCK, &block, &old);
    pid_t pid = fork();
    if (pid == 0) {
        dup2(inp[0], 0);
        dup2(outp[1], 1);
        dup2(errp[1], 2);
        int pw = pwp[0];
        if (pw != 3) dup2(pw, 3); else fcntl(3, F_SETFD, 0);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        execv(helper_path, (char *const *)av);
        _exit(127);
    }
    close(inp[0]); close(pwp[0]); close(outp[1]); close(errp[1]);
    int rc = -1;
    if (pid > 0) {
        /* The password first (small, fits the pipe), then stdin and stdout interleaved with poll. */
        if (password && *password) {
            size_t l = strlen(password);
            char *tmp = NULL;
            (void)tmp;
            if (write(pwp[1], password, l) < 0) { /* helper gone: reported by its exit */ }
        }
        close(pwp[1]);
        const char *src = in;
        size_t sent = 0;
        size_t got = 0;
        int in_open = 1, out_open = 1, err_open = 1;
        size_t egot = 0;
        if (!in || !in_len) { close(inp[1]); in_open = 0; }
        while (in_open || out_open || err_open) {
            struct pollfd pf[3] = { { in_open ? inp[1] : -1, POLLOUT, 0 }, { out_open ? outp[0] : -1, POLLIN, 0 }, { err_open ? errp[0] : -1, POLLIN, 0 } };
            if (poll(pf, 3, -1) < 0 && errno != EINTR) break;
            if (in_open && (pf[0].revents & (POLLOUT | POLLERR | POLLHUP))) {
                ssize_t w = write(inp[1], src + sent, in_len - sent);
                if (w > 0) sent += (size_t)w;
                if (w < 0 || sent >= in_len) { close(inp[1]); in_open = 0; }
            }
            if (out_open && (pf[1].revents & (POLLIN | POLLHUP | POLLERR))) {
                char tmpb[4096];
                ssize_t r = read(outp[0], tmpb, sizeof tmpb);
                if (r <= 0) out_open = 0;
                else if (out && out_cap > 1 && got < out_cap - 1) {
                    size_t k = (size_t)r < out_cap - 1 - got ? (size_t)r : out_cap - 1 - got;
                    memcpy(out + got, tmpb, k); got += k; out[got] = '\0';
                }
            }
            if (err_open && (pf[2].revents & (POLLIN | POLLHUP | POLLERR))) {
                char tmpb[256];
                ssize_t r = read(errp[0], tmpb, sizeof tmpb);
                if (r <= 0) err_open = 0;
                else if (egot < sizeof last_err - 1) {
                    size_t k = (size_t)r < sizeof last_err - 1 - egot ? (size_t)r : sizeof last_err - 1 - egot;
                    memcpy(last_err + egot, tmpb, k); egot += k; last_err[egot] = '\0';
                }
            }
        }
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
        if (WIFEXITED(st) && WEXITSTATUS(st) <= 3) rc = WEXITSTATUS(st);
    } else {
        close(inp[1]); close(pwp[1]);
    }
    close(outp[0]); close(errp[0]);
    if (in_len == 0 || !in) { /* nothing owned to wipe */ }
    wipe(&old, 0);
    sigprocmask(SIG_SETMASK, &old, NULL);
    return rc;
}

int priv_run_fds(const char *const argv[], int in_fd, int out_fd, const char *password) {
    int pwp[2];
    const char *av[16];
    size_t n = 0;
    if (!argv || !argv[0]) return -1;
    av[n++] = helper_path;
    for (size_t i = 0; argv[i] && n < 15; i++) av[n++] = argv[i];
    av[n] = NULL;
    if (pipe2(pwp, O_CLOEXEC)) return -1;
    sigset_t block, old;
    sigemptyset(&block);
    sigaddset(&block, SIGPIPE);
    sigprocmask(SIG_BLOCK, &block, &old);
    pid_t pid = fork();
    if (pid == 0) {
        int nul = (in_fd < 0 || out_fd < 0) ? open("/dev/null", O_RDWR) : -1;
        int src_in = in_fd < 0 ? nul : in_fd, src_out = out_fd < 0 ? nul : out_fd;
        int pw = pwp[0];
        if (pw < 3) pw = fcntl(pw, F_DUPFD_CLOEXEC, 10);   /* never let the dups below overwrite it */
        if (src_in < 3) src_in = fcntl(src_in, F_DUPFD_CLOEXEC, 10);
        if (src_out < 3) src_out = fcntl(src_out, F_DUPFD_CLOEXEC, 10);
        dup2(src_in, 0);
        dup2(src_out, 1);
        if (pw != 3) dup2(pw, 3); else fcntl(3, F_SETFD, 0);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        execv(helper_path, (char *const *)av);
        _exit(127);
    }
    close(pwp[0]);
    int rc = -1;
    if (pid > 0) {
        if (password && *password && write(pwp[1], password, strlen(password)) < 0) { /* helper gone: reported by its exit */ }
        close(pwp[1]);
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
        if (WIFEXITED(st) && WEXITSTATUS(st) <= 3) rc = WEXITSTATUS(st);
    } else close(pwp[1]);
    sigprocmask(SIG_SETMASK, &old, NULL);
    return rc;
}

static int system_writer(const char *key, const char *value) {
    const char *const av[] = { "setting-set", key, value, NULL };
    char out[256];
    return priv_run(av, NULL, 0, NULL, out, sizeof out) == 0 ? 0 : -1;
}

void priv_client_register(void) {
    if (registered) return;
    registered = 1;
    config_set_system_writer(system_writer);
}
