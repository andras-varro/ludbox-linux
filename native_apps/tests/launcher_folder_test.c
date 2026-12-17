/* Host regression for app_launcher's tile order, its tile cap and the folder's hide dialog.
 * Same technique as launcher_args_test.c: the launcher's translation unit is included with main
 * renamed, and scan_apps() reads manifests written to a temporary directory.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I. -Dmain=app_launcher_main_unused \
 *       -o build/launcher_folder_test tests/launcher_folder_test.c <the launcher_args_test objects> \
 *       -lm && ./build/launcher_folder_test
 *
 *   A  app_manifest_load() reads pinned=yes; no key, or another value, is not pinned
 *   B  scan_apps(): pinned tiles come first, each part sorted by name
 *   C  scan_apps() loads more manifests than one screen of pages used to hold
 *   D  the hidden list applies on the home and in a folder; the Control Panel is shown when
 *      nothing else would be (display time, list untouched)
 *   E  open_hide_dialog(): START, HIDE THIS, MOVE, SHOW/HIDE..., CANCEL (tile_set.h says which); a pinned
 *      tile and a folder's last tile can be hidden; no MOVE on a one-tile grid; the fallback tile has no HIDE
 */
#include <stdio.h>

#include "app_launcher/app_launcher.c"
#undef main

static int fails;
static int checks;
static Launcher L;
static char dir[] = "/tmp/launcher_folder_XXXXXX";

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        fails++;
        printf("FAIL %s\n", what);
    }
}

static void write_app(const char *stem, const char *name, const char *extra)
{
    char path[256];
    snprintf(path, sizeof path, "%s/%s.app", dir, stem);
    FILE *f = fopen(path, "w");
    if (f) {
        fprintf(f, "name=%s\nexec=/bin/sh\nargs=none\n%s", name, extra);
        fclose(f);
    }
}

static void clear_dir(void)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char path[512];
    while (d && (e = readdir(d)) != NULL) {
        if (e->d_name[0] != '.') {
            snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
            remove(path);
        }
    }
    if (d) {
        closedir(d);
    }
}

static int manifest(const char *extra, AppManifest *app)
{
    write_app("probe", "Probe", extra);
    char path[256];
    snprintf(path, sizeof path, "%s/probe.app", dir);
    int rc = app_manifest_load(path, app);
    clear_dir();
    return rc;
}

static void write_list(const char *text)
{
    FILE *f = fopen(grid_list, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

int main(void)
{
    if (!mkdtemp(dir)) {
        printf("FAIL no temporary directory\n");
        return 1;
    }
    apps_dir = dir;
    snprintf(grid_list, sizeof grid_list, "%s/hidden_apps.list", dir);
    grid.cols = 3;
    grid.rows = 2;
    grid.per_page = 6;
    AppManifest a;

    check(manifest("pinned=yes\n", &a) == 0 && a.pinned, "A1 pinned=yes is read");
    check(manifest("", &a) == 0 && !a.pinned, "A2 no key, not pinned");
    check(manifest("pinned=no\n", &a) == 0 && !a.pinned, "A3 pinned=no, not pinned");
    check(manifest("pinned=1\n", &a) == 0 && !a.pinned, "A4 another value, not pinned");

    write_app("b", "Bravo", "");
    write_app("i", "Install", "pinned=yes\n");
    write_app("a", "Alpha", "");
    write_app("u", "Uninstall", "pinned=yes\n");
    write_app("c", "charlie", "");
    check(scan_apps(&L) == 5, "B1 five tiles");
    check(!strcmp(L.apps[0].m.name, "Install") && !strcmp(L.apps[1].m.name, "Uninstall"), "B2 pinned first, by name");
    check(!strcmp(L.apps[2].m.name, "Alpha") && !strcmp(L.apps[3].m.name, "Bravo") &&
          !strcmp(L.apps[4].m.name, "charlie"), "B3 then the rest, by name");
    clear_dir();

    for (int i = 0; i < 30; i++) {
        char stem[16];
        snprintf(stem, sizeof stem, "t%02d", i);
        write_app(stem, stem, "");
    }
    check(scan_apps(&L) == 30, "C1 thirty manifests, thirty tiles");
    clear_dir();

    /* D: the one list code path.  Home first: grid_list is HIDDEN_APPS_PATH there, so point it
     * at a temporary file. */
    snprintf(grid_list, sizeof grid_list, "%s/hidden_apps.list", dir);
    write_app("i", "Install", "pinned=yes\n");
    write_app("a", "Alpha", "");
    write_app("b", "Bravo", "");
    write_app("control_panel", "Control Panel", "keep=yes\n");
    write_list("gone\n");
    check(scan_apps(&L) == 4, "D1 a stem with no manifest hides nothing");
    write_list("gone\nb\n");
    check(scan_apps(&L) == 3, "D2 a stem with a manifest hides it, on the home");
    write_list("i\na\nb\ncontrol_panel\n");
    check(scan_apps(&L) == 1 && !strcmp(L.apps[0].stem, "control_panel"),
          "D3 home, everything hidden: the Control Panel is shown anyway");
    char *kept = hidden_apps_load(grid_list);
    check(kept && hidden_apps_has(kept, "control_panel") && hidden_apps_has(kept, "a"),
          "D4 the list is not modified by that");
    free(kept);
    write_list("i\na\nb\n");
    check(scan_apps(&L) == 1 && !strcmp(L.apps[0].stem, "control_panel"), "D5 only the CP left shows");
    write_list("a\nb\ncontrol_panel\n");
    check(scan_apps(&L) == 1 && !strcmp(L.apps[0].stem, "i"), "D6 something visible: keep tile stays hidden");
    folder_title = "Folder";
    write_list("i\na\nb\ncontrol_panel\n");
    check(scan_apps(&L) == 1 && !strcmp(L.apps[0].stem, "control_panel"), "D7 a folder forces its keep=yes tile too");

    /* E: the menu, in a folder */
    write_list("b\n");
    scan_apps(&L);   /* Install (pinned), Alpha, Control Panel */
    check(open_hide_dialog(&L, 0) && hide_dialog.button_count == 5 && hide_action[0] == HD_START &&
          hide_action[1] == HD_HIDE && hide_action[2] == HD_MOVE && hide_action[3] == HD_APPS &&
          hide_action[4] == HD_CANCEL,
          "E1 pinned tile: START, HIDE THIS (pinned is order only), MOVE, SHOW/HIDE..., CANCEL");
    modal_dialog_hide(&hide_dialog);
    check(open_hide_dialog(&L, 1) && hide_dialog.button_count == 5 && hide_action[0] == HD_START &&
          hide_action[1] == HD_HIDE && hide_action[2] == HD_MOVE && hide_action[3] == HD_APPS &&
          hide_action[4] == HD_CANCEL,
          "E2 other tile: START, HIDE THIS, MOVE, SHOW/HIDE..., CANCEL");
    modal_dialog_hide(&hide_dialog);
    check(!open_hide_dialog(&L, -1) && !open_hide_dialog(&L, L.app_count), "E3 no tile, no menu");
    write_list("a\nb\ncontrol_panel\n");
    scan_apps(&L);   /* the pinned tile only */
    check(L.app_count == 1 && open_hide_dialog(&L, 0) && hide_dialog.button_count == 4 &&
          hide_action[1] == HD_HIDE && hide_action[2] == HD_APPS,
          "E4 folder, last tile (pinned): HIDE THIS offered, no MOVE");
    modal_dialog_hide(&hide_dialog);
    write_list("i\na\n");
    scan_apps(&L);   /* Bravo, Control Panel */
    write_list("i\na\ncontrol_panel\n");
    scan_apps(&L);   /* Bravo alone */
    check(L.app_count == 1 && open_hide_dialog(&L, 0) && hide_dialog.button_count == 4 &&
          hide_action[1] == HD_HIDE && hide_action[2] == HD_APPS, "E5 folder, last tile: HIDE THIS offered, no MOVE");
    modal_dialog_hide(&hide_dialog);
    folder_title = NULL;
    check(open_hide_dialog(&L, 0) && hide_dialog.button_count == 4 &&
          hide_action[1] == HD_HIDE && hide_action[2] == HD_APPS,
          "E6 home, last tile: HIDE offered, no MOVE");
    modal_dialog_hide(&hide_dialog);
    write_list("i\na\nb\ncontrol_panel\n");
    scan_apps(&L);   /* nothing else shows: the keep tile is forced */
    check(L.app_count == 1 && open_hide_dialog(&L, 0) && hide_dialog.button_count == 3 &&
          hide_action[1] == HD_APPS, "E7 the fallback tile has SHOW/HIDE... and no HIDE THIS");
    modal_dialog_hide(&hide_dialog);
    clear_dir();
    rmdir(dir);

    printf("launcher_folder_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
