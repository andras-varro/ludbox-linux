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
 *   G  the shared folder beside the user's own: games from both, the shared system and core win a clash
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

    /* Amiga: a .uae lists its floppies with floppyN=<path>; the images are hidden when uae is in exts */
    reset();
    put("", "g1.adf", "x");
    put("", "g2.adf", "x");
    put("", "solo.adf", "x");
    put("", "Game.uae", "nr_floppies=2\nfloppy0=/media/x/g1.adf\nfloppy1=g2.adf\n");
    expect("adf,uae", "Game|solo", "a .uae hides the floppies it names, by file name");
    expect("adf", "g1|g2|solo", "uae not in exts: nothing hidden");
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

    /* G */
    reset();
    mkd("CD1"); put("CD1", "x.mdf", "x");
    mkd("CD2"); put("CD2", "x.mdf", "x");
    mkd("CD3"); put("CD3", "x.mdf", "x");
    mkd("Other"); put("Other", "y.mdf", "x");
    put("", "set.m3u", "CD1/x.mdf\n./CD2/x.mdf\nCD3\\x.mdf\n");
    expect("mdf,m3u", "Other|set", "G a subfolder an .m3u in the same folder lists a disc from is not offered on its own");
    expect("mdf", "CD1|CD2|CD3|Other", "G m3u not in exts: the folders hide nothing");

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

    /* H: a multi-file disc image one folder down (Dreamcast: Name/Name.gdi + trackNN.bin/raw) is one game titled by the folder */
    reset();
    mkd("RallyGame");
    put("RallyGame", "Rally Game (US).gdi", "3\n");
    put("RallyGame", "track01.bin", "x");
    put("RallyGame", "track02.raw", "x");
    put("RallyGame", "track03.bin", "x");
    put("", "Rally Game (US).zip", "x");
    expect("cdi,gdi,chd,cue", "RallyGame|Please unzip: Rally Game (US).zip", "H a disc folder is one game titled by the folder; its track files are not listed, a zip beside it is greyed");

    /* G: the shared folder (games, systems, cores) beside the user's own */
    {
        char r2[160], cmd[900], buf[4096];
        snprintf(r2, sizeof r2, "%s.shared", root);
        reset();
        snprintf(cmd, sizeof cmd, "rm -rf '%s' && mkdir -p '%s/games/c64' '%s/cores' '%s/systems' '%s/cores' '%s/systems'",
                 r2, r2, r2, r2, root, root);
        if (system(cmd)) { perror("G mkdir"); return 2; }
        snprintf(cmd, sizeof cmd, "%s/games/c64/shared.d64", r2);
        FILE *f = fopen(cmd, "w"); if (f) { fputs("x", f); fclose(f); }
        put("", "own.d64", "x");
        System s;
        memset(&s, 0, sizeof s);
        snprintf(s.exts, sizeof s.exts, "d64");
        snprintf(s.roms, sizeof s.roms, "%s", root);
        snprintf(s.roms2, sizeof s.roms2, "%s/games/c64", r2);
        Game *g = NULL;
        int c = scan_games(&s, 0, &g);
        buf[0] = 0;
        for (int i = 0; i < c; i++) { size_t l = strlen(buf); snprintf(buf + l, sizeof buf - l, "%s%s", i ? "|" : "", g[i].title); }
        free(g);
        check(c == 2 && strstr(buf, "own") && strstr(buf, "shared"), "G a game in the shared folder and one in the user's own both list");
        s.roms2[0] = 0;
        g = NULL; c = scan_games(&s, 0, &g); free(g);
        check(c == 1, "G (control) without a shared games folder only the user's own game lists");

        /* systems: the shared definition wins an id clash; a user-only system and a user-only core still load */
        char p[300];
        snprintf(p, sizeof p, "%s/cores/a_libretro.so", r2);   f = fopen(p, "w"); if (f) fclose(f);
        snprintf(p, sizeof p, "%s/cores/b_libretro.so", root); f = fopen(p, "w"); if (f) fclose(f);
        snprintf(p, sizeof p, "%s/systems/x.sys", r2);   f = fopen(p, "w"); if (f) { fputs("name=Shared X\ncore=a_libretro.so\nexts=d64\n", f); fclose(f); }
        snprintf(p, sizeof p, "%s/systems/x.sys", root); f = fopen(p, "w"); if (f) { fputs("name=Own X\ncore=b_libretro.so\nexts=d64\n", f); fclose(f); }
        snprintf(p, sizeof p, "%s/systems/y.sys", root); f = fopen(p, "w"); if (f) { fputs("name=Own Y\ncore=b_libretro.so\nexts=d64\n", f); fclose(f); }
        snprintf(g_shared, sizeof g_shared, "%s", r2);
        snprintf(g_data, sizeof g_data, "%s", root);
        load_systems();
        int xs = -1, ys = -1;
        for (int i = 0; i < g_nsys; i++) { if (!strcmp(g_sys[i].id, "x")) xs = i; if (!strcmp(g_sys[i].id, "y")) ys = i; }
        check(g_nsys == 2 && xs >= 0 && ys >= 0, "G two systems: the clashing id once, plus the user's own");
        check(xs >= 0 && !strcmp(g_sys[xs].name, "Shared X") && strstr(g_sys[xs].corepath, r2) != NULL, "G on a clash the shared system and its core win");
        check(ys >= 0 && !strcmp(g_sys[ys].name, "Own Y") && strstr(g_sys[ys].corepath, root) != NULL, "G a user-only system finds its core in the user's cores dir");
        check(xs >= 0 && strstr(g_sys[xs].roms2, r2) != NULL && strstr(g_sys[xs].roms, root) != NULL, "G the games dirs are the shared one and the user's own");
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", r2);
        if (system(cmd)) { }
    }

    /* I: an archive the system cannot read lists greyed after the playable games; one it can read is a game */
    reset();
    put("", "a.cue", "x");
    put("", "zeta.zip", "x");
    put("", "b.7z", "x");
    put("", "notes.txt", "x");
    {
        System s;
        memset(&s, 0, sizeof s);
        snprintf(s.exts, sizeof s.exts, "cue,bin");
        snprintf(s.roms, sizeof s.roms, "%s", root);
        Game *g = NULL;
        int c = scan_games(&s, 0, &g);
        check(c == 3 && !g[0].unpack && !strcmp(g[0].title, "a"), "I the playable game lists first");
        check(c == 3 && g[1].unpack && g[2].unpack && !strcmp(g[1].title, "Please unzip: b.7z") &&
              !strcmp(g[2].title, "Please unzip: zeta.zip"), "I archives list greyed after it, titled 'Please unzip: <file>'");
        free(g);
        snprintf(s.exts, sizeof s.exts, "cue,zip");
        g = NULL; c = scan_games(&s, 0, &g);
        int zipgame = 0;
        for (int i = 0; i < c; i++) if (!strcmp(g[i].title, "zeta")) zipgame = !g[i].unpack;
        check(zipgame, "I (control) a system that lists zip plays it, no hint");
        free(g);
    }

    reset();
    if (rmdir(root)) { }
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
