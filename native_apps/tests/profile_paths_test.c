/* profile_paths_test.c: the profile resolver (arca_user.h) against the list of profile-owned paths (profile_items.h).
 * No profile: every arca_p*_path is byte-identical to its account twin.  With a profile: each item sits under
 * <home>/profiles/<id>/.  Bad ids are refused.  A path missing in the profile reads from the account when that exists. */
#define ARCA_HOME_TEST_OVERRIDE 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "arca_user.h"
#include "profile_items.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static int eq(const char *a, const char *b) { return a && b && strcmp(a, b) == 0; }
static void touch(const char *path) { FILE *f = fopen(path, "w"); if (f) { fputs("x", f); fclose(f); } }

/* Which resolver family owns a home-relative item: split "data/x" or ".config/arca/launcher/y" into (dir, name). */
static const char *split(const char *rel, const char **dir_out)
{
    if (!strncmp(rel, "data/", 5)) { *dir_out = "data"; return rel + 5; }
    if (!strncmp(rel, ".config/arca/", 13)) { *dir_out = ".config/arca"; return rel + 13; }
    *dir_out = NULL; return NULL;
}
static const char *acct_path(const char *dir, const char *name) { return arca_user_path(dir, name); }
static const char *prof(const char *dir, const char *name)
{
    return !strcmp(dir, "data") ? arca_pdata_path(name) : arca_pconfig_path(name);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *root = "/tmp/profpaths";
    char cmd[700], home[300], want[600], pf[300];
    snprintf(cmd, sizeof cmd, "rm -rf %s && mkdir -p %s/home", root, root);
    if (system(cmd) != 0) return 2;
    snprintf(home, sizeof home, "%s/home", root);
    setenv("ARCA_TEST_HOME", home, 1);
    snprintf(pf, sizeof pf, "%s/active", root);
    setenv("ARCA_TEST_PROFILE_FILE", pf, 1);   /* a runtime file that does not exist yet */
    unsetenv("ARCA_PROFILE");

    /* the pure selection rule */
    CHECK(arca_profile_pick(NULL, NULL) == NULL);
    CHECK(arca_profile_pick("", "") == NULL);
    CHECK(eq(arca_profile_pick("p2", NULL), "p2"));
    CHECK(eq(arca_profile_pick(NULL, "p12\n"), "p12"));
    CHECK(eq(arca_profile_pick("p3", "p9\n"), "p3"));              /* env wins over the file */
    CHECK(arca_profile_pick("../x", "p1") == NULL);                          /* a bad env never falls through to the file */
    CHECK(arca_profile_pick(NULL, "p") == NULL);
    CHECK(arca_profile_pick(NULL, "p1234") == NULL);
    CHECK(arca_profile_pick(NULL, "q1") == NULL);
    CHECK(arca_profile_pick(NULL, "p1/../x") == NULL);
    CHECK(arca_profile_pick(NULL, "p1x") == NULL);
    CHECK(eq(arca_profile_pick(NULL, "p7 junk"), "p7"));

    /* zero profile: identical strings for every item */
    CHECK(arca_profile_id() == NULL);
    for (int i = 0; i < PROFILE_ITEM_COUNT; i++) {
        const char *dir, *name = split(PROFILE_ITEMS[i].rel, &dir);
        CHECK(name != NULL);
        if (!name) continue;
        char a[600];
        snprintf(a, sizeof a, "%s", acct_path(dir, name));
        CHECK(strcmp(prof(dir, name), a) == 0);
    }
    CHECK(strcmp(arca_plauncher_path("apps"), arca_launcher_path("apps")) == 0);
    CHECK(strcmp(arca_plauncher_path(""), arca_launcher_path("")) == 0);
    CHECK(strcmp(arca_pdata_path(""), arca_data_path("")) == 0);
    CHECK(strcmp(arca_pconfig_path(""), arca_config_path("")) == 0);

    /* a profile via the environment: every item under profiles/<id>/ (nothing exists there, nor in the account) */
    setenv("ARCA_PROFILE", "p4", 1);
    CHECK(eq(arca_profile_id(), "p4"));
    for (int i = 0; i < PROFILE_ITEM_COUNT; i++) {
        const char *dir, *name = split(PROFILE_ITEMS[i].rel, &dir);
        if (!name) continue;
        snprintf(want, sizeof want, "%s/profiles/p4/%s", home, PROFILE_ITEMS[i].rel);
        CHECK(strcmp(prof(dir, name), want) == 0);
    }
    snprintf(want, sizeof want, "%s/profiles/p4/.config/arca/launcher/apps", home);
    CHECK(strcmp(arca_plauncher_path("apps"), want) == 0);
    snprintf(want, sizeof want, "%s/profiles/p4", home);
    char out[300];
    CHECK(arca_profile_join(out, sizeof out, "p4", "") == 0 && strcmp(out, want) == 0);
    /* the account helpers do not move */
    snprintf(want, sizeof want, "%s/data/x", home);
    CHECK(strcmp(arca_data_path("x"), want) == 0);

    /* bad ids: no profile, account paths */
    const char *bad[] = { "../x", "p", "p1234", "q1", "p1/..", "" };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        setenv("ARCA_PROFILE", bad[i], 1);
        CHECK(arca_profile_id() == NULL || bad[i][0] == '\0');
        snprintf(want, sizeof want, "%s/data/x", home);
        CHECK(strcmp(arca_pdata_path("x"), want) == 0);
        CHECK(!arca_profile_valid(bad[i]));
        CHECK(arca_profile_join(out, sizeof out, bad[i], "data/x") == 0 && strcmp(out, want) == 0);
    }

    /* read fallback: the profile has no such file, the account has */
    setenv("ARCA_PROFILE", "p4", 1);
    snprintf(cmd, sizeof cmd, "mkdir -p %s/data", home);
    if (system(cmd) != 0) return 2;
    snprintf(want, sizeof want, "%s/data/old.conf", home);
    touch(want);
    CHECK(strcmp(arca_pdata_path("old.conf"), want) == 0);
    snprintf(want, sizeof want, "%s/profiles/p4/data/new.conf", home);
    CHECK(strcmp(arca_pdata_path("new.conf"), want) == 0);              /* absent in both: a write goes to the profile */
    snprintf(cmd, sizeof cmd, "mkdir -p %s/profiles/p4/data", home);
    if (system(cmd) != 0) return 2;
    touch(want);
    snprintf(want, sizeof want, "%s/profiles/p4/data/old.conf", home);
    touch(want);
    CHECK(strcmp(arca_pdata_path("old.conf"), want) == 0);              /* once the profile has it, the profile wins */

    /* the runtime file selects when the env does not */
    unsetenv("ARCA_PROFILE");
    FILE *f = fopen(pf, "w"); fputs("p2\n", f); fclose(f);
    CHECK(arca_profile_id() && eq(arca_profile_id(), "p2"));

    if (fails) { printf("profile_paths_test: %d FAILED\n", fails); return 1; }
    printf("profile_paths_test: OK\n");
    return 0;
}
