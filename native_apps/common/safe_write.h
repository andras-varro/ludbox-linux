/*
 * safe_write.h -- write a file so that nothing planted beside it is followed.
 *
 * Header-only on purpose: config.c is linked by ScummVM and vnc_client as well, and
 * a new object would need a line in each of their link lists for ~100 lines of code.
 *
 * Why it exists: `fopen("<path>.tmp", "w")` follows a symlink planted at that name,
 * truncating and overwriting whatever it points to with the privileges of the writer.
 * Any directory an unprivileged user can write in is such a place, so a program that
 * may run with more privilege than that user must never write there that way.
 *
 * What these do instead:
 *   - the temporary file is created with O_CREAT|O_EXCL|O_NOFOLLOW under a name that
 *     is not predictable and not reused, so an existing entry of any kind makes the
 *     open fail instead of being written through;
 *   - mode (and optionally owner) are set on the open FILE DESCRIPTOR, never on a
 *     path, so a link swapped in afterwards is not followed;
 *   - the data is fsynced, then renameat() moves the temp file over the target.
 *     rename replaces a symlink at the target name itself and does not follow it;
 *   - with SAFE_WRITE_NOFOLLOW_DIR the parent directory is opened O_NOFOLLOW too, so a
 *     link planted in place of the directory is refused (ELOOP).  Use it for every
 *     write that can run as root.  The directories root writes into (/etc/arca, ...)
 *     are root-owned and not writable by users; this flag is the second line.
 *
 * Returns 0 on success, -1 with errno set on failure; on failure the target is as it
 * was and no temporary file is left behind.
 */

#ifndef ARCA_COMMON_SAFE_WRITE_H
#define ARCA_COMMON_SAFE_WRITE_H

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define SAFE_WRITE_NOFOLLOW_DIR 1   /* refuse a parent directory that is a symlink */

static inline int safe_write_file(const char *path, const void *data, size_t len,
                                  mode_t mode, int flags)
{
    char dir[512];
    const char *base;
    const char *slash = path ? strrchr(path, '/') : NULL;
    if (!path || !*path) { errno = EINVAL; return -1; }
    if (!slash) { strcpy(dir, "."); base = path; }
    else {
        size_t dl = (size_t)(slash - path);
        if (dl == 0) dl = 1;                       /* "/name": the directory is "/" */
        if (dl >= sizeof(dir)) { errno = ENAMETOOLONG; return -1; }
        memcpy(dir, path, dl);
        dir[dl] = '\0';
        base = slash + 1;
    }
    if (!*base || strlen(base) > 200 || strchr(base, '/')) { errno = EINVAL; return -1; }

    int dflags = O_RDONLY | O_DIRECTORY | O_CLOEXEC;
    if (flags & SAFE_WRITE_NOFOLLOW_DIR) dflags |= O_NOFOLLOW;
    int dfd = open(dir, dflags);
    if (dfd < 0) return -1;

    static unsigned counter;
    char tmp[256];
    int fd = -1;
    for (int attempt = 0; attempt < 100; attempt++) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        snprintf(tmp, sizeof(tmp), ".%s.%lx%lx%x%x", base, (unsigned long)getpid(),
                 (unsigned long)ts.tv_nsec, ++counter, (unsigned)attempt);
        fd = openat(dfd, tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0 || errno != EEXIST) break;
    }
    if (fd < 0) { int e = errno; close(dfd); errno = e; return -1; }

    int rc = -1, e = 0;
    const char *p = (const char *)data;
    size_t left = len;
    while (left > 0) {
        ssize_t w = write(fd, p, left);
        if (w < 0) { if (errno == EINTR) continue; e = errno; goto out; }
        p += w; left -= (size_t)w;
    }
    if (fchmod(fd, mode) != 0 || fsync(fd) != 0) { e = errno; goto out; }
    if (close(fd) != 0) { fd = -1; e = errno; goto out; }
    fd = -1;
    if (renameat(dfd, tmp, dfd, base) != 0) { e = errno; goto out; }
    (void)fsync(dfd);       /* the rename itself survives a power cut; best effort */
    rc = 0;
out:
    if (fd >= 0) close(fd);
    if (rc != 0) unlinkat(dfd, tmp, 0);
    close(dfd);
    if (rc != 0) errno = e;
    return rc;
}

#endif /* ARCA_COMMON_SAFE_WRITE_H */
