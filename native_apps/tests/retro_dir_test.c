/* Host regression for retro/retro_dir.c, the creation of the save folder the core is handed.
 *
 *   cd native_apps && gcc -Wall -Wextra -I retro -o build/retro_dir_test \
 *       tests/retro_dir_test.c retro/retro_dir.c && ./build/retro_dir_test
 *
 *   A  a missing folder (whose parent exists) is created and is a directory
 *   B  a folder that already exists is not an error and keeps its content
 *   C  missing parents are created too (mkdir -p): the default <data>/retro/saves needs <data>/retro as well
 *   D  a path that is a regular file fails with ENOTDIR
 *   E  a regular file in the middle of the path fails with ENOTDIR
 *   F  a trailing slash is accepted
 */
#include "retro.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails, checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) { fails++; printf("FAIL: %s\n", what); }
}

int main(void)
{
    char root[] = "/tmp/retro_dir_XXXXXX";
    if (!mkdtemp(root)) { perror("mkdtemp"); return 2; }
    char p[300], q[400];
    struct stat st;

    snprintf(p, sizeof p, "%s/saves", root);
    check(retro_ensure_dir(p) == 0 && stat(p, &st) == 0 && S_ISDIR(st.st_mode), "A a missing folder is created");

    snprintf(q, sizeof q, "%s/keep.srm", p);
    FILE *f = fopen(q, "w");
    if (f) { fputs("x", f); fclose(f); }
    check(retro_ensure_dir(p) == 0 && access(q, F_OK) == 0, "B an existing folder is fine and keeps its files");

    snprintf(p, sizeof p, "%s/no/such/saves", root);
    errno = 0;
    check(retro_ensure_dir(p) == 0 && stat(p, &st) == 0 && S_ISDIR(st.st_mode), "C missing parents are created too");

    snprintf(p, sizeof p, "%s/afile", root);
    f = fopen(p, "w");
    if (f) {
        fclose(f);
    }
    errno = 0;
    check(retro_ensure_dir(p) != 0 && errno == ENOTDIR, "D a regular file at the path is an error, errno ENOTDIR");

    snprintf(p, sizeof p, "%s/afile/saves", root);
    errno = 0;
    check(retro_ensure_dir(p) != 0 && errno == ENOTDIR, "E a regular file in the middle of the path is an error, errno ENOTDIR");

    snprintf(p, sizeof p, "%s/slash/saves/", root);
    check(retro_ensure_dir(p) == 0 && stat(p, &st) == 0 && S_ISDIR(st.st_mode), "F a trailing slash is accepted");

    snprintf(q, sizeof q, "rm -rf '%s'", root);
    if (system(q)) { }
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
