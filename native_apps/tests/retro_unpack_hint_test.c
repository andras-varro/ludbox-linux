/* Host regression for retro_picker/unpack_hint.c, the picker's "Please unzip" rule.
 *
 *   cd native_apps && gcc -Wall -Wextra -I retro_picker -o build/retro_unpack_hint_test \
 *       tests/retro_unpack_hint_test.c retro_picker/unpack_hint.c && ./build/retro_unpack_hint_test
 *
 *   A  a system whose exts= has no archive (Dreamcast): zip, 7z and rar are greyed, case-insensitive
 *   B  a system whose exts= lists zip (NES): zip is playable, 7z and rar are still greyed
 *   C  other extensions are never greyed (cdi, nes, a folder name with no dot)
 *   D  a name whose extension only contains an archive name is not an archive (x.zipx, x.rar2)
 */
#include "unpack_hint.h"

#include <stdio.h>

static int fails, checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) { fails++; printf("FAIL: %s\n", what); }
}

int main(void)
{
    const char *dc = "cdi,gdi,chd,cue";
    const char *nes = "nes,fds,unf,zip";
    check(unpack_hint(dc, "Game.zip") == 1, "A1 zip greyed on a system without zip");
    check(unpack_hint(dc, "Game.7z") == 1, "A2 7z greyed");
    check(unpack_hint(dc, "Game.RAR") == 1, "A3 RAR greyed (case-insensitive)");
    check(unpack_hint(nes, "Game.zip") == 0, "B1 zip playable where exts lists zip");
    check(unpack_hint(nes, "Game.7z") == 1, "B2 7z greyed where exts lists only zip");
    check(unpack_hint(dc, "Game.cdi") == 0, "C1 cdi unaffected");
    check(unpack_hint(nes, "Game.nes") == 0, "C2 nes unaffected");
    check(unpack_hint(dc, "Game") == 0, "C3 no extension");
    check(unpack_hint(dc, "x.zipx") == 0, "D1 zipx is not an archive");
    check(unpack_hint(dc, "x.rar2") == 0, "D2 rar2 is not an archive");
    check(unpack_hint(NULL, "x.zip") == 0, "D3 no exts");
    printf("retro_unpack_hint_test: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
