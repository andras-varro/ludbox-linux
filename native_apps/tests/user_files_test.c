/* user_files_test.c: the user's directories (arca_user.h), the two-directory tile scan (tile_set.h) and the
 * read fallback of the launcher lists (hidden_apps.h, grid_view.h).  Built with -DARCA_HOME_TEST_OVERRIDE and
 * the legacy directories pointed into the sandbox, so it needs no root and touches no real path. */
#define ARCA_HOME_TEST_OVERRIDE 1
#define HIDDEN_APPS_LEGACY_DIR1 "/tmp/ufiles_unused_old1"
#define HIDDEN_APPS_LEGACY_DIR2 "/tmp/ufiles/old2"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "arca_user.h"
#include "tile_set.h"
#include "grid_view.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void put(const char *path, const char *text, int exec) {
    FILE *f = fopen(path, "w");
    if (!f) { printf("cannot write %s\n", path); exit(2); }
    fputs(text, f);
    fclose(f);
    if (exec) chmod(path, 0755);
}

int main(void) {
    char root[256], cmd[600], p[600], sys[600], usr[600];
    snprintf(root, sizeof root, "/tmp/ufiles");
    snprintf(cmd, sizeof cmd, "rm -rf %s && mkdir -p %s/old1 %s/old2 %s/sys %s/home", root, root, root, root, root);
    if (system(cmd) != 0) return 2;
    snprintf(p, sizeof p, "%s/home", root);
    setenv("ARCA_TEST_HOME", p, 1);

    /* the home rule, as a pure function */
    CHECK(strcmp(arca_home_pick(1000, 1000, "/home/u", "/home/pw"), "/home/u") == 0);
    CHECK(strcmp(arca_home_pick(0, 0, "/tmp/evil", "/home/root"), "/home/root") == 0);
    CHECK(strcmp(arca_home_pick(0, 0, NULL, NULL), ARCA_FALLBACK_HOME) == 0);
    CHECK(strcmp(arca_home_pick(1000, 0, "/home/u", NULL), ARCA_FALLBACK_HOME) == 0);
    CHECK(strcmp(arca_data_path("a.sav"), p) != 0 && strstr(arca_data_path("a.sav"), "/home/data/a.sav"));
    CHECK(strstr(arca_launcher_path("apps"), "/home/.config/arca/launcher/apps") != NULL);
    CHECK(strstr(arca_log_path(""), "/home/log") != NULL);

    /* two-directory scan */
    snprintf(sys, sizeof sys, "%s/sys", root);
    snprintf(usr, sizeof usr, "%s", arca_launcher_path("apps"));
    snprintf(p, sizeof p, "%s/bin", root); put(p, "#!/bin/sh\n", 1);
    char m[400];
    snprintf(m, sizeof m, "name=Shipped\nexec=%s/bin\n", root);
    snprintf(p, sizeof p, "%s/game.app", sys); put(p, m, 0);
    snprintf(m, sizeof m, "name=Fake\nexec=%s/bin\n", root);
    hidden_apps__mkparent(usr[0] ? strcat(strcpy(p, usr), "/x") : p);
    snprintf(p, sizeof p, "%s/game.app", usr); put(p, m, 0);            /* collides: system wins */
    snprintf(m, sizeof m, "name=Mine\nexec=%s/bin\nshortcut=yes\n", root);
    snprintf(p, sizeof p, "%s/sc-mine.app", usr); put(p, m, 0);         /* user shortcut: shown */
    snprintf(m, sizeof m, "name=Root\nexec=%s/bin\nprivileged=yes\n", root);
    snprintf(p, sizeof p, "%s/rooty.app", usr); put(p, m, 0);           /* privileged in user dir: ignored */
    TileSet s;
    tile_set_init(&s, hidden_apps_default_path());
    int n = tile_set_scan_merged(&s, sys, usr, true);
    CHECK(n == 2);
    CHECK(tile_set_find(&s, "game") >= 0 && !strcmp(s.t[tile_set_find(&s, "game")].m.name, "Shipped"));
    CHECK(tile_set_find(&s, "rooty") < 0);
    int mi = tile_set_find(&s, "sc-mine");
    CHECK(mi >= 0 && s.t[mi].user);
    tile_set_compose(&s);
    mi = tile_set_find(&s, "sc-mine");
    CHECK(tile_set_remove(&s, mi) == 0);
    snprintf(p, sizeof p, "%s/sc-mine.app", usr);
    CHECK(access(p, F_OK) != 0);                                        /* removed from the USER directory */
    tile_set_free(&s);

    /* read fallback of the lists: absent in the home, present in an old home */
    snprintf(p, sizeof p, "%s/old2/hidden_apps.list", root); put(p, "game\n", 0);
    snprintf(p, sizeof p, "%s/old2/grid_view", root); put(p, "small\n", 0);
    char *l = hidden_apps_load(hidden_apps_default_path());
    CHECK(l && hidden_apps_has(l, "game"));
    free(l);
    CHECK(grid_view_load(hidden_apps_default_path()) == GRID_VIEW_SMALL);
    /* a write goes to the home (made on demand), and the old file no longer shows once the user emptied it */
    CHECK(hidden_apps_save(hidden_apps_default_path(), "other\n") == 0);
    l = hidden_apps_load(hidden_apps_default_path());
    CHECK(l && hidden_apps_has(l, "other") && !hidden_apps_has(l, "game"));
    free(l);
    CHECK(hidden_apps_save(hidden_apps_default_path(), "") == 0);
    l = hidden_apps_load(hidden_apps_default_path());
    CHECK(l && !hidden_apps_has(l, "game"));
    free(l);
    CHECK(grid_view_save(hidden_apps_default_path(), GRID_VIEW_NORMAL) == 0);
    CHECK(grid_view_load(hidden_apps_default_path()) == GRID_VIEW_NORMAL);
    /* control panel tile lists: a legacy cp_tiles dir is read, a save goes under the launcher directory */
    snprintf(p, sizeof p, "%s/old2/cp_tiles", root); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/old2/cp_tiles/hidden_apps.list", root); put(p, "wifi\n", 0);
    l = hidden_apps_load(arca_launcher_path("cp_tiles/hidden_apps.list"));
    CHECK(l && hidden_apps_has(l, "wifi"));
    free(l);
    CHECK(hidden_apps_save(arca_launcher_path("cp_tiles/hidden_apps.list"), "x\n") == 0);

    /* arca_mkdirs: nested, idempotent, refuses a path that is a file */
    snprintf(p, sizeof p, "%s/mk/a/b/c", root);
    CHECK(arca_mkdirs(p) == 0 && access(p, F_OK) == 0);
    CHECK(arca_mkdirs(p) == 0);
    snprintf(usr, sizeof usr, "%s/mk/file", root); put(usr, "x", 0);
    snprintf(p, sizeof p, "%s/mk/file/sub", root);
    CHECK(arca_mkdirs(p) == -1);
    CHECK(arca_mkdirs("") == -1);
    /* arca_pick_readable: new path when readable, else the old one when that is, else new (so a save lands there) */
    snprintf(sys, sizeof sys, "%s/new.conf", root); snprintf(usr, sizeof usr, "%s/old.conf", root);
    char got[600];
    arca_pick_readable(got, sizeof got, sys, usr);
    CHECK(strcmp(got, sys) == 0);                       /* neither exists */
    put(usr, "old\n", 0);
    arca_pick_readable(got, sizeof got, sys, usr);
    CHECK(strcmp(got, usr) == 0);                       /* only the old one: read it */
    put(sys, "new\n", 0);
    arca_pick_readable(got, sizeof got, sys, usr);
    CHECK(strcmp(got, sys) == 0);                       /* both: the new one wins */
    /* the read-old, write-new rule end to end: a save goes to the new path, the old file is untouched */
    unlink(sys);
    arca_pick_readable(got, sizeof got, sys, usr);
    CHECK(strcmp(got, usr) == 0);
    put(sys, "saved\n", 0);
    arca_pick_readable(got, sizeof got, sys, usr);
    CHECK(strcmp(got, sys) == 0);
    FILE *of = fopen(usr, "r"); char ob[16] = ""; if (of) { if (!fgets(ob, sizeof ob, of)) ob[0] = 0; fclose(of); }
    CHECK(strcmp(ob, "old\n") == 0);

    snprintf(cmd, sizeof cmd, "rm -rf %s", root);
    (void)!system(cmd);
    printf("%s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
