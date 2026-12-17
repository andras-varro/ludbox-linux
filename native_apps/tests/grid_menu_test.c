/* Host test for common/grid_menu.h.  cd native_apps && gcc -Wall -Wextra -I common -o /tmp/grid_menu_test tests/grid_menu_test.c && /tmp/grid_menu_test
 *   A  launch key: release launches, 600 ms hold opens the menu, once
 *   B  grid_menu_can_hide: pinned/stemless never; last tile only on the home
 *   C  grid_force_keep: a grid that would show no tile shows its keep=yes manifests, at display time
 *   D  grid_args_parse: --grid DIR LIST
 *   E  grid_menu_move_to: move mode steps
 */
#include <stdio.h>
#include "grid_menu.h"
static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
int main(void) {
    GridKey k = {0};
    CHECK(grid_key_step(&k, true, true, 1000) == GRID_KEY_NONE);
    CHECK(grid_key_step(&k, false, true, 1500) == GRID_KEY_NONE);
    CHECK(grid_key_step(&k, false, false, 1500) == GRID_KEY_LAUNCH);
    CHECK(grid_key_step(&k, false, false, 1600) == GRID_KEY_NONE);
    grid_key_step(&k, true, true, 2000);
    CHECK(grid_key_step(&k, false, true, 2599) == GRID_KEY_NONE);
    CHECK(grid_key_step(&k, false, true, 2600) == GRID_KEY_MENU);
    CHECK(grid_key_step(&k, false, false, 2700) == GRID_KEY_NONE);   /* release after the menu launches nothing */

    CHECK(grid_menu_can_hide(5, true, false, true));
    CHECK(!grid_menu_can_hide(5, true, true, true));
    CHECK(!grid_menu_can_hide(5, false, false, false));
    CHECK(grid_menu_can_hide(1, true, false, true));
    CHECK(!grid_menu_can_hide(1, true, false, false));

    /* keep=yes: a grid with no tile shows its keepers; the list is read, never written */
    CHECK(grid_force_keep("control_panel\ntetris\n", 0, true, "control_panel"));
    CHECK(!grid_force_keep("control_panel\n", 1, true, "control_panel"));      /* another tile shows: not forced */
    CHECK(!grid_force_keep("tetris\n", 0, true, "control_panel"));            /* not listed hidden: pass 0 showed it */
    CHECK(!grid_force_keep("files\n", 0, false, "files"));                    /* no keep key: stays hidden */
    CHECK(grid_force_keep("add\nfiles\n", 0, true, "files"));                /* a folder too */
    CHECK(!grid_force_keep("files\n", 1, true, "files"));
    CHECK(!grid_force_keep(NULL, 0, true, "files"));

    const char *d = 0, *l = 0;
    char *a1[] = {"cp", "/fb", "/t", "apps", "--grid", "/x/apps", "/x/apps/hidden_apps.list"};
    CHECK(grid_args_parse(7, a1, &d, &l) && !strcmp(d, "/x/apps") && !strcmp(l, "/x/apps/hidden_apps.list"));
    char *a2[] = {"cp", "apps", "--grid", "/x"};
    d = 0;
    CHECK(!grid_args_parse(4, a2, &d, &l) && !d);
    CHECK(!grid_args_parse(2, a2, &d, &l));
    /* E  grid_menu_move_to: a step in reading order or by a row, nothing past either end */
    CHECK(grid_menu_move_to(2, 5, 1) == 3 && grid_menu_move_to(2, 5, -1) == 1);
    CHECK(grid_menu_move_to(1, 9, 4) == 5 && grid_menu_move_to(5, 9, -4) == 1);
    CHECK(grid_menu_move_to(0, 5, -1) == 0 && grid_menu_move_to(4, 5, 1) == 4);
    CHECK(grid_menu_move_to(3, 5, 4) == 3 && grid_menu_move_to(1, 5, -4) == 1);
    CHECK(grid_menu_move_to(-1, 5, 1) == -1 && grid_menu_move_to(5, 5, -1) == 5);
    printf(fails ? "grid_menu_test: %d FAILED\n" : "grid_menu_test: PASS\n", fails);
    return fails != 0;
}
