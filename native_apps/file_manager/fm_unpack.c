/* Archive unpack child processes (see fm_unpack.h). */
#include "fm_unpack.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define UP_LIST_MAX (4 * 1024 * 1024)

static void release(FmUnpack *u) {
    if (u->fd >= 0) { close(u->fd); u->fd = -1; }
    free(u->out);
    u->out = NULL; u->len = u->cap = 0;
    u->pid = -1;
}

static void remove_dest(FmUnpack *u) {
    pid_t pid = fork();
    if (pid == 0) {
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 1); dup2(nul, 2); }
        execlp("rm", "rm", "-rf", "--", u->dest, (char *)NULL);
        _exit(127);
    }
    if (pid > 0) while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {}
}

/* An unpack child leads its own process group (setpgid in the child), so a .tgz's "sh -c 'gunzip | tar'" stops as a
 * whole: signalling the sh alone leaves gunzip and tar writing into the folder that is about to be removed. */
static void kill_reap(FmUnpack *u) {
    if (u->pid <= 0) return;
    if (kill(-u->pid, SIGTERM) < 0) kill(u->pid, SIGTERM);
    while (waitpid(u->pid, NULL, 0) < 0 && errno == EINTR) {}
    u->pid = -1;
}

static FmuState fail(FmUnpack *u, const char *what) {
    if (u->phase == 2) remove_dest(u);
    snprintf(u->err, sizeof u->err, "%s", what);
    release(u);
    return FMU_FAIL;
}

static int extract_start(FmUnpack *u) {
    if (mkdir(u->dest, 0755) < 0) { snprintf(u->err, sizeof u->err, "%s", strerror(errno)); return -1; }
    (void)chmod(u->dest, 0755);                       /* a restrictive process umask must not make the library unreadable to other profiles */
    u->phase = 2;
    pid_t pid = fork();
    if (pid < 0) { snprintf(u->err, sizeof u->err, "CANNOT START"); return -1; }
    if (pid == 0) {
        setpgid(0, 0);
        umask(022);                                   /* unpacked files 0644, folders 0755 */
        int nul = open("/dev/null", O_RDWR);
        if (u->kind == FM_ARC_GZ) {
            char o[FM_NAME_MAX], p[FM_PATH_MAX];
            fm_archive_gz_out(u->arc_name, o, sizeof o);
            int fd = fm_path_join(u->dest, o, p, sizeof p) ? open(p, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644) : -1;
            if (fd < 0) _exit(126);
            dup2(fd, 1);
            if (nul >= 0) dup2(nul, 2);
            execlp("gunzip", "gunzip", "-c", u->src, (char *)NULL);
        } else {
            if (nul >= 0) { dup2(nul, 1); dup2(nul, 2); }
            if (u->kind == FM_ARC_ZIP) execlp("unzip", "unzip", "-q", "-n", u->src, "-d", u->dest, (char *)NULL);
            else if (u->kind == FM_ARC_TGZ)   /* our BusyBox tar has no -z: a pipe, whose status is tar's */
                execlp("sh", "sh", "-c", "gunzip -c \"$1\" | tar -x -o -f - -C \"$2\"", "sh", u->src, u->dest, (char *)NULL);
            else if (u->kind == FM_ARC_BSD)   /* -k: keep what exists (unzip -n); -o: not the archive's owner */
                execlp("bsdtar", "bsdtar", "-x", "-k", "-o", "-f", u->src, "-C", u->dest, (char *)NULL);
            else execlp("tar", "tar", "-x", "-o", "-f", u->src, "-C", u->dest, (char *)NULL);
        }
        _exit(127);
    }
    u->pid = pid;
    u->count_init = 0;
    u->count = 0;
    return 0;
}

int fmu_start(FmUnpack *u, const char *src, const char *arc_name, const char *dest,
              const char *count_parent, const char *count_name) {
    memset(u, 0, sizeof *u);
    u->fd = -1; u->pid = -1;
    u->kind = fm_archive_kind(arc_name);
    snprintf(u->arc_name, sizeof u->arc_name, "%s", arc_name);
    snprintf(u->src, sizeof u->src, "%s", src);
    snprintf(u->dest, sizeof u->dest, "%s", dest);
    snprintf(u->count_parent, sizeof u->count_parent, "%s", count_parent);
    snprintf(u->count_name, sizeof u->count_name, "%s", count_name);
    if (u->kind == FM_ARC_NONE) { snprintf(u->err, sizeof u->err, "CANNOT START"); return -1; }
    if (u->kind == FM_ARC_GZ) {
        if (extract_start(u) < 0) { release(u); return -1; }   /* phase 2 may be set: nothing created if mkdir failed */
        return 0;
    }
    int pf[2];
    if (pipe(pf) < 0) { snprintf(u->err, sizeof u->err, "CANNOT START"); return -1; }
    u->phase = 1;
    pid_t pid = fork();
    if (pid < 0) { close(pf[0]); close(pf[1]); snprintf(u->err, sizeof u->err, "CANNOT START"); return -1; }
    if (pid == 0) {
        setpgid(0, 0);
        umask(022);                                   /* unpacked files 0644, folders 0755 */
        close(pf[0]);
        int nul = open("/dev/null", O_RDWR);
        dup2(pf[1], 1);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 2); }
        if (u->kind == FM_ARC_ZIP) execlp("unzip", "unzip", "-l", u->src, (char *)NULL);
        else if (u->kind == FM_ARC_TGZ) execlp("sh", "sh", "-c", "gunzip -c \"$1\" | tar -tvf -", "sh", u->src, (char *)NULL);
        else if (u->kind == FM_ARC_BSD) execlp("bsdtar", "bsdtar", "-t", "-v", "-f", u->src, (char *)NULL);
        else execlp("tar", "tar", "-tvf", u->src, (char *)NULL);
        _exit(127);
    }
    close(pf[1]);
    fcntl(pf[0], F_SETFL, fcntl(pf[0], F_GETFL, 0) | O_NONBLOCK);
    u->fd = pf[0];
    u->pid = pid;
    return 0;
}

void fmu_cancel(FmUnpack *u) {
    kill_reap(u);
    if (u->phase == 2) remove_dest(u);
    release(u);
}

int fmu_phase(const FmUnpack *u) { return u->phase; }
int fmu_percent(const FmUnpack *u) { return u->phase == 2 && u->kind != FM_ARC_GZ ? u->pct : -1; }
void fmu_progress_text(const FmUnpack *u, char *buf, size_t n) {
    int pct = fmu_percent(u);
    if (pct >= 0) snprintf(buf, n, "%d%%  %d FILES SO FAR", pct, u->count);
    else snprintf(buf, n, "%d FILES SO FAR", u->count);
}
FmArcKind fmu_kind(const FmUnpack *u) { return u->kind; }

FmuState fmu_step(FmUnpack *u, uint32_t now_ms) {
    if (u->phase == 1) {
        char buf[4096];
        ssize_t r;
        while ((r = read(u->fd, buf, sizeof buf)) > 0) {
            if (u->len + (size_t)r + 1 > UP_LIST_MAX) { kill_reap(u); return fail(u, "THE ARCHIVE HAS TOO MANY FILES"); }
            if (u->len + (size_t)r + 1 > u->cap) {
                size_t nc = u->cap ? u->cap * 2 : 65536;
                while (nc < u->len + (size_t)r + 1) nc *= 2;
                char *nb = realloc(u->out, nc);
                if (!nb) { kill_reap(u); return fail(u, "OUT OF MEMORY"); }
                u->out = nb; u->cap = nc;
            }
            memcpy(u->out + u->len, buf, (size_t)r);
            u->len += (size_t)r;
        }
        if (r < 0 && errno != EAGAIN && errno != EINTR) r = 0;
        if (r != 0) return FMU_RUN;                      /* EAGAIN: more may come */
        int st;
        pid_t w;
        do w = waitpid(u->pid, &st, 0); while (w < 0 && errno == EINTR);   /* EOF: the child is closing */
        u->pid = -1;
        if (w >= 0 && u->kind == FM_ARC_BSD && WIFEXITED(st) && WEXITSTATUS(st) == 127)   /* execlp failed: no such program */
            return fail(u, "BSDTAR IS MISSING ON THIS UNIT,\nSO THIS TYPE OF ARCHIVE CANNOT BE UNPACKED");
        if (w < 0 || !WIFEXITED(st) || WEXITSTATUS(st) != 0)
            return fail(u, "THE FILE IS NOT A VALID ARCHIVE,\nOR TAR / UNZIP IS MISSING");
        if (u->out) u->out[u->len] = '\0';
        char bad[96];
        if (!fm_archive_list_safe(u->kind, u->out ? u->out : "", bad, sizeof bad)) {
            char m[200];
            bad[90] = '\0';
            snprintf(m, sizeof m, "UNSAFE ARCHIVE, NOTHING UNPACKED:\n%.90s", bad);
            return fail(u, m);
        }
        u->bytes_total = fm_archive_list_bytes(u->kind, u->out ? u->out : "", &u->entries_total);
        u->pct = -1;
        free(u->out); u->out = NULL; u->len = u->cap = 0;
        close(u->fd); u->fd = -1;
        if (extract_start(u) < 0) { u->phase = 1; release(u); return FMU_FAIL; }
        return FMU_RUN;
    }
    int st;
    pid_t w = waitpid(u->pid, &st, WNOHANG);
    if (w == 0) {
        if (!u->count_init) { u->count_init = 1; u->count_ms = now_ms; }
        if (u->kind != FM_ARC_GZ && now_ms - u->count_ms >= 1000) {
            const char *nm[1] = { u->count_name };
            int c;
            int fc; long long fb;
            if (fm_tree_stats(u->dest, &fc, &fb)) {      /* one walk gives the count and the bytes written so far */
                u->count = fc;
                u->pct = u->bytes_total > 0 ? fm_progress_pct(fb, u->bytes_total, u->pct, false)
                       : fm_progress_pct(fc, u->entries_total, u->pct, false);
            } else if (fm_count_files(u->count_parent, nm, 1, &c)) u->count = c;
            u->count_ms = now_ms;
        }
        return FMU_RUN;
    }
    int ok = w == u->pid && WIFEXITED(st) && WEXITSTATUS(st) == 0;
    u->pid = -1;
    if (!ok) return fail(u, "THE ARCHIVE COULD NOT BE UNPACKED.\nIS THE DISK FULL?");
    release(u);
    return FMU_DONE;
}
