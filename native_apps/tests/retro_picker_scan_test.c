/* Host regression for the retro picker's ROM folder scan (scan_games): which files are
 * offered, and which are hidden because a .m3u playlist in the same folder lists them.
 *
 * scan_games() is static in a main()-bearing translation unit, so this test includes
 * retro_picker.c and the build line renames its entry point (-Dmain=retro_picker_main_unused);
 * the whole picker is compiled, so the link line carries every object it normally links.
 *
 *   cd native_apps && gcc -Wall -Wextra -Wno-unused-parameter -I. -I common -I retro_picker \
 *       -Dmain=retro_picker_main_unused -o build/retro_picker_scan_test tests/retro_picker_scan_test.c \
 *       retro_picker/retro_lists.c <the objects of the retro_picker_scan_test row in tests/run-all.sh> -lm \
 *       && ./build/retro_picker_scan_test
 *
 *   A  no m3u in exts: a playlist is an ordinary file and hides nothing
 *   B  m3u in exts: a listed file is hidden, by its file name only (any path form, either slash)
 *   C  what a playlist line is: comments, blanks, CRLF, a missing final newline, case, spaces
 *   D  which playlists count: not the entry itself, not dot files, extension case-insensitive
 *   E  a game folder is never hidden by a playlist
 *   F  the same result with many playlists and many files (the scan must not depend on the count)
 */
#include "../retro_picker/retro_picker.c"
#undef main

#include <sys/stat.h>

static int fails, checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) { fails++; printf("FAIL: %s\n", what); }
}

static char root[128];

static void put(const char *dir, const char *name, const char *body)
{
    char p[400];
    snprintf(p, sizeof p, "%s/%s%s%s", root, dir, dir[0] ? "/" : "", name);
    FILE *f = fopen(p, "w");
    if (!f) { perror(p); exit(2); }
    fputs(body, f);
    fclose(f);
}

static void mkd(const char *name)
{
    char p[400];
    snprintf(p, sizeof p, "%s/%s", root, name);
    if (mkdir(p, 0755)) { perror(p); exit(2); }
}

/* The titles scan_games returns, sorted by it, joined with '|'. */
static const char *scan(const char *exts, char *buf, size_t n)
{
    System s;
    memset(&s, 0, sizeof s);
    snprintf(s.exts, sizeof s.exts, "%s", exts);
    snprintf(s.roms, sizeof s.roms, "%s", root);
    Game *g = NULL;
    int c = scan_games(&s, 0, &g);
    buf[0] = 0;
    for (int i = 0; i < c; i++) {
        size_t l = strlen(buf);
        snprintf(buf + l, n - l, "%s%s", i ? "|" : "", g[i].title);
    }
    free(g);
    return buf;
}

static void expect(const char *exts, const char *want, const char *what)
{
    char got[4096];
    scan(exts, got, sizeof got);
    check(!strcmp(got, want), what);
    if (strcmp(got, want)) {
        printf("  want [%s]\n  got  [%s]\n", want, got);
    }
}

static void reset(void)
{
    char c[300];
    snprintf(c, sizeof c, "rm -rf '%s' && mkdir '%s'", root, root);
    if (system(c)) { perror("reset"); exit(2); }
}

int main(void)
{
    snprintf(root, sizeof root, "/tmp/retro_picker_scan_XXXXXX");
    if (!mkdtemp(root)) { perror("mkdtemp"); return 2; }

    /* A */
    reset();
    put("", "disk1.d64", "x");
    put("", "disk2.d64", "x");
    put("", "game.m3u", "disk1.d64\ndisk2.d64\n");
    expect("d64", "disk1|disk2", "A m3u not in exts: the playlist is not a game and hides nothing");
    expect("d64,m3u", "game", "A m3u in exts: the playlist replaces the disks it lists");
    expect("m3u,d64", "game", "A the position of m3u in exts does not matter");

    /* B */
    reset();
    for (int i = 1; i <= 6; i++) {
        char n[32];
        snprintf(n, sizeof n, "d%d.d64", i);
        put("", n, "x");
    }
    put("", "pl.m3u", "d1.d64\n./d2.d64\nsub/dir/d3.d64\nC:\\games\\d4.d64\n/abs/d5.d64\n");
    expect("d64,m3u", "d6|pl", "B bare name, ./, relative, backslash and absolute paths all hide by file name");

    /* C */
    reset();
    put("", "a.d64", "x"); put("", "b.d64", "x"); put("", "c.d64", "x");
    put("", "e.d64", "x"); put("", "f.d64", "x"); put("", "g.d64", "x");
    put("", "pl.m3u", "# a.d64\r\n\r\n\nb.d64\r\n  c.d64\r\nE.D64\r\nf.d64 \r\ng.d64");
    expect("d64,m3u", "a|c|e|f|pl", "C comment, indented, other-case and trailing-space lines hide nothing; CRLF and a missing final newline hide");

    /* D */
    reset();
    put("", "a.d64", "x"); put("", "b.d64", "x"); put("", "c.d64", "x");
    put("", "self.m3u", "self.m3u\na.d64\n");
    put("", ".hidden.m3u", "b.d64\n");
    put("", "UP.M3U", "c.d64\n");
    expect("d64,m3u", "b|self|UP", "D a playlist listing itself stays; a dot playlist hides nothing; an upper-case .M3U hides");
    reset();
    put("", "x.m3u", "y.m3u\n");
    put("", "y.m3u", "x.m3u\n");
    put("", "z.m3u", "z.m3u\n");
    expect("m3u", "z", "D playlists listing each other hide each other, a self-listing one stays");

    /* E */
    reset();
    mkd("Game.d64");
    put("Game.d64", "Game.d64", "x");
    mkd("folder");
    put("folder", "boot.d64", "x");
    put("", "pl.m3u", "Game.d64\nfolder\nboot.d64\n");
    expect("d64,m3u", "folder|Game.d64|pl", "E a game folder is listed whatever a playlist says");

    /* F */
    reset();
    for (int i = 0; i < 300; i++) {
        char n[32], b[64];
        snprintf(n, sizeof n, "g%03d.d64", i);
        put("", n, "x");
        if (i % 3 == 0) {
            snprintf(n, sizeof n, "p%03d.m3u", i);
            snprintf(b, sizeof b, "g%03d.d64\n", i + 1);
            put("", n, b);
        }
    }
    char got[40000];
    scan("d64,m3u", got, sizeof got);
    int ng = 0, np = 0;
    for (const char *p = got; *p; ) {
        ng += p[0] == 'g';
        np += p[0] == 'p';
        const char *bar = strchr(p, '|');
        if (!bar) {
            break;
        }
        p = bar + 1;
    }
    check(np == 100 && ng == 200, "F 100 playlists hide the 100 games they list: 100 p + 200 g shown");
    check(strstr(got, "g001|") == NULL && strstr(got, "g003|") != NULL, "F g001 (listed) is hidden, g003 (not listed) is shown");

    reset();
    if (rmdir(root)) { }
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
