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
    /* disc grouping: names that differ only by a disc marker */
    {
        char k[64];
        CHECK(add_disc_key("Game (Disc 1).cue", k, sizeof k) == 1 && !strcmp(k, "Game"));
        CHECK(add_disc_key("Game (Europe) (Disc 2).cue", k, sizeof k) == 2 && !strcmp(k, "Game (Europe)"));
        CHECK(add_disc_key("Game (Disk 3 of 4).adf", k, sizeof k) == 3 && !strcmp(k, "Game"));
        CHECK(add_disc_key("Game CD1.cue", k, sizeof k) == 1 && !strcmp(k, "Game"));
        CHECK(add_disc_key("Game - Disc 2.iso", k, sizeof k) == 2 && !strcmp(k, "Game"));
        CHECK(add_disc_key("Game [disc 2].chd", k, sizeof k) == 2 && !strcmp(k, "Game"));
        CHECK(add_disc_key("Game_CD_2.cue", k, sizeof k) == 2 && !strcmp(k, "Game"));
        CHECK(add_disc_key("ACD1.cue", k, sizeof k) == 0);            /* CD1 inside a word is not a marker */
        CHECK(add_disc_key("Game.cue", k, sizeof k) == 0);
        CHECK(add_disc_key("Disc1x.cue", k, sizeof k) == 0);          /* digits must end the marker */
        const char *nm[7] = { "Game (Disc 2).cue", "Other.cue", "Game (Disc 1).cue", "Solo (Disc 1).cue",
                              "GAME (Disc 3).cue", "Dup (Disc 1).cue", "Dup (Disc 1).bin" };
        int grp[7], disc[7];
        CHECK(add_disc_groups(nm, 7, grp, disc) == 1);
        CHECK(grp[0] == 0 && grp[2] == 0 && grp[4] == 0);              /* case-insensitive key; group id = first member */
        CHECK(grp[1] == -1 && grp[3] == -1);                           /* not a disc / one disc alone */
        CHECK(grp[5] == -1 && grp[6] == -1);                           /* the same disc number twice: not grouped */
        char m3u[256], title[64];
        CHECK(add_disc_m3u(nm, disc, 7, grp, 0, m3u, sizeof m3u, title, sizeof title) == 3);
        CHECK(!strcmp(m3u, "Game (Disc 1).cue\nGame (Disc 2).cue\nGAME (Disc 3).cue\n") && !strcmp(title, "Game"));
        CHECK(add_disc_m3u(nm, disc, 7, grp, 0, m3u, 20, title, sizeof title) == -1);   /* too small: refused, not cut */
    }
    /* .m3u parsing: relative paths, one per line, # comments and blanks skipped, CRLF tolerated */
    {
        const char *txt = "#EXTM3U\r\nDisc 1.cue\r\n\r\n  # note\r\n sub/Disc 2.cue \r\nlast.cue";
        const char *p = txt;
        char l[64];
        CHECK(add_m3u_next(&p, l, sizeof l) == 1 && !strcmp(l, "Disc 1.cue"));
        CHECK(add_m3u_next(&p, l, sizeof l) == 1 && !strcmp(l, "sub/Disc 2.cue"));
        CHECK(add_m3u_next(&p, l, sizeof l) == 1 && !strcmp(l, "last.cue"));
        CHECK(add_m3u_next(&p, l, sizeof l) == 0);
        const char *e = "";
        CHECK(add_m3u_next(&e, l, sizeof l) == 0);
        CHECK(add_rel_safe("a.cue") && add_rel_safe("sub/a.cue") && add_rel_safe("a..b/c"));
        CHECK(!add_rel_safe("/etc/passwd") && !add_rel_safe("../x") && !add_rel_safe("a/../../x") && !add_rel_safe("a/..") && !add_rel_safe(""));
    }
    /* system capability and .opt names */
    {
        AddSys a, b;
        memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
        strcpy(a.exts, "m3u,cue,chd"); strcpy(b.exts, "cue,m3u8");
        CHECK(add_sys_has_ext(&a, "m3u") && add_sys_has_ext(&a, "CHD") && !add_sys_has_ext(&b, "m3u") && !add_sys_has_ext(&b, "m3"));
        char o1[80], o2[80];
        add_opt_sources("Game.cue", o1, sizeof o1, o2, sizeof o2);
        CHECK(!strcmp(o1, "Game.cue.opt") && !strcmp(o2, "Game.opt"));
        add_opt_sources("noext", o1, sizeof o1, o2, sizeof o2);
        CHECK(!strcmp(o1, "noext.opt") && !strcmp(o2, "noext.opt"));
        add_opt_target("Game (2).cue", o1, sizeof o1);                  /* the frontend reads <content path>.opt: follows a rename */
        CHECK(!strcmp(o1, "Game (2).cue.opt"));
    }
    /* an unpacked archive settles to what adding the content itself gives */
    {
        AddSys cart;
        memset(&cart, 0, sizeof cart);
        strcpy(cart.exts, "gba,gb");
        char stg[300], dst[400], out[400], f[500];
        snprintf(stg, sizeof stg, "%s/stg1", d); mkdir(stg, 0755);
        snprintf(dst, sizeof dst, "%s/Game", stg); mkdir(dst, 0755);
        snprintf(f, sizeof f, "%s/Game/Game.gba", stg); put(f, "rom");
        CHECK(add_settle_unpacked(stg, "Game", &cart, out, sizeof out) == 1);      /* one ROM: the file itself */
        snprintf(f, sizeof f, "%s/Game.gba", stg);
        CHECK(!strcmp(out, f) && access(f, F_OK) == 0 && access(dst, F_OK) != 0);
        /* one wrapping folder around a ROM and a readme: the folder level goes, the files stay in "Game" */
        snprintf(stg, sizeof stg, "%s/stg2", d); mkdir(stg, 0755);
        snprintf(dst, sizeof dst, "%s/Disc", stg); mkdir(dst, 0755);
        snprintf(f, sizeof f, "%s/Disc/Inner", stg); mkdir(f, 0755);
        snprintf(f, sizeof f, "%s/Disc/Inner/a.cue", stg); put(f, "c");
        snprintf(f, sizeof f, "%s/Disc/Inner/a.bin", stg); put(f, "b");
        CHECK(add_settle_unpacked(stg, "Disc", &cart, out, sizeof out) == 0);
        snprintf(f, sizeof f, "%s/Disc/a.cue", stg);
        CHECK(!strcmp(out, dst) && access(f, F_OK) == 0);
        snprintf(f, sizeof f, "%s/Disc/Inner", stg);
        CHECK(access(f, F_OK) != 0);
        /* a wrapper folder with the same name as its only child folder */
        snprintf(stg, sizeof stg, "%s/stg3", d); mkdir(stg, 0755);
        snprintf(f, sizeof f, "%s/Same", stg); mkdir(f, 0755);
        snprintf(f, sizeof f, "%s/Same/Same", stg); mkdir(f, 0755);
        snprintf(f, sizeof f, "%s/Same/Same/x.bin", stg); put(f, "x");
        snprintf(f, sizeof f, "%s/Same/Same/y.bin", stg); put(f, "y");
        CHECK(add_settle_unpacked(stg, "Same", &cart, out, sizeof out) == 0);
        snprintf(f, sizeof f, "%s/Same/x.bin", stg); CHECK(access(f, F_OK) == 0);
        /* a single file that the system does not list stays in its folder */
        snprintf(stg, sizeof stg, "%s/stg4", d); mkdir(stg, 0755);
        snprintf(f, sizeof f, "%s/Z", stg); mkdir(f, 0755);
        snprintf(f, sizeof f, "%s/Z/readme.txt", stg); put(f, "t");
        CHECK(add_settle_unpacked(stg, "Z", &cart, out, sizeof out) == 0);
        snprintf(f, sizeof f, "%s/Z/readme.txt", stg); CHECK(access(f, F_OK) == 0);
        /* a lone folder next to download-site notes: the notes stay out, the folder level goes */
        snprintf(stg, sizeof stg, "%s/stg5", d); mkdir(stg, 0755);
        snprintf(dst, sizeof dst, "%s/Site", stg); mkdir(dst, 0755);
        snprintf(f, sizeof f, "%s/Site/Quest", stg); mkdir(f, 0755);
        snprintf(f, sizeof f, "%s/Site/Quest/q.adf", stg); put(f, "a");
        snprintf(f, sizeof f, "%s/Site/Quest/q2.adf", stg); put(f, "a");
        snprintf(f, sizeof f, "%s/Site/About THE SITE.TXT", stg); put(f, "n");
        snprintf(f, sizeof f, "%s/Site/Get more.url", stg); put(f, "n");
        snprintf(f, sizeof f, "%s/Site/README", stg); put(f, "n");
        snprintf(f, sizeof f, "%s/Site/cover.JPG", stg); put(f, "n");
        CHECK(add_settle_unpacked(stg, "Site", &cart, out, sizeof out) == 0);
        snprintf(f, sizeof f, "%s/Site/q.adf", stg); CHECK(access(f, F_OK) == 0);
        snprintf(f, sizeof f, "%s/Site/Quest", stg); CHECK(access(f, F_OK) != 0);
        snprintf(f, sizeof f, "%s/Site/About THE SITE.TXT", stg); CHECK(access(f, F_OK) != 0);
        snprintf(f, sizeof f, "%s/Site/Get more.url", stg); CHECK(access(f, F_OK) != 0);
        snprintf(f, sizeof f, "%s/Site/README", stg); CHECK(access(f, F_OK) != 0);
        snprintf(f, sizeof f, "%s/Site/cover.JPG", stg); CHECK(access(f, F_OK) != 0);
        /* a lone folder next to a single ROM the system lists: the notes go, then the ROM moves up */
        snprintf(stg, sizeof stg, "%s/stg6", d); mkdir(stg, 0755);
        snprintf(dst, sizeof dst, "%s/R", stg); mkdir(dst, 0755);
        snprintf(f, sizeof f, "%s/R/G", stg); mkdir(f, 0755);
        snprintf(f, sizeof f, "%s/R/G/g.gba", stg); put(f, "r");
        snprintf(f, sizeof f, "%s/R/info.nfo", stg); put(f, "n");
        CHECK(add_settle_unpacked(stg, "R", &cart, out, sizeof out) == 1);
        snprintf(f, sizeof f, "%s/g.gba", stg); CHECK(access(f, F_OK) == 0);
        /* a lone folder next to a file that is not a note: today's behaviour, nothing moves or goes */
        snprintf(stg, sizeof stg, "%s/stg7", d); mkdir(stg, 0755);
        snprintf(dst, sizeof dst, "%s/K", stg); mkdir(dst, 0755);
        snprintf(f, sizeof f, "%s/K/G", stg); mkdir(f, 0755);
        snprintf(f, sizeof f, "%s/K/G/g.bin", stg); put(f, "r");
        snprintf(f, sizeof f, "%s/K/info.txt", stg); put(f, "n");
        snprintf(f, sizeof f, "%s/K/setup.exe", stg); put(f, "x");
        CHECK(add_settle_unpacked(stg, "K", &cart, out, sizeof out) == 0);
        snprintf(f, sizeof f, "%s/K/G/g.bin", stg); CHECK(access(f, F_OK) == 0);
        snprintf(f, sizeof f, "%s/K/info.txt", stg); CHECK(access(f, F_OK) == 0);
        /* two folders next to a note: no lone folder */
        snprintf(stg, sizeof stg, "%s/stg8", d); mkdir(stg, 0755);
        snprintf(dst, sizeof dst, "%s/T", stg); mkdir(dst, 0755);
        snprintf(f, sizeof f, "%s/T/A", stg); mkdir(f, 0755);
        snprintf(f, sizeof f, "%s/T/B", stg); mkdir(f, 0755);
        snprintf(f, sizeof f, "%s/T/info.txt", stg); put(f, "n");
        CHECK(add_settle_unpacked(stg, "T", &cart, out, sizeof out) == 0);
        snprintf(f, sizeof f, "%s/T/A", stg); CHECK(access(f, F_OK) == 0);
        snprintf(f, sizeof f, "%s/T/info.txt", stg); CHECK(access(f, F_OK) == 0);
        /* the disc spellings of the Amiga sets group */
        const char *dn[4] = { "Game X v1 Disk 1 of 4.adf", "Game X v1 Disk 2 of 4.adf", "Game X v1 Disk 3 of 4.adf", "Game X v1 Disk 4 of 4.adf" };
        int gr[4], di[4];
        CHECK(add_disc_groups(dn, 4, gr, di) == 1 && gr[3] == 0 && di[3] == 4);
        /* a plain add of disc 2 next to disc 1 is recognised as a sibling disc */
        CHECK(add_disc_sibling("Game X v1 Disk 2 of 4.adf", "Game X v1 Disk 1 of 4.adf") == 1);
        CHECK(add_disc_sibling("Game X v1 Disk 2 of 4.adf", "Game X v1 Disk 2 of 4.adf") == 0);
        CHECK(add_disc_sibling("Game X v1 Disk 2 of 4.adf", "Other Disk 1 of 4.adf") == 0);
        CHECK(add_disc_sibling("Game X.adf", "Game X Disk 1.adf") == 0);
    }
    {   /* files a .cue / .gdi names travel with it; the m3u writer never lists an .m3u */
        const char *cue = "REM x\r\nFILE \"Game X (Disc 1) (Track 1).bin\" BINARY\n  TRACK 01 MODE2/2352\nFILE plain.bin BINARY\nFILE \"../evil.bin\" BINARY\n";
        const char *q = cue; char o[200];
        CHECK(add_ref_next(&q, 0, o, sizeof o) == 1 && !strcmp(o, "Game X (Disc 1) (Track 1).bin"));
        CHECK(add_ref_next(&q, 0, o, sizeof o) == 1 && !strcmp(o, "plain.bin"));
        CHECK(add_ref_next(&q, 0, o, sizeof o) == 1 && !strcmp(o, "../evil.bin") && !add_ref_safe(o));
        CHECK(add_ref_next(&q, 0, o, sizeof o) == 0);
        const char *gdi = "3\n1 0 4 2352 track01.bin 0\n2 450 0 2352 \"track 02.raw\" 0\n3 45000 4 2352 track03.bin 0\n";
        q = gdi;
        CHECK(add_ref_next(&q, 1, o, sizeof o) == 1 && !strcmp(o, "track01.bin"));
        CHECK(add_ref_next(&q, 1, o, sizeof o) == 1 && !strcmp(o, "track 02.raw"));
        CHECK(add_ref_next(&q, 1, o, sizeof o) == 1 && !strcmp(o, "track03.bin"));
        CHECK(add_ref_next(&q, 1, o, sizeof o) == 0);
        CHECK(add_ref_safe("a b.bin") && !add_ref_safe("") && !add_ref_safe("..") && !add_ref_safe("a/b.bin") && !add_ref_safe("/etc/x") && !add_ref_safe("a\\b.bin"));
        const char *mn[3] = { "G (Disc 1).cue", "G.m3u", "G (Disc 2).cue" };
        int md[3] = { 1, 2, 2 }, mg[3] = { 0, 0, 0 }; char m3[300], tt[64];
        CHECK(add_disc_m3u(mn, md, 3, mg, 0, m3, sizeof m3, tt, 0) == 2 && !strstr(m3, ".m3u") && strstr(m3, "G (Disc 1).cue") && strstr(m3, "G (Disc 2).cue"));
        /* a .cue added next to disc 1 (.cue + .bin): the bundle is the two .cue files, not the .bin */
        const char *lib[2] = { "Game X (Disc 1).cue", "Game X (Disc 1).bin" }, *mm[8];
        CHECK(add_disc_find_sibling("Game X (Disc 2).cue", lib, 2) == 0);
        CHECK(add_disc_find_sibling("Game X (Disc 2).CUE", lib, 2) == 0);
        CHECK(add_disc_find_sibling("Game X (Disc 2).cue", lib + 1, 1) == -1);
        CHECK(add_disc_members("Game X (Disc 2).cue", lib, 2, mm, 8) == 2 && !strcmp(mm[0], "Game X (Disc 2).cue") && !strcmp(mm[1], "Game X (Disc 1).cue"));
        int g2[2], d2[2];
        CHECK(add_disc_groups(mm, 2, g2, d2) > 0);
    }
    {   /* an .mdf needs its .mds beside it (the core refuses the image without it) */
        char o[64];
        CHECK(add_sidecar_name("G [PAL].mdf", o, sizeof o) == 1 && !strcmp(o, "G [PAL].mds"));
        CHECK(add_sidecar_name("G.MDF", o, sizeof o) == 1 && !strcmp(o, "G.MDS"));
        CHECK(add_sidecar_name("G.bin", o, sizeof o) == 0 && add_sidecar_name("mdf", o, sizeof o) == 0 && add_sidecar_name("G.mdf", o, 5) == 0);
    }
    {   /* The per-system bundle format.  Amiga: a .uae (the core reads no .m3u); elsewhere an .m3u */
        AddSys am = { "amiga", "Amiga", "adf,dms,zip,hdf,lha,uae", "/media/lib/amiga" };
        AddSys ps = { "psx", "PlayStation", "m3u,cue,chd", "/media/lib/psx" };
        AddSys nb = { "nes", "NES", "nes,zip", "/media/lib/nes" };
        const AddBundleFmt *fa = add_bundle_fmt(&am, "Game (Disk 1 of 3).adf"), *fp = add_bundle_fmt(&ps, "G (Disc 1).cue");
        CHECK(fa && !strcmp(fa->ext, "uae") && fp && !strcmp(fp->ext, "m3u") && !add_bundle_fmt(&nb, "a.nes"));
        CHECK(!add_bundle_fmt(&am, "Game.zip") && !add_bundle_fmt(&am, "Game.hdf"));          /* not a floppy: no bundle */
        CHECK(add_bundle_fmt(&am, "Game (Disk 1 of 3).ADF") && add_bundle_fmt(&am, "Game.dms"));
        const char *n3[3] = { "Game (Disk 3 of 3).adf", "Game (Disk 1 of 3).adf", "Game (Disk 2 of 3).adf" };
        int g3[3], d3[3];
        CHECK(add_disc_groups(n3, 3, g3, d3) == 1);
        char o[1024], t[64];
        CHECK(add_bundle_write(fa, "/media/lib/amiga", n3, d3, 3, g3, 0, o, sizeof o, t, sizeof t) == 3);
        CHECK(!strcmp(o, "nr_floppies=3\nfloppy0=/media/lib/amiga/Game (Disk 1 of 3).adf\nfloppy1=/media/lib/amiga/Game (Disk 2 of 3).adf\n"
                         "floppy2=/media/lib/amiga/Game (Disk 3 of 3).adf\n") && !strcmp(t, "Game"));
        const char *n6[6] = { "G (Disk 6 of 6).adf", "G (Disk 2 of 6).adf", "G (Disk 1 of 6).adf", "G (Disk 5 of 6).adf", "G (Disk 4 of 6).adf", "G (Disk 3 of 6).adf" };
        int g6[6], d6[6];
        CHECK(add_disc_groups(n6, 6, g6, d6) == 1);
        CHECK(add_bundle_write(fa, "/r", n6, d6, 6, g6, 0, o, sizeof o, t, sizeof t) == 6);
        CHECK(!strcmp(o, "nr_floppies=4\nfloppy0=/r/G (Disk 1 of 6).adf\nfloppy1=/r/G (Disk 2 of 6).adf\nfloppy2=/r/G (Disk 3 of 6).adf\nfloppy3=/r/G (Disk 4 of 6).adf\n"));
        const char *nc[2] = { "G (Disc 2).cue", "G (Disc 1).cue" };
        int gc[2], dc[2];
        CHECK(add_disc_groups(nc, 2, gc, dc) == 1);
        CHECK(add_bundle_write(fp, "/media/lib/psx", nc, dc, 2, gc, 0, o, sizeof o, t, sizeof t) == 2 && !strcmp(o, "G (Disc 1).cue\nG (Disc 2).cue\n"));
        CHECK(add_bundle_write(fa, "/r", n3, d3, 3, g3, 0, o, 20, t, sizeof t) == -1);       /* too small: refused */
        /* the lines a .uae lists (the picker hides those images) */
        const char *u = "nr_floppies=2\r\nfloppy0=/a/b/Disk 1.adf\nfloppy1=Disk 2.adf\nchipmem_size=4\n";
        const char *q = u; char l[200];
        CHECK(add_uae_image_next(&q, l, sizeof l) == 1 && !strcmp(l, "/a/b/Disk 1.adf"));
        CHECK(add_uae_image_next(&q, l, sizeof l) == 1 && !strcmp(l, "Disk 2.adf"));
        CHECK(add_uae_image_next(&q, l, sizeof l) == 0);
    }
    char cmd[400]; snprintf(cmd, sizeof cmd, "rm -rf %s", d); if (system(cmd)) {}
    printf(fails ? "FAILED %d\n" : "retro_add_test: all ok\n", fails);
    return fails ? 1 : 0;
}
