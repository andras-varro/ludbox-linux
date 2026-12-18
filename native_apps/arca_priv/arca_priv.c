/* arca_priv - the setuid-root helper the unprivileged app user calls for the few root operations.
 *
 * Installed /opt/games/arca_priv, mode 4750 root:arcapriv, linked static.  The whitelist is
 * arca_priv_verbs.c; this file acts on the plan: scrub the process on entry, authenticate admin and
 * debug verbs (admin-mode file or the root password on fd 3), audit the call, then act in-process or
 * exec a fixed root-owned program with a fixed environment.  No shell is run.
 * Exit: 0 ok, 1 refused/invalid, 2 auth needed or wrong password, 3 action failed.
 */
#define _GNU_SOURCE
#include "arca_priv_verbs.h"
#include "sha512crypt.h"
#include "../common/arca_user.h"
#include "../common/safe_write.h"

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/kd.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

/* Fixed paths.  Only a test build may move them under a fixture root, never the installed binary. */
#ifdef ARCA_PRIV_TESTING
static const char *test_root;   /* saved before the environment is cleared */
#endif
static const char *rp(const char *path) {
#ifdef ARCA_PRIV_TESTING
    static char ring[8][512];
    static int n;
    const char *root = test_root;
    if (root && *root) { char *b = ring[n++ & 7]; snprintf(b, 512, "%s%s", root, path); return b; }
#endif
    return path;
}

#define IS_VERB_CHAR(c) (((c) >= 'a' && (c) <= 'z') || ((c) >= 'A' && (c) <= 'Z') || ((c) >= '0' && (c) <= '9') || (c) == '-' || (c) == '_')
static uid_t caller_uid;
static char verb_log[40] = "?";

/* One audit line: never the stdin frame or a password; the verb word is sanitised. */
static void audit(const char *result) {
    struct stat st;
    const char *dir = rp("/var/log/arca"), *file = rp("/var/log/arca/priv.log"), *old = rp("/var/log/arca/priv.log.1");
    if (lstat(dir, &st) != 0 || !S_ISDIR(st.st_mode) || (st.st_uid != 0 && geteuid() == 0) || (st.st_mode & (S_IWGRP | S_IWOTH))) return;
    int fd = open(file, O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) return;
    if (fstat(fd, &st) == 0 && st.st_size >= 256 * 1024) {
        close(fd);
        rename(file, old);
        fd = open(file, O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
        if (fd < 0) return;
    }
    char line[200];
    time_t t = time(NULL);
    struct tm tm;
    gmtime_r(&t, &tm);
    int n = snprintf(line, sizeof line, "%04d-%02d-%02dT%02d:%02d:%02dZ verb=%s pid=%d uid=%u result=%s\n", tm.tm_year + 1900,
                     tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, verb_log, (int)getpid(), (unsigned)caller_uid, result);
    if (n > 0 && write(fd, line, (size_t)n) < 0) { /* nothing to do about it */ }
    close(fd);
}

static int done(int code, const char *result) { audit(result); return code; }

/* Entry hygiene (design 5.5).  The password is read from fd 3 first, then every fd >= 3 is closed. */
static char pwbuf[1024];
static size_t pwlen;
static void hygiene(void) {
    umask(077);
    for (int fd = 0; fd < 3; fd++)
        if (fcntl(fd, F_GETFD) < 0) { int n = open("/dev/null", O_RDWR); if (n != fd && n >= 0) close(n); }
    ssize_t r = fcntl(3, F_GETFD) < 0 ? -1 : read(3, pwbuf, sizeof pwbuf - 1);
    pwlen = r > 0 ? (size_t)r : 0;
    for (int fd = 3; fd < 1024; fd++) close(fd);   /* /proc may be absent; a fixed bound keeps it simple */
    if (chdir("/") != 0) { /* "/" always exists */ }
    static const int lims[] = { RLIMIT_FSIZE, RLIMIT_CORE, RLIMIT_NOFILE, RLIMIT_AS, RLIMIT_DATA, RLIMIT_CPU };
    for (size_t i = 0; i < sizeof lims / sizeof *lims; i++) {
        struct rlimit rl = { RLIM_INFINITY, RLIM_INFINITY };
        if (lims[i] == RLIMIT_CORE) rl.rlim_cur = rl.rlim_max = 0;
        if (lims[i] == RLIMIT_NOFILE) rl.rlim_cur = rl.rlim_max = 1024;
        setrlimit(lims[i], &rl);
    }
    for (int s = 1; s < NSIG; s++) if (s != SIGKILL && s != SIGSTOP) signal(s, SIG_DFL);
    sigset_t all;
    sigemptyset(&all);
    sigprocmask(SIG_SETMASK, &all, NULL);
    prctl(PR_SET_DUMPABLE, 0);
    clearenv();
    if (setgroups(0, NULL) != 0 || setresgid(0, 0, 0) != 0 || setresuid(0, 0, 0) != 0) {
#ifndef ARCA_PRIV_TESTING
        fprintf(stderr, "arca_priv: not setuid root\n");
        _exit(3);
#endif
    }
}

static int read_all(const char *path, char *buf, size_t cap) {
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t n = 0;
    ssize_t r;
    while (n < cap - 1 && (r = read(fd, buf + n, cap - 1 - n)) > 0) n += (size_t)r;
    close(fd);
    buf[n] = '\0';
    return (int)n;
}

static int admin_mode(void) {
    struct stat st;
    return lstat(rp("/etc/arca/admin-mode"), &st) == 0 && S_ISREG(st.st_mode) && (st.st_uid == 0 || geteuid() != 0);
}

/* The password hash field of one account in /etc/shadow; 0 found, -1 not. */
static int shadow_field(const char *buf, const char *user, char *out, size_t cap) {
    size_t ul = strlen(user);
    for (const char *p = buf; *p;) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (len > ul && strncmp(p, user, ul) == 0 && p[ul] == ':') {
            const char *f = p + ul + 1, *fe = memchr(f, ':', len - ul - 1);
            size_t fl = fe ? (size_t)(fe - f) : len - ul - 1;
            if (fl >= cap) return -1;
            memcpy(out, f, fl);
            out[fl] = '\0';
            return 0;
        }
        p += len + (e ? 1 : 0);
        if (!e) break;
    }
    return -1;
}

/* 0 ok; 2 refused.  Failure count in /run/arca-priv/fail: lock 60 s after 5 failures. */
static int authenticate(const char *password) {
    static char sh[16384];
    char field[400];
    if (read_all(rp("/etc/shadow"), sh, sizeof sh) < 0 || shadow_field(sh, "root", field, sizeof field) != 0) return 2;
    if (field[0] == '\0' || field[0] == '!' || field[0] == '*') { fprintf(stderr, "arca_priv: no admin password set\n"); return 2; }
    const char *dir = rp("/run/arca-priv"), *failf = rp("/run/arca-priv/fail");
    struct stat st;
    mkdir(dir, 0700);
    if (lstat(dir, &st) != 0 || !S_ISDIR(st.st_mode) || (st.st_uid != 0 && geteuid() == 0)) return 2;
    unsigned count = 0;
    long last = 0;
    char fb[64];
    if (read_all(failf, fb, sizeof fb) > 0) sscanf(fb, "%u %ld", &count, &last);
    long now = (long)time(NULL);
    if (count >= 5 && now - last < 60) { fprintf(stderr, "arca_priv: locked, try later\n"); return 2; }
    if (password && sha512crypt_verify(password, field)) { unlink(failf); return 0; }
#ifndef ARCA_PRIV_TESTING
    sleep(2);   /* slow down guessing; a test build skips it */
#endif
    count = count >= 5 ? 1 : count + 1;
    int fd = open(failf, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd >= 0) { int n = snprintf(fb, sizeof fb, "%u %ld\n", count, now); if (write(fd, fb, (size_t)n) < 0) { } close(fd); }
    fprintf(stderr, "arca_priv: wrong password\n");
    return 2;
}

static int read_stdin(char *buf, size_t cap, size_t *len) {
    size_t n = 0;
    ssize_t r;
    while (n < cap && (r = read(0, buf + n, cap - n)) > 0) n += (size_t)r;
    if (n == cap && read(0, buf, 0) == 0) { char c; if (read(0, &c, 1) > 0) return -1; }   /* one byte over the cap */
    *len = n;
    return 0;
}

static int setting_set(const char *key, const char *value) {
    static char cur[65536], nw[65536 + 256];
    const char *path = rp("/etc/arca/system.conf");
    int n = read_all(path, cur, sizeof cur);
    if (n < 0) { cur[0] = '\0'; n = 0; }
    size_t kl = strlen(key), o = 0;
    int replaced = 0;
    for (const char *p = cur; *p;) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (len > kl && strncmp(p, key, kl) == 0 && p[kl] == '=') {
            if (!replaced) o += (size_t)snprintf(nw + o, sizeof nw - o, "%s=%s\n", key, value);
            replaced = 1;
        } else {
            memcpy(nw + o, p, len); o += len; nw[o++] = '\n';
        }
        p += len + (e ? 1 : 0);
        if (!e) break;
    }
    if (!replaced) o += (size_t)snprintf(nw + o, sizeof nw - o, "%s=%s\n", key, value);
    return safe_write_file(path, nw, o, 0644, SAFE_WRITE_NOFOLLOW_DIR) == 0 ? 0 : 3;
}

static char *line_at(const char *s, int k, char *buf, size_t cap) {   /* copy of the k-th line of s into buf; NULL if absent */
    for (int i = 0; i < k; i++) { s = strchr(s, '\n'); if (!s) return NULL; s++; }
    size_t n = strcspn(s, "\n");
    if (n >= cap) return NULL;
    memcpy(buf, s, n); buf[n] = '\0';
    return buf;
}

static int users_passwd(const char *who, const char *lines, int nlines) {
    static char sh[16384], nw[16384 + 512];
    char hash[200];
    char b1[SHA512CRYPT_MAX_PW + 8], b2[SHA512CRYPT_MAX_PW + 8];
    char *p1 = nlines >= 3 ? line_at(lines, 1, b1, sizeof b1) : line_at(lines, 0, b1, sizeof b1);
    char *p2 = nlines >= 3 ? line_at(lines, 2, b2, sizeof b2) : line_at(lines, 1, b2, sizeof b2);
    if (!p1 || !p2 || strcmp(p1, p2) != 0 || !*p1 || strlen(p1) > SHA512CRYPT_MAX_PW) { fprintf(stderr, "arca_priv: passwords differ or empty\n"); return 1; }
    const char *user = strcmp(who, "root") == 0 ? "root" : arca_user_name();
    if (sha512crypt_hash(p1, hash, sizeof hash) != 0) return 3;
    const char *path = rp("/etc/shadow");
    struct stat st;
    if (stat(path, &st) != 0 || read_all(path, sh, sizeof sh) < 0) return 3;
    size_t ul = strlen(user), o = 0;
    int found = 0;
    for (const char *p = sh; *p;) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        const char *f = p + ul + 1, *fe;
        if (len > ul && strncmp(p, user, ul) == 0 && p[ul] == ':' && (fe = memchr(f, ':', len - ul - 1)) != NULL) {
            o += (size_t)snprintf(nw + o, sizeof nw - o, "%s:%s", user, hash);
            memcpy(nw + o, fe, (size_t)(p + len - fe)); o += (size_t)(p + len - fe);
            found = 1;
        } else { memcpy(nw + o, p, len); o += len; }
        if (e) nw[o++] = '\n';
        p += len + (e ? 1 : 0);
        if (!e) break;
    }
    if (!found) { fprintf(stderr, "arca_priv: no such account\n"); return 1; }
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.XXXXXX", path);
    int fd = mkstemp(tmp);
    if (fd < 0) return 3;
    int ok = fchmod(fd, st.st_mode & 07777) == 0 && write(fd, nw, o) == (ssize_t)o && fsync(fd) == 0;
    close(fd);
    if (!ok || rename(tmp, path) != 0) { unlink(tmp); return 3; }
    char dir[300];
    snprintf(dir, sizeof dir, "%s", path);
    *strrchr(dir, '/') = '\0';
    int dfd = open(dir, O_RDONLY | O_DIRECTORY);
    if (dfd >= 0) { fsync(dfd); close(dfd); }
    return 0;
}

static int wifi_ctl(const char *iface, char *cmd, size_t len) {
    while (len && (cmd[len - 1] == '\n' || cmd[len - 1] == '\r')) len--;
    cmd[len] = '\0';
    if (!priv_wpa_cmd_ok(cmd)) { fprintf(stderr, "arca_priv: command refused\n"); return 1; }
    struct sockaddr_un to = { .sun_family = AF_UNIX }, me = { .sun_family = AF_UNIX };
    snprintf(to.sun_path, sizeof to.sun_path, "%s/%s", rp("/var/run/wpa_supplicant"), iface);
    int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (s < 0) return 3;
    mkdir(rp("/run/arca-priv"), 0700);
    snprintf(me.sun_path, sizeof me.sun_path, "%s/wpa.%d", rp("/run/arca-priv"), (int)getpid());
    unlink(me.sun_path);
    static char reply[65536];
    int rc = 3;
    if (bind(s, (struct sockaddr *)&me, sizeof me) == 0 && sendto(s, cmd, len, 0, (struct sockaddr *)&to, sizeof to) >= 0) {
        struct pollfd pf = { s, POLLIN, 0 };
        if (poll(&pf, 1, 10000) > 0) {
            ssize_t r = recv(s, reply, sizeof reply, 0);
            if (r >= 0 && fwrite(reply, 1, (size_t)r, stdout) == (size_t)r) rc = 0;
        }
    }
    unlink(me.sun_path);
    close(s);
    return rc;
}

static const char *read_bootloader_record(void) {   /* "yes" | "no" | NULL (none or untrusted) */
    static char b[16];
    struct stat st;
    const char *path = rp("/opt/arca/update-trial/bootloader");
    if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode) || (st.st_uid != 0 && geteuid() == 0) || read_all(path, b, sizeof b) < 0) return NULL;
    b[strcspn(b, "\n")] = '\0';
    return strcmp(b, "yes") == 0 ? "yes" : strcmp(b, "no") == 0 ? "no" : NULL;
}

static int write_record(const char *val) {
    char buf[8];
    int n = snprintf(buf, sizeof buf, "%s\n", val);
    mkdir(rp("/opt/arca/update-trial"), 0755);
    return safe_write_file(rp("/opt/arca/update-trial/bootloader"), buf, (size_t)n, 0644, SAFE_WRITE_NOFOLLOW_DIR) == 0 ? 0 : 3;
}

static int in_media(const char *dir) {   /* --from, realpath-checked to stay below /media */
    char rpth[512];
    if (!realpath(rp(dir), rpth)) return 0;
    return strncmp(rpth, rp("/media/"), strlen(rp("/media/"))) == 0;
}

int main(int argc, char *argv[]) {
    PrivPlan plan;
    char *const envp[] = { "PATH=/usr/sbin:/usr/bin:/sbin:/bin", "HOME=/root", "TERM=linux", NULL };
    caller_uid = getuid();
#ifdef ARCA_PRIV_TESTING
    test_root = getenv("ARCA_PRIV_ROOT");
#endif
    hygiene();
    if (argc > 1) {
        size_t i = 0;
        for (; argv[1][i] && i < sizeof verb_log - 1; i++) verb_log[i] = IS_VERB_CHAR(argv[1][i]) ? argv[1][i] : '?';
        verb_log[i] = '\0';
    }
    if (priv_plan(argc, argv, &plan) != 0) { fprintf(stderr, "arca_priv: refused\n"); return done(1, "refused"); }

    static char frame[PRIV_STDIN_CAP + 1];
    size_t flen = 0;
    if (plan.needs_stdin && read_stdin(frame, PRIV_STDIN_CAP, &flen) != 0) { fprintf(stderr, "arca_priv: stdin too large\n"); return done(1, "refused"); }

    if (plan.cls == PRIV_ADMIN || plan.cls == PRIV_DEBUG) {
        int nlines = 0;
        for (size_t i = 0; i < pwlen; i++) if (pwbuf[i] == '\n') nlines++;
        pwbuf[pwlen] = '\0';
        /* users-passwd: [current\n]new\nnew\n; every other verb: current\n */
        int has_current = plan.kind == PRIV_USERS_PASSWD ? nlines >= 3 : nlines >= 1;
        if (!admin_mode()) {
            char cur[SHA512CRYPT_MAX_PW + 2] = "";
            if (has_current) { snprintf(cur, sizeof cur, "%.*s", (int)strcspn(pwbuf, "\n"), pwbuf); }
            if (authenticate(has_current ? cur : NULL) != 0) return done(2, "auth");
        }
    }

    int rc = 0;
    switch (plan.kind) {
    case PRIV_CONSOLE_GRAPHICS: {
        int fd = open(rp("/dev/tty0"), O_RDWR | O_NOCTTY | O_CLOEXEC);
        rc = fd >= 0 && ioctl(fd, KDSETMODE, KD_GRAPHICS) == 0 ? 0 : 3;
        if (fd >= 0) close(fd);
        return done(rc, rc ? "failed" : "ok");
    }
    case PRIV_SETTING_SET: rc = setting_set(plan.a[0], plan.a[1]); return done(rc, rc ? "failed" : "ok");
    case PRIV_USERS_PASSWD: {
        int nlines = 0;
        for (size_t i = 0; i < pwlen; i++) if (pwbuf[i] == '\n') nlines++;
        rc = users_passwd(plan.a[0], pwbuf, nlines);
        return done(rc, rc ? "failed" : "ok");
    }
    case PRIV_WIFI_CTL: rc = wifi_ctl(plan.a[0], frame, flen); return done(rc, rc ? "failed" : "ok");
    case PRIV_LED: {
        static const char *const leds[] = { "/sys/class/leds/red_led/brightness", "/sys/class/leds/green_led/brightness" };
        rc = 3;
        for (int i = 0; i < 2; i++) {
            int fd = open(rp(leds[i]), O_WRONLY | O_CLOEXEC);
            if (fd >= 0 && write(fd, plan.a[0], strlen(plan.a[0])) > 0) rc = 0;
            if (fd >= 0) close(fd);
        }
        return done(rc, rc ? "failed" : "ok");
    }
    case PRIV_ADMIN_MODE_SET: {
        const char *f = rp("/etc/arca/admin-mode");
        if (strcmp(plan.a[0], "on") == 0) { int fd = open(f, O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644); rc = fd < 0 ? 3 : 0; if (fd >= 0) close(fd); }
        else rc = unlink(f) == 0 || errno == ENOENT ? 0 : 3;
        return done(rc, rc ? "failed" : "ok");
    }
    case PRIV_UPDATE_KEEP: {
        const char *bl = read_bootloader_record();
        if (bl) { static char opt[32]; snprintf(opt, sizeof opt, "--bootloader=%s", bl); plan.argv[2] = opt; }
        break;
    }
    case PRIV_UPDATE_APPLY:
        for (int i = 0; plan.argv[i]; i++)
            if (strcmp(plan.argv[i], "--from") == 0 && !in_media(plan.argv[i + 1])) { fprintf(stderr, "arca_priv: --from outside /media\n"); return done(1, "refused"); }
        if (write_record(plan.a[0]) != 0) return done(3, "failed");
        break;
    case PRIV_LAUNCH: {
        struct stat st;
        if (lstat(rp(plan.path), &st) != 0 || !S_ISREG(st.st_mode) || (st.st_uid != 0 && geteuid() == 0) || (st.st_mode & (S_IWGRP | S_IWOTH))) {
            fprintf(stderr, "arca_priv: untrusted target\n");
            return done(1, "refused");
        }
        break;
    }
    default: break;
    }
    audit("exec");
    setsid();
    execve(rp(plan.path), (char *const *)plan.argv, envp);
    perror("arca_priv: exec");
    return 3;
}
