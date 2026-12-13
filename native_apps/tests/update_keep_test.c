/* Host test for the launcher's Keep decision (common/update_trial.c):
 *   cd native_apps && gcc -Wall -Wextra -I. -o build/update_keep_test \
 *       tests/update_keep_test.c common/update_trial.c && ./build/update_keep_test
 *
 *   A  status text -> is a boot-loader replacement pending?
 *   B  pending + the dialog's answer -> the command (or none: abort)
 *   C  keep's exit code -> reboot / reboot with a warning / error
 */
#include "common/update_trial.h"
#include <stdio.h>
#include <string.h>

static int fails, total;
#define CHECK(c) do { total++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(void) {
    /* A */
    CHECK(update_keep_bootloader_pending("state=idle\ntrial=trial-passed\nbootloader=pending\n"));
    CHECK(update_keep_bootloader_pending("bootloader=pending"));
    CHECK(update_keep_bootloader_pending("trial=trial-passed\r\nbootloader=pending\r\n"));
    CHECK(!update_keep_bootloader_pending("state=idle\ntrial=trial-passed\n"));
    CHECK(!update_keep_bootloader_pending("bootloader=written\n"));
    CHECK(!update_keep_bootloader_pending("xbootloader=pending\n"));
    CHECK(!update_keep_bootloader_pending("bootloader=pending2\n"));
    CHECK(!update_keep_bootloader_pending(""));
    CHECK(!update_keep_bootloader_pending(NULL));

    /* B */
    CHECK(strcmp(update_keep_command(false, BLC_YES), "/usr/sbin/arca-update keep") == 0);
    CHECK(strcmp(update_keep_command(false, BLC_NO), "/usr/sbin/arca-update keep") == 0);
    CHECK(strcmp(update_keep_command(false, BLC_CANCEL), "/usr/sbin/arca-update keep") == 0);
    CHECK(strcmp(update_keep_command(true, BLC_YES), "/usr/sbin/arca-update keep --bootloader=yes") == 0);
    CHECK(strcmp(update_keep_command(true, BLC_NO), "/usr/sbin/arca-update keep --bootloader=no") == 0);
    CHECK(update_keep_command(true, BLC_CANCEL) == NULL);

    /* C */
    CHECK(update_keep_outcome(0) == KEEP_REBOOT);
    CHECK(update_keep_outcome(12) == KEEP_REBOOT_WARN);
    CHECK(update_keep_outcome(1) == KEEP_FAILED);
    CHECK(update_keep_outcome(2) == KEEP_FAILED);
    CHECK(update_keep_outcome(-1) == KEEP_FAILED);
    CHECK(update_keep_outcome(127) == KEEP_FAILED);

    printf("%d checks, %d failed\n", total, fails);
    return fails ? 1 : 0;
}
