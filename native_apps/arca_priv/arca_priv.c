/* arca_priv — the setuid-root helper the unprivileged app user calls for the few root operations.
 *
 * Installed /opt/games/arca_priv, mode 4750 root:arcapriv: only members of that group can run it.
 * Everything it may do is the whitelist in arca_priv_verbs.c; this file only acts on the plan:
 * become root for real (scripts run as root, and a shell would drop a mismatched effective uid),
 * clear the environment, check a launch target is a root-owned file nobody else can write, exec.
 * No shell is run by this program itself.  Every call is logged to syslog.
 */
#define _GNU_SOURCE   /* setresuid, setresgid */
#include "arca_priv_verbs.h"

#include <fcntl.h>
#include <grp.h>
#include <linux/kd.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <syslog.h>
#include <unistd.h>

/* A target, and every directory above it, must be root-owned and not group/world-writable, or
 * a user able to replace any one of them could get code run as root. */
static int path_trusted(const char *path, int want_file) {
    struct stat st;
    if (lstat(path, &st) != 0) return 0;
    if (want_file ? !S_ISREG(st.st_mode) : !S_ISDIR(st.st_mode)) return 0;
    if (st.st_uid != 0 || (st.st_mode & (S_IWGRP | S_IWOTH))) return 0;
    char dir[PRIV_PATH_LEN];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (!slash) return 0;
    if (slash == dir) return want_file ? path_trusted("/", 0) : 1;
    *slash = '\0';
    return path_trusted(dir, 0);
}

int main(int argc, char *argv[]) {
    PrivPlan plan;
    uid_t caller = getuid();
    openlog("arca_priv", LOG_PID, LOG_AUTH);
    if (priv_plan(argc, argv, &plan) != 0) {
        syslog(LOG_WARNING, "uid %u: refused verb '%s'", (unsigned)caller, argc > 1 ? argv[1] : "");
        fprintf(stderr, "arca_priv: refused\n");
        return 2;
    }
    if (setgroups(0, NULL) != 0 || setresgid(0, 0, 0) != 0 || setresuid(0, 0, 0) != 0) {
        syslog(LOG_ERR, "uid %u: cannot become root (not installed setuid?)", (unsigned)caller);
        fprintf(stderr, "arca_priv: not setuid root\n");
        return 3;
    }
    umask(022);

    if (plan.kind == PRIV_CONSOLE_GRAPHICS) {
        /* The respawn loop calls this before each launch: the app user has no controlling tty
         * and no CAP_SYS_TTY_CONFIG, so its own KD_GRAPHICS attempt fails and console text
         * would show over a game after a crash. */
        int fd = open("/dev/tty0", O_RDWR | O_NOCTTY | O_CLOEXEC);
        int ok = fd >= 0 && ioctl(fd, KDSETMODE, KD_GRAPHICS) == 0;
        if (fd >= 0) close(fd);
        syslog(ok ? LOG_INFO : LOG_WARNING, "uid %u: console-graphics %s", (unsigned)caller, ok ? "ok" : "failed");
        return ok ? 0 : 1;
    }
    if (plan.kind == PRIV_LAUNCH && !path_trusted(plan.path, 1)) {
        syslog(LOG_WARNING, "uid %u: untrusted launch target %s", (unsigned)caller, plan.path);
        fprintf(stderr, "arca_priv: untrusted target %s\n", plan.path);
        return 4;
    }
    syslog(LOG_INFO, "uid %u: %s %s", (unsigned)caller, argv[1], plan.path);
    closelog();
    char *const envp[] = { "PATH=/usr/sbin:/usr/bin:/sbin:/bin", "HOME=/home/root", "TERM=linux", NULL };
    execve(plan.path, (char *const *)plan.argv, envp);
    perror("arca_priv: exec");
    return 127;
}
