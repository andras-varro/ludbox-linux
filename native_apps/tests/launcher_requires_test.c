/* Host regression for app_launcher's `requires=` manifest key, which hides an app on a unit
 * with no touchscreen.  Same technique as launcher_args_test.c: the launcher's translation
 * unit is included with main renamed.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I. -Dmain=app_launcher_main_unused \
 *       -o build/launcher_requires_test tests/launcher_requires_test.c <the launcher_args_test objects> \
 *       -lm && ./build/launcher_requires_test
 *
 *   A  app_manifest_load() reads requires=touch into the entry, and a manifest without the key
 *      (every shipped app but one) does not need touch
 *   B  app_usable(): a touch-only app is usable only where there is a touchscreen
 *   C  a requires value other than touch does not hide the app
 */
#include <stdio.h>

#include "app_launcher/app_launcher.c"
#undef main

static int fails;
static int checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        fails++;
        printf("FAIL %s\n", what);
    }
}

static int manifest(const char *extra, AppManifest *app)
{
    const char *path = "launcher_requires_test.app";
    FILE *f = fopen(path, "w");
    if (!f) {
        return -1;
    }
    fprintf(f, "name=Probe\nexec=/bin/sh\nicon=\nargs=fb,touch\n%s", extra);
    fclose(f);
    int rc = app_manifest_load(path, app);
    remove(path);
    return rc;
}

int main(void)
{
    AppManifest a;

    check(manifest("requires=touch\n", &a) == 0 && a.needs_touch, "A1 requires=touch is read");
    check(manifest("", &a) == 0 && !a.needs_touch, "A2 no key, no requirement");
    check(manifest("requires=\n", &a) == 0 && !a.needs_touch, "A3 empty value, no requirement");
    check(manifest("requires=touch\n", &a) == 0 && a.args == ARG_FB_TOUCH, "A4 args unaffected");

    AppManifest need = { .needs_touch = true }, free_app = { .needs_touch = false };
    check(app_usable(&need, true), "B1 touch app with a touchscreen");
    check(!app_usable(&need, false), "B2 touch app without a touchscreen is hidden");
    check(app_usable(&free_app, false), "B3 other apps stay");
    check(app_usable(&free_app, true), "B4 other apps stay with touch");

    check(manifest("requires=keyboard\n", &a) == 0 && !a.needs_touch, "C1 other requirement is not touch");

    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
