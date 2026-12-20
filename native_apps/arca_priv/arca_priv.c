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
#include "../control_panel/sys_settings.h"

#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <grp.h>
#include <pwd.h>
#include <linux/kd.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <limits.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

/* Fixed paths.  Only a test build may move them under a fixture root, never the installed binary. */
#ifdef ARCA_PRIV_TESTING
static const char *test_root;   /* saved before the environment is cleared */
static const char *test_uid;    /* fixture user id for kill-foreground (the account is not on the host) */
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

#define IS_B64(c) (((c) >= 'a' && (c) <= 'z') || ((c) >= 'A' && (c) <= 'Z') || ((c) >= '0' && (c) <= '9') || (c) == '+' || (c) == '/' || (c) == '=')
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
    /* The counter file is locked from the read to the update, around the guess itself, so parallel helpers
     * take their guesses one at a time.  The window is measured on CLOCK_BOOTTIME (the file is in /run, so a
     * reboot clears it): `date -s` through the open time verb cannot move it.  An old-format or garbage file,
     * or a stamp in the future, is no lock. */
    int fd = open(failf, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0 || flock(fd, LOCK_EX) != 0) { if (fd >= 0) close(fd); return 2; }
    unsigned count = 0;
    long last = 0;
    char fb[64];
    ssize_t got = pread(fd, fb, sizeof fb - 1, 0);
    if (got > 0) { fb[got] = '\0'; if (sscanf(fb, "%u %ld", &count, &last) != 2) count = 0; }
    struct timespec ts = { 0, 0 };
    clock_gettime(CLOCK_BOOTTIME, &ts);
    long now = (long)ts.tv_sec;
    if (count >= 5 && last <= now && now - last < 60) { fprintf(stderr, "arca_priv: locked, try later\n"); close(fd); return 2; }
    if (password && sha512crypt_verify(password, field)) { if (ftruncate(fd, 0) != 0) { } close(fd); return 0; }
#ifndef ARCA_PRIV_TESTING
    sleep(2);   /* slow down guessing, lock still held; a test build skips it */
#endif
    count = count >= 5 ? 1 : count + 1;
    int n = snprintf(fb, sizeof fb, "%u %ld\n", count, now);
    if (ftruncate(fd, 0) == 0 && pwrite(fd, fb, (size_t)n, 0) < 0) { }
    close(fd);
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
    int ok = fchown(fd, st.st_uid, st.st_gid) == 0 && fchmod(fd, st.st_mode & 07777) == 0 && write(fd, nw, o) == (ssize_t)o && fsync(fd) == 0;
    close(fd);
    if (!ok || rename(tmp, path) != 0) { unlink(tmp); return 3; }
    char dir[300];
    snprintf(dir, sizeof dir, "%s", path);
    *strrchr(dir, '/') = '\0';
    int dfd = open(dir, O_RDONLY | O_DIRECTORY);
    if (dfd >= 0) { fsync(dfd); close(dfd); }
    return 0;
}

/* --- first boot and users-status ---------------------------------------------------------------
 * A fresh image has root locked and no admin-mode, so every admin verb would refuse and the owner
 * could never choose how the unit is administered.  That state (and no first-boot-done marker) is
 * the UNDECIDED first boot.  Undecided means "the user is admin": it has exactly the power of admin
 * mode, so every admin and debug verb runs without authentication (auth_not_needed(), the one
 * predicate).  Only the two choices write the marker (users-passwd root, admin-mode-set on) and end
 * the state, so it is never re-entered, and nothing in the helper locks root again.  The launcher
 * asks again at every start while the marker is absent. */
static int account_state(const char *user) {   /* 1 = a password hash, 0 = locked or empty, -1 = no shadow or no such account */
    static char sh[16384];
    char field[400];
    if (read_all(rp("/etc/shadow"), sh, sizeof sh) < 0 || shadow_field(sh, user, field, sizeof field) != 0) return -1;
    return !(field[0] == '\0' || field[0] == '!' || field[0] == '*');
}

static int first_boot_done(void) {
    struct stat st;
    return lstat(rp("/etc/arca/first-boot-done"), &st) == 0;
}

static int first_boot_state(void) {
    return account_state("root") == 0 && !admin_mode() && !first_boot_done();
}

/* No password is asked for an admin or debug verb: admin mode is on, or the unit is still undecided. */
static int auth_not_needed(void) {
    return admin_mode() || first_boot_state();
}

static void first_boot_mark(void) {
    int fd = open(rp("/etc/arca/first-boot-done"), O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd >= 0) close(fd);
}

/* yes when an authorized_keys file holds a line that is neither blank nor a '#' comment.  The file and
 * the read cap are the ones ssh-key-add uses; read_all's O_NOFOLLOW makes a symlink count as no key. */
static int keys_file_present(const char *path) {
    static char keys[65536];
    if (read_all(path, keys, sizeof keys) < 0) return 0;
    for (const char *p = keys; *p;) {
        const char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p) : strlen(p), i = 0;
        while (i < l && (p[i] == ' ' || p[i] == '\t' || p[i] == '\r')) i++;
        if (i < l && p[i] != '#') return 1;
        if (!e) break;
        p += l + 1;
    }
    return 0;
}

/* The default user's authorized_keys: the home comes from its passwd entry, never a fixed path.  A host
 * test has no such account, so it reads the entry from the test root's passwd instead. */
static int user_keys_present(void) {
    char path[300], home[256] = "";
#ifdef ARCA_PRIV_TESTING
    static char pwf[4096];
    size_t ul = strlen(arca_user_name());
    if (read_all(rp("/etc/passwd"), pwf, sizeof pwf) >= 0)
        for (const char *p = pwf; *p;) {
            const char *e = strchr(p, '\n');
            size_t l = e ? (size_t)(e - p) : strlen(p);
            if (l > ul && strncmp(p, arca_user_name(), ul) == 0 && p[ul] == ':') {
                int c = 0;
                const char *h = p;
                while (h < p + l && c < 5) if (*h++ == ':') c++;
                const char *he = memchr(h, ':', (size_t)(p + l - h));
                if (c == 5 && he && (size_t)(he - h) < sizeof home) { memcpy(home, h, (size_t)(he - h)); home[he - h] = '\0'; }
                break;
            }
            if (!e) break;
            p = e + 1;
        }
#else
    struct passwd *pw = arca_user_pw();
    if (pw && pw->pw_dir && strlen(pw->pw_dir) < sizeof home) snprintf(home, sizeof home, "%s", pw->pw_dir);
#endif
    if (home[0] != '/' || snprintf(path, sizeof path, "%s/.ssh/authorized_keys", home) >= (int)sizeof path) return 0;
    return keys_file_present(rp(path));
}

static int users_status(void) {
    printf("root=%s user=%s admin=%s firstboot=%s keys=%s ukeys=%s\n", account_state("root") == 1 ? "set" : "locked", account_state(arca_user_name()) == 1 ? "set" : "locked",
           admin_mode() ? "on" : "off", first_boot_state() ? "yes" : "no", keys_file_present(rp("/home/root/.ssh/authorized_keys")) ? "yes" : "no", user_keys_present() ? "yes" : "no");
    return fflush(stdout) == 0 ? 0 : 3;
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

/* ---- kill-foreground: every process of the default user, never uid 0, never ourselves ---- */
/* Pids under proc_root whose REAL uid is uid and that are not zombies.  The real uid is read from
 * <pid>/status ("Uid:" first field), so a fixture tree of plain files is enough for the host test. */
static int proc_pids_of_uid(const char *proc_root, uid_t uid, pid_t *out, int max) {
    int n = 0;
    if (uid == 0) return 0;
    DIR *d = opendir(proc_root);
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && n < max) {
        char *end;
        long pid = strtol(e->d_name, &end, 10);
        if (*end || pid <= 1 || pid == (long)getpid()) continue;
        char path[300], buf[1024];
        snprintf(path, sizeof path, "%s/%s/status", proc_root, e->d_name);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        ssize_t r = read(fd, buf, sizeof buf - 1);
        close(fd);
        if (r <= 0) continue;
        buf[r] = '\0';
        const char *u = strstr(buf, "\nUid:"), *s = strstr(buf, "\nState:");
        if (!u || (s && s[7 + strspn(s + 7, " \t")] == 'Z')) continue;
        if (strtoul(u + 5, NULL, 10) == (unsigned long)uid) out[n++] = (pid_t)pid;
    }
    closedir(d);
    return n;
}

static int kill_foreground(void) {
    uid_t uid;
#ifdef ARCA_PRIV_TESTING
    const char *tu = test_uid;
    struct passwd *pw = tu ? NULL : arca_user_pw();
    uid = tu ? (uid_t)atol(tu) : pw ? pw->pw_uid : 0;
#else
    struct passwd *pw = arca_user_pw();
    uid = pw ? pw->pw_uid : 0;
#endif
    if (uid == 0) { fprintf(stderr, "arca_priv: no such account\n"); return 3; }
    pid_t pids[512];
    const char *proc = rp("/proc");
    int n = proc_pids_of_uid(proc, uid, pids, 512);
    for (int i = 0; i < n; i++) kill(pids[i], SIGTERM);
    for (int t = 0; t < 20 && n > 0; t++) {        /* up to 2 s for them to go */
        usleep(100000);
        int alive = 0;
        for (int i = 0; i < n; i++) if (kill(pids[i], 0) == 0) alive++;
        if (!alive) return 0;
    }
    n = proc_pids_of_uid(proc, uid, pids, 512);
    for (int i = 0; i < n; i++) kill(pids[i], SIGKILL);
    return 0;
}

/* ---- wifi-events: the control socket attached for events only; nothing from the caller reaches the daemon ---- */
#define WIFI_EVENT_MAX 4096
static int wifi_events(const char *iface) {
    struct sockaddr_un to = { .sun_family = AF_UNIX }, me = { .sun_family = AF_UNIX };
    snprintf(to.sun_path, sizeof to.sun_path, "%s/%s", rp("/var/run/wpa_supplicant"), iface);
    signal(SIGPIPE, SIG_IGN);
    int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (s < 0) return 3;
    mkdir(rp("/run/arca-priv"), 0700);
    snprintf(me.sun_path, sizeof me.sun_path, "%s/wev.%d", rp("/run/arca-priv"), (int)getpid());
    unlink(me.sun_path);
    int rc = 3;
    if (bind(s, (struct sockaddr *)&me, sizeof me) != 0 || connect(s, (struct sockaddr *)&to, sizeof to) != 0 || send(s, "ATTACH", 6, 0) < 0) goto out;
    static char msg[65536 + 1];
    int attached = 0, idle = 0;
    for (;;) {
        struct pollfd pf[2] = { { s, POLLIN, 0 }, { 1, 0, 0 } };   /* fd 1 with no events: only POLLERR/POLLHUP when the reader closed */
        int pr = poll(pf, 2, 10000);
        if (pr < 0 && errno == EINTR) continue;
        if (pr < 0 || (pf[1].revents & (POLLERR | POLLHUP | POLLNVAL))) { rc = 0; break; }
        if (pr == 0) {                          /* quiet: a PING shows whether the daemon is still there */
            if (++idle > 1 && !attached) break;
            if (send(s, "PING", 4, 0) < 0) break;
            continue;
        }
        ssize_t r = recv(s, msg, sizeof msg - 1, 0);
        if (r < 0) { if (errno == EINTR || errno == EAGAIN) continue; break; }
        if (r >= 2 && msg[0] == '<') {
            attached = 1;
            size_t len = (size_t)r;
            while (len && (msg[len - 1] == '\n' || msg[len - 1] == '\r' || msg[len - 1] == '\0')) len--;
            if (len > WIFI_EVENT_MAX - 1) len = WIFI_EVENT_MAX - 1;
            for (size_t i = 0; i < len; i++) if ((unsigned char)msg[i] < 0x20 || msg[i] == 0x7f) msg[i] = ' ';
            msg[len++] = '\n';
            if (write(1, msg, len) != (ssize_t)len) { rc = 0; break; }   /* EPIPE: the caller is gone */
        } else if (r >= 2 && msg[0] == 'O') attached = 1;
    }
    send(s, "DETACH", 6, 0);
out:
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

/* ---- verbs added in the second pass: fixed argv children and small in-process writers ---- */
static char *const PRIV_ENV[] = { "PATH=/usr/sbin:/usr/bin:/sbin:/bin", "HOME=/root", "TERM=linux", NULL };

static int run_fixed(const char *a0, const char *a1, const char *a2, const char *a3) {   /* fork, exec, wait: 0 on exit 0 */
    const char *av[5] = { a0, a1, a2, a3, NULL };
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) { execve(rp(a0), (char *const *)av, PRIV_ENV); _exit(127); }
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return -1;
    return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -1;
}

static int ssh_apply(const char *mode, const char *root) {
    static char cur[32768], a[32768 + 128], b[32768 + 256];
    const char *cfg = rp("/etc/ssh/sshd_config"), *marker = rp("/etc/ssh/sshd_off");
    char tmp[300];
    struct stat st;
    snprintf(tmp, sizeof tmp, "%s.new", cfg);
    if (stat(cfg, &st) != 0 || read_all(cfg, cur, sizeof cur) < 0) return 3;
    const char *src = cur;
    if (strcmp(mode, "key") == 0 || strcmp(mode, "password") == 0) {
        if (sys_ssh_set_mode(src, strcmp(mode, "key") == 0 ? SSH_MODE_KEY_ONLY : SSH_MODE_PASSWORD, a, sizeof a) < 0) return 3;
        src = a;
    }
    if (strcmp(root, "keep") != 0) {
        if (sys_ssh_set_root_login(src, strcmp(root, "yes") == 0 ? SSH_ROOT_PASSWORD : SSH_ROOT_KEY, b, sizeof b) < 0) return 3;
        src = b;
    }
    if (strcmp(src, cur) != 0) {
        unlink(tmp);
        if (safe_write_file(tmp, src, strlen(src), st.st_mode & 0777, SAFE_WRITE_NOFOLLOW_DIR) != 0) return 3;
        if (run_fixed("/usr/sbin/sshd", "-t", "-f", tmp) != 0 || rename(tmp, cfg) != 0) { unlink(tmp); return 3; }
    }
    if (strcmp(mode, "off") == 0) {   /* the marker first: a failed stop still leaves sshd off after a reboot */
        int fd = open(marker, O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
        if (fd < 0 || fsync(fd) != 0) { if (fd >= 0) close(fd); return 3; }
        close(fd);
        run_fixed("/etc/init.d/sshd", "stop", NULL, NULL);
        return 0;
    }
    if (strcmp(mode, "keep") == 0 && access(marker, F_OK) == 0) return 0;   /* off: the file is written, nothing runs */
    if (unlink(marker) != 0 && errno != ENOENT) return 3;
    if (run_fixed("/etc/init.d/sshd", "reload", NULL, NULL) != 0 && run_fixed("/etc/init.d/sshd", "start", NULL, NULL) != 0) return 3;
    return 0;
}

static int ssh_key_ok(const char *k) {   /* one line: known key type, base64 blob of 20+, optional printable comment */
    static const char *const T[] = { "ssh-ed25519 ", "ssh-rsa ", "ecdsa-sha2-nistp256 ", "ecdsa-sha2-nistp384 ", "ecdsa-sha2-nistp521 ", "sk-ssh-ed25519@openssh.com " };
    for (size_t i = 0; i < sizeof T / sizeof *T; i++) {
        size_t l = strlen(T[i]);
        if (strncmp(k, T[i], l) != 0) continue;
        size_t n = 0;
        const char *p = k + l;
        while (IS_B64(p[n])) n++;
        if (n < 20 || (p[n] != '\0' && p[n] != ' ')) return 0;
        for (const char *c = p + n; *c; c++) if ((unsigned char)*c < 0x20 || (unsigned char)*c > 0x7e) return 0;
        return 1;
    }
    return 0;
}

static int ssh_key_add(char *frame, size_t len) {
    static char keys[65536 + 1024];
    while (len && (frame[len - 1] == '\n' || frame[len - 1] == '\r')) len--;
    frame[len] = '\0';
    if (len < 30 || len > 1024 || strchr(frame, '\n') || !ssh_key_ok(frame)) { fprintf(stderr, "arca_priv: not a plain public key line\n"); return 1; }
    const char *path = rp("/home/root/.ssh/authorized_keys");
    char dir[300];
    snprintf(dir, sizeof dir, "%s", path);
    *strrchr(dir, '/') = '\0';
    mkdir(dir, 0700);
    int n = read_all(path, keys, 65536);
    if (n < 0) { keys[0] = '\0'; n = 0; }
    for (const char *p = keys; *p;) {
        const char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == len && strncmp(p, frame, len) == 0) return 0;   /* already there */
        p += l + (e ? 1 : 0);
        if (!e) break;
    }
    size_t o = (size_t)n;
    if (o && keys[o - 1] != '\n') keys[o++] = '\n';
    memcpy(keys + o, frame, len); o += len; keys[o++] = '\n';
    return safe_write_file(path, keys, o, 0600, SAFE_WRITE_NOFOLLOW_DIR) == 0 ? 0 : 3;
}

static int timezone_set(const char *z) {
    char want[400], real[PATH_MAX], tmp[300], root[PATH_MAX], zl[400];
    snprintf(want, sizeof want, "/usr/share/zoneinfo/%s", z);
    snprintf(zl, sizeof zl, "%s/", rp("/usr/share/zoneinfo"));
    struct stat st;
    if (!realpath(rp("/usr/share/zoneinfo"), root) || !realpath(rp(want), real) || strncmp(real, root, strlen(root)) != 0 || real[strlen(root)] != '/'
        || stat(real, &st) != 0 || !S_ISREG(st.st_mode)) { fprintf(stderr, "arca_priv: no such zone\n"); return 1; }
    snprintf(tmp, sizeof tmp, "%s.new", rp("/etc/localtime"));
    unlink(tmp);
    if (symlink(rp(want), tmp) != 0 || rename(tmp, rp("/etc/localtime")) != 0) { unlink(tmp); return 3; }
    char line[100];
    int n = snprintf(line, sizeof line, "%s\n", z);
    return safe_write_file(rp("/etc/timezone"), line, (size_t)n, 0644, SAFE_WRITE_NOFOLLOW_DIR) == 0 ? 0 : 3;
}

static int usb_rebind(void) {
    static const char *const nodes[] = { "/sys/bus/platform/drivers/musb-hdrc/unbind", "/sys/bus/platform/drivers/musb-hdrc/bind" };
    for (int i = 0; i < 2; i++) {
        int fd = open(rp(nodes[i]), O_WRONLY | O_CLOEXEC);
        if (fd >= 0) { if (write(fd, "musb-hdrc.0.auto", 16) < 0) { /* unbound already: not an error */ } close(fd); }
        else if (i == 1) return 3;
        if (i == 0) { struct timespec ts = { 0, 300000000L }; nanosleep(&ts, NULL); }
    }
    return 0;
}

static int boot_target_set(const char *stem) {
    static char m[4096], target[300];
    char path[300];
    struct stat st;
    snprintf(path, sizeof path, "%s/%s.app", rp("/opt/arca/apps"), stem);
    if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode) || (st.st_uid != 0 && geteuid() == 0) || (st.st_mode & (S_IWGRP | S_IWOTH)) || read_all(path, m, sizeof m) < 0) {
        fprintf(stderr, "arca_priv: no such app\n"); return 1;
    }
    for (const char *p = m; *p;) {
        const char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l > 6 && strncmp(p, "exec=", 5) == 0) {
            if (l - 5 >= sizeof target) return 1;
            memcpy(target, p + 5, l - 5); target[l - 5] = '\0';
            for (size_t k = 0; target[k]; k++) if ((unsigned char)target[k] <= 0x20 || (unsigned char)target[k] > 0x7e) return 1;
            if (strncmp(target, "/opt/", 5) != 0 || strstr(target, "..")) return 1;
            strcat(target, "\n");
            return safe_write_file(rp("/opt/arca/default-app"), target, strlen(target), 0644, SAFE_WRITE_NOFOLLOW_DIR) == 0 ? 0 : 3;
        }
        p += l + (e ? 1 : 0);
        if (!e) break;
    }
    fprintf(stderr, "arca_priv: manifest has no exec line\n");
    return 1;
}

/* Points the boot loop back at the launcher: the same fixed file and write as boot_target_set, with a fixed
 * content, so it is open to the default user (a remote session that ends cannot choose anything). */
static int boot_target_launcher(void) {
    static const char t[] = "/opt/games/app_launcher\n";
    return safe_write_file(rp("/opt/arca/default-app"), t, sizeof t - 1, 0644, SAFE_WRITE_NOFOLLOW_DIR) == 0 ? 0 : 3;
}

static int mirror_password(char *frame, size_t len) {
    while (len && (frame[len - 1] == '\n' || frame[len - 1] == '\r')) len--;
    if (len < 1 || len > 64) { fprintf(stderr, "arca_priv: password length\n"); return 1; }
    for (size_t i = 0; i < len; i++) if ((unsigned char)frame[i] < 0x20 || frame[i] == 0x7f) return 1;
    char line[72];
    memcpy(line, frame, len); line[len] = '\n';
    int rc = safe_write_file(rp("/opt/screen_mirror/password"), line, len + 1, 0600, SAFE_WRITE_NOFOLLOW_DIR) == 0 ? 0 : 3;
    explicit_bzero(line, sizeof line);
    return rc;
}

/* restore-system: the caller's stdin (an uncompressed tar stream) is relayed to arca-backup's stdin through a pipe,
 * never held in memory, and cut at PRIV_STREAM_CAP: past it the child is killed and the verb fails (exit 3). */
static int restore_system(const char **argv) {
    int p[2];
    if (pipe(p) != 0) return 3;
    pid_t pid = fork();
    if (pid < 0) { close(p[0]); close(p[1]); return 3; }
    if (pid == 0) {
        signal(SIGPIPE, SIG_DFL);   /* the parent ignores it; an ignored signal would survive the exec */
        dup2(p[0], 0);
        close(p[0]); close(p[1]);
        execve(rp(argv[0]), (char *const *)argv, PRIV_ENV);
        _exit(127);
    }
    close(p[0]);
    signal(SIGPIPE, SIG_IGN);
    static char buf[65536];
    long total = 0;
    int over = 0, werr = 0;
    ssize_t r;
    while ((r = read(0, buf, sizeof buf)) != 0) {
        if (r < 0) { if (errno == EINTR) continue; werr = 1; break; }
        total += r;
        if (total > PRIV_STREAM_CAP) { over = 1; break; }
        for (ssize_t o = 0; o < r;) {
            ssize_t w = write(p[1], buf + o, (size_t)(r - o));
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) { werr = 1; break; }   /* the child stopped reading: its exit status decides */
            o += w;
        }
        if (werr) break;
    }
    close(p[1]);
    if (over) { kill(pid, SIGKILL); fprintf(stderr, "arca_priv: stream over the cap\n"); }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return 3;
    return !over && WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : 3;
}

/* calib-save.  Words of one line: n integers `-?[0-9]{1,6}`, optionally behind a keyword. */
static int calib_words(const char *line, size_t len, const char *keyword, int n) {
    size_t i = 0;
    int got = 0;
    if (keyword) {
        size_t kl = strlen(keyword);
        if (len < kl + 1 || strncmp(line, keyword, kl) != 0 || line[kl] != ' ') return 0;
        i = kl;
    }
    while (i < len) {
        while (i < len && line[i] == ' ') i++;
        if (i >= len) break;
        if (line[i] == '-') i++;
        size_t d = i;
        while (i < len && line[i] >= '0' && line[i] <= '9') i++;
        if (i == d || i - d > 6 || (i < len && line[i] != ' ')) return 0;
        got++;
    }
    return got == n;
}

/* The body must be the file touch_save_calibration writes: comments, one 8-number (or legacy 4-number) curve line first,
 * then optionally the 4-number bezel line and the `reach` line.  Anything else is refused: the file is read by every app. */
static int calib_valid(const char *b, size_t len) {
    int curve = 0, bezel = 0, reach = 0;
    if (len < 1 || len > PRIV_CALIB_CAP || memchr(b, '\0', len)) return 0;
    for (size_t i = 0; i < len; ) {
        const char *l = b + i;
        const char *nl = memchr(l, '\n', len - i);
        size_t ll = nl ? (size_t)(nl - l) : len - i;
        i += nl ? ll + 1 : ll;
        for (size_t k = 0; k < ll; k++) if ((unsigned char)l[k] < 0x20 || (unsigned char)l[k] > 0x7e) return 0;
        if (ll == 0 || l[0] == '#') continue;
        if (!curve) { if (!calib_words(l, ll, NULL, 8) && !calib_words(l, ll, NULL, 4)) return 0; curve = 1; }
        else if (!bezel && calib_words(l, ll, NULL, 4)) bezel = 1;
        else if (!reach && calib_words(l, ll, "reach", 4)) reach = 1;
        else return 0;
    }
    return curve;
}

static int calib_save(const char *body, size_t len) {
    static char old[PRIV_CALIB_CAP * 2];
    const char *path = rp("/etc/touch_calibration.conf");
    struct stat st;
    if (!calib_valid(body, len)) { fprintf(stderr, "arca_priv: calibration body refused\n"); return 1; }
    if (lstat(path, &st) == 0 && S_ISREG(st.st_mode)) {   /* keep the previous file beside it, as the wizard always did */
        int n = read_all(path, old, sizeof old - 1);
        if (n >= 0) {
            for (int k = 1; k < 100; k++) {
                char bak[300];
                snprintf(bak, sizeof bak, "%s.bak%d", path, k);
                if (lstat(bak, &st) == 0) continue;
                (void)safe_write_file(bak, old, (size_t)n, 0644, SAFE_WRITE_NOFOLLOW_DIR);
                break;
            }
        }
    }
    return safe_write_file(path, body, len, 0644, SAFE_WRITE_NOFOLLOW_DIR) == 0 ? 0 : 3;
}

static int update_notice_ack(void) {   /* unlink never follows a link; an absent notice is already acknowledged */
    return unlink(rp("/opt/arca/update-trial/revert-notice")) == 0 || errno == ENOENT ? 0 : 3;
}

/* ---- the Wine account: entered only through this drop, never by exec of a file the account can write ---- */
typedef struct { uid_t uid; gid_t gid; gid_t groups[32]; int ngroups; char home[200]; } WineAcct;

/* passwd and group read as files (no NSS in a static binary; a fixture root in the host test).
 * Supplementary groups: every group whose member list names the account, plus its primary group. */
static int wine_account(const char *user, WineAcct *a) {
    char buf[16384], *save = NULL;
    size_t ul = strlen(user);
    memset(a, 0, sizeof *a);
    a->uid = 0;
    if (read_all(rp("/etc/passwd"), buf, sizeof buf) < 0) return -1;
    for (char *l = strtok_r(buf, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        char *f[7] = { 0 }; int n = 0;
        for (char *p = l; n < 7; n++) { f[n] = p; p = strchr(p, ':'); if (!p) { n++; break; } *p++ = '\0'; }
        if (n < 6 || strcmp(f[0], user) != 0 || f[5][0] != '/') continue;
        a->uid = (uid_t)strtoul(f[2], NULL, 10); a->gid = (gid_t)strtoul(f[3], NULL, 10);
        snprintf(a->home, sizeof a->home, "%s", f[5]);
        break;
    }
    if (a->uid == 0 || a->gid == 0 || !a->home[0]) return -1;
    a->groups[a->ngroups++] = a->gid;
    if (read_all(rp("/etc/group"), buf, sizeof buf) < 0) return 0;
    for (char *l = strtok_r(buf, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        char *c2 = strchr(l, ':'), *c3 = c2 ? strchr(c2 + 1, ':') : NULL, *c4 = c3 ? strchr(c3 + 1, ':') : NULL;
        if (!c4) continue;
        gid_t g = (gid_t)strtoul(c3 + 1, NULL, 10);
        for (char *m = c4 + 1; *m && g != 0 && a->ngroups < 32; m += strcspn(m, ",") + (m[strcspn(m, ",")] ? 1 : 0))
            if (strncmp(m, user, ul) == 0 && (m[ul] == ',' || m[ul] == '\0')) { if (g != a->gid) a->groups[a->ngroups++] = g; break; }
    }
    return 0;
}

/* The drop as a plan through function pointers, so the host test can assert the order and that a
 * failing step stops before exec.  rootdir NULL = no chroot. */
typedef struct {
    int (*chroot_)(const char *);
    int (*chdir_)(const char *);
    int (*setgroups_)(size_t, const gid_t *);
    int (*setresgid_)(gid_t, gid_t, gid_t);
    int (*setresuid_)(uid_t, uid_t, uid_t);
    int (*execve_)(const char *, char *const[], char *const[]);
} DropOps;

static int wine_enter(const DropOps *o, const WineAcct *a, const char *rootdir, const char *path, char *const argv[]) {
    static char home[256], prefix[280];
    snprintf(home, sizeof home, "HOME=%s", a->home);
    snprintf(prefix, sizeof prefix, "WINEPREFIX=%s/.wine", a->home);
    char *const env[] = { home, prefix, "TERM=linux", "LANG=C.UTF-8", "PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", NULL };
    if (a->uid == 0 || a->gid == 0) return -1;
    if (rootdir && o->chroot_(rootdir) != 0) return -1;
    if (o->chdir_("/") != 0) return -1;
    if (o->setgroups_((size_t)a->ngroups, a->groups) != 0) return -1;
    if (o->setresgid_(a->gid, a->gid, a->gid) != 0) return -1;
    if (o->setresuid_(a->uid, a->uid, a->uid) != 0) return -1;
    if (o->setresuid_(0, 0, 0) == 0) return -1;   /* root must be gone for good */
    o->execve_(path, argv, env);
    return -1;
}

static int sys_setgroups(size_t n, const gid_t *g) { return setgroups(n, g); }
static const DropOps SYS_DROP = { chroot, chdir, sys_setgroups, setresgid, setresuid, execve };

/* wine-exec's root: absolute, an existing directory (not a link), root-owned when we are root, not group/other-writable. */
static int wine_rootdir_ok(const char *dir) {
    struct stat st;
    return dir[0] == '/' && lstat(dir, &st) == 0 && S_ISDIR(st.st_mode) && !(st.st_uid != 0 && geteuid() == 0) && !(st.st_mode & (S_IWGRP | S_IWOTH));
}

/* wine-add's program: realpath below /media/ or below the Wine account's drive_c. */
static int wine_exe_place_ok(const char *exe, const WineAcct *a) {
    char r[PATH_MAX], c[PATH_MAX], dc[300];
    if (!realpath(rp(exe), r)) return 0;
    snprintf(dc, sizeof dc, "%s/.wine/drive_c", a->home);
    if (strncmp(r, rp("/media/"), strlen(rp("/media/"))) == 0) return 1;
    return realpath(rp(dc), c) && strncmp(r, c, strlen(c)) == 0 && r[strlen(c)] == '/';
}

int main(int argc, char *argv[]) {
    PrivPlan plan;
    char *const envp[] = { "PATH=/usr/sbin:/usr/bin:/sbin:/bin", "HOME=/root", "TERM=linux", NULL };
    caller_uid = getuid();
#ifdef ARCA_PRIV_TESTING
    test_root = getenv("ARCA_PRIV_ROOT");
    test_uid = getenv("ARCA_PRIV_TEST_UID");
#endif
    hygiene();
    if (argc > 1) {
        size_t i = 0;
        for (; argv[1][i] && i < sizeof verb_log - 1; i++) verb_log[i] = IS_VERB_CHAR(argv[1][i]) ? argv[1][i] : '?';
        verb_log[i] = '\0';
    }
    if (priv_plan(argc, argv, &plan) != 0) { fprintf(stderr, "arca_priv: refused\n"); return done(1, "refused"); }
    if (plan.cls == PRIV_ROOT_ONLY && caller_uid != 0) { fprintf(stderr, "arca_priv: root callers only\n"); return done(1, "refused"); }

    static char frame[PRIV_STDIN_CAP + 1];
    size_t flen = 0;
    if (plan.needs_stdin && read_stdin(frame, PRIV_STDIN_CAP, &flen) != 0) { fprintf(stderr, "arca_priv: stdin too large\n"); return done(1, "refused"); }

    if (plan.cls == PRIV_ADMIN || plan.cls == PRIV_DEBUG) {
        int nlines = 0;
        for (size_t i = 0; i < pwlen; i++) if (pwbuf[i] == '\n') nlines++;
        pwbuf[pwlen] = '\0';
        /* users-passwd: [current\n]new\nnew\n; every other verb: current\n */
        int has_current = plan.kind == PRIV_USERS_PASSWD ? nlines >= 3 : nlines >= 1;
        if (!auth_not_needed()) {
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
    case PRIV_USERS_STATUS: rc = users_status(); return done(rc, rc ? "failed" : "ok");
    case PRIV_SETTING_SET: rc = setting_set(plan.a[0], plan.a[1]); return done(rc, rc ? "failed" : "ok");
    case PRIV_USERS_PASSWD: {
        int nlines = 0;
        for (size_t i = 0; i < pwlen; i++) if (pwbuf[i] == '\n') nlines++;
        int fb_choice = strcmp(plan.a[0], "root") == 0 && first_boot_state();
        rc = users_passwd(plan.a[0], pwbuf, nlines);
        if (rc == 0 && fb_choice) first_boot_mark();
        return done(rc, rc ? "failed" : "ok");
    }
    case PRIV_WIFI_CTL: rc = wifi_ctl(plan.a[0], frame, flen); return done(rc, rc ? "failed" : "ok");
    case PRIV_WIFI_EVENTS: rc = wifi_events(plan.a[0]); return done(rc, rc ? "failed" : "ok");
    case PRIV_KILL_FOREGROUND: rc = kill_foreground(); return done(rc, rc ? "failed" : "ok");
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
        if (strcmp(plan.a[0], "on") == 0) {
            int fb_choice = first_boot_state();
            int fd = open(f, O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
            rc = fd < 0 ? 3 : 0;
            if (fd >= 0) close(fd);
            if (rc == 0 && fb_choice) first_boot_mark();
        } else if (account_state("root") != 1) {   /* switching it off would leave nobody able to administer the unit */
            fprintf(stderr, "arca_priv: set an admin password first\n");
            return done(1, "refused");
        }
        else rc = unlink(f) == 0 || errno == ENOENT ? 0 : 3;
        return done(rc, rc ? "failed" : "ok");
    }
    case PRIV_SSH_APPLY: rc = ssh_apply(plan.a[0], plan.a[1]); return done(rc, rc ? "failed" : "ok");
    case PRIV_SSH_KEY_ADD: rc = ssh_key_add(frame, flen); return done(rc, rc ? "failed" : "ok");
    case PRIV_SSH_KEY_CLEAR: rc = safe_write_file(rp("/home/root/.ssh/authorized_keys"), "", 0, 0600, SAFE_WRITE_NOFOLLOW_DIR) == 0 ? 0 : 3; return done(rc, rc ? "failed" : "ok");
    case PRIV_TIME_SET:
        if (run_fixed("/bin/date", "-s", plan.a[0], NULL) != 0) return done(3, "failed");
        rc = run_fixed("/sbin/hwclock", "-w", "-u", NULL) == 0 ? 0 : 3;   /* RTC holds UTC */
        return done(rc, rc ? "failed" : "ok");
    case PRIV_TIMEZONE_SET: rc = timezone_set(plan.a[0]); return done(rc, rc ? "failed" : "ok");
    case PRIV_USB_REBIND: rc = usb_rebind(); return done(rc, rc ? "failed" : "ok");
    case PRIV_BOOT_TARGET_SET: rc = boot_target_set(plan.a[0]); return done(rc, rc ? "failed" : "ok");
    case PRIV_BOOT_TARGET_LAUNCHER: rc = boot_target_launcher(); return done(rc, rc ? "failed" : "ok");
    case PRIV_RESTORE_SYSTEM: rc = restore_system(plan.argv); return done(rc, rc ? "failed" : "ok");
    case PRIV_MIRROR_PASSWORD: rc = mirror_password(frame, flen); return done(rc, rc ? "failed" : "ok");
    case PRIV_CALIB_SAVE: rc = calib_save(frame, flen); return done(rc, rc ? "failed" : "ok");
    case PRIV_UPDATE_NOTICE_ACK: rc = update_notice_ack(); return done(rc, rc ? "failed" : "ok");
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
    case PRIV_WINE_EXEC:
    case PRIV_WINE_BOTTLE: {
        WineAcct wa;
        if (plan.kind == PRIV_WINE_EXEC && !wine_rootdir_ok(plan.a[0])) { fprintf(stderr, "arca_priv: untrusted root\n"); return done(1, "refused"); }
        if (wine_account(ARCA_WINE_USER, &wa) != 0) { fprintf(stderr, "arca_priv: no wine account\n"); return done(3, "failed"); }
        audit("exec");
        if (plan.kind == PRIV_WINE_EXEC) {
            char *const sh[] = { "sh", "-c", (char *)plan.a[1], NULL };
            wine_enter(&SYS_DROP, &wa, strcmp(plan.a[0], "/") == 0 ? NULL : plan.a[0], "/bin/sh", sh);
        } else wine_enter(&SYS_DROP, &wa, NULL, rp(plan.path), (char *const *)plan.argv);
        perror("arca_priv: wine drop");
        return 3;
    }
    case PRIV_WINE_ADD: {
        WineAcct wa;
        if (wine_account(ARCA_WINE_USER, &wa) != 0 || !wine_exe_place_ok(plan.a[0], &wa)) { fprintf(stderr, "arca_priv: program outside C: and /media\n"); return done(1, "refused"); }
        break;
    }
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
    if (!plan.no_setsid) setsid();
    execve(rp(plan.path), (char *const *)plan.argv, envp);
    perror("arca_priv: exec");
    return 3;
}
