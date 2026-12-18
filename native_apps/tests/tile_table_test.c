/* Host test for the table source of common/tile_set.h (tile_set_add_table, tile_set_stem_of,
 * tile_set_find): a grid whose tiles come from a caller's table (the Control Panel's pages), not
 * from .app files, composed with the same hidden list, order list and keep fallback.
 *   cd native_apps && gcc -Wall -Wextra -I common -o /tmp/tile_table_test tests/tile_table_test.c && /tmp/tile_table_test
 *   A  stems from names       B  the table fills the set (icon path, keep)
 *   C  hidden list            D  order list             E  hide everything -> the keep tile
 */
#include <stdio.h>
#include <sys/stat.h>
#include "tile_set.h"
static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void put(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); }
}

int main(void) {
    char st[64];
    /* A */
    CHECK(tile_set_stem_of("Control Panel Settings", st, sizeof st) && !strcmp(st, "control_panel_settings"));
    CHECK(tile_set_stem_of("Wi-Fi", st, sizeof st) && !strcmp(st, "wi_fi"));
    CHECK(tile_set_stem_of("USB", st, sizeof st) && !strcmp(st, "usb"));
    CHECK(!tile_set_stem_of("", st, sizeof st));
    CHECK(!tile_set_stem_of("--", st, sizeof st));

    char dir[] = "/tmp/tile_table_XXXXXX";
    if (!mkdtemp(dir)) { printf("tile_table_test: no temp dir\n"); return 1; }
    char list[256], order[256];
    snprintf(list, sizeof list, "%s/hidden_apps.list", dir);
    snprintf(order, sizeof order, "%s/app_order.list", dir);
    const char *names[] = { "Audio", "Display", "Wi-Fi", "Control Panel Settings" };
    const char *icons[] = { "audio", NULL, "wifi", "cpset" };

    /* B */
    TileSet s;
    tile_set_init(&s, list);
    CHECK(tile_set_add_table(&s, names, icons, 4, 3, "/opt/arca/icons") == 4);
    tile_set_compose(&s);
    CHECK(s.n == 4 && tile_set_visible_count(&s) == 4);
    int a = tile_set_find(&s, "audio"), d = tile_set_find(&s, "display"), k = tile_set_find(&s, "control_panel_settings");
    CHECK(a >= 0 && !strcmp(s.t[a].m.name, "Audio") && !strcmp(s.t[a].m.icon_path, "/opt/arca/icons/audio.ppm"));
    CHECK(d >= 0 && s.t[d].m.icon_path[0] == '\0');
    CHECK(k >= 0 && s.t[k].m.keep && !s.t[a].m.keep);
    CHECK(tile_set_find(&s, "nosuch") == -1);
    CHECK(!strcmp(s.t[tile_set_visible_at(&s, 0)].m.name, "Audio"));   /* default order: by name */

    /* C */
    put(list, "display\nwi_fi\n");
    tile_set_compose(&s);
    CHECK(tile_set_visible_count(&s) == 2);
    CHECK(!tile_set_visible(&s, tile_set_find(&s, "display")));
    CHECK(tile_set_hide(&s, tile_set_find(&s, "audio"), true) == 0 && tile_set_visible_count(&s) == 1);
    CHECK(tile_set_hide(&s, tile_set_find(&s, "audio"), false) == 0 && tile_set_visible_count(&s) == 2);

    /* D */
    put(list, "");
    put(order, "wi_fi\ncontrol_panel_settings\n");
    tile_set_compose(&s);
    CHECK(!strcmp(s.t[0].stem, "wi_fi") && !strcmp(s.t[1].stem, "control_panel_settings"));
    CHECK(tile_set_move_visible(&s, 0, 3) && tile_set_save_order(&s) == 0);
    tile_set_compose(&s);
    CHECK(!strcmp(s.t[3].stem, "wi_fi"));

    /* E */
    put(list, "audio\ndisplay\nwi_fi\ncontrol_panel_settings\n");
    tile_set_compose(&s);
    CHECK(tile_set_visible_count(&s) == 1);
    k = tile_set_visible_at(&s, 0);
    CHECK(k >= 0 && !strcmp(s.t[k].stem, "control_panel_settings") && s.t[k].forced);


    /* F: a table's default order is the table's own order, not by name; a .app set still sorts by name */
    {
        const char *rn[] = { "Wi-Fi", "Audio", "Display" };
        TileSet r;
        tile_set_init(&r, list);
        put(list, "");
        unlink(order);
        CHECK(tile_set_add_table(&r, rn, NULL, 3, -1, "/x") == 3);
        tile_set_compose(&r);
        CHECK(!strcmp(r.t[0].stem, "wi_fi") && !strcmp(r.t[1].stem, "audio") && !strcmp(r.t[2].stem, "display"));
        tile_set_free(&r);
        tile_set_init(&r, list);
        AppManifest m;
        memset(&m, 0, sizeof m);
        snprintf(m.name, sizeof m.name, "Zed");
        tile_set_add(&r, "zed", &m);
        snprintf(m.name, sizeof m.name, "Alpha");
        tile_set_add(&r, "alpha", &m);
        tile_set_compose(&r);
        CHECK(!strcmp(r.t[0].stem, "alpha"));
        tile_set_free(&r);
    }
    tile_set_free(&s);
    unlink(list);
    unlink(order);
    rmdir(dir);
    printf(fails ? "tile_table_test: %d FAILED\n" : "tile_table_test: PASS\n", fails);
    return fails != 0;
}
