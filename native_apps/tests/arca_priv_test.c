/* arca_priv_test.c — the setuid helper's whole whitelist: every accepted form and the refusals. */
#include "arca_priv_verbs.h"
#include <stdio.h>
#include <string.h>

static int fails = 0, passes = 0;
#define CHECK(c, msg) do { if (c) passes++; else { fails++; printf("FAIL: %s\n", msg); } } while (0)

static int run(PrivPlan *p, int n, const char *a1, const char *a2, const char *a3) {
    char *av[5] = { "arca_priv", (char *)a1, (char *)a2, (char *)a3, NULL };
    return priv_plan(n, av, p);
}

static void refused(int n, const char *a1, const char *a2, const char *a3, const char *msg) {
    PrivPlan p;
    int rc = run(&p, n, a1, a2, a3);
    CHECK(rc == -1 && p.kind == PRIV_REFUSE && p.argv[0] == NULL, msg);
}

int main(void) {
    PrivPlan p;
    CHECK(run(&p, 2, "console-graphics", NULL, NULL) == 0 && p.kind == PRIV_CONSOLE_GRAPHICS, "console-graphics");
    CHECK(run(&p, 3, "launch", "control_panel", NULL) == 0 && p.kind == PRIV_LAUNCH &&
          strcmp(p.argv[0], "/opt/games/control_panel") == 0 && p.argv[1] == NULL, "launch control_panel");
    CHECK(run(&p, 3, "launch", "w-notepad-0a1b2c3d", NULL) == 0 &&
          strcmp(p.path, "/home/root/winlab/root/ludbox/apps/w-notepad-0a1b2c3d.sh") == 0, "launch wine entry");
    CHECK(run(&p, 3, "launch", "install", NULL) == 0, "launch wine install tile");
    CHECK(run(&p, 3, "power", "off", NULL) == 0 && strcmp(p.argv[0], "/sbin/poweroff") == 0, "power off");
    CHECK(run(&p, 3, "power", "reboot", NULL) == 0 && strcmp(p.argv[0], "/sbin/reboot") == 0, "power reboot");
    CHECK(run(&p, 3, "update", "status", NULL) == 0 && strcmp(p.argv[1], "status") == 0 && !p.argv[2], "update status");
    CHECK(run(&p, 3, "update", "keep", NULL) == 0 && strcmp(p.argv[1], "keep") == 0 && !p.argv[2], "update keep");
    CHECK(run(&p, 4, "update", "keep", "--bootloader=no") == 0 &&
          strcmp(p.argv[2], "--bootloader=no") == 0 && !p.argv[3], "update keep bootloader");

    refused(1, NULL, NULL, NULL, "no verb");
    refused(2, "sh", NULL, NULL, "unknown verb");
    refused(2, "launch", NULL, NULL, "launch without stem");
    refused(4, "launch", "control_panel", "x", "launch extra arg");
    refused(3, "launch", "snake", NULL, "launch of a non-root app");
    refused(3, "launch", "../../bin/sh", NULL, "launch path traversal");
    refused(3, "launch", "w-a;reboot", NULL, "launch shell metacharacter");
    refused(3, "launch", "w-a b", NULL, "launch space");
    refused(3, "launch", "w-", NULL, "launch bare wine prefix");
    refused(3, "launch", "-control_panel", NULL, "launch leading dash");
    refused(3, "launch", "w-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", NULL, "launch stem too long");
    refused(3, "launch", "", NULL, "launch empty stem");
    refused(3, "power", "halt", NULL, "power unknown");
    refused(4, "power", "off", "now", "power extra arg");
    refused(4, "update", "status", "x", "update status extra arg");
    refused(4, "update", "keep", "--bootloader=maybe", "update keep bad bootloader");
    refused(3, "update", "install", NULL, "update verb outside phase");
    refused(3, "Launch", "control_panel", NULL, "verb case");

    printf("arca_priv_test: %d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
