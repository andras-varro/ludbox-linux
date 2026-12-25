/* Host regression for retro/retro_unzip.c, the zip half of the libretro frontend.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I retro -o build/retro_unzip_test \
 *       tests/retro_unzip_test.c retro/retro_unzip.c && ./build/retro_unzip_test
 *
 *   A  retro_ext_in_list: the name's extension against the core's '|' list; zip never counts
 *   B  retro_unzip extracts into a folder named for the calling uid
 */
#include "retro.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails;
static int checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        fails++;
        printf("FAIL %s\n", what);
    }
}

int main(void)
{
    /* A: extension match */
    check(retro_ext_in_list("Game.NES", "nes|fds") == 1, "A1 Game.NES in nes|fds");
    check(retro_ext_in_list("a.zip", "nes|zip") == 0, "A2 zip is never a content file");
    check(retro_ext_in_list("noext", "nes|fds") == 0, "A3 no extension");
    check(retro_ext_in_list("x.fds", "nes|fds") == 1, "A4 last list entry matches");
    check(retro_ext_in_list("x.nesx", "nes|fds") == 0, "A5 longer extension does not match");
    check(retro_ext_in_list("x.ne", "nes|fds") == 0, "A6 shorter extension does not match");
    check(retro_ext_in_list("x.nes", "") == 0, "A7 empty list");
    check(retro_ext_in_list("game.nes.", "nes|fds") == 0, "A8 trailing dot is no extension");
    check(retro_ext_in_list("x.zip", "zip|nes") == 0, "A9 zip stays excluded when listed");
    check(retro_ext_in_list("x.FDS", "nes|fds") == 1, "A10 case-insensitive");
    check(retro_ext_in_list("x.unf", "fds|nes|unf") == 1, "A11 middle and last entries");
    check(retro_ext_in_list("x.nes", "xnes|nesy") == 0, "A12 list entries are whole tokens");
    check(retro_ext_in_list("dir.nes/readme", "nes|fds") == 0, "A13 dot in a directory is no extension");
    check(retro_ext_in_list("dir/b.nes", "nes|fds") == 1, "A14 extension after a directory");
    check(retro_ext_in_list(NULL, "nes|fds") == 0 && retro_ext_in_list("x.nes", NULL) == 0,
          "A15 NULL arguments");

    /* B: the extraction folder belongs to the calling user. A folder left behind by another account (a root
     * test run, say) cannot be emptied by the app user, and the zip was then handed to the core unpacked. */
    {
        char dir[] = "/tmp/retro_unzip_test_XXXXXX";
        if (mkdtemp(dir)) {
            char cmd[600], out[600] = "", ep[64];
            snprintf(cmd, sizeof cmd, "cd %s && : > g.nes && (zip -q g.zip g.nes || python3 -c \"import zipfile;zipfile.ZipFile('g.zip','w').write('g.nes')\")", dir);
            if (system(cmd) == 0) {
                snprintf(cmd, sizeof cmd, "%s/g.zip", dir);
                int rc = retro_unzip(cmd, "nes|fds", out, sizeof out);
                snprintf(ep, sizeof ep, "/tmp/retro-unzip-%lu/", (unsigned long)getuid());
                check(rc == 0, "B1 a zip is unpacked");
                check(strncmp(out, ep, strlen(ep)) == 0, "B2 the folder is named for the calling uid");
            } else printf("SKIP B: no zip tool\n");
            snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
            system(cmd);
        }
    }

    printf("retro_unzip_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
