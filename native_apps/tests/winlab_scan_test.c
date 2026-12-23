/* Host test for wl_scan_imports (control_panel/winlab_parse.c).  Build line:
 *   cd native_apps && gcc -Wall -Wextra -I. -o /tmp/winlab_scan_test tests/winlab_scan_test.c control_panel/winlab_parse.c && /tmp/winlab_scan_test
 *
 *   A  a bottle at the stick root and in a direct folder
 *   B  the backup export layout, with and without a folder around it
 *   C  the scan is bounded: a bottle deeper than the export layout is not listed
 *   D  negative controls: look-alikes are not listed
 */
#include "control_panel/winlab_parse.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails, total;
#define CHECK(c) do { total++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static char base[200];

static void mk(const char *rel) {
    char cmd[600];
    snprintf(cmd, sizeof cmd, "mkdir -p '%s/%s'", base, rel);
    if (system(cmd) != 0) { printf("mkdir failed\n"); exit(2); }
}

static int scan(const char *stick, WlImport *o) {
    int n = 0;
    char root[260];
    snprintf(root, sizeof root, "%s/%s", base, stick);
    wl_scan_imports(root, stick, o, &n, 16);
    return n;
}

static bool has(WlImport *o, int n, const char *label) {
    for (int i = 0; i < n; i++) if (!strcmp(o[i].label, label)) return true;
    return false;
}

int main(void) {
    WlImport o[16];
    snprintf(base, sizeof base, "/tmp/winlab_scan_%d", (int)getpid());
    mk("sA/direct/prefix/drive_c");
    mk("sA/plain/other");
    mk("sR/prefix/drive_c");
    mk("sB/ludbox-files-host/home/wine/bottles/game1/prefix/drive_c");
    mk("sB/ludbox-files-host/home/wine/bottles/game2/prefix/drive_c");
    mk("sB/ludbox-files-host/home/wine/bottles/empty");
    mk("sC/ludbox-backup/ludbox-files-host/home/wine/bottles/game3/prefix/drive_c");
    mk("sD/a/b/c/d/e/home/wine/bottles/deep/prefix/drive_c");
    mk("sD/ludbox-files-x/home/wine/bottles/ok/prefix/drive_c/deep/er");
    mk("sE/notfiles/home/wine/bottles/x/prefix/drive_c");
    mk("sE/ludbox-files-y/etc/bottles/z/prefix/drive_c");
    mk("sF/Default/prefix/drive_c");
    mk("sF/ludbox-files-host/home/wine/bottles/Default/prefix/drive_c");

    /* A */
    int n = scan("sA", o);
    CHECK(n == 1 && has(o, n, "direct"));
    n = scan("sR", o);
    CHECK(n == 1 && has(o, n, "sR"));
    /* B */
    n = scan("sB", o);
    CHECK(n == 2 && has(o, n, "game1 (ludbox-files-host)") && has(o, n, "game2 (ludbox-files-host)"));
    CHECK(n >= 1 && strstr(o[0].path, "/ludbox-files-host/home/wine/bottles/game") != NULL);
    n = scan("sC", o);
    CHECK(n == 1 && has(o, n, "game3 (ludbox-files-host)"));
    /* C */
    n = scan("sD", o);
    CHECK(n == 1 && has(o, n, "ok (ludbox-files-x)"));
    /* D */
    n = scan("sE", o);
    CHECK(n == 0);
    /* E: a bare Default folder and an export's Default bottle get different labels */
    n = scan("sF", o);
    CHECK(n == 2);
    CHECK(has(o, n, "Default") && has(o, n, "Default (ludbox-files-host)"));
    CHECK(n == 2 && strcmp(o[0].label, o[1].label) != 0);

    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", base);
    if (system(cmd) != 0) printf("cleanup failed\n");
    printf("%d checks, %d failed\n", total, fails);
    return fails ? 1 : 0;
}
