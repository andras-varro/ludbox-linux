/* profile_access_test.c: the restricted-profile deny predicate (common/profile_access.h) and the launcher tile
 * filter that uses it (tile_set_restrict in common/tile_set.h): allowed + own pins shown, the deny list wins. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include "tile_set.h"
#include "profile_access.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static char bindir[64];
/* exec is a program name; manifests only load when the program exists and is executable, so one is made under bindir. */
static void put(const char *dir, const char *stem, const char *name, const char *exec, int priv) {
    char x[256];
    snprintf(x, sizeof x, "%s/%s", bindir, exec);
    FILE *xf = fopen(x, "w"); fputs("#!/bin/sh\n", xf); fclose(xf); chmod(x, 0755);
    char p[512];
    snprintf(p, sizeof p, "%s/%s.app", dir, stem);
    FILE *f = fopen(p, "w");
    fprintf(f, "name=%s\nexec=%s\nargs=none\n%s", name, x, priv ? "privileged=yes\n" : "");
    fclose(f);
}

int main(void) {
    AppManifest m;
    memset(&m, 0, sizeof m);
    snprintf(m.exec_path, sizeof m.exec_path, "/opt/games/snake");
    CHECK(!profile_access_denied("snake", &m));
    CHECK(profile_access_denied("control_panel", &m));          /* by stem */
    CHECK(profile_access_denied("file_manager", &m));
    CHECK(profile_access_denied("terminal", &m));
    snprintf(m.exec_path, sizeof m.exec_path, "/opt/games/terminal");
    CHECK(profile_access_denied("harmless", &m));                /* by exec basename: a pin carrying another stem */
    snprintf(m.exec_path, sizeof m.exec_path, "/opt/games/snake");
    m.privileged = true;
    CHECK(profile_access_denied("snake", &m));                   /* by privileged=yes */

    char al[3][64] = { "snake", "clock", "control_panel" };
    CHECK(profile_access_listed(al, 3, "clock") && !profile_access_listed(al, 3, "pong") && !profile_access_listed(al, 3, ""));

    char sys[] = "/tmp/pa_sysXXXXXX", usr[] = "/tmp/pa_usrXXXXXX", lst[600];
    CHECK(mkdtemp(sys) && mkdtemp(usr));
    snprintf(bindir, sizeof bindir, "%s", sys);
    put(sys, "snake", "Snake", "snake", 0);
    put(sys, "clock", "Clock", "clock", 0);
    put(sys, "pong", "Pong", "pong", 0);
    put(sys, "control_panel", "Control Panel", "control_panel", 0);
    put(sys, "wine", "Wine", "wine", 1);
    put(usr, "mypin", "My Pin", "retro", 0);
    put(usr, "sneaky", "Sneaky", "terminal", 0);
    snprintf(lst, sizeof lst, "%s/hidden_apps.list", usr);
    FILE *h = fopen(lst, "w"); fputs("snake\n", h); fclose(h);   /* a restricted profile's own hidden list must not count */

    TileSet s;
    tile_set_init(&s, lst);
    tile_set_scan_merged(&s, sys, usr, true);
    char allowed[4][64] = { "snake", "control_panel", "wine", "ghost" };
    tile_set_restrict(&s, allowed, 4);
    tile_set_compose(&s);
    CHECK(tile_set_visible_count(&s) == 2);                      /* snake (allowed) + mypin (own pin) */
    CHECK(tile_set_find(&s, "snake") >= 0 && tile_set_visible(&s, tile_set_find(&s, "snake")));
    CHECK(tile_set_find(&s, "mypin") >= 0);
    CHECK(tile_set_find(&s, "clock") < 0 && tile_set_find(&s, "pong") < 0);   /* not allowed: absent */
    CHECK(tile_set_find(&s, "control_panel") < 0 && tile_set_find(&s, "wine") < 0 && tile_set_find(&s, "sneaky") < 0);
    TileAct acts[6];
    CHECK(tile_set_menu(&s, tile_set_find(&s, "snake"), acts) == 1 && acts[0] == TILE_ACT_START);

    /* nothing allowed: only the own pin remains; no fallback tile appears */
    tile_set_free(&s);
    tile_set_init(&s, lst);
    tile_set_scan_merged(&s, sys, usr, true);
    tile_set_restrict(&s, allowed, 0);
    tile_set_compose(&s);
    CHECK(tile_set_visible_count(&s) == 1);
    tile_set_free(&s);

    /* negative control: an unrestricted set keeps the hidden list and the full menu */
    tile_set_init(&s, lst);
    tile_set_scan_merged(&s, sys, usr, true);
    tile_set_compose(&s);
    CHECK(tile_set_visible_count(&s) > 3 && !tile_set_visible(&s, tile_set_find(&s, "snake")));
    CHECK(tile_set_menu(&s, tile_set_find(&s, "pong"), acts) > 1);
    tile_set_free(&s);

    if (fails) { printf("%d failed\n", fails); return 1; }
    printf("profile_access_test: ok\n");
    return 0;
}
