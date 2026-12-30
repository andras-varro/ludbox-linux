/* Host regression for retro_picker/retro_lists.c, the Favourites and Recent lists.
 *
 *   cd native_apps && gcc -Wall -Wextra -I retro_picker -o build/retro_lists_test \
 *       tests/retro_lists_test.c retro_picker/retro_lists.c && ./build/retro_lists_test
 *
 *   A  toggle: add appends, a second toggle removes, other entries keep their order
 *   B  push_front: newest first, a replay moves to the front without a duplicate, max trims the oldest
 *   C  save + load round trip, and the save leaves no .tmp behind
 *   D  load skips malformed lines (no TAB, empty field, over-long) and duplicates
 *   E  a missing file loads as an empty list
 */
#include "retro_lists.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails, checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) { fails++; printf("FAIL: %s\n", what); }
}

static int is(const RlList *l, int i, const char *sys, const char *file)
{
    return i < l->n && !strcmp(l->e[i].sys, sys) && !strcmp(l->e[i].file, file);
}

int main(void)
{
    char dir[] = "/tmp/retro_lists_XXXXXX";
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 2; }
    char path[256], tmp[300];
    snprintf(path, sizeof path, "%s/favourites", dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);

    /* A */
    RlList f = {0};
    check(rl_toggle(&f, "c64", "/r/c64/a.d64") == 1, "A toggle adds");
    check(rl_toggle(&f, "nes", "/r/nes/b.nes") == 1, "A second add");
    check(rl_toggle(&f, "c64", "-") == 1, "A a no-content entry is a game too");
    check(f.n == 3 && is(&f, 0, "c64", "/r/c64/a.d64") && is(&f, 2, "c64", "-"), "A appended in order");
    check(rl_toggle(&f, "c64", "/r/c64/a.d64") == 0 && f.n == 2, "A second toggle removes");
    check(is(&f, 0, "nes", "/r/nes/b.nes") && is(&f, 1, "c64", "-"), "A the others keep their order");
    check(rl_find(&f, "nes", "/r/c64/a.d64") == -1, "A find matches system AND path");

    /* B */
    RlList r = {0};
    rl_push_front(&r, "c64", "a", 3);
    rl_push_front(&r, "nes", "b", 3);
    rl_push_front(&r, "snes", "c", 3);
    check(r.n == 3 && is(&r, 0, "snes", "c") && is(&r, 2, "c64", "a"), "B newest first");
    rl_push_front(&r, "c64", "a", 3);
    check(r.n == 3 && is(&r, 0, "c64", "a") && is(&r, 1, "snes", "c") && is(&r, 2, "nes", "b"),
          "B a replay moves to the front, no duplicate");
    rl_push_front(&r, "gb", "d", 3);
    check(r.n == 3 && is(&r, 0, "gb", "d") && rl_find(&r, "nes", "b") == -1, "B max drops the oldest");

    /* C */
    check(rl_save(&f, path) == 0, "C save");
    check(access(tmp, F_OK) != 0, "C no .tmp left");
    RlList g = {0};
    check(rl_load(&g, path) == 2 && is(&g, 0, "nes", "/r/nes/b.nes") && is(&g, 1, "c64", "-"), "C round trip");

    /* D */
    FILE *w = fopen(path, "w");
    fprintf(w, "no-tab-line\n\t/empty/sys\nc64\t\nnes\t/ok/one\r\nnes\t/ok/one\nsnes\t");
    for (int i = 0; i < RL_FILE_MAX + 20; i++) fputc('x', w);
    fprintf(w, "\ngb\t/ok/two\n");
    fclose(w);
    check(rl_load(&g, path) == 2 && is(&g, 0, "nes", "/ok/one") && is(&g, 1, "gb", "/ok/two"),
          "D malformed, over-long and duplicate lines skipped, CRLF accepted");

    /* E */
    unlink(path);
    check(rl_load(&g, path) == 0 && g.n == 0, "E missing file = empty list");

    /* F */
    check(rl_title_match("Super Plumber Bros", "") == 1, "F empty query matches");
    check(rl_title_match("Super Plumber Bros", NULL) == 1, "F NULL query matches");
    check(rl_title_match("Super Plumber Bros", "plumber") == 1, "F lower-case query, mixed-case title");
    check(rl_title_match("super plumber bros", "PLUMBER") == 1, "F upper-case query, lower-case title");
    check(rl_title_match("Super Plumber Bros", "r b") == 1, "F substring across a space");
    check(rl_title_match("Super Plumber Bros", "wizard") == 0, "F no match");
    check(rl_title_match("Plumber", "Plumber Bros") == 0, "F query longer than title");
    check(rl_title_match("", "a") == 0, "F empty title, non-empty query");
    check(rl_title_match("Zeta", "z") == 1 && rl_title_match("Zeta", "a") == 1, "F first and last character");

    /* G */
    RlList q = {0};
    rl_push_front(&q, "c64", "a", 5);
    rl_push_front(&q, "nes", "b", 5);
    rl_push_front(&q, "snes", "c", 5);
    rl_remove(&q, rl_find(&q, "nes", "b"));
    check(q.n == 2 && is(&q, 0, "snes", "c") && is(&q, 1, "c64", "a"), "G remove takes one game, the rest keep order");
    rl_remove(&q, 7);
    rl_remove(&q, -1);
    check(q.n == 2, "G remove out of range does nothing");
    rl_clear(&q);
    check(q.n == 0 && rl_find(&q, "c64", "a") == -1, "G clear empties the list");
    check(rl_push_front(&q, "gb", "d", 5) == 0 && q.n == 1 && is(&q, 0, "gb", "d"), "G a cleared list takes a game again");
    rl_clear(&q);
    check(rl_save(&q, path) == 0 && rl_load(&g, path) == 0 && g.n == 0, "G a cleared list saves and loads empty");
    unlink(path);
    rl_clear(&q);
    rl_free(&q);

    /* H hidden list: a game is visible in normal views unless listed, and only then in the Hidden view */
    {
        RlList h = {0}, h2 = {0};
        check(rl_visible(&h, "gb", "a", 0) == 1 && rl_visible(&h, "gb", "a", 1) == 0, "H nothing hidden: normal views show it, Hidden view does not");
        check(rl_toggle(&h, "gb", "a") == 1 && rl_toggle(&h, "nes", "b") == 1, "H hide two games");
        check(rl_visible(&h, "gb", "a", 0) == 0 && rl_visible(&h, "gb", "a", 1) == 1, "H a hidden game leaves the normal views and fills the Hidden view");
        check(rl_visible(&h, "gb", "b", 0) == 1 && rl_visible(&h, "nes", "a", 0) == 1, "H same file under another system, or another file, stays visible");
        char hp[300]; snprintf(hp, sizeof hp, "%s/hidden", dir);
        check(rl_save(&h, hp) == 0 && rl_load(&h2, hp) == 2 && rl_visible(&h2, "nes", "b", 0) == 0, "H the hidden set survives save and load");
        check(rl_toggle(&h2, "gb", "a") == 0 && rl_visible(&h2, "gb", "a", 0) == 1 && rl_visible(&h2, "gb", "a", 1) == 0, "H unhide brings it back");
        unlink(hp); rl_free(&h); rl_free(&h2);
    }
    rl_free(&f); rl_free(&r); rl_free(&g);
    rmdir(dir);
    printf("retro_lists_test: %d/%d checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
