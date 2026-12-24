/* Host test for kms_probe.c against a fake sysfs tree in a temporary directory.
 * cd native_apps && gcc -Wall -Wextra -I common -o build/kms_probe_test \
 *     tests/kms_probe_test.c common/kms_probe.c && ./build/kms_probe_test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "kms_probe.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static char root[256];

static void put(const char *rel, const char *text) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", root, rel);
    FILE *f = fopen(path, "w");
    if (!f) {
        printf("cannot write %s\n", path);
        exit(2);
    }
    fputs(text, f);
    fclose(f);
}

static void dir(const char *rel) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", root, rel);
    mkdir(path, 0755);
}

static void conn_dir(const char *name, const char *status) {
    char rel[256];
    snprintf(rel, sizeof rel, "sys/class/drm/%s", name);
    dir(rel);
    if (status) {
        snprintf(rel, sizeof rel, "sys/class/drm/%s/status", name);
        put(rel, status);
    }
}

static int fit_is(int sw, int sh, int mw, int mh, int fill, int ex, int ey, int ew, int eh) {
    int x, y, w, h;
    kms_fit_rect(sw, sh, mw, mh, fill, &x, &y, &w, &h);
    return x == ex && y == ey && w == ew && h == eh;
}

int main(void) {
    char card[64], conn[512], want_conn[512];
    snprintf(root, sizeof root, "/tmp/kms_probe_test.XXXXXX");
    if (!mkdtemp(root)) {
        printf("mkdtemp failed\n");
        return 2;
    }

    /* A: no drm class, then a class with only the render card: fbdev path */
    CHECK(kms_probe(root, NULL, card, sizeof card, conn, sizeof conn) == -1);
    dir("sys"); dir("sys/class"); dir("sys/class/drm");
    conn_dir("card0", NULL);
    conn_dir("renderD128", NULL);
    put("sys/class/drm/version", "drm 1.1.0\n");
    CHECK(kms_probe(root, NULL, card, sizeof card, conn, sizeof conn) == -1);
    { KmsConn c[4]; CHECK(kms_connectors_read(root, c, 4) == 0); }

    /* B: two connectors, neither connected: the first by name */
    conn_dir("card1-HDMI-A-2", "disconnected\n");
    conn_dir("card1-HDMI-A-1", "disconnected\n");
    conn_dir("card1-Writeback-1", "unknown\n");
    CHECK(kms_probe(root, NULL, card, sizeof card, conn, sizeof conn) == 0);
    CHECK(strcmp(card, "/dev/dri/card1") == 0);
    snprintf(want_conn, sizeof want_conn, "%s/sys/class/drm/card1-HDMI-A-1", root);
    CHECK(strcmp(conn, want_conn) == 0);

    /* C: only the second connected: it wins over name order */
    put("sys/class/drm/card1-HDMI-A-2/status", "connected\n");
    CHECK(kms_probe(root, "auto", card, sizeof card, conn, sizeof conn) == 0);
    snprintf(want_conn, sizeof want_conn, "%s/sys/class/drm/card1-HDMI-A-2", root);
    CHECK(strcmp(conn, want_conn) == 0);
    CHECK(kms_probe(root, "", card, sizeof card, conn, sizeof conn) == 0 && strcmp(conn, want_conn) == 0);

    /* D: both connected: the first by name, unless one is wanted */
    put("sys/class/drm/card1-HDMI-A-1/status", "connected\n");
    CHECK(kms_probe(root, NULL, card, sizeof card, conn, sizeof conn) == 0);
    snprintf(want_conn, sizeof want_conn, "%s/sys/class/drm/card1-HDMI-A-1", root);
    CHECK(strcmp(conn, want_conn) == 0);
    CHECK(kms_probe(root, "HDMI-A-2", card, sizeof card, conn, sizeof conn) == 0);
    snprintf(want_conn, sizeof want_conn, "%s/sys/class/drm/card1-HDMI-A-2", root);
    CHECK(strcmp(conn, want_conn) == 0);

    /* E: a wanted connector that is not connected, or does not exist: the auto pick */
    put("sys/class/drm/card1-HDMI-A-2/status", "disconnected\n");
    CHECK(kms_probe(root, "HDMI-A-2", card, sizeof card, conn, sizeof conn) == 0);
    snprintf(want_conn, sizeof want_conn, "%s/sys/class/drm/card1-HDMI-A-1", root);
    CHECK(strcmp(conn, want_conn) == 0);
    CHECK(kms_probe(root, "HDMI-A-9", card, sizeof card, conn, sizeof conn) == 0 && strcmp(conn, want_conn) == 0);
    CHECK(kms_probe(root, "card1-HDMI-A-2", card, sizeof card, conn, sizeof conn) == 0 && strcmp(conn, want_conn) == 0);

    /* F: connectors list: HDMI only, sorted, with their status */
    {
        KmsConn c[4];
        CHECK(kms_connectors_read(root, c, 4) == 2);
        CHECK(strcmp(c[0].name, "HDMI-A-1") == 0 && c[0].connected == 1);
        CHECK(strcmp(c[1].name, "HDMI-A-2") == 0 && c[1].connected == 0);
        CHECK(kms_connectors_read(root, c, 1) == 1 && strcmp(c[0].name, "HDMI-A-1") == 0);
    }

    /* G: short output buffers fail instead of truncating */
    CHECK(kms_probe(root, NULL, card, 8, conn, sizeof conn) == -1);
    CHECK(kms_probe(root, NULL, card, sizeof card, conn, 12) == -1);

    /* H: modes: file order, repeats and suffixed entries dropped */
    snprintf(want_conn, sizeof want_conn, "%s/sys/class/drm/card1-HDMI-A-1", root);
    {
        KmsSize m[KMS_MODES_MAX];
        CHECK(kms_modes_read(want_conn, m, KMS_MODES_MAX) == 0);
        put("sys/class/drm/card1-HDMI-A-1/modes",
            "1920x1080\n1920x1080\n1920x1080i\n1280x720\n720x576i\n1024x768\n1280x720\n640x480\n");
        CHECK(kms_modes_read(want_conn, m, KMS_MODES_MAX) == 4);
        CHECK(m[0].w == 1920 && m[0].h == 1080);
        CHECK(m[1].w == 1280 && m[1].h == 720);
        CHECK(m[2].w == 1024 && m[2].h == 768);
        CHECK(m[3].w == 640 && m[3].h == 480);
        CHECK(kms_modes_read(want_conn, m, 2) == 2 && m[1].w == 1280);
    }

    /* I: setting text */
    {
        KmsSize s = { -1, -1 };
        CHECK(kms_mode_parse("auto", &s) == 0 && s.w == 0 && s.h == 0);
        CHECK(kms_mode_parse("1280x720", &s) == 0 && s.w == 1280 && s.h == 720);
        CHECK(kms_mode_parse("640x480", &s) == 0 && s.w == 640 && s.h == 480);
        CHECK(kms_mode_parse("", &s) == -1);
        CHECK(kms_mode_parse(NULL, &s) == -1);
        CHECK(kms_mode_parse("Auto", &s) == -1);
        CHECK(kms_mode_parse("1920x1080i", &s) == -1);
        CHECK(kms_mode_parse("1920X1080", &s) == -1);
        CHECK(kms_mode_parse("0x480", &s) == -1);
        CHECK(kms_mode_parse("640x0", &s) == -1);
        CHECK(kms_mode_parse("-640x480", &s) == -1);
        CHECK(kms_mode_parse("640x", &s) == -1);
        CHECK(kms_mode_parse("x480", &s) == -1);
        CHECK(kms_mode_parse(" 640x480", &s) == -1);
        CHECK(kms_mode_parse("640x480 ", &s) == -1);
        CHECK(kms_mode_parse("99999999999x480", &s) == -1);
    }

    /* J: plane rect */
    CHECK(fit_is(800, 480, 1920, 1080, 0, 60, 0, 1800, 1080));
    CHECK(fit_is(800, 480, 1920, 1080, 1, 0, 0, 1920, 1080));
    CHECK(fit_is(640, 480, 1920, 1080, 0, 240, 0, 1440, 1080));
    CHECK(fit_is(1920, 480, 1920, 1080, 0, 0, 300, 1920, 480));
    CHECK(fit_is(1920, 1080, 1920, 1080, 0, 0, 0, 1920, 1080));
    CHECK(fit_is(800, 480, 1024, 768, 0, 0, 76, 1024, 614));
    CHECK(fit_is(1024, 768, 1920, 1080, 0, 240, 0, 1440, 1080));
    {
        int x, y, w, h;
        kms_fit_rect(801, 479, 1366, 768, 0, &x, &y, &w, &h);
        CHECK(x % 2 == 0 && y % 2 == 0 && w % 2 == 0 && h % 2 == 0);
        CHECK(x + w <= 1366 && y + h <= 768 && h == 768);
    }
    CHECK(fit_is(0, 480, 1920, 1080, 0, 0, 0, 1920, 1080));

    CHECK(kms_fbdev_emulated("vc4drmfb") == 1);
    CHECK(kms_fbdev_emulated("simpledrmdrmfb") == 1);
    CHECK(kms_fbdev_emulated("omapfb") == 0);
    CHECK(kms_fbdev_emulated("BCM2708 FB") == 0);
    CHECK(kms_fbdev_emulated("simple") == 0);
    CHECK(kms_fbdev_emulated("drmfb") == 0);
    CHECK(kms_fbdev_emulated("") == 0);
    CHECK(kms_fbdev_emulated(NULL) == 0);
    CHECK(kms_resume_action(1, 1, 1, 0) == KMS_RESUME_NOW);
    CHECK(kms_resume_action(1, 1, 1, 1) == KMS_RESUME_DEFER);
    CHECK(kms_resume_action(0, 1, 1, 0) == KMS_RESUME_SKIP);
    CHECK(kms_resume_action(1, 0, 1, 0) == KMS_RESUME_SKIP);
    CHECK(kms_resume_action(1, 1, 0, 0) == KMS_RESUME_SKIP);
    CHECK(kms_resume_action(0, 0, 0, 1) == KMS_RESUME_SKIP);

    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    if (system(cmd) != 0) {
        printf("cleanup of %s failed\n", root);
    }
    printf("kms_probe_test: %d of %d check(s) failed\n", fails, checks);
    return fails != 0;
}
