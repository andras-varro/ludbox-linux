/* Host test for common/grid_view.h.  cd native_apps && gcc -Wall -Wextra -I common -o /tmp/grid_view_test tests/grid_view_test.c && /tmp/grid_view_test
 *   A  parse / name / next: the three views and the unknown-reads-normal rule
 *   B  path: beside the hidden list, home and folder
 *   C  save/load round trip; normal deletes the file; a bad file reads normal
 *   D  layout: every view keeps every slot inside the safe width less both page-flip bands
 *      and inside the height; list is one column, small is denser than normal, normal is 3x2
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "grid_view.h"
static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void fits(GridView v, bool portrait, int sw, int ah) {
    GridViewDims d = grid_view_dims(v, portrait, sw, ah);
    CHECK(d.cols >= 1 && d.rows >= 1 && d.tile_w > 0 && d.tile_h > 0);
    int cw = d.cols * d.tile_w + (d.cols - 1) * d.gap_x, ch = d.rows * d.tile_h + (d.rows - 1) * d.gap_y;
    CHECK(ch <= ah);
    if (v != GRID_VIEW_NORMAL) CHECK(cw <= sw - 2 * GRID_VIEW_PAGE_BAND);
    else CHECK(cw <= sw);
    if (v != GRID_VIEW_NORMAL) CHECK(d.icon <= d.tile_h - 8);   /* normal keeps its old, unchecked arithmetic */
}

int main(void) {
    CHECK(grid_view_parse(NULL) == GRID_VIEW_NORMAL);
    CHECK(grid_view_parse("") == GRID_VIEW_NORMAL);
    CHECK(grid_view_parse("small\n") == GRID_VIEW_SMALL);
    CHECK(grid_view_parse("  LIST") == GRID_VIEW_LIST);
    CHECK(grid_view_parse("normal") == GRID_VIEW_NORMAL);
    CHECK(grid_view_parse("huge") == GRID_VIEW_NORMAL);
    CHECK(grid_view_next(GRID_VIEW_NORMAL) == GRID_VIEW_SMALL);
    CHECK(grid_view_next(GRID_VIEW_SMALL) == GRID_VIEW_LIST);
    CHECK(grid_view_next(GRID_VIEW_LIST) == GRID_VIEW_NORMAL);
    CHECK(!strcmp(grid_view_name(GRID_VIEW_SMALL), "small") && !strcmp(grid_view_name(GRID_VIEW_LIST), "list"));

    char p[64];
    CHECK(grid_view_path("/opt/games/hidden_apps.list", p, sizeof p) && !strcmp(p, "/opt/games/grid_view"));
    CHECK(grid_view_path("/x/apps/hidden_apps.list", p, sizeof p) && !strcmp(p, "/x/apps/grid_view"));
    CHECK(!grid_view_path("/opt/games/hidden_apps.list", p, 10));

    char dir[] = "/tmp/gvtestXXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char list[128], file[128];
    snprintf(list, sizeof list, "%s/hidden_apps.list", dir);
    snprintf(file, sizeof file, "%s/grid_view", dir);
    CHECK(grid_view_load(list) == GRID_VIEW_NORMAL);
    CHECK(grid_view_save(list, GRID_VIEW_LIST) == 0 && access(file, F_OK) == 0);
    CHECK(grid_view_load(list) == GRID_VIEW_LIST);
    CHECK(grid_view_save(list, GRID_VIEW_SMALL) == 0 && grid_view_load(list) == GRID_VIEW_SMALL);
    FILE *f = fopen(file, "w"); fputs("garbage\n", f); fclose(f);
    CHECK(grid_view_load(list) == GRID_VIEW_NORMAL);
    CHECK(grid_view_save(list, GRID_VIEW_NORMAL) == 0 && access(file, F_OK) != 0);
    CHECK(grid_view_save(list, GRID_VIEW_NORMAL) == 0);   /* deleting an absent file is fine */
    char cmd[160]; snprintf(cmd, sizeof cmd, "rm -rf %s", dir); if (system(cmd)) {}

    GridViewDims n = grid_view_dims(GRID_VIEW_NORMAL, false, 800, 380);
    CHECK(n.cols == 3 && n.rows == 2 && n.tile_w == 200 && n.tile_h == 150 && n.icon == 96);
    GridViewDims np = grid_view_dims(GRID_VIEW_NORMAL, true, 480, 700);
    CHECK(np.cols == 2 && np.rows == 3);
    GridViewDims s = grid_view_dims(GRID_VIEW_SMALL, false, 800, 380);
    GridViewDims l = grid_view_dims(GRID_VIEW_LIST, false, 800, 380);
    CHECK(s.cols * s.rows > 2 * n.cols * n.rows);
    CHECK(l.cols == 1 && l.rows >= 6 && l.icon == GRID_VIEW_LIST_ICON);
    CHECK(s.icon == GRID_VIEW_SMALL_ICON);
    int sws[] = {800, 760, 700, 480, 1920}, ahs[] = {380, 330, 700, 1000};
    for (int a = 0; a < 5; a++)
        for (int b = 0; b < 4; b++)
            for (int v = 0; v < GRID_VIEW_COUNT; v++)
                for (int pt = 0; pt < 2; pt++) fits((GridView)v, pt, sws[a], ahs[b]);
    printf(fails ? "FAILED %d\n" : "OK\n", fails);
    return fails != 0;
}
