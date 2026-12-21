/* profiles_logic_test.c - which authorization a profile edit needs, and which add or delete is refused unasked. */
#include "../control_panel/profiles_logic.h"
#include "../common/profiles.h"
#include <stdio.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

int main(void) {
    CHECK(profiles_edit_auth(PROF_EDIT_NAME, true) == PROF_AUTH_NONE, "P1 own name is free");
    CHECK(profiles_edit_auth(PROF_EDIT_AVATAR, true) == PROF_AUTH_NONE, "P2 own avatar is free");
    CHECK(profiles_edit_auth(PROF_EDIT_NAME, false) == PROF_AUTH_PARENT, "P3 another's name needs the parent");
    CHECK(profiles_edit_auth(PROF_EDIT_AVATAR, false) == PROF_AUTH_PARENT, "P4 another's avatar needs the parent");
    CHECK(profiles_edit_auth(PROF_EDIT_KIND, true) == PROF_AUTH_PARENT, "P5 own kind needs the parent");
    CHECK(profiles_edit_auth(PROF_EDIT_KIND, false) == PROF_AUTH_PARENT, "P6 another's kind needs the parent");
    CHECK(profiles_add_auth() == PROF_AUTH_ROOT, "P7 add needs root");
    CHECK(profiles_delete_auth() == PROF_AUTH_ROOT, "P8 delete needs root");
    CHECK(profiles_delete_check(3, "p2", "p1") == 0, "P9 another of several may be deleted");
    CHECK(profiles_delete_check(3, "p1", "p1") == PROFILES_E_ACTIVE, "P10 the active one is refused");
    CHECK(profiles_delete_check(1, "p1", "p2") == PROFILES_E_LAST, "P11 the last one is refused");
    CHECK(profiles_delete_check(1, "p1", "p1") == PROFILES_E_ACTIVE, "P12 active and last: active is judged first");
    CHECK(profiles_delete_check(2, "p2", NULL) == 0, "P13 no active profile: nothing is protected as active");
    CHECK(profiles_delete_check(2, NULL, "p1") == PROFILES_E_NOT_FOUND, "P14 no target is not found");
    CHECK(profiles_add_check(1) == 0 && profiles_add_check(0) == 0, "P15 add is open below the maximum");
    CHECK(profiles_add_check(PROFILES_MAX - 1) == 0, "P16 the last free slot is open");
    CHECK(profiles_add_check(PROFILES_MAX) == PROFILES_E_FULL, "P17 a full registry refuses");
    CHECK(profiles_admin_ops_enabled(true) && !profiles_admin_ops_enabled(false), "P18 add and delete need a root password to exist");
    if (fails) { printf("%d failure(s)\n", fails); return 1; }
    printf("profiles_logic_test: all passed\n");
    return 0;
}
