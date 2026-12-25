/* retro_unzip: unpacks a zip content file for a libretro core that loads from memory. No shell: the
 * unzip child is exec'd directly, because ROM names carry spaces, brackets, parentheses and apostrophes. */
#include "retro.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

/* One folder per user: a folder another account left behind (a root test run) cannot be emptied by the app user. */
static char unzip_dir[64];

static int eq_ci(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
    }
    return 1;
}

int retro_ext_in_list(const char *name, const char *exts)
{
    if (!name || !exts) return 0;
    const char *base = strrchr(name, '/');
    base = base ? base + 1 : name;
    const char *dot = strrchr(base, '.');
    if (!dot || !dot[1]) return 0;
    const char *ext = dot + 1;
    size_t elen = strlen(ext);
    if (elen == 3 && eq_ci(ext, "zip", 3)) return 0;
    const char *s = exts;
    while (1) {
        const char *e = strchr(s, '|');
        size_t tlen = e ? (size_t)(e - s) : strlen(s);
        if (tlen == elen && eq_ci(s, ext, elen)) return 1;
        if (!e) break;
        s = e + 1;
    }
    return 0;
}

/* Removes the contents of dir (not dir itself). depth bounds the recursion into archive folders. */
static int wipe(const char *dir, int depth)
{
    DIR *d = opendir(dir);
    if (!d) return -1;
    struct dirent *e;
    int rc = 0;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char path[PATH_MAX];
        if (snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path) { rc = -1; continue; }
        struct stat st;
        if (lstat(path, &st) != 0) { rc = -1; continue; }
        if (S_ISDIR(st.st_mode)) {
            if (depth <= 0 || wipe(path, depth - 1) != 0 || rmdir(path) != 0) rc = -1;
        } else if (unlink(path) != 0) {
            rc = -1;
        }
    }
    closedir(d);
    return rc;
}

/* Keeps the alphabetically first matching regular file (by path relative to the extraction root) in best.
 * Scans dir and, with depth 1, its immediate subfolders. */
static void scan(const char *dir, const char *rel, const char *exts, int depth,
                 char *best, size_t bestsz, int *found)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char path[PATH_MAX], r[PATH_MAX];
        if (snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path) continue;
        int nr = rel[0] ? snprintf(r, sizeof r, "%s/%s", rel, e->d_name) : snprintf(r, sizeof r, "%s", e->d_name);
        if (nr < 0 || (size_t)nr >= sizeof r) continue;
        struct stat st;
        if (lstat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth > 0) scan(path, r, exts, depth - 1, best, bestsz, found);
        } else if (S_ISREG(st.st_mode) && retro_ext_in_list(e->d_name, exts)) {
            if (!*found || strcmp(r, best) < 0) {
                if (strlen(r) < bestsz) strcpy(best, r);
                *found = 1;
            }
        }
    }
    closedir(d);
}

int retro_unzip(const char *zip, const char *exts, char *out, size_t outsz)
{
    if (!zip || !exts || !out || outsz == 0) return -1;
    snprintf(unzip_dir, sizeof unzip_dir, "/tmp/retro-unzip-%lu", (unsigned long)getuid());
    if (mkdir(unzip_dir, 0755) != 0 && errno != EEXIST) {
        fprintf(stderr, "retro: cannot create %s: %s\n", unzip_dir, strerror(errno));
        return -1;
    }
    if (wipe(unzip_dir, 4) != 0) {
        fprintf(stderr, "retro: cannot empty %s\n", unzip_dir);
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "retro: fork for unzip failed: %s\n", strerror(errno));
        return -1;
    }
    if (pid == 0) {
        execlp("unzip", "unzip", "-o", "-q", zip, "-d", unzip_dir, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            fprintf(stderr, "retro: waitpid for unzip failed: %s\n", strerror(errno));
            return -1;
        }
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "retro: unzip of %s failed (status %d)\n", zip, status);
        return -1;
    }

    char best[PATH_MAX];
    int found = 0;
    best[0] = 0;
    scan(unzip_dir, "", exts, 1, best, sizeof best, &found);
    if (!found) {
        fprintf(stderr, "retro: no file with a core extension (%s) in %s\n", exts, zip);
        return -1;
    }
    if (snprintf(out, outsz, "%s/%s", unzip_dir, best) >= (int)outsz) {
        fprintf(stderr, "retro: extracted path too long\n");
        return -1;
    }
    return 0;
}
