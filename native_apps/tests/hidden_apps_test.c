/* Host test for common/hidden_apps.h (the launcher's hidden_apps list).  Build line:
 *   cd native_apps && gcc -Wall -Wextra -I common -o /tmp/hidden_apps_test tests/hidden_apps_test.c && /tmp/hidden_apps_test
 *
 *   A  membership: whole entries, blanks, empty list, a stem that is a prefix of another
 *   B  hidden_apps_set: add, remove, duplicates, blanks, empty entries, refusals
 *   C  hidden_apps_hides: the Control Panel is never hidden, even if listed
 *   D  hidden_apps_stem: manifest file name to stem
 *   E  hidden_apps_listed: the Apps page omits the panel and capability-hidden apps
 */
#include "hidden_apps.h"
#include <stdio.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define SAME(a, b) do { if (strcmp((a), (b)) != 0) { printf("FAIL line %d: \"%s\" != \"%s\"\n", __LINE__, (a), (b)); fails++; } } while (0)

int main(void) {
    /* A */
    CHECK(hidden_apps_has("ludfin,ludkino", "ludfin"));
    CHECK(hidden_apps_has("ludfin,ludkino", "ludkino"));
    CHECK(!hidden_apps_has("ludfin,ludkino", "lud"));
    CHECK(!hidden_apps_has("ludfin", "ludfin2"));
    CHECK(!hidden_apps_has("ludfin2", "ludfin"));
    CHECK(hidden_apps_has("  a ,\tludfin , b", "ludfin"));
    CHECK(!hidden_apps_has("", "ludfin"));
    CHECK(!hidden_apps_has(NULL, "ludfin"));
    CHECK(!hidden_apps_has(",,,", "ludfin"));
    CHECK(!hidden_apps_has("ludfin", ""));
    CHECK(!hidden_apps_has("ludfin", NULL));

    /* B */
    char b[64] = "";
    CHECK(hidden_apps_set(b, sizeof b, "ludfin", true));   SAME(b, "ludfin");
    CHECK(hidden_apps_set(b, sizeof b, "ludkino", true));  SAME(b, "ludfin,ludkino");
    CHECK(hidden_apps_set(b, sizeof b, "ludfin", true));   SAME(b, "ludfin,ludkino");   /* no duplicate */
    CHECK(hidden_apps_set(b, sizeof b, "lud", true));      SAME(b, "ludfin,ludkino,lud");
    CHECK(hidden_apps_set(b, sizeof b, "lud", false));     SAME(b, "ludfin,ludkino");   /* prefix removal keeps the longer */
    CHECK(hidden_apps_set(b, sizeof b, "ludfin", false));  SAME(b, "ludkino");
    CHECK(hidden_apps_set(b, sizeof b, "ludkino", false)); SAME(b, "");
    CHECK(hidden_apps_set(b, sizeof b, "ludkino", false)); SAME(b, "");                 /* absent: no-op */
    snprintf(b, sizeof b, " a , ,b,, a ,c ");
    CHECK(hidden_apps_set(b, sizeof b, "d", true));        SAME(b, "a,b,c,d");          /* normalised, deduped */
    snprintf(b, sizeof b, "a,a,b,a");
    CHECK(hidden_apps_set(b, sizeof b, "b", false));       SAME(b, "a");
    snprintf(b, sizeof b, "keep");
    CHECK(!hidden_apps_set(b, sizeof b, "", true));        SAME(b, "keep");
    CHECK(!hidden_apps_set(b, sizeof b, "x,y", true));     SAME(b, "keep");
    CHECK(!hidden_apps_set(b, sizeof b, NULL, true));      SAME(b, "keep");
    {   /* the stored value must fit CONFIG_VAL_LEN (64): 63 chars is the limit */
        char s[64];
        snprintf(s, sizeof s, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"); /* 62 */
        CHECK(!hidden_apps_set(s, sizeof s, "bb", true));   /* 62+1+2 = 65: refused, untouched */
        CHECK(strlen(s) == 62);
        CHECK(hidden_apps_set(s, sizeof s, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", false));
        SAME(s, "");
        char t[8] = "";
        CHECK(hidden_apps_set(t, sizeof t, "abcdefg", true)); /* 7 chars + NUL fits exactly */
        CHECK(!hidden_apps_set(t, sizeof t, "h", true));
        SAME(t, "abcdefg");
    }

    /* C */
    CHECK(hidden_apps_hides("ludfin", "ludfin"));
    CHECK(!hidden_apps_hides("ludfin", "ludkino"));
    CHECK(!hidden_apps_hides("control_panel,ludfin", "control_panel"));
    CHECK(hidden_apps_hides("control_panel,ludfin", "ludfin"));
    CHECK(!hidden_apps_hides("", "ludfin"));
    CHECK(!hidden_apps_hides("ludfin", NULL));

    /* D */
    char st[32];
    CHECK(hidden_apps_stem("ludfin.app", st, sizeof st));  SAME(st, "ludfin");
    CHECK(!hidden_apps_stem(".app", st, sizeof st));
    CHECK(!hidden_apps_stem("ludfin.txt", st, sizeof st));
    CHECK(!hidden_apps_stem("ludfin", st, sizeof st));
    CHECK(!hidden_apps_stem("abcdefgh.app", st, 8));       /* 8-char stem needs 9 bytes */
    CHECK(hidden_apps_stem("abcdefg.app", st, 8));
    CHECK(!hidden_apps_stem(NULL, st, sizeof st));

    /* E */
    CHECK(hidden_apps_listed("ludfin", false, false));
    CHECK(hidden_apps_listed("ludfin", false, true));
    CHECK(hidden_apps_listed("snake", true, true));
    CHECK(!hidden_apps_listed("snake", true, false));      /* capability-hidden: omitted */
    CHECK(!hidden_apps_listed("control_panel", false, true));
    CHECK(!hidden_apps_listed("control_panel", true, true));
    CHECK(!hidden_apps_listed("", false, true));
    CHECK(hidden_apps_listed("control_panel2", false, true));   /* only the exact stem is excluded */

    if (fails) { printf("hidden_apps_test: %d FAILED\n", fails); return 1; }
    printf("hidden_apps_test: all passed\n");
    return 0;
}
