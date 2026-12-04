/* retro_dir: the save folder the core is handed (env 31) and the .srm files live in. */
#include "retro.h"

#include <errno.h>
#include <limits.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

/* One level: 0 when `path` is now a directory, else -1 with errno set (ENOTDIR for a file in the way). */
static int ensure_one(const char *path)
{
    if (mkdir(path, 0755) == 0) {
        return 0;
    }
    if (errno == EEXIST) {
        struct stat st;
        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
            return 0;
        }
        errno = ENOTDIR;
    }
    return -1;
}

int retro_ensure_dir(const char *path)
{
    char p[PATH_MAX];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof p) {
        errno = n ? ENAMETOOLONG : ENOENT;
        return -1;
    }
    memcpy(p, path, n + 1);
    while (n > 1 && p[n - 1] == '/') {
        p[--n] = 0;
    }
    /* Each parent in turn, then the folder itself: mkdir -p. */
    for (char *s = p + 1; (s = strchr(s, '/')); s++) {
        *s = 0;
        int r = ensure_one(p);
        *s = '/';
        if (r) {
            return -1;
        }
    }
    return ensure_one(p);
}
