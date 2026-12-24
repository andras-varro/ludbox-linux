/* profiles_logic_test.c - which authorization a profile edit needs, and which add or delete is refused unasked. */
#include "../control_panel/profiles_logic.h"
#include "../common/profiles.h"
#include "../common/ppm.h"
#include <stdlib.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

int main(void) {
    CHECK(profiles_edit_auth(PROF_EDIT_NAME, true) == PROF_AUTH_NONE, "P1 own name is free");
    CHECK(profiles_edit_auth(PROF_EDIT_AVATAR, true) == PROF_AUTH_NONE, "P2 own avatar is free");
    CHECK(profiles_edit_auth(PROF_EDIT_NAME, false) == PROF_AUTH_PARENT, "P3 another's name needs the parent");
    CHECK(profiles_edit_auth(PROF_EDIT_AVATAR, false) == PROF_AUTH_PARENT, "P4 another's avatar needs the parent");
    CHECK(profiles_edit_auth(PROF_EDIT_KIND, true) == PROF_AUTH_PARENT, "P5 own kind needs the parent");
    CHECK(profiles_edit_auth(PROF_EDIT_KIND, false) == PROF_AUTH_PARENT, "P6 another's kind needs the parent");
    CHECK(profiles_edit_auth(PROF_EDIT_LOCK, true) == PROF_AUTH_NONE, "P6a own lock delay is free");
    CHECK(profiles_edit_auth(PROF_EDIT_LOCK, false) == PROF_AUTH_PARENT, "P6b another's lock delay needs the parent");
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
    CHECK(profiles_resolve_auth(PROF_AUTH_PARENT, true, true) == PROF_AUTH_PARENT_PIN, "P19 a parent PIN set: ask it");
    CHECK(profiles_resolve_auth(PROF_AUTH_PARENT, true, false) == PROF_AUTH_PARENT_PIN, "P20 PIN set, nobody restricted: still the PIN");
    CHECK(profiles_resolve_auth(PROF_AUTH_PARENT, false, true) == PROF_AUTH_ROOT, "P21 no PIN, a restricted profile: root");
    CHECK(profiles_resolve_auth(PROF_AUTH_PARENT, false, false) == PROF_AUTH_NONE, "P22 no PIN, nobody restricted: free");
    for (int pin = 0; pin < 2; pin++)
        for (int res = 0; res < 2; res++) {
            CHECK(profiles_resolve_auth(PROF_AUTH_ROOT, pin, res) == PROF_AUTH_ROOT, "P23 root passes through");
            CHECK(profiles_resolve_auth(PROF_AUTH_NONE, pin, res) == PROF_AUTH_NONE, "P24 none passes through");
            CHECK(profiles_resolve_auth(PROF_AUTH_PARENT_PIN, pin, res) == PROF_AUTH_PARENT_PIN, "P25 a resolved value stays");
            for (int rs = 0; rs < 2; rs++)
                CHECK(profiles_parent_auth(pin, rs, res) == profiles_resolve_auth(PROF_AUTH_PARENT, pin, res), "P26 the two agree");
        }
    CHECK(profiles_parent_pin_change_auth(false) == PROF_AUTH_ROOT, "P27 first parent PIN needs root");
    CHECK(profiles_parent_pin_change_auth(true) == PROF_AUTH_PARENT_PIN, "P28 changing it asks the old PIN");
    CHECK(profiles_parent_pin_reset_auth() == PROF_AUTH_ROOT, "P29 reset needs root");
    CHECK(profiles_own_pin_auth(false) == PROF_AUTH_NONE, "P30 a first own PIN is free");
    CHECK(profiles_own_pin_auth(true) == PROF_AUTH_PROFILE_PIN, "P31 changing an own PIN asks the current one");
    CHECK(profiles_pin_edit_auth(true, false) == PROF_AUTH_NONE, "P32 own first PIN is free");
    CHECK(profiles_pin_edit_auth(true, true) == PROF_AUTH_PROFILE_PIN, "P33 own change asks the current PIN");
    CHECK(profiles_pin_edit_auth(false, false) == PROF_AUTH_PARENT && profiles_pin_edit_auth(false, true) == PROF_AUTH_PARENT,
          "P34 another's PIN is the parent's");
    {
        ProfileRegistry r = { .count = 4 };
        snprintf(r.p[0].name, sizeof r.p[0].name, "ANNA"); r.p[0].kind = PROFILE_NORMAL;
        snprintf(r.p[1].name, sizeof r.p[1].name, "BEN");  r.p[1].kind = PROFILE_RESTRICTED;
        snprintf(r.p[2].name, sizeof r.p[2].name, "CARLA"); r.p[2].kind = PROFILE_NORMAL;
        snprintf(r.p[3].name, sizeof r.p[3].name, "DAN");  r.p[3].kind = PROFILE_NORMAL;
        bool pins[4] = { false, false, true, false };
        int idx[PROFILES_MAX];
        char t[64];
        int n = profiles_unprotected(&r, pins, idx, PROFILES_MAX);
        CHECK(n == 2 && idx[0] == 0 && idx[1] == 3, "P35 normal profiles without a PIN are named, restricted and PIN'd ones are not");
        profiles_unprotected_text(&r, idx, n, 40, t, sizeof t);
        CHECK(strcmp(t, "NO PIN: ANNA, DAN") == 0, "P36 the warning names them");
        profiles_unprotected_text(&r, idx, n, 12, t, sizeof t);
        CHECK(strlen(t) <= 12, "P37 a narrow line never exceeds its width");
        profiles_unprotected_text(&r, idx, n, 20, t, sizeof t);
        CHECK(strcmp(t, "NO PIN: ANNA, DAN") == 0, "P38a names that fit stay whole");
        profiles_unprotected_text(&r, idx, n, 16, t, sizeof t);
        CHECK(strlen(t) == 16, "P38 names that do not fit are cut to the width");
        profiles_unprotected_text(&r, idx, n, 3, t, sizeof t);
        CHECK(strcmp(t, "NO ") == 0, "P39 an impossibly narrow line is cut, not overrun");
        bool all[4] = { true, true, true, true };
        CHECK(profiles_unprotected(&r, all, idx, PROFILES_MAX) == 0, "P40 everyone has a PIN: no warning");
        r.p[1].kind = PROFILE_NORMAL;
        CHECK(profiles_unprotected(&r, pins, idx, PROFILES_MAX) == 0, "P41 nobody restricted: no warning");
        r.p[1].kind = PROFILE_RESTRICTED;
        CHECK(profiles_unprotected(&r, pins, idx, 1) == 1, "P42 max bounds the list");
        profiles_unprotected_text(&r, idx, 0, 40, t, sizeof t);
        CHECK(t[0] == 0, "P43 nothing to warn about: empty text");
    }
    CHECK(profiles_add_note_needed(0), "P44 no profiles yet: the first add shows the note");
    CHECK(!profiles_add_note_needed(1) && !profiles_add_note_needed(PROFILES_MAX - 1), "P45 once profiles exist: no note");
    {
        ProfilesHints h = profiles_hints(false, false, true);
        CHECK(h.helper_missing && !h.no_root && !h.admin_warn && !h.add_delete, "P46 no helper: only that is said");
        h = profiles_hints(true, false, false);
        CHECK(h.no_root && !h.add_delete && !h.admin_warn && !h.helper_missing, "P47 no admin password: set one first");
        h = profiles_hints(true, true, false);
        CHECK(h.add_delete && !h.admin_warn && !h.no_root, "P48 password set, admin mode off: the ordinary hint");
        h = profiles_hints(true, true, true);
        CHECK(h.add_delete && h.admin_warn, "P49 admin mode on: the warning joins the hint");
        h = profiles_hints(true, false, true);
        CHECK(h.no_root && h.admin_warn && !h.add_delete, "P50 admin mode and no password: both warnings");
    }
    {   /* an avatar's white must not be the colour key (it is what ppm_load returns for white) */
        char path[] = "/tmp/profiles_logic_avatar_XXXXXX";
        int fd = mkstemp(path);
        CHECK(fd >= 0, "P40 temp file");
        if (fd >= 0) {
            FILE *f = fdopen(fd, "wb");
            fputs("P6\n2 1\n255\n", f);
            fwrite("\xFF\xFF\xFF\x10\x20\x30", 1, 6, f);
            fclose(f);
            int w = 0, h = 0;
            uint32_t *px = ppm_load(path, &w, &h);
            CHECK(px && w == 2 && h == 1, "P41 the fixture loads");
            if (px) {
                CHECK(px[0] != PROFILES_AVATAR_COLOR_KEY, "P42 a white avatar pixel is not keyed out");
                CHECK(px[1] != PROFILES_AVATAR_COLOR_KEY, "P43 a coloured avatar pixel is not keyed out");
                free(px);
            }
            remove(path);
        }
    }
    if (fails) { printf("%d failure(s)\n", fails); return 1; }
    printf("profiles_logic_test: all passed\n");
    return 0;
}
