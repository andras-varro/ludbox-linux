/* Host test for common/tile_set.h (one tile set for every grid).  Build line:
 *   cd native_apps && gcc -Wall -Wextra -I common -o /tmp/tile_set_test tests/tile_set_test.c && /tmp/tile_set_test
 *
 *   A  a pinned tile can be hidden (pinned is order only)
 *   B  hide every tile: only the keep tiles show, the list file is byte-for-byte unchanged
 *   C  no keep tile and everything hidden: nothing is shown (the only guard is the fallback)
 *   D  caller-supplied tiles (tile_set_add) behave like manifests: hide by stem, order, fallback
 *   E  order list + hidden list + pinned together
 *   F  the launcher's visible order equals the Apps page's row order from the same inputs
 *   G  tile_set_menu: hideable, one visible tile has no MOVE, the fallback tile has no HIDE, a stemless tile has no HIDE
 *   G2 GAME SETTINGS... only for a tile with settings=; no menu has a CANCEL button
 *   H  move_visible + save_order round trip through a fresh set; a hidden tile keeps its place; swap
 *   I  file formats are those of hidden_apps.h; tile_set_reset empties both
 */
#include "tile_set.h"
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define SAME(a, b) do { const char *a_ = (a); if (!a_ || strcmp(a_, (b)) != 0) { printf("FAIL line %d: \"%s\" != \"%s\"\n", __LINE__, a_ ? a_ : "(null)", (b)); fails++; } } while (0)

static char dir[512], list[512], root[256];

static void put(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); }
}

static void manifest(const char *stem, const char *name, bool pinned, bool keep) {
    char p[640];
    snprintf(p, sizeof p, "%s/%s.app", dir, stem);
    FILE *f = fopen(p, "w");
    if (!f) return;
    fprintf(f, "name=%s\nexec=/bin/sh\nicon=/x.ppm\n%s%s", name, pinned ? "pinned=yes\n" : "", keep ? "keep=yes\n" : "");
    fclose(f);
}

/* A fresh grid: Add (pinned), Files (pinned, keep), Zed, Alpha, Mid. */
static void fresh(void) {
    char cmd[700];
    snprintf(cmd, sizeof cmd, "rm -rf %s/*", dir);
    if (system(cmd) != 0) printf("cleanup failed\n");
    manifest("add", "Add program", true, false);
    manifest("files", "Files", true, true);
    manifest("zed", "Zed", false, false);
    manifest("alpha", "Alpha", false, false);
    manifest("mid", "Mid", false, false);
}

static char *slurp(const char *p) { return hidden_apps_load(p); }

static void order_of(const TileSet *s, char *out, size_t cap, bool only_visible) {
    out[0] = '\0';
    for (int i = 0; i < s->n; i++) {
        if (only_visible && !tile_set_visible(s, i)) continue;
        size_t l = strlen(out);
        snprintf(out + l, cap - l, "%s%s", l ? "," : "", s->t[i].stem[0] ? s->t[i].stem : s->t[i].m.name);
    }
}

static void load(TileSet *s) {
    tile_set_init(s, list);
    tile_set_scan(s, dir, true);
    tile_set_compose(s);
}

static int idx(const TileSet *s, const char *stem) {
    for (int i = 0; i < s->n; i++) if (strcmp(s->t[i].stem, stem) == 0) return i;
    return -1;
}

int main(void) {
    snprintf(root, sizeof root, "/tmp/tile_set_test.XXXXXX");
    if (!mkdtemp(root)) { printf("mkdtemp failed\n"); return 1; }
    char sub[300];
    snprintf(sub, sizeof sub, "%s/state", root);      /* lists live in a sibling directory of the manifests */
    char mf[300];
    snprintf(mf, sizeof mf, "%s/apps", root);
    mkdir(sub, 0755);
    mkdir(mf, 0755);
    snprintf(list, sizeof list, "%s/hidden_apps.list", sub);
    snprintf(dir, sizeof dir, "%s", mf);
    char order_path[640], ord[256];
    snprintf(order_path, sizeof order_path, "%s/%s", sub, APP_ORDER_FILE);
    TileSet s;

    /* A */
    fresh();
    load(&s);
    order_of(&s, ord, sizeof ord, true);
    SAME(ord, "add,files,alpha,mid,zed");                      /* pinned first, then by name */
    CHECK(tile_set_can_hide(&s, idx(&s, "add")));
    CHECK(tile_set_can_hide(&s, idx(&s, "files")));
    CHECK(tile_set_hide(&s, idx(&s, "add"), true) == 0);
    CHECK(!tile_set_visible(&s, idx(&s, "add")));
    order_of(&s, ord, sizeof ord, true);
    SAME(ord, "files,alpha,mid,zed");
    char *txt = slurp(list);
    SAME(txt, "add\n");
    free(txt);
    CHECK(!tile_set_can_hide(&s, idx(&s, "add")));             /* already hidden */
    CHECK(tile_set_hide(&s, idx(&s, "add"), false) == 0);
    CHECK(tile_set_visible(&s, idx(&s, "add")));
    tile_set_free(&s);

    /* B */
    fresh();
    put(list, "");
    load(&s);
    const char *all[] = { "add", "files", "zed", "alpha", "mid" };
    for (int k = 0; k < 5; k++) CHECK(tile_set_hide(&s, idx(&s, all[k]), true) == 0);
    order_of(&s, ord, sizeof ord, true);
    SAME(ord, "files");                                        /* the keep tile, forced */
    CHECK(s.t[idx(&s, "files")].forced && s.t[idx(&s, "files")].hidden);
    txt = slurp(list);
    CHECK(txt && hidden_apps_has(txt, "files") && hidden_apps_has(txt, "add") && hidden_apps_has(txt, "mid"));
    char *before = txt;
    load(&s);                                                  /* a recompose does not rewrite the file */
    txt = slurp(list);
    SAME(txt, before);
    free(txt); free(before);
    CHECK(tile_set_visible_count(&s) == 1);
    /* unhiding one other tile puts the keeper back to hidden */
    CHECK(tile_set_hide(&s, idx(&s, "zed"), false) == 0);
    order_of(&s, ord, sizeof ord, true);
    SAME(ord, "zed");
    CHECK(!s.t[idx(&s, "files")].forced);
    tile_set_free(&s);

    /* C: no keep tile, everything hidden: nothing is shown (decided: the fallback is the only guard) */
    fresh();
    manifest("files", "Files", true, false);
    put(list, "add\nfiles\nzed\nalpha\nmid\n");
    load(&s);
    CHECK(s.n == 5);
    CHECK(tile_set_visible_count(&s) == 0);
    CHECK(tile_set_visible_at(&s, 0) == -1);
    tile_set_free(&s);

    /* D: caller-supplied tiles */
    {
        AppManifest m;
        memset(&m, 0, sizeof m);
        tile_set_init(&s, list);
        put(list, "");
        put(order_path, "");
        snprintf(m.name, sizeof m.name, "Pinned"); m.pinned = true;
        CHECK(tile_set_add(&s, "p", &m));
        snprintf(m.name, sizeof m.name, "Keeper"); m.pinned = false; m.keep = true;
        CHECK(tile_set_add(&s, "k", &m));
        snprintf(m.name, sizeof m.name, "Bee"); m.keep = false;
        CHECK(tile_set_add(&s, "b", &m));
        snprintf(m.name, sizeof m.name, "Nostem");
        CHECK(tile_set_add(&s, "", &m));
        tile_set_compose(&s);
        order_of(&s, ord, sizeof ord, true);
        SAME(ord, "p,b,k,Nostem");
        CHECK(tile_set_hide(&s, idx(&s, "p"), true) == 0);
        CHECK(tile_set_hide(&s, idx(&s, "b"), true) == 0);
        CHECK(tile_set_hide(&s, idx(&s, "k"), true) == 0);
        order_of(&s, ord, sizeof ord, true);
        SAME(ord, "Nostem");                                   /* the stemless tile is never hidden */
        CHECK(tile_set_hide(&s, 3, true) == -1);               /* index of the stemless tile */
        put(list, "p\nb\nk\n");
        put(order_path, "b\nk\n");
        tile_set_compose(&s);
        order_of(&s, ord, sizeof ord, false);
        SAME(ord, "b,k,p,Nostem");
        tile_set_free(&s);
    }

    /* E: order + hidden + pinned together */
    fresh();
    put(list, "alpha\nfiles\n");
    put(order_path, "zed\nfiles\nmid\n");
    load(&s);
    order_of(&s, ord, sizeof ord, false);
    SAME(ord, "zed,files,mid,add,alpha");
    order_of(&s, ord, sizeof ord, true);
    SAME(ord, "zed,mid,add");
    tile_set_free(&s);

    /* F: launcher view (visible tiles) == Apps page rows (all tiles minus hidden when hide_hidden) */
    {
        TileSet launcher, page;
        load(&launcher);
        load(&page);
        char a[256], b[256];
        order_of(&launcher, a, sizeof a, true);
        b[0] = '\0';
        for (int i = 0; i < page.n; i++) {
            if (page.t[i].hidden) continue;
            size_t l = strlen(b);
            snprintf(b + l, sizeof b - l, "%s%s", l ? "," : "", page.t[i].stem);
        }
        SAME(a, b);
        tile_set_free(&launcher);
        tile_set_free(&page);
    }

    /* G: menu */
    fresh();
    put(list, "");
    put(order_path, "");
    load(&s);
    TileAct acts[6];
    int n = tile_set_menu(&s, idx(&s, "add"), acts);
    CHECK(n == 4 && acts[0] == TILE_ACT_START && acts[1] == TILE_ACT_HIDE && acts[2] == TILE_ACT_MOVE &&
          acts[3] == TILE_ACT_APPS);                           /* no CANCEL: a tap outside, B and Esc close it */
    for (int k = 0; k < 4; k++) tile_set_hide(&s, idx(&s, all[k + 1]), true);   /* leaves only add */
    CHECK(tile_set_visible_count(&s) == 1);
    n = tile_set_menu(&s, idx(&s, "add"), acts);
    CHECK(n == 3 && acts[1] == TILE_ACT_HIDE && acts[2] == TILE_ACT_APPS);     /* one visible: no MOVE */
    tile_set_hide(&s, idx(&s, "add"), true);                   /* now the fallback shows files alone */
    n = tile_set_menu(&s, idx(&s, "files"), acts);
    CHECK(n == 2 && acts[0] == TILE_ACT_START && acts[1] == TILE_ACT_APPS);
    tile_set_free(&s);
    {
        AppManifest m;
        memset(&m, 0, sizeof m);
        snprintf(m.name, sizeof m.name, "Nostem");
        tile_set_init(&s, list);
        tile_set_add(&s, "", &m);
        tile_set_add(&s, "x", &m);
        tile_set_compose(&s);
        n = tile_set_menu(&s, 0, acts);
        CHECK(n == 3 && acts[1] == TILE_ACT_MOVE);             /* START, MOVE, TILES...: no HIDE */
        tile_set_free(&s);
    }

    /* G2: GAME SETTINGS... appears only for a tile whose manifest has settings=, and is the one place it is offered */
    fresh();
    put(list, "");
    put(order_path, "");
    {
        char p[640];
        snprintf(p, sizeof p, "%s/game.app", dir);
        put(p, "name=Game\nexec=/bin/sh\nsettings=/bin/sh --game-settings\n");
    }
    load(&s);
    n = tile_set_menu(&s, idx(&s, "game"), acts);
    CHECK(n == 6 && acts[0] == TILE_ACT_START && acts[1] == TILE_ACT_HIDE && acts[2] == TILE_ACT_MOVE &&
          acts[3] == TILE_ACT_SETTINGS && acts[4] == TILE_ACT_ADDHOME && acts[5] == TILE_ACT_APPS);
    CHECK(!strcmp(s.t[idx(&s, "game")].m.settings, "/bin/sh --game-settings"));
    n = tile_set_menu(&s, idx(&s, "zed"), acts);                /* no settings= key: no item */
    CHECK(n == 4);
    for (int k = 0; k < n; k++) CHECK(acts[k] != TILE_ACT_SETTINGS);
    n = tile_set_menu(&s, idx(&s, "files"), acts);
    for (int k = 0; k < n; k++) CHECK(acts[k] != TILE_ACT_SETTINGS);
    tile_set_free(&s);

    /* H: move_visible + save_order round trip; swap */
    fresh();
    put(list, "alpha\n");
    put(order_path, "");
    load(&s);
    order_of(&s, ord, sizeof ord, false);
    SAME(ord, "add,files,alpha,mid,zed");
    CHECK(tile_set_move_visible(&s, 3, 0));                    /* visible: add,files,mid,zed -> zed first */
    order_of(&s, ord, sizeof ord, false);
    SAME(ord, "zed,add,files,alpha,mid");
    CHECK(!tile_set_move_visible(&s, 9, 0));
    CHECK(tile_set_save_order(&s) == 0);
    tile_set_free(&s);
    load(&s);
    order_of(&s, ord, sizeof ord, false);
    SAME(ord, "zed,add,files,alpha,mid");                      /* alpha, hidden, kept its place */
    CHECK(tile_set_swap(&s, idx(&s, "zed"), idx(&s, "files")));
    order_of(&s, ord, sizeof ord, false);
    SAME(ord, "files,add,zed,alpha,mid");                      /* tiles between keep their place */
    CHECK(!tile_set_swap(&s, 0, 9));
    tile_set_free(&s);

    /* I: formats and reset */
    fresh();
    put(list, "");
    put(order_path, "");
    load(&s);
    tile_set_hide(&s, idx(&s, "mid"), true);
    tile_set_hide(&s, idx(&s, "zed"), true);
    txt = slurp(list);
    SAME(txt, "mid\nzed\n");
    free(txt);
    tile_set_save_order(&s);
    txt = slurp(order_path);
    SAME(txt, "add\nfiles\nalpha\nmid\nzed\n");                 /* app_order_text of the set */
    free(txt);
    CHECK(tile_set_reset(&s) == 0);
    struct stat st;
    CHECK(stat(list, &st) != 0 && stat(order_path, &st) != 0);
    tile_set_compose(&s);
    CHECK(tile_set_visible_count(&s) == 5);
    tile_set_free(&s);

    /* J  privileged=yes: a folder (tile_set_scan) keeps it, as the Wine Cellar folder needs; a user directory on
     * the home grid (tile_set_scan_merged) never does. */
    {
        char fd[600], ud[600], p[700];
        snprintf(fd, sizeof fd, "%s/privfolder", root);
        snprintf(ud, sizeof ud, "%s/privuser", root);
        mkdir(fd, 0755); mkdir(ud, 0755);
        snprintf(p, sizeof p, "%s/w-game.app", fd);
        put(p, "name=Game\nexec=/bin/sh\nprivileged=yes\n");
        snprintf(p, sizeof p, "%s/w-evil.app", ud);
        put(p, "name=Evil\nexec=/bin/sh\nprivileged=yes\n");
        snprintf(p, sizeof p, "%s/w-fine.app", ud);
        put(p, "name=Fine\nexec=/bin/sh\n");
        TileSet s;
        tile_set_init(&s, list);
        CHECK(tile_set_scan(&s, fd, true) == 1 && s.t[0].m.privileged);
        tile_set_free(&s);
        tile_set_init(&s, list);
        CHECK(tile_set_scan_merged(&s, fd, ud, true) == 2 && tile_set_find(&s, "w-evil") < 0 && tile_set_find(&s, "w-fine") >= 0
              && s.t[tile_set_find(&s, "w-game")].m.privileged);
        tile_set_free(&s);
    }

    /* L  a user pin never takes the stem of a shipped app, even one the scan left out (requires=touch, no touchscreen) */
    {
        char sd[600], ud[600], p[700];
        snprintf(sd, sizeof sd, "%s/shadsys", root);
        snprintf(ud, sizeof ud, "%s/shaduser", root);
        mkdir(sd, 0755); mkdir(ud, 0755);
        snprintf(p, sizeof p, "%s/touchy.app", sd);
        put(p, "name=Touchy\nexec=/bin/sh\nrequires=touch\n");
        snprintf(p, sizeof p, "%s/touchy.app", ud);
        put(p, "name=Pin\nexec=/bin/sh\n");
        TileSet s;
        tile_set_init(&s, list);
        CHECK(tile_set_scan_merged(&s, sd, ud, false) == 0 && tile_set_find(&s, "touchy") < 0);
        tile_set_free(&s);
    }

    /* K  folder mode: a manifest in another account's folder is shown only when it cannot choose the program the
     * launcher runs as the default user (the helper with privileged=yes and a stem, or a fixed wrapper), and an icon
     * outside the folder is dropped. */
    {
        char fd[600], p[700], t[900];
        snprintf(fd, sizeof fd, "%s/kfolder", root);
        mkdir(fd, 0755);
        tile_set_folder_helper = "/bin/sh";            /* a runnable file stands in for the helper on the host */
        static const char *wr[] = { "/bin/true", NULL };
        tile_set_folder_wrappers[0] = wr[0];
        snprintf(p, sizeof p, "%s/w-good.app", fd);
        snprintf(t, sizeof t, "name=Good\nexec=/bin/sh\nprivileged=yes\nicon=%s/w-good.ppm\n", fd);
        put(p, t);
        snprintf(p, sizeof p, "%s/add.app", fd);
        put(p, "name=Add\nexec=/bin/true\n");
        snprintf(p, sizeof p, "%s/w-evil1.app", fd);       /* plain tile naming another program */
        put(p, "name=Evil1\nexec=/bin/ls\n");
        snprintf(p, sizeof p, "%s/w-evil2.app", fd);       /* privileged but naming another program: the launcher could exec it */
        put(p, "name=Evil2\nexec=/bin/ls\nprivileged=yes\n");
        snprintf(p, sizeof p, "%s/w-evil3.app", fd);       /* the helper without privileged=yes */
        put(p, "name=Evil3\nexec=/bin/sh\n");
        snprintf(p, sizeof p, "%s/w-icon.app", fd);
        put(p, "name=Icon\nexec=/bin/sh\nprivileged=yes\nicon=/etc/passwd\n");
        snprintf(p, sizeof p, "%s/w-set1.app", fd);        /* a foreign settings= would be exec'd as the default user by GAME SETTINGS */
        put(p, "name=Set1\nexec=/bin/sh\nprivileged=yes\nsettings=/home/x/p.sh\n");
        snprintf(p, sizeof p, "%s/w-set2.app", fd);        /* the one value winentries.sh writes is kept */
        put(p, "name=Set2\nexec=/bin/sh\nprivileged=yes\nsettings=/opt/games/control_panel --game-settings\n");
        snprintf(p, sizeof p, "%s/w-icon2.app", fd);
        snprintf(t, sizeof t, "name=Icon2\nexec=/bin/sh\nprivileged=yes\nicon=%s/../x.ppm\n", fd);
        put(p, t);
        TileSet s;
        int refused = -1;
        tile_set_init(&s, list);
        CHECK(tile_set_scan_folder(&s, fd, true, &refused) == 6 && refused == 3);
        CHECK(tile_set_find(&s, "w-good") >= 0 && tile_set_find(&s, "add") >= 0 && tile_set_find(&s, "w-icon") >= 0);
        CHECK(tile_set_find(&s, "w-evil1") < 0 && tile_set_find(&s, "w-evil2") < 0 && tile_set_find(&s, "w-evil3") < 0);
        CHECK(s.t[tile_set_find(&s, "w-good")].m.icon_path[0] != '\0');
        CHECK(s.t[tile_set_find(&s, "w-icon")].m.icon_path[0] == '\0' && s.t[tile_set_find(&s, "w-icon2")].m.icon_path[0] == '\0');
        CHECK(s.t[tile_set_find(&s, "w-set1")].m.settings[0] == '\0' && strcmp(s.t[tile_set_find(&s, "w-set2")].m.settings, "/opt/games/control_panel --game-settings") == 0);
        tile_set_free(&s);
        CHECK(tile_set_icon_in_dir("/a/b/c.ppm", "/a/b") && tile_set_icon_in_dir("/a/b/c.ppm", "/a/b/"));
        CHECK(!tile_set_icon_in_dir("/a/bc/c.ppm", "/a/b") && !tile_set_icon_in_dir("/a/b/../c.ppm", "/a/b") &&
              !tile_set_icon_in_dir("/a/b/x/c.ppm", "/a/b") && !tile_set_icon_in_dir("/a/b/", "/a/b"));
        /* the shipped values name the helper and the Add program wrapper */
        CHECK(strcmp(ARCA_PRIV_PATH, "/opt/games/arca_priv") == 0);
    }

    char cmd[700];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    if (system(cmd) != 0) printf("cleanup failed\n");
    if (fails) { printf("%d FAILED\n", fails); return 1; }
    printf("tile_set_test: all passed\n");
    return 0;
}
