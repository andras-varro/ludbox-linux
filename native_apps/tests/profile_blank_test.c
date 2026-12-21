/* profile_blank_test.c: the screen blank delay follows the active profile (profile_blank.h).
 *   cd native_apps && gcc -Wall -Wextra -I common -o build/profile_blank_test tests/profile_blank_test.c common/config.c && ./build/profile_blank_test
 * Two profiles hold different delays and each reads its own; a profile that never saved one reads the account's;
 * with no profile the account's value is the only one. */
#define ARCA_HOME_TEST_OVERRIDE 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "profile_blank.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void select_profile(const char *root, const char *id) {
    char pf[300];
    snprintf(pf, sizeof pf, "%s/active", root);
    FILE *f = fopen(pf, "w");
    if (f) { fputs(id, f); fclose(f); }
    setenv("ARCA_TEST_PROFILE_FILE", pf, 1);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *root = "/tmp/profblank";
    char cmd[400], home[300], acct[400];
    snprintf(cmd, sizeof cmd, "rm -rf %s && mkdir -p %s/home/.config/arca %s/home/profiles/p1 %s/home/profiles/p2", root, root, root, root);
    if (system(cmd) != 0) return 2;
    snprintf(home, sizeof home, "%s/home", root);
    setenv("ARCA_TEST_HOME", home, 1);
    unsetenv("ARCA_PROFILE");
    snprintf(acct, sizeof acct, "%s/.config/arca/arca_config.conf", home);

    Config a;
    config_init_path(&a, acct);
    config_set_int(&a, "blank_minutes", 7);
    CHECK(config_save(&a) == 0);
    config_load(&a);

    select_profile(root, "");                     /* no profile */
    CHECK(profile_blank_minutes(&a) == 7);
    CHECK(profile_blank_save(3) == -1);           /* nothing to save for: the caller writes the account */

    select_profile(root, "p1");
    CHECK(profile_blank_minutes(&a) == 7);        /* never saved: the account's */
    CHECK(profile_blank_save(2) == 0);
    select_profile(root, "p2");
    CHECK(profile_blank_minutes(&a) == 7);        /* p1's choice does not reach p2 */
    CHECK(profile_blank_save(0) == 0);
    CHECK(profile_blank_minutes(&a) == 0);        /* 0 = never is a value, not "unset" */
    select_profile(root, "p1");
    CHECK(profile_blank_minutes(&a) == 2);

    profile_blank_forget();
    CHECK(profile_blank_minutes(&a) == 7);
    select_profile(root, "p2");
    CHECK(profile_blank_minutes(&a) == 0);

    select_profile(root, "");
    CHECK(profile_blank_minutes(&a) == 7);        /* the account file was never touched */
    printf(fails ? "profile_blank_test: %d FAILED\n" : "profile_blank_test: PASS\n", fails);
    return fails ? 1 : 0;
}
