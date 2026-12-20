/* wine_paths_test.c - the shared Wine Cellar path function and the helper argv the pages build. */
#include "../common/wine_paths.h"
#include "../common/priv_client.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char *seen;
static const char *home_ok(const char *n) { seen = n; return "/srv/w"; }
static const char *home_none(const char *n) { (void)n; return NULL; }
static const char *home_rel(const char *n) { (void)n; return "relative"; }

int main(void) {
    char b[64];
    wine_paths_set_lookup(home_ok);
    CHECK(wine_paths_home(b, sizeof b) && strcmp(b, "/srv/w") == 0);
    CHECK(seen && strcmp(seen, "wine") == 0);
    CHECK(wine_paths_apps(b, sizeof b) && strcmp(b, "/srv/w/apps") == 0);
    CHECK(wine_paths_drive_c(b, sizeof b) && strcmp(b, "/srv/w/.wine/drive_c") == 0);
    char tiny[8];
    CHECK(!wine_paths_apps(tiny, sizeof tiny) && tiny[0] == '\0');
    wine_paths_set_lookup(home_none);
    CHECK(!wine_paths_apps(b, sizeof b) && b[0] == '\0');
    wine_paths_set_lookup(home_rel);
    CHECK(!wine_paths_home(b, sizeof b));
    wine_paths_set_lookup(NULL);
    CHECK(!wine_paths_home(b, sizeof b) || b[0] == '/');   /* real getpwnam: absent on a host, or absolute */

    priv_client_set_helper_path("/x/priv");
    char *a[8];
    wine_paths_bottle_argv(a, "list", NULL, NULL);
    CHECK(!strcmp(a[0], "/x/priv") && !strcmp(a[1], "wine-bottle") && !strcmp(a[2], "list") && !a[3]);
    wine_paths_bottle_argv(a, "copy", "one", "two");
    CHECK(!strcmp(a[3], "one") && !strcmp(a[4], "two") && !a[5]);
    wine_paths_bottle_argv(a, "switch", "one", NULL);
    CHECK(!strcmp(a[3], "one") && !a[4]);
    wine_paths_add_argv(a, true, "/media/usb0/g.exe", "G");
    CHECK(!strcmp(a[1], "wine-add") && !strcmp(a[2], "add") && !strcmp(a[3], "--file-only") && !strcmp(a[4], "/media/usb0/g.exe") && !strcmp(a[5], "G") && !a[6]);
    wine_paths_add_argv(a, false, "/media/usb0/g.exe", "G");
    CHECK(!strcmp(a[3], "/media/usb0/g.exe") && !strcmp(a[4], "G") && !a[5]);
    printf(fails ? "wine_paths_test: %d FAILED\n" : "wine_paths_test: all passed\n", fails);
    return fails != 0;
}
