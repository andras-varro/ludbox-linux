/* Host test of retro_picker/add_logic.c: title key, system guess, duplicate decision, identical content. */
#include "../retro_picker/add_logic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
static void key_is(const char *name, const char *want)
{
    char k[64];
    add_title_key(name, k, sizeof k);
    if (strcmp(k, want)) { printf("FAIL key(\"%s\") = \"%s\", want \"%s\"\n", name, k, want); fails++; }
}
static void put(const char *p, const char *s) { FILE *f = fopen(p, "wb"); fputs(s, f); fclose(f); }

int main(void)
{
    key_is("game.dsk", "game");
    key_is("GAME.TAP", "game");
    key_is("Game (E) [!].dsk", "game");
    key_is("Game (Europe) (v1.2) [a1].zip", "game");
    key_is("GAME_v1.2 (Europe)", "gamev12");   /* bare _v1.2 is not special */
    key_is("Super Game-2: Return!.nes", "supergame2return");
    key_is("folder.name.with.dots", "foldernamewith");   /* ".dots" is 4 alnum: stripped as an extension */
    key_is("a.verylongext", "averylongext");
    key_is("(E)", "");
    CHECK(strcmp("x", "y") != 0);

    AddSys s[2];
    memset(s, 0, sizeof s);
    strcpy(s[0].id, "a"); strcpy(s[0].exts, "dsk,TAP");
    strcpy(s[1].id, "b"); strcpy(s[1].exts, "nes,zip,dsk");
    CHECK(add_guess_system(s, 2, "g.tap") == 0);
    CHECK(add_guess_system(s, 2, "g.NES") == 1);
    CHECK(add_guess_system(s, 2, "g.dsk") == 0);      /* ties go to the first */
    CHECK(add_guess_system(s, 2, "g.zi") == -1);
    CHECK(add_guess_system(s, 2, "noext") == -1);

    const char *names[3] = { "other.nes", "Game (E).tap", "third.dsk" };
    int ident[3] = { 0, 0, 0 }, clash = -1;
    CHECK(add_decide("game", names, ident, 3, &clash) == ADD_ASK_SAME_TITLE && clash == 1);
    CHECK(add_decide("nothing", names, ident, 3, &clash) == ADD_GO);
    ident[2] = 1;
    CHECK(add_decide("game", names, ident, 3, &clash) == ADD_SKIP_IDENTICAL);

    char d[] = "/tmp/retro_add_XXXXXX";
    if (!mkdtemp(d)) return 2;
    char a[300], b[300], c[300], da[300], db[300], p[400], q[400];
    snprintf(a, sizeof a, "%s/a", d); snprintf(b, sizeof b, "%s/b", d); snprintf(c, sizeof c, "%s/c", d);
    put(a, "hello world"); put(b, "hello world"); put(c, "hello_world");   /* c: same size, one byte differs */
    CHECK(add_path_same(a, b) == 1);
    CHECK(add_path_same(a, c) == 0);
    CHECK(add_path_same(a, "/nonexistent/zz") == -1);
    snprintf(da, sizeof da, "%s/da", d); snprintf(db, sizeof db, "%s/db", d);
    mkdir(da, 0755); mkdir(db, 0755);
    snprintf(p, sizeof p, "%s/x", da); snprintf(q, sizeof q, "%s/x", db);
    put(p, "same"); put(q, "same");
    CHECK(add_path_same(da, db) == 1);
    snprintf(p, sizeof p, "%s/y", da); put(p, "extra");
    CHECK(add_path_same(da, db) == 0);                 /* an extra file on one side */
    snprintf(q, sizeof q, "%s/y", db); put(q, "extrA");
    CHECK(add_path_same(da, db) == 0);                 /* same names and sizes, one byte differs */
    CHECK(add_path_same(da, a) == 0);                  /* folder vs file */
    /* KEEP BOTH under an exact-name clash: a unique name, "name (2).ext", folders "name (2)" */
    {
        const char *taken[4] = { "game.dsk", "game (2).dsk", "dir", "dir (2)" };
        char u[64];
        add_unique_name("game.dsk", 0, taken, 4, u, sizeof u); CHECK(!strcmp(u, "game (3).dsk"));
        add_unique_name("free.dsk", 0, taken, 4, u, sizeof u); CHECK(!strcmp(u, "free.dsk"));
        add_unique_name("dir", 1, taken, 4, u, sizeof u);      CHECK(!strcmp(u, "dir (3)"));
        add_unique_name("noext", 0, taken, 4, u, sizeof u);    CHECK(!strcmp(u, "noext"));
        const char *t2[1] = { "a.b.zip" };
        add_unique_name("a.b.zip", 0, t2, 1, u, sizeof u);     CHECK(!strcmp(u, "a.b (2).zip"));
        const char *t3[1] = { ".hidden" };
        add_unique_name(".hidden", 0, t3, 1, u, sizeof u);     CHECK(!strcmp(u, ".hidden (2)"));
        const char *t4[1] = { "x.y" };
        add_unique_name("x.y", 1, t4, 1, u, sizeof u);         CHECK(!strcmp(u, "x.y (2)"));   /* a folder name has no extension */
    }
    /* system chooser: the X is the cursor row; a guess only sets the start row */
    CHECK(add_chooser_start(3, 5) == 3 && add_chooser_start(-1, 5) == 0 && add_chooser_start(7, 5) == 0);
    CHECK(add_chooser_marked(2, 2) == 1 && add_chooser_marked(3, 2) == 0);   /* guess row 3, cursor moved to 2: the X is on 2 */
    { int cur = add_chooser_start(3, 5), marks = 0; cur = 1; for (int i = 0; i < 5; i++) marks += add_chooser_marked(i, cur); CHECK(marks == 1 && add_chooser_marked(1, cur) && !add_chooser_marked(3, cur)); }
    char cmd[400]; snprintf(cmd, sizeof cmd, "rm -rf %s", d); if (system(cmd)) {}
    printf(fails ? "FAILED %d\n" : "retro_add_test: all ok\n", fails);
    return fails ? 1 : 0;
}
