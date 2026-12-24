/* profile_pick_test.c: the launcher's picker decision (common/profile_pick.h): who is asked, who is activated silently,
 * who goes straight home; the picker's focus movement; and the runtime file's writer. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "profile_pick.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void mkreg(ProfileRegistry *r, int n)
{
    memset(r, 0, sizeof *r);
    r->next_id = n + 1;
    r->count = n;
    for (int i = 0; i < n; i++) {
        snprintf(r->p[i].id, sizeof r->p[i].id, "p%d", i + 1);
        snprintf(r->p[i].name, sizeof r->p[i].name, i == 0 ? "Grown" : i == 1 ? "Kid" : "Guest%d", i);
        r->p[i].avatar = i + 1;
    }
}

int main(void)
{
    ProfileRegistry r;
    const char *aid = NULL;

    /* no registry, or an empty one */
    CHECK(profile_pick_decide(NULL, NULL, NULL, &aid) == PROFILE_PICK_NONE);
    CHECK(profile_pick_decide(NULL, "p1", "p1\n", &aid) == PROFILE_PICK_NONE);
    mkreg(&r, 0);
    CHECK(profile_pick_decide(&r, NULL, NULL, &aid) == PROFILE_PICK_NONE);

    /* one profile: activated silently unless already active */
    mkreg(&r, 1);
    CHECK(profile_pick_decide(&r, NULL, NULL, &aid) == PROFILE_PICK_AUTO && aid && strcmp(aid, "p1") == 0);
    CHECK(profile_pick_decide(&r, "p1", NULL, &aid) == PROFILE_PICK_NONE && aid == NULL);
    CHECK(profile_pick_decide(&r, NULL, "p1\n", &aid) == PROFILE_PICK_NONE);
    CHECK(profile_pick_decide(&r, NULL, "p7\n", &aid) == PROFILE_PICK_AUTO);   /* stale id */

    /* two and more: the picker unless the selection is valid and in the registry */
    mkreg(&r, 2);
    CHECK(profile_pick_decide(&r, NULL, NULL, &aid) == PROFILE_PICK_SHOW && aid == NULL);
    CHECK(profile_pick_decide(&r, "", "", &aid) == PROFILE_PICK_SHOW);
    CHECK(profile_pick_decide(&r, "p2", NULL, &aid) == PROFILE_PICK_NONE);
    CHECK(profile_pick_decide(&r, NULL, "p2\n", &aid) == PROFILE_PICK_NONE);
    CHECK(profile_pick_decide(&r, "p1", "p2\n", &aid) == PROFILE_PICK_NONE);       /* env wins */
    CHECK(profile_pick_decide(&r, NULL, "p3\n", &aid) == PROFILE_PICK_SHOW);       /* stale: deleted profile */
    CHECK(profile_pick_decide(&r, "p9", "p2\n", &aid) == PROFILE_PICK_SHOW);       /* bad env never falls through */
    CHECK(profile_pick_decide(&r, "../x", NULL, &aid) == PROFILE_PICK_SHOW);
    CHECK(profile_pick_decide(&r, NULL, "garbage", &aid) == PROFILE_PICK_SHOW);
    mkreg(&r, PROFILES_MAX);
    CHECK(profile_pick_decide(&r, NULL, "p12", &aid) == PROFILE_PICK_NONE);
    CHECK(profile_pick_decide(&r, NULL, "p13", &aid) == PROFILE_PICK_SHOW);

    CHECK(!profile_pick_switch_offered(NULL));
    mkreg(&r, 1); CHECK(!profile_pick_switch_offered(&r));
    mkreg(&r, 2); CHECK(profile_pick_switch_offered(&r));

    /* a lone profile that has a PIN is asked for it, not activated silently; one without keeps the silent path */
    CHECK(profile_pick_auto_asks(PROFILE_PICK_AUTO, "1234$hash") == 1);
    CHECK(profile_pick_auto_asks(PROFILE_PICK_AUTO, "") == 0);
    CHECK(profile_pick_auto_asks(PROFILE_PICK_AUTO, NULL) == 0);
    CHECK(profile_pick_auto_asks(PROFILE_PICK_SHOW, "x") == 0);
    CHECK(profile_pick_auto_asks(PROFILE_PICK_NONE, "x") == 0);

    /* Enter on a hidden ring acts on nothing; on a shown ring it acts on the selected tile */
    ProfilePickFocus f = { 0, 0 };
    mkreg(&r, 6);
    CHECK(profile_pick_enter(&f, r.count) == -1);
    f.shown = 1; f.sel = 0;
    CHECK(profile_pick_enter(&f, r.count) == 0);


    /* the runtime file */
    const char *path = "/tmp/profile_pick_test.active";
    unlink(path);
    CHECK(profile_runtime_write(path, "p2") == 0);
    char line[16] = "";
    FILE *fp = fopen(path, "r");
    CHECK(fp && fgets(line, sizeof line, fp)); if (fp) fclose(fp);
    CHECK(strcmp(line, "p2\n") == 0);
    struct stat st;
    CHECK(stat(path, &st) == 0 && (st.st_mode & 0777) == 0644);
    CHECK(profile_runtime_write(path, "p3") == 0);
    fp = fopen(path, "r"); line[0] = 0; if (fp) { if (!fgets(line, sizeof line, fp)) line[0] = 0; fclose(fp); }
    CHECK(strcmp(line, "p3\n") == 0);
    CHECK(arca_profile_pick(NULL, line) && strcmp(arca_profile_pick(NULL, line), "p3") == 0);
    CHECK(profile_runtime_write(path, "../etc") != 0);
    CHECK(profile_runtime_write(path, "p3x") != 0);
    CHECK(profile_runtime_write("/nonexistent-dir/x", "p1") != 0);
    CHECK(profile_runtime_write(path, NULL) == 0 && access(path, F_OK) != 0);
    CHECK(profile_runtime_write(path, NULL) == 0);                  /* already gone is fine */

    {   /* a launcher that started with no registry restarts once one appears (the first ADD) */
        ProfileRegistry r0 = { 0 }, r1 = { 0 }, r2 = { 0 };
        r1.count = 1; r2.count = 2;
        CHECK(profile_pick_restart_needed(0, &r1) == 1);
        CHECK(profile_pick_restart_needed(0, &r2) == 1);
        CHECK(profile_pick_restart_needed(0, &r0) == 0);   /* a registry with nobody in it is still none */
        CHECK(profile_pick_restart_needed(0, NULL) == 0);
        CHECK(profile_pick_restart_needed(1, &r2) == 0);   /* one that had it never restarts here */
    }
    if (fails) { printf("profile_pick_test: %d FAILED\n", fails); return 1; }
    printf("profile_pick_test: all passed\n");
    return 0;
}
