/* rescue_core.c - see rescue_core.h. */
#include "rescue_core.h"
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

int rescue_exit_for(RescueAction a, int ok)
{
    switch (a) {
    case RESCUE_RETRY:    return RESCUE_EXIT_RETRY;
    case RESCUE_REBOOT:   return ok ? RESCUE_EXIT_REBOOT : -1;
    case RESCUE_POWEROFF: return ok ? RESCUE_EXIT_POWEROFF : -1;
    case RESCUE_ROLLBACK: return ok ? RESCUE_EXIT_ROLLBACK : -1;
    default:              return -1;
    }
}

int rescue_tail(const char *raw, size_t n, int max_lines, char out[][RESCUE_LINE_MAX])
{
    if (!raw || max_lines <= 0) return 0;
    /* Walk back from the end over `max_lines` non-empty lines, then forward copying. */
    size_t start = n;
    int seen = 0;
    size_t end = n;
    while (end > 0 && seen < max_lines) {
        size_t e = end;
        while (e > 0 && (raw[e - 1] == '\n' || raw[e - 1] == '\r')) e--;
        if (e == 0) { end = 0; break; }
        size_t s = e;
        while (s > 0 && raw[s - 1] != '\n') s--;
        start = s;
        end = s;
        seen++;
    }
    if (seen == 0) return 0;
    int count = 0;
    size_t i = start;
    while (i < n && count < max_lines) {
        size_t s = i;
        while (i < n && raw[i] != '\n') i++;
        size_t e = i;
        if (i < n) i++;
        while (e > s && raw[e - 1] == '\r') e--;
        if (e == s) continue;
        char *o = out[count];
        size_t k = 0;
        for (size_t j = s; j < e && k < RESCUE_LINE_MAX - 1; j++) {
            unsigned char c = (unsigned char)raw[j];
            o[k++] = c == '\t' ? ' ' : (c < 0x20 || c >= 0x7f) ? '?' : (char)c;
        }
        o[k] = '\0';
        count++;
    }
    return count;
}

int rescue_shadow_field(const char *shadow, const char *user, char *field, size_t cap)
{
    size_t ul = strlen(user);
    const char *p = shadow;
    while (p && *p) {
        if (strncmp(p, user, ul) == 0 && p[ul] == ':') {
            const char *f = p + ul + 1;
            size_t len = strcspn(f, ":\n");
            if (len >= cap) return -1;
            memcpy(field, f, len);
            field[len] = '\0';
            return 0;
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
    return -1;
}

int rescue_field_locked(const char *field)
{
    return !field || !*field || field[0] == '!' || field[0] == '*';
}

int rescue_password_ok(const char *field, const char *password,
                       int (*verify)(const char *pw, const char *field))
{
    if (rescue_field_locked(field) || !password || !verify) return 0;
    return verify(password, field) ? 1 : 0;
}

/* The file is locked from read to update; the open is O_NOFOLLOW so a planted link is no counter. */
static int lock_open(const char *path)
{
    int fd = open(path, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd >= 0 && flock(fd, LOCK_EX) != 0) { close(fd); return -1; }
    return fd;
}

static void lock_read(int fd, unsigned *count, long *last)
{
    char b[64];
    ssize_t got = pread(fd, b, sizeof b - 1, 0);
    *count = 0; *last = 0;
    if (got > 0) { b[got] = 0; if (sscanf(b, "%u %ld", count, last) != 2) *count = 0; }
}

int rescue_lock_active(const char *path, long now)
{
    int fd = lock_open(path);
    if (fd < 0) return 0;
    unsigned count; long last;
    lock_read(fd, &count, &last);
    close(fd);
    return count >= 5 && last <= now && now - last < 60;
}

void rescue_lock_fail(const char *path, long now)
{
    int fd = lock_open(path);
    if (fd < 0) return;
    unsigned count; long last;
    lock_read(fd, &count, &last);
    count = count >= 5 ? 1 : count + 1;
    char b[64];
    int n = snprintf(b, sizeof b, "%u %ld\n", count, now);
    if (ftruncate(fd, 0) == 0 && pwrite(fd, b, (size_t)n, 0) < 0) { /* the counter stays as it was */ }
    close(fd);
}

void rescue_lock_clear(const char *path)
{
    int fd = lock_open(path);
    if (fd < 0) return;
    if (ftruncate(fd, 0) != 0) { /* nothing more to do */ }
    close(fd);
}

int rescue_reset_launcher(const RescueOps *ops, const char *user, const char *stamp)
{
    struct passwd *pw = ops->lookup(user);
    if (!pw || !pw->pw_dir || pw->pw_dir[0] != '/') return RESCUE_RESET_NO_USER;
    char home[256];
    if (snprintf(home, sizeof home, "%s", pw->pw_dir) >= (int)sizeof home) return RESCUE_RESET_NO_USER;
    if (ops->drop(pw) != 0) return RESCUE_RESET_DROP_FAIL;
    /* From here on the kernel enforces the user's own access on every path. */
    int moved = 0, failed = 0;
    char from[300], to[340];
    if (snprintf(from, sizeof from, "%s/.config/arca/launcher", home) >= (int)sizeof from) return RESCUE_RESET_FAIL;
    if (snprintf(to, sizeof to, "%s.bad-%s", from, stamp) >= (int)sizeof to) return RESCUE_RESET_FAIL;
    if (ops->exists(from)) { if (ops->rename_to(from, to) == 0) moved++; else failed++; }
    /* Each profile keeps its own launcher folder at the same relative path. */
    char ids[16][8];
    char pdir[300];
    int n = 0;
    if (ops->profile_ids && snprintf(pdir, sizeof pdir, "%s/profiles", home) < (int)sizeof pdir)
        n = ops->profile_ids(pdir, ids, 16);
    for (int i = 0; i < n; i++) {
        /* the hook lists names and is not trusted to vet them: only "p" and one to three digits get a path */
        size_t l = strnlen(ids[i], 8);
        int ok = l >= 2 && l <= 4 && ids[i][0] == 'p';
        for (size_t k = 1; ok && k < l; k++) if (ids[i][k] < '0' || ids[i][k] > '9') ok = 0;
        if (!ok) continue;
        if (snprintf(from, sizeof from, "%s/%s/.config/arca/launcher", pdir, ids[i]) >= (int)sizeof from) { failed++; continue; }
        if (snprintf(to, sizeof to, "%s.bad-%s", from, stamp) >= (int)sizeof to) { failed++; continue; }
        if (!ops->exists(from)) continue;
        if (ops->rename_to(from, to) == 0) moved++; else failed++;
    }
    if (failed) return RESCUE_RESET_FAIL;
    return moved ? RESCUE_RESET_OK : RESCUE_RESET_NOTHING;
}

int rescue_lock_guess(const char *path, long now, const char *field, const char *password,
                      int (*verify)(const char *pw, const char *field))
{
    int fd = lock_open(path);
    if (fd < 0) return RESCUE_GUESS_NOLOCK;
    unsigned count; long last;
    lock_read(fd, &count, &last);
    if (count >= 5 && last <= now && now - last < 60) { close(fd); return RESCUE_GUESS_LOCKED; }
    if (rescue_password_ok(field, password, verify)) {
        if (ftruncate(fd, 0) != 0) { /* nothing more to do */ }
        close(fd);
        return RESCUE_GUESS_OK;
    }
    count = count >= 5 ? 1 : count + 1;
    char b[64];
    int n = snprintf(b, sizeof b, "%u %ld\n", count, now);
    if (ftruncate(fd, 0) == 0 && pwrite(fd, b, (size_t)n, 0) < 0) { /* the counter stays as it was */ }
    close(fd);
    return RESCUE_GUESS_WRONG;
}
