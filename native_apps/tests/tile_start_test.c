/* Host test for the broken-tile rule (common/tile_set.h tile_set_start_check, app_manifest.h lenient load).
 * Build line:
 *   cd native_apps && gcc -Wall -Wextra -I common -o /tmp/tile_start_test tests/tile_start_test.c && /tmp/tile_start_test
 *
 *   A  startable / exec missing / exec not executable / shortcut target gone: the check, for a user pin and a system tile
 *   B  the strict loader refuses a dead manifest, the lenient one loads it with unstartable set
 *   C  a merged scan keeps a dead USER pin (flagged) and still drops a dead SYSTEM tile
 *   D  tile_set_icon_owned: inside the launcher directory (the apps directory's parent) only
 *   E  tile_set_remove_user deletes the pin and the icon it owns, leaves an icon outside; a system tile is refused
 */
#include "tile_set.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void put(const char *p, const char *t, mode_t mode) {
    FILE *f = fopen(p, "w");
    if (f) { fputs(t, f); fclose(f); }
    chmod(p, mode);
}
static bool exists(const char *p) { return access(p, F_OK) == 0; }

int main(void) {
    char root[] = "/tmp/tstartXXXXXX", sysd[200], usr[200], p[700], list[200], body[900], icon[220], outicon[220];
    if (!mkdtemp(root)) return 2;
    snprintf(sysd, sizeof sysd, "%s/sys", root);
    snprintf(usr, sizeof usr, "%s/l/apps", root);
    snprintf(list, sizeof list, "%s/list", root);
    snprintf(p, sizeof p, "mkdir -p %s %s", sysd, usr);
    if (system(p) != 0) return 2;
    char good[200], plain[200], gone[200], tgt[200];
    snprintf(good, sizeof good, "%s/good", root);   put(good, "#!/bin/sh\n", 0755);
    snprintf(plain, sizeof plain, "%s/plain", root); put(plain, "x", 0644);
    snprintf(gone, sizeof gone, "%s/gone", root);
    snprintf(tgt, sizeof tgt, "%s/rom", root);

    /* A */
    AppManifest m;
    memset(&m, 0, sizeof m);
    snprintf(m.exec_path, sizeof m.exec_path, "%s", good);
    CHECK(tile_set_start_check(&m, true) == TILE_START_OK && tile_set_start_check(&m, false) == TILE_START_OK);
    snprintf(m.exec_path, sizeof m.exec_path, "%s", gone);
    CHECK(tile_set_start_check(&m, true) == TILE_START_ASK_REMOVE);
    CHECK(tile_set_start_check(&m, false) == TILE_START_NOTICE);
    snprintf(m.exec_path, sizeof m.exec_path, "%s", plain);
    CHECK(tile_set_start_check(&m, true) == TILE_START_ASK_REMOVE);
    snprintf(m.exec_path, sizeof m.exec_path, "%s", good);
    m.shortcut = true;
    snprintf(m.target, sizeof m.target, "%s", tgt);
    CHECK(tile_set_start_check(&m, true) == TILE_START_ASK_REMOVE);
    put(tgt, "rom", 0644);
    CHECK(tile_set_start_check(&m, true) == TILE_START_OK);

    /* B */
    snprintf(icon, sizeof icon, "%s/l/dead.ppm", root);
    snprintf(body, sizeof body, "name=Dead\nexec=%s\nicon=%s\n", gone, icon);
    snprintf(p, sizeof p, "%s/dead.app", usr);
    put(p, body, 0644);
    put(icon, "P6", 0644);
    CHECK(app_manifest_load(p, &m) != 0);
    CHECK(app_manifest_load_lenient(p, &m) == 0 && m.unstartable);

    /* C: a dead pin of the user and a dead tile of the system directory, and one live of each */
    snprintf(p, sizeof p, "%s/sysdead.app", sysd);
    snprintf(body, sizeof body, "name=SysDead\nexec=%s\n", gone);
    put(p, body, 0644);
    snprintf(p, sizeof p, "%s/sysok.app", sysd);
    snprintf(body, sizeof body, "name=SysOk\nexec=%s\n", good);
    put(p, body, 0644);
    snprintf(p, sizeof p, "%s/usrok.app", usr);
    snprintf(body, sizeof body, "name=UsrOk\nexec=%s\n", good);
    put(p, body, 0644);
    TileSet s;
    tile_set_init(&s, list);
    CHECK(tile_set_scan_merged(&s, sysd, usr, true) == 3);   /* sysok, dead, usrok; not sysdead */
    int di = -1, oi = -1;
    for (int i = 0; i < s.n; i++) {
        if (!strcmp(s.t[i].stem, "dead")) di = i;
        if (!strcmp(s.t[i].stem, "sysok")) oi = i;
        CHECK(strcmp(s.t[i].stem, "sysdead") != 0);
    }
    CHECK(di >= 0 && oi >= 0);
    if (di < 0 || oi < 0) return 1;
    CHECK(s.t[di].user && s.t[di].m.unstartable && tile_set_start_check(&s.t[di].m, s.t[di].user) == TILE_START_ASK_REMOVE);
    CHECK(!s.t[oi].user && tile_set_start_check(&s.t[oi].m, s.t[oi].user) == TILE_START_OK);

    /* D */
    CHECK(tile_set_icon_owned(icon, usr));
    snprintf(outicon, sizeof outicon, "%s/out.ppm", root);
    CHECK(!tile_set_icon_owned(outicon, usr));
    snprintf(outicon, sizeof outicon, "%s/l2/x.ppm", root);
    CHECK(!tile_set_icon_owned(outicon, usr));
    snprintf(outicon, sizeof outicon, "%s/l/../out.ppm", root);
    CHECK(!tile_set_icon_owned(outicon, usr) && !tile_set_icon_owned("", usr) && !tile_set_icon_owned(icon, ""));

    /* E: the system tile is refused and its file stays; the pin goes with its icon */
    CHECK(tile_set_remove_user(&s, oi) != 0);
    snprintf(p, sizeof p, "%s/sysok.app", sysd);
    CHECK(exists(p));
    CHECK(tile_set_remove_user(&s, di) == 0);
    snprintf(p, sizeof p, "%s/dead.app", usr);
    CHECK(!exists(p) && !exists(icon));
    CHECK(tile_set_remove_user(&s, -1) != 0 && tile_set_remove_user(&s, 99) != 0);
    /* an icon outside the user directory survives its pin */
    snprintf(outicon, sizeof outicon, "%s/keep.ppm", root);
    put(outicon, "P6", 0644);
    snprintf(p, sizeof p, "%s/dead2.app", usr);
    snprintf(body, sizeof body, "name=Dead2\nexec=%s\nicon=%s\n", gone, outicon);
    put(p, body, 0644);
    tile_set_free(&s);
    tile_set_init(&s, list);
    tile_set_scan_merged(&s, sysd, usr, true);
    for (int i = 0; i < s.n; i++)
        if (!strcmp(s.t[i].stem, "dead2")) CHECK(tile_set_remove_user(&s, i) == 0);
    CHECK(!exists(p) && exists(outicon));
    tile_set_free(&s);

    snprintf(p, sizeof p, "rm -rf %s", root);
    if (system(p) != 0) printf("cleanup failed\n");
    printf(fails ? "tile_start_test: %d FAILED\n" : "tile_start_test: PASS\n", fails);
    return fails ? 1 : 0;
}
