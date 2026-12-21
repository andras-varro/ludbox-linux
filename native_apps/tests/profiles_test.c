/* profiles_test.c: the profile registry, migration and delete (common/profiles.c) on fixture homes under /tmp.
 * Covers the first-add migration (items move, shared data stays, registry last), a resumed interrupted migration, that
 * a fresh profile cannot read the first profile's data through the resolver's account fallback, delete refusals
 * (active, last, bad ids, a folder that resolves outside profiles/), ids never reused, the cap, name rules, and the
 * per-profile files. */
#define ARCA_HOME_TEST_OVERRIDE 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "arca_user.h"
#include "profile_items.h"
#include "profiles.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static const char *ROOT = "/tmp/profiles_test";
static char home[300];

static int exists(const char *p) { struct stat st; return lstat(p, &st) == 0; }
static int eq(const char *a, const char *b) { return a && b && strcmp(a, b) == 0; }
static void put(const char *rel, const char *text)
{
    char p[600], dir[600];
    snprintf(p, sizeof p, "%s/%s", home, rel);
    snprintf(dir, sizeof dir, "%s", p);
    *strrchr(dir, '/') = '\0';
    arca_mkdirs(dir);
    FILE *f = fopen(p, "w");
    if (f) { fputs(text, f); fclose(f); }
}
static int has(const char *rel, const char *text)
{
    char p[600], buf[64] = "";
    snprintf(p, sizeof p, "%s/%s", home, rel);
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    if (!fgets(buf, sizeof buf, f)) buf[0] = '\0';
    fclose(f);
    return strcmp(buf, text) == 0;
}
static int hasp(const char *id, const char *rel, const char *text)
{
    char r[600];
    snprintf(r, sizeof r, "profiles/%s/%s", id, rel);
    return has(r, text);
}
static int gone(const char *rel) { char p[600]; snprintf(p, sizeof p, "%s/%s", home, rel); return !exists(p); }

/* A fresh home holding every kind of file: profile-owned ones and shared ones. */
static void fixture(const char *name)
{
    char cmd[2400];
    snprintf(cmd, sizeof cmd, "rm -rf %s/%s && mkdir -p %s/%s", ROOT, name, ROOT, name);
    if (system(cmd) != 0) exit(2);
    snprintf(home, sizeof home, "%s/%s", ROOT, name);
    setenv("ARCA_TEST_HOME", home, 1);
    profiles_set_home(home);
    put(".config/arca/launcher/apps/x.app", "pin-x");
    put(".config/arca/launcher/hidden", "hid");
    put("data/customization.conf", "look");
    put(".config/arca/ludfin/token", "tok");
    put("data/ludkino/settings", "lk");
    put(".config/arca/vnc_client.conf", "vnc");
    put("data/retro/favourites", "fav");
    put("data/retro/saves/a.sav", "sav");
    put("data/retro/retro.cfg", "cfg");
    put("data/scummvm-saves/s1", "scs");
    put("data/highscores/snake", "hs");          /* shared */
    put("data/retro/roms/g.rom", "rom");         /* shared */
    put(".config/arca/wifi.conf", "wifi");       /* shared */
    put("log/app.log", "log");                   /* shared */
}

static void check_migrated(void)
{
    CHECK(gone(".config/arca/launcher"));
    CHECK(gone("data/customization.conf"));
    CHECK(gone(".config/arca/ludfin"));
    CHECK(gone("data/ludkino"));
    CHECK(gone(".config/arca/vnc_client.conf"));
    CHECK(gone("data/retro/favourites"));
    CHECK(gone("data/retro/saves"));
    CHECK(gone("data/scummvm-saves/s1"));
    CHECK(hasp("p1", ".config/arca/launcher/apps/x.app", "pin-x"));
    CHECK(hasp("p1", ".config/arca/launcher/hidden", "hid"));
    CHECK(hasp("p1", "data/customization.conf", "look"));
    CHECK(hasp("p1", ".config/arca/ludfin/token", "tok"));
    CHECK(hasp("p1", "data/ludkino/settings", "lk"));
    CHECK(hasp("p1", ".config/arca/vnc_client.conf", "vnc"));
    CHECK(hasp("p1", "data/retro/favourites", "fav"));
    CHECK(hasp("p1", "data/retro/saves/a.sav", "sav"));
    CHECK(hasp("p1", "data/retro/retro.cfg", "cfg"));
    CHECK(hasp("p1", "data/scummvm-saves/s1", "scs"));
    /* shared data untouched */
    CHECK(has("data/highscores/snake", "hs"));
    CHECK(has("data/retro/roms/g.rom", "rom"));
    CHECK(has(".config/arca/wifi.conf", "wifi"));
    CHECK(has("log/app.log", "log"));
}

static void test_names(void)
{
    CHECK(profiles_name_valid("Anna"));
    CHECK(profiles_name_valid("Zo\xc3\xab"));
    CHECK(profiles_name_valid("a"));
    CHECK(profiles_name_valid("123456789012345678901234"));          /* 24 bytes */
    CHECK(!profiles_name_valid("1234567890123456789012345"));         /* 25 */
    CHECK(!profiles_name_valid(""));
    CHECK(!profiles_name_valid("   "));
    CHECK(!profiles_name_valid("a\tb"));
    CHECK(!profiles_name_valid("a\nb"));
    CHECK(!profiles_name_valid("a\x01" "b"));
    CHECK(!profiles_name_valid(NULL));
}

static void test_migration(void)
{
    fixture("mig");
    ProfileRegistry reg;
    CHECK(profiles_load(&reg) == 1);
    char id[8];
    CHECK(profiles_add("", 2, PROFILE_NORMAL, "Mine", id, sizeof id) == PROFILES_E_BAD_NAME);
    CHECK(profiles_add("Kid", 0, PROFILE_NORMAL, "Mine", id, sizeof id) == PROFILES_E_BAD_AVATAR);
    CHECK(profiles_add("Kid", 13, PROFILE_NORMAL, "Mine", id, sizeof id) == PROFILES_E_BAD_AVATAR);
    CHECK(profiles_add("Kid", 2, PROFILE_NORMAL, "a\tb", id, sizeof id) == PROFILES_E_BAD_NAME);
    CHECK(gone("profiles/profiles.conf"));
    CHECK(has("data/customization.conf", "look"));                  /* refused adds moved nothing */

    CHECK(profiles_add("Kid", 5, PROFILE_RESTRICTED, "Mine", id, sizeof id) == PROFILES_OK);
    CHECK(eq(id, "p2"));
    check_migrated();
    CHECK(gone("profiles/.migrating"));
    CHECK(gone("profiles/profiles.conf.tmp"));
    CHECK(profiles_load(&reg) == 0);
    CHECK(reg.count == 2 && reg.next_id == 3);
    CHECK(eq(reg.p[0].id, "p1") && eq(reg.p[0].name, "Mine") && reg.p[0].avatar == 1 && reg.p[0].kind == PROFILE_NORMAL);
    CHECK(eq(reg.p[1].id, "p2") && eq(reg.p[1].name, "Kid") && reg.p[1].avatar == 5 && reg.p[1].kind == PROFILE_RESTRICTED);
    for (int i = 1; i <= 2; i++) {
        char rel[64];
        snprintf(rel, sizeof rel, "profiles/p%d/data/retro", i);
        CHECK(!gone(rel));
        snprintf(rel, sizeof rel, "profiles/p%d/data/scummvm-saves", i);
        CHECK(!gone(rel));
        snprintf(rel, sizeof rel, "profiles/p%d/.config/arca/launcher", i);
        CHECK(!gone(rel));
    }
    /* p2 starts empty */
    CHECK(gone("profiles/p2/data/customization.conf"));
    CHECK(gone("profiles/p2/data/retro/favourites"));

    /* the resolver's account fallback must not show p2 anything of p1's: the account copies are gone */
    setenv("ARCA_TEST_PROFILE_FILE", "/tmp/profiles_test/none", 1);
    setenv("ARCA_PROFILE", "p2", 1);
    char want[700];
    snprintf(want, sizeof want, "%s/profiles/p2/data/retro/favourites", home);
    CHECK(eq(arca_pdata_path("retro/favourites"), want));
    snprintf(want, sizeof want, "%s/profiles/p2/data/customization.conf", home);
    CHECK(eq(arca_pdata_path("customization.conf"), want));
    CHECK(access(arca_pdata_path("customization.conf"), F_OK) != 0);
    snprintf(want, sizeof want, "%s/profiles/p2/.config/arca/ludfin/token", home);
    CHECK(eq(arca_pconfig_path("ludfin/token"), want));
    CHECK(access(arca_pconfig_path("ludfin/token"), F_OK) != 0);
    setenv("ARCA_PROFILE", "p1", 1);
    CHECK(access(arca_pdata_path("customization.conf"), F_OK) == 0);
    CHECK(access(arca_pconfig_path("ludfin/token"), F_OK) == 0);
    unsetenv("ARCA_PROFILE");
}

static void test_resume(void)
{
    fixture("resume");
    /* an interrupted run: the marker, profiles/p1 with two items already moved, no registry */
    char cmd[2400];
    snprintf(cmd, sizeof cmd, "mkdir -p %s/profiles/p1/data %s/profiles/p1/.config/arca && touch %s/profiles/.migrating"
             " && mv %s/data/customization.conf %s/profiles/p1/data/ && mv %s/.config/arca/launcher %s/profiles/p1/.config/arca/",
             home, home, home, home, home, home, home);
    CHECK(system(cmd) == 0);
    ProfileRegistry reg;
    CHECK(profiles_load(&reg) == 1);                                 /* not visible as profiles yet */
    CHECK(has(".config/arca/wifi.conf", "wifi"));
    char id[8];
    CHECK(profiles_add("Kid", 2, PROFILE_NORMAL, "Mine", id, sizeof id) == PROFILES_OK);
    CHECK(eq(id, "p2"));
    check_migrated();
    CHECK(gone("profiles/.migrating"));
    CHECK(profiles_load(&reg) == 0 && reg.count == 2);

    /* a finished migration whose marker survived: the next add clears it */
    snprintf(cmd, sizeof cmd, "touch %s/profiles/.migrating", home);
    CHECK(system(cmd) == 0);
    CHECK(profiles_add("Third", 3, PROFILE_NORMAL, "x", id, sizeof id) == PROFILES_OK);
    CHECK(eq(id, "p3"));
    CHECK(gone("profiles/.migrating"));
    CHECK(has("profiles/p1/data/customization.conf", "look"));       /* not migrated twice into anything else */

    /* an item on both sides is a conflict, never an overwrite */
    fixture("conflict");
    put("profiles/p1/data/ludkino/settings", "other");
    put("profiles/p1/data/ludkino/extra", "e");
    CHECK(profiles_add("Kid", 2, PROFILE_NORMAL, "Mine", id, sizeof id) != PROFILES_OK);
    CHECK(hasp("p1", "data/ludkino/settings", "other"));
    CHECK(has("data/ludkino/settings", "lk"));
    CHECK(profiles_load(&reg) == 1);
    CHECK(!gone("profiles/.migrating"));
}

static void test_delete(void)
{
    fixture("del");
    char id[8], id3[8], id4[8], id5[8];
    CHECK(profiles_add("B", 2, PROFILE_NORMAL, "A", id, sizeof id) == PROFILES_OK);          /* p2 */
    CHECK(profiles_add("C", 3, PROFILE_NORMAL, NULL, id3, sizeof id3) == PROFILES_OK);       /* p3 */
    CHECK(eq(id3, "p3"));
    put("profiles/p3/data/retro/saves/z.sav", "z");
    CHECK(profiles_delete("p2", "p2") == PROFILES_E_ACTIVE);
    CHECK(!gone("profiles/p2"));
    const char *bad[] = { "", "p", "P1", "p1/../..", "../p1", "p1234", "p1/", "/p1", "p1 ", "..", ".", "p-1", "p1/../p2", NULL };
    for (int i = 0; bad[i]; i++) CHECK(profiles_delete(bad[i], NULL) == PROFILES_E_BAD_ID);
    CHECK(profiles_delete(NULL, NULL) == PROFILES_E_BAD_ID);
    CHECK(profiles_delete("p9", NULL) == PROFILES_E_NOT_FOUND);
    CHECK(has("data/highscores/snake", "hs") && has("profiles/p1/data/customization.conf", "look"));

    CHECK(profiles_delete("p3", "p1") == PROFILES_OK);
    CHECK(gone("profiles/p3"));
    ProfileRegistry reg;
    CHECK(profiles_load(&reg) == 0 && reg.count == 2 && !profiles_find(&reg, "p3"));
    CHECK(has("data/highscores/snake", "hs") && has("data/retro/roms/g.rom", "rom"));       /* shared data untouched */
    CHECK(profiles_add("D", 4, PROFILE_NORMAL, NULL, id4, sizeof id4) == PROFILES_OK);
    CHECK(eq(id4, "p4"));                                                                    /* p3 is not reused */
    CHECK(profiles_load(&reg) == 0 && reg.next_id == 5);

    /* a profile folder that is a link out of profiles/ is refused, and nothing outside is touched */
    CHECK(profiles_add("E", 5, PROFILE_NORMAL, NULL, id5, sizeof id5) == PROFILES_OK);      /* p5 */
    char cmd[2400];
    snprintf(cmd, sizeof cmd, "rm -rf %s/profiles/p5 && mkdir -p %s/outside && echo keep > %s/outside/f && ln -s %s/outside %s/profiles/p5",
             home, home, home, home, home);
    CHECK(system(cmd) == 0);
    CHECK(profiles_delete("p5", NULL) == PROFILES_E_BAD_PATH);
    CHECK(has("outside/f", "keep\n"));
    CHECK(!gone("profiles/p5"));
    CHECK(profiles_load(&reg) == 0 && profiles_find(&reg, "p5"));
    snprintf(cmd, sizeof cmd, "rm %s/profiles/p5 && mkdir %s/profiles/p5", home, home);
    CHECK(system(cmd) == 0);
    CHECK(profiles_delete("p5", NULL) == PROFILES_OK);

    /* down to the last profile */
    CHECK(profiles_delete("p4", NULL) == PROFILES_OK);
    CHECK(profiles_delete("p2", NULL) == PROFILES_OK);
    CHECK(profiles_load(&reg) == 0 && reg.count == 1);
    CHECK(profiles_delete("p1", NULL) == PROFILES_E_LAST);
    CHECK(!gone("profiles/p1/data/customization.conf"));
    CHECK(profiles_delete("p1", "p1") == PROFILES_E_ACTIVE);
}

static void test_cap(void)
{
    fixture("cap");
    char id[8];
    CHECK(profiles_add("N1", 2, PROFILE_NORMAL, "First", id, sizeof id) == PROFILES_OK);
    for (int i = 3; i <= PROFILES_MAX; i++) {
        char nm[16];
        snprintf(nm, sizeof nm, "N%d", i);
        CHECK(profiles_add(nm, 1 + i % 12, PROFILE_NORMAL, NULL, id, sizeof id) == PROFILES_OK);
    }
    ProfileRegistry reg;
    CHECK(profiles_load(&reg) == 0 && reg.count == PROFILES_MAX);
    CHECK(profiles_add("Over", 2, PROFILE_NORMAL, NULL, id, sizeof id) == PROFILES_E_FULL);
    CHECK(profiles_load(&reg) == 0 && reg.count == PROFILES_MAX && reg.next_id == PROFILES_MAX + 1);
    CHECK(gone("profiles/p13"));
}

static void test_files(void)
{
    fixture("files");
    char id[8];
    CHECK(profiles_add("Kid", 2, PROFILE_NORMAL, "Mine", id, sizeof id) == PROFILES_OK);
    CHECK(profiles_set_name("p2", "Kiddo") == 0);
    CHECK(profiles_set_name("p2", "bad\tname") == PROFILES_E_BAD_NAME);
    CHECK(profiles_set_name("p8", "Nope") == PROFILES_E_NOT_FOUND);
    CHECK(profiles_set_name("../x", "Nope") == PROFILES_E_BAD_ID);
    CHECK(profiles_set_avatar("p2", 12) == 0);
    CHECK(profiles_set_avatar("p2", 13) == PROFILES_E_BAD_AVATAR);
    CHECK(profiles_set_kind("p2", PROFILE_RESTRICTED) == 0);
    ProfileRegistry reg;
    CHECK(profiles_load(&reg) == 0);
    const Profile *p = profiles_find(&reg, "p2");
    CHECK(p && eq(p->name, "Kiddo") && p->avatar == 12 && p->kind == PROFILE_RESTRICTED);

    ProfileConf c;
    CHECK(profiles_conf_load("p2", &c) == 0 && !c.pin[0] && c.lock_min == 5 && c.pin_fails == 0);
    CHECK(profiles_set_lock("p2", 15) == 0);
    CHECK(profiles_set_lock("p2", 601) == PROFILES_E_BAD_VALUE && profiles_set_lock("p2", 7) == PROFILES_E_BAD_VALUE && profiles_set_lock("p2", -2) == PROFILES_E_BAD_VALUE);
    snprintf(c.pin, sizeof c.pin, "%s", "$6$salt$hash");
    c.lock_min = 15; c.pin_fails = 2;
    CHECK(profiles_conf_save("p2", &c) == 0);
    ProfileConf d;
    CHECK(profiles_conf_load("p2", &d) == 0 && eq(d.pin, "$6$salt$hash") && d.lock_min == 15 && d.pin_fails == 2);

    char in[3][PROFILE_STEM_MAX] = { "snake", "retro", "clock" }, out[8][PROFILE_STEM_MAX];
    CHECK(profiles_allowed_load("p2", out, 8) == 0);
    CHECK(profiles_allowed_save("p2", in, 3) == 0);
    CHECK(profiles_allowed_load("p2", out, 8) == 3 && eq(out[0], "snake") && eq(out[2], "clock"));
    char badstem[1][PROFILE_STEM_MAX] = { "a/b" };
    CHECK(profiles_allowed_save("p2", badstem, 1) == PROFILES_E_BAD_VALUE);
    CHECK(profiles_allowed_load("p2", out, 8) == 3);                 /* the refused save changed nothing */

    /* set: add is idempotent, remove drops one stem and keeps the order, a bad stem and an unknown profile are refused */
    CHECK(profiles_allowed_set("p2", "tetris", 1) == 0);
    CHECK(profiles_allowed_set("p2", "tetris", 1) == 0);
    CHECK(profiles_allowed_load("p2", out, 8) == 4 && eq(out[3], "tetris"));
    CHECK(profiles_allowed_set("p2", "retro", 0) == 0);
    CHECK(profiles_allowed_load("p2", out, 8) == 3 && eq(out[0], "snake") && eq(out[1], "clock") && eq(out[2], "tetris"));
    CHECK(profiles_allowed_set("p2", "nothere", 0) == 0 && profiles_allowed_load("p2", out, 8) == 3);
    CHECK(profiles_allowed_set("p2", "a/b", 1) == PROFILES_E_BAD_VALUE);
    CHECK(profiles_allowed_set("zz", "snake", 1) == PROFILES_E_BAD_ID);
    CHECK(profiles_allowed_load("p2", out, 8) == 3);

    char pin[64];
    CHECK(profiles_parent_pin_get(pin, sizeof pin) == 1);
    CHECK(profiles_parent_pin_set("hashvalue") == 0);
    CHECK(profiles_parent_pin_get(pin, sizeof pin) == 0 && eq(pin, "hashvalue"));
    CHECK(profiles_parent_pin_set("") == 0);
    CHECK(profiles_parent_pin_get(pin, sizeof pin) == 1);

    /* set_pin keeps lock_min, replaces the hash, and resets the lockout pair. */
    CHECK(profiles_conf_load("p2", &c) == 0);
    c.pin_fails = 3; c.pin_locked_until = 5000;
    CHECK(profiles_conf_save("p2", &c) == 0);
    CHECK(profiles_conf_load("p2", &d) == 0 && d.pin_fails == 3 && d.pin_locked_until == 5000 && d.lock_min == 15);
    CHECK(profiles_set_pin("p2", "$6$new$hash") == 0);
    CHECK(profiles_conf_load("p2", &d) == 0 && eq(d.pin, "$6$new$hash") && d.lock_min == 15 &&
          d.pin_fails == 0 && d.pin_locked_until == 0);
    CHECK(profiles_set_pin("p2", "") == 0);
    CHECK(profiles_conf_load("p2", &d) == 0 && !d.pin[0] && d.lock_min == 15);
    CHECK(profiles_set_pin("p9", "x") != 0 && profiles_set_pin("../x", "x") != 0);
    CHECK(profiles_set_pin("p2", "bad\nvalue") == PROFILES_E_BAD_VALUE);

    /* the parent PIN's lock file: set and clear both reset it. */
    int pf; long pu;
    CHECK(profiles_parent_lock_load(&pf, &pu) == 0 && pf == 0 && pu == 0);
    CHECK(profiles_parent_lock_save(2, 700) == 0);
    CHECK(profiles_parent_lock_load(&pf, &pu) == 0 && pf == 2 && pu == 700);
    CHECK(profiles_parent_pin_set("hashvalue") == 0);
    CHECK(profiles_parent_lock_load(&pf, &pu) == 0 && pf == 0 && pu == 0 && gone("profiles/parent.lock"));
    CHECK(profiles_parent_lock_save(4, 0) == 0);
    CHECK(profiles_parent_pin_set("") == 0);
    CHECK(profiles_parent_lock_load(&pf, &pu) == 0 && pf == 0 && pu == 0);
}

static void test_avatar(void)
{
    ProfileRegistry r;
    memset(&r, 0, sizeof r);
    CHECK(profiles_lowest_free_avatar(&r) == 1);
    r.count = 2; r.p[0].avatar = 1; r.p[1].avatar = 2;
    CHECK(profiles_lowest_free_avatar(&r) == 3);
    r.p[0].avatar = 1; r.p[1].avatar = 3;
    CHECK(profiles_lowest_free_avatar(&r) == 2);
    r.count = 1; r.p[0].avatar = 2;
    CHECK(profiles_lowest_free_avatar(&r) == 1);
    r.count = 12;
    for (int i = 0; i < 12; i++) r.p[i].avatar = 12 - i;
    CHECK(profiles_lowest_free_avatar(&r) == 1 + 12 % 12);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    char cmd[100];
    snprintf(cmd, sizeof cmd, "mkdir -p %s", ROOT);
    if (system(cmd) != 0) return 2;
    test_names();
    test_migration();
    test_resume();
    test_delete();
    test_cap();
    test_files();
    test_avatar();
    printf(fails ? "profiles_test: %d FAILED\n" : "profiles_test: all passed\n", fails);
    return fails ? 1 : 0;
}
