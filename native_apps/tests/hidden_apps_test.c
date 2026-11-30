/* Host test for common/hidden_apps.h (the launcher's hidden-apps list).  Build line:
 *   cd native_apps && gcc -Wall -Wextra -I common -o /tmp/hidden_apps_test tests/hidden_apps_test.c && /tmp/hidden_apps_test
 *
 *   A  membership: whole entries, blanks, CRLF, empty list, a stem that is a prefix of another
 *   B  hidden_apps_with: add, remove, duplicates, blanks, empty lines, refusals
 *   C  no length limit: 500 long stems, every one found, every one removable
 *   D  hidden_apps_hides: the Control Panel is never hidden, even if listed
 *   E  hidden_apps_stem: manifest file name to stem
 *   F  hidden_apps_listed: the Apps page omits the panel and capability-hidden apps
 *   G  the file: missing reads as empty, save/load round trip past the first
 *      read buffer, an empty save deletes the file, no .tmp left behind
 */
#include "hidden_apps.h"
#include <stdio.h>
#include <sys/stat.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define SAME(a, b) do { const char *a_ = (a); if (!a_ || strcmp(a_, (b)) != 0) { printf("FAIL line %d: \"%s\" != \"%s\"\n", __LINE__, a_ ? a_ : "(null)", (b)); fails++; } } while (0)

/* list with stem toggled to hide, freeing the old one. */
static char *step(char *list, const char *stem, bool hide) {
    char *n = hidden_apps_with(list, stem, hide);
    if (n) free(list);
    return n ? n : list;
}

static bool exists(const char *p) { struct stat st; return stat(p, &st) == 0; }

int main(void) {
    /* A */
    CHECK(hidden_apps_has("ludfin\nludkino\n", "ludfin"));
    CHECK(hidden_apps_has("ludfin\nludkino", "ludkino"));       /* last line without '\n' */
    CHECK(!hidden_apps_has("ludfin\nludkino\n", "lud"));
    CHECK(!hidden_apps_has("ludfin\n", "ludfin2"));
    CHECK(!hidden_apps_has("ludfin2\n", "ludfin"));
    CHECK(hidden_apps_has("  a \n\tludfin \r\nb\n", "ludfin"));
    CHECK(hidden_apps_has("a\r\nb\r\n", "a"));
    CHECK(!hidden_apps_has("ludfin,ludkino\n", "ludfin"));      /* a comma is no separator */
    CHECK(!hidden_apps_has("", "ludfin"));
    CHECK(!hidden_apps_has(NULL, "ludfin"));
    CHECK(!hidden_apps_has("\n\n\n", "ludfin"));
    CHECK(!hidden_apps_has("ludfin\n", ""));
    CHECK(!hidden_apps_has("ludfin\n", NULL));

    /* B */
    char *b = (char *)calloc(1, 1);
    b = step(b, "ludfin", true);   SAME(b, "ludfin\n");
    b = step(b, "ludkino", true);  SAME(b, "ludfin\nludkino\n");
    b = step(b, "ludfin", true);   SAME(b, "ludfin\nludkino\n");          /* no duplicate */
    b = step(b, "lud", true);      SAME(b, "ludfin\nludkino\nlud\n");
    b = step(b, "lud", false);     SAME(b, "ludfin\nludkino\n");          /* prefix removal keeps the longer */
    b = step(b, "ludfin", false);  SAME(b, "ludkino\n");
    b = step(b, "ludkino", false); SAME(b, "");
    b = step(b, "ludkino", false); SAME(b, "");                           /* absent: no-op */
    free(b);
    char *n = hidden_apps_with(" a \n\nb\r\na\n\tc\n", "d", true);
    SAME(n, "a\nb\nc\nd\n");                                              /* normalised, deduped */
    free(n);
    n = hidden_apps_with("a\nb\nb\n", "b", false);  SAME(n, "a\n");  free(n);
    n = hidden_apps_with(NULL, "x", true);          SAME(n, "x\n");  free(n);
    CHECK(hidden_apps_with("keep\n", "", true) == NULL);
    CHECK(hidden_apps_with("keep\n", "x\ny", true) == NULL);
    CHECK(hidden_apps_with("keep\n", "x\r", true) == NULL);
    CHECK(hidden_apps_with("keep\n", " x", true) == NULL);
    CHECK(hidden_apps_with("keep\n", NULL, true) == NULL);

    /* C */
    {
        char *big = (char *)calloc(1, 1), stem[80];
        for (int i = 0; i < 500; i++) {
            snprintf(stem, sizeof stem, "a_rather_long_manifest_stem_number_%03d", i);
            big = step(big, stem, true);
        }
        CHECK(strlen(big) == 500 * 39);
        int found = 0;
        for (int i = 0; i < 500; i++) {
            snprintf(stem, sizeof stem, "a_rather_long_manifest_stem_number_%03d", i);
            found += hidden_apps_has(big, stem);
        }
        CHECK(found == 500);
        for (int i = 0; i < 500; i++) {
            snprintf(stem, sizeof stem, "a_rather_long_manifest_stem_number_%03d", i);
            big = step(big, stem, false);
        }
        SAME(big, "");
        free(big);
    }

    /* D */
    CHECK(hidden_apps_hides("ludfin\n", "ludfin"));
    CHECK(!hidden_apps_hides("ludfin\n", "ludkino"));
    CHECK(!hidden_apps_hides("control_panel\nludfin\n", "control_panel"));
    CHECK(hidden_apps_hides("control_panel\nludfin\n", "ludfin"));
    CHECK(!hidden_apps_hides("", "ludfin"));
    CHECK(!hidden_apps_hides(NULL, "ludfin"));
    CHECK(!hidden_apps_hides("ludfin\n", NULL));

    /* E */
    char st[32];
    CHECK(hidden_apps_stem("ludfin.app", st, sizeof st));  SAME(st, "ludfin");
    CHECK(!hidden_apps_stem(".app", st, sizeof st));
    CHECK(!hidden_apps_stem("ludfin.txt", st, sizeof st));
    CHECK(!hidden_apps_stem("ludfin", st, sizeof st));
    CHECK(!hidden_apps_stem("abcdefgh.app", st, 8));       /* 8-char stem needs 9 bytes */
    CHECK(hidden_apps_stem("abcdefg.app", st, 8));
    CHECK(!hidden_apps_stem(NULL, st, sizeof st));

    /* F */
    CHECK(hidden_apps_listed("ludfin", false, false));
    CHECK(hidden_apps_listed("ludfin", false, true));
    CHECK(hidden_apps_listed("snake", true, true));
    CHECK(!hidden_apps_listed("snake", true, false));      /* capability-hidden: omitted */
    CHECK(!hidden_apps_listed("control_panel", false, true));
    CHECK(!hidden_apps_listed("control_panel", true, true));
    CHECK(!hidden_apps_listed("", false, true));
    CHECK(hidden_apps_listed("control_panel2", false, true));   /* only the exact stem is excluded */

    /* G */
    {
        char dir[] = "/tmp/hidden_apps_test.XXXXXX", path[128], tmp[140];
        CHECK(mkdtemp(dir) != NULL);
        snprintf(path, sizeof path, "%s/hidden_apps.list", dir);
        snprintf(tmp, sizeof tmp, "%s.tmp", path);
        char *l = hidden_apps_load(path);
        SAME(l, "");                                       /* missing file: empty list */
        CHECK(hidden_apps_save(path, "") == 0);            /* deleting what is absent succeeds */
        char stem[80];
        for (int i = 0; i < 100; i++) {                    /* 3900 bytes: past the 256-byte first buffer */
            snprintf(stem, sizeof stem, "a_rather_long_manifest_stem_number_%03d", i);
            l = step(l, stem, true);
        }
        CHECK(hidden_apps_save(path, l) == 0);
        CHECK(exists(path) && !exists(tmp));
        char *r = hidden_apps_load(path);
        SAME(r, l);
        free(r);
        CHECK(hidden_apps_save(path, "\n  \n") == 0);      /* no entry: the file goes */
        CHECK(!exists(path) && !exists(tmp));
        free(l);
        rmdir(dir);
    }

    if (fails) { printf("hidden_apps_test: %d FAILED\n", fails); return 1; }
    printf("hidden_apps_test: all passed\n");
    return 0;
}
