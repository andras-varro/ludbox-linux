/* Host regression for app_launcher's tile order, its tile cap and the folder's hide dialog.
 * Same technique as launcher_args_test.c: the launcher's translation unit is included with main
 * renamed, and scan_apps() reads manifests written to a temporary directory.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I. -Dmain=app_launcher_main_unused \
 *       -o build/launcher_folder_test tests/launcher_folder_test.c <the launcher_args_test objects> \
 *       -lm && ./build/launcher_folder_test
 *
 *   A  load_manifest() reads pinned=yes; no key, or another value, is not pinned
 *   B  scan_apps(): pinned tiles come first, each part sorted by name
 *   C  scan_apps() loads more manifests than one screen of pages used to hold
 *   D  in a folder, SHOW ALL is offered only when the list hid a tile of this scan
 *   E  open_hide_dialog(): no HIDE on a pinned tile, HIDE first on another; hide_offers()
 *      says where a long press is a plain tap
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

static int manifest(const char *extra, AppEntry *app)
{
    write_app("probe", "Probe", extra);
    char path[256];
    snprintf(path, sizeof path, "%s/probe.app", dir);
    int rc = load_manifest(path, app);
    clear_dir();
    return rc;
}

static void write_list(const char *text)
{
    FILE *f = fopen(folder_list, "w");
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
    grid.cols = 3;
    grid.rows = 2;
    grid.per_page = 6;
    AppEntry a;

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
    check(!strcmp(L.apps[0].name, "Install") && !strcmp(L.apps[1].name, "Uninstall"), "B2 pinned first, by name");
    check(!strcmp(L.apps[2].name, "Alpha") && !strcmp(L.apps[3].name, "Bravo") &&
          !strcmp(L.apps[4].name, "charlie"), "B3 then the rest, by name");
    clear_dir();

    for (int i = 0; i < 30; i++) {
        char stem[16];
        snprintf(stem, sizeof stem, "t%02d", i);
        write_app(stem, stem, "");
    }
    check(scan_apps(&L) == 30, "C1 thirty manifests, thirty tiles");
    clear_dir();

    folder_title = "Folder";
    snprintf(folder_list, sizeof folder_list, "%s/hidden_apps.list", dir);
    write_app("i", "Install", "pinned=yes\n");
    write_app("a", "Alpha", "");
    write_app("b", "Bravo", "");
    write_list("gone\n");
    check(scan_apps(&L) == 3 && !folder_hidden_any, "D1 a stem with no manifest hides nothing");
    write_list("gone\nb\n");
    check(scan_apps(&L) == 2 && folder_hidden_any, "D2 a stem with a manifest hides it");

    check(open_hide_dialog(&L, 0) && hide_dialog.button_count == 2 && hide_action[0] == HD_SHOW,
          "E1 pinned tile: SHOW ALL and CANCEL, no HIDE");
    modal_dialog_hide(&hide_dialog);
    check(open_hide_dialog(&L, 1) && hide_dialog.button_count == 3 && hide_action[0] == HD_HIDE,
          "E2 other tile: HIDE first");
    modal_dialog_hide(&hide_dialog);
    write_list("gone\n");
    scan_apps(&L);
    check(!open_hide_dialog(&L, 0), "E3 pinned tile and nothing hidden: no dialog");
    check(!hide_offers(&L, 0) && hide_offers(&L, 1) && !hide_offers(&L, -1),
          "E4 a hold is a tap where nothing is offered: pinned, or no tile");
    clear_dir();
    rmdir(dir);

    printf("launcher_folder_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
