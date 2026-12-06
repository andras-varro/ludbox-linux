/* Host regression for the retro picker's requires= decision (requirement_met): a system that
 * says requires=gles3 is listed only where gpu_cap_gles3() is true, a system with no requires=
 * line always, and a requires= value this picker does not know is hidden whatever the GPU says.
 *
 * requirement_met() is static in a main()-bearing translation unit, so this test includes
 * retro_picker.c (the build line renames its entry point) and supplies gpu_cap_gles3() itself
 * instead of linking common/gpu_cap.c.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I. -I common -I retro_picker \
 *       -Dmain=retro_picker_main_unused -o build/retro_requires_test tests/retro_requires_test.c \
 *       retro_picker/retro_lists.c <the objects of the retro_requires_test row in tests/run-all.sh> -lm \
 *       && ./build/retro_requires_test
 *
 *   A  requires=gles3, no V3D render node: hidden
 *   B  requires=gles3, V3D render node: shown
 *   C  no requires= line: shown either way
 *   D  an unknown requires= value: hidden either way
 */
#include "../common/gpu_cap.h"
static bool g_gles3;
bool gpu_cap_gles3(void) { return g_gles3; }

#include "../retro_picker/retro_picker.c"
#undef main

#include <sys/stat.h>

static int fails, checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) { fails++; printf("FAIL: %s\n", what); }
}

/* shown(body, gles3): parse a .sys file with that body and ask the picker's decision. */
static int shown(const char *body, bool gles3)
{
    char path[128];
    snprintf(path, sizeof path, "/tmp/retro_requires_%d.sys", (int)getpid());
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); exit(2); }
    fputs(body, f);
    fclose(f);
    System s;
    memset(&s, 0, sizeof s);
    int rc = parse_sys(path, "x", &s);
    unlink(path);
    if (rc != 0) { printf("FAIL: parse_sys refused the fixture\n"); fails++; return -1; }
    g_gles3 = gles3;
    return requirement_met(&s) ? 1 : 0;
}

int main(void)
{
    const char *base = "name=X\ncore=x_libretro.so\nexts=z64\n";
    char b[256];

    snprintf(b, sizeof b, "%srequires=gles3\n", base);
    check(shown(b, false) == 0, "A requires=gles3 without the V3D node is hidden");
    check(shown(b, true) == 1,  "B requires=gles3 with the V3D node is shown");
    check(shown(base, false) == 1 && shown(base, true) == 1, "C no requires= line is shown either way");
    snprintf(b, sizeof b, "%srequires=gpu\n", base);
    check(shown(b, false) == 0 && shown(b, true) == 0, "D an unknown requires= value is hidden either way");

    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
