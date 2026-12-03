/* retro_dir: the save folder the core is handed (env 31) and the .srm files live in. */
#include "retro.h"

#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>

int retro_ensure_dir(const char *path)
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
