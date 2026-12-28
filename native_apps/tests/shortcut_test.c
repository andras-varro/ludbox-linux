/* Host test for common/shortcut.h and the shortcut rules of common/tile_set.h / app_manifest.h.
 *   cd native_apps && gcc -Wall -Wextra -I common -o /tmp/shortcut_test tests/shortcut_test.c && /tmp/shortcut_test
 *
 *   A  retro manifest: name, exec (the wrapper), icon, marker, target; the wrapper execs the picker with the game
 *   B  retro icon: the system's icon is copied; a missing one falls back to the picker's icon
 *   C  wine manifest: the same exec and args as the Wine tile, the game's name, the marker, no settings=
 *   D  wine icon: copied from the tile; a tile with none gets a generated one
 *   E  removable rule: only a shortcut can be removed; removing deletes manifest, wrapper and icon, nothing else
 *   F  dead target: a shortcut whose ROM or start script is gone is not a tile; a plain manifest is unaffected
 *   G  the tile menu: ADD TO HOME on a tile with settings= (not on a shortcut), REMOVE only on a shortcut
 *   N  negative controls: an ordinary manifest is not removable; a live target loads
 */
#include "shortcut.h"
#ifdef SHORTCUT_EDIT_STUB   /* the failing first run: the editing calls do nothing */
#define EDIT_RENAME(d, s, n) ((void)(d), (void)(s), (void)(n), -1)
#define EDIT_ICON(d, s, i) ((void)(d), (void)(s), (void)(i), -1)
#define EDIT_LIST(a, b, o, m) ((void)(a), (void)(b), (void)(o), (void)(m), 0)
#else
#define EDIT_RENAME shortcut_rename
#define EDIT_ICON shortcut_set_icon
#define EDIT_LIST shortcut_icon_list
#endif
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define SAME(a, b) do { const char *a_ = (a); if (!a_ || strcmp(a_, (b)) != 0) { printf("FAIL line %d: \"%s\" != \"%s\"\n", __LINE__, a_ ? a_ : "(null)", (b)); fails++; } } while (0)

static char root[256], home[300], cellar[300], list[320], pic[320], rom[320], icon_sys[320], icon_fb[320];

static void put(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); }
}
static bool exists(const char *p) { return access(p, F_OK) == 0; }
static char run_verb[32], run_stem[64];
static int fake_run(const char *verb, const char *stem) { snprintf(run_verb, sizeof run_verb, "%s", verb); snprintf(run_stem, sizeof run_stem, "%s", stem); return 0; }
static long size_of(const char *p) { struct stat st; return stat(p, &st) == 0 ? (long)st.st_size : -1; }
static char *slurp(const char *p) { return hidden_apps_load(p); }

static void fresh(void) {
    char cmd[1000];
    snprintf(cmd, sizeof cmd, "rm -rf '%s' && mkdir -p '%s' '%s'", root, home, cellar);
    if (system(cmd) != 0) printf("setup failed\n");
    snprintf(list, sizeof list, "%s/hidden_apps.list", home);
    snprintf(pic, sizeof pic, "%s/retro_picker", root);
    put(pic, "#!/bin/sh\n"); chmod(pic, 0755);
    snprintf(rom, sizeof rom, "%s/it's a game.d64", root);     /* a quote and spaces: the wrapper must survive them */
    put(rom, "rom");
    snprintf(icon_sys, sizeof icon_sys, "%s/c64.ppm", root);
    put(icon_sys, "P6\n1 1\n255\n\1\2\3");
    snprintf(icon_fb, sizeof icon_fb, "%s/retro_picker.ppm", root);
    put(icon_fb, "P6\n1 1\n255\n\7\7\7");
}

/* A Wine Cellar tile as winentries.sh writes it: <id>.app, <id>.sh, <id>.ppm. */
static void wine_tile(const char *id, bool with_icon) {
    char p[400], t[800];
    snprintf(p, sizeof p, "%s/%s.sh", cellar, id);
    put(p, "#!/bin/sh\n"); chmod(p, 0755);
    snprintf(p, sizeof p, "%s/%s.ppm", cellar, id);
    if (with_icon) put(p, "P6\n1 1\n255\n\4\5\6");
    snprintf(p, sizeof p, "%s/%s.app", cellar, id);
    snprintf(t, sizeof t, "name=Some Game\nexec=/bin/sh\nprivileged=yes\n%sargs=none\nsettings=/opt/games/control_panel --game-settings\n",
             with_icon ? "icon=" : "");
    if (with_icon) snprintf(t, sizeof t, "name=Some Game\nexec=/bin/sh\nprivileged=yes\nicon=%s/%s.ppm\nargs=none\nsettings=/opt/games/control_panel --game-settings\n",
                            cellar, id);
    put(p, t);
}

static int load_tiles(TileSet *s, const char *dir) {
    tile_set_init(s, list);
    tile_set_scan(s, dir, true);
    tile_set_compose(s);
    return s->n;
}

int main(void) {
    tile_set_folder_helper = "/bin/sh";   /* the helper path does not exist on the host; any runnable file stands in */
    snprintf(root, sizeof root, "/tmp/shortcut_test_%d", (int)getpid());
    snprintf(home, sizeof home, "%s/home", root);
    snprintf(cellar, sizeof cellar, "%s/cellar", root);
    char stem[64], p[700], *txt;
    AppManifest m;

    /* A, B: retro */
    fresh();
    CHECK(shortcut_write_retro(home, "My Game", "c64", rom, pic, icon_sys, icon_fb, stem, sizeof stem) == 0);
    snprintf(p, sizeof p, "%s/%s.app", home, stem);
    CHECK(app_manifest_load(p, &m) == 0);
    SAME(m.name, "My Game");
    CHECK(m.shortcut);
    SAME(m.target, rom);
    snprintf(p, sizeof p, "%s/%s.sh", home, stem);
    SAME(m.exec_path, p);
    txt = slurp(p);
    CHECK(txt && strstr(txt, pic) && strstr(txt, "--play") && strstr(txt, "'c64'") && strstr(txt, "it'\\''s a game.d64"));
    free(txt);
    snprintf(p, sizeof p, "%s/%s.ppm", home, stem);
    SAME(m.icon_path, p);
    CHECK(size_of(p) == size_of(icon_sys));
    char stem2[64];
    CHECK(shortcut_write_retro(home, "My Game", "c64", rom, pic, "/nonexistent.ppm", icon_fb, stem2, sizeof stem2) == 0);
    SAME(stem2, stem);                                          /* same game: same shortcut, overwritten */
    CHECK(size_of(p) == size_of(icon_fb));                      /* B: the fallback icon */
    TileSet s;
    CHECK(load_tiles(&s, home) == 1);
    tile_set_free(&s);

    /* C, D: wine */
    fresh();
    wine_tile("w-abc", true);
    wine_tile("w-noicon", false);
    {   /* a source another account wrote: plain tile naming a program is refused */
        AppManifest bad = {0};
        snprintf(bad.name, sizeof bad.name, "X");
        snprintf(bad.exec_path, sizeof bad.exec_path, "/bin/ls");
        char bs[64];
        CHECK(shortcut_write_wine(home, &bad, cellar, "w-bad", bs, sizeof bs) != 0);
        bad.privileged = true;
        CHECK(shortcut_write_wine(home, &bad, cellar, "w-bad", bs, sizeof bs) != 0);
    }
    char src[700];
    snprintf(src, sizeof src, "%s/w-abc.app", cellar);
    AppManifest wm;
    CHECK(app_manifest_load(src, &wm) == 0);
    CHECK(shortcut_write_wine(home, &wm, cellar, "w-abc", stem, sizeof stem) == 0);
    snprintf(p, sizeof p, "%s/%s.app", home, stem);
    AppManifest sm;
    CHECK(app_manifest_load(p, &sm) == 0);
    SAME(sm.name, "Some Game");
    SAME(sm.exec_path, wm.exec_path);
    CHECK(sm.args == ARG_NONE && sm.shortcut && !sm.settings[0]);
    snprintf(p, sizeof p, "%s/%s.ppm", home, stem);
    SAME(sm.icon_path, p);
    CHECK(size_of(p) == size_of(wm.icon_path));
    snprintf(src, sizeof src, "%s/w-noicon.app", cellar);
    CHECK(app_manifest_load(src, &wm) == 0);
    CHECK(shortcut_write_wine(home, &wm, cellar, "w-noicon", stem2, sizeof stem2) == 0);
    snprintf(p, sizeof p, "%s/%s.ppm", home, stem2);
    CHECK(size_of(p) > 96 * 96 * 3);                            /* D: generated, a 96x96 P6 */
    CHECK(strcmp(stem, stem2) != 0);
    /* D2: the home grid's merged scan shows the Wine shortcut (privileged, helper exec, target stem) and nothing else privileged */
    {
        char sysd[700], q[700];
        snprintf(sysd, sizeof sysd, "%s/emptysys", root);
        mkdir(sysd, 0755);
        TileSet ms;
        tile_set_init(&ms, list);
        CHECK(tile_set_scan_merged(&ms, sysd, home, true) == 2);
        int wi = -1;
        for (int k = 0; k < ms.n; k++) if (ms.t[k].m.shortcut && ms.t[k].m.privileged) wi = k;
        CHECK(wi >= 0 && strcmp(ms.t[wi].stem, stem) == 0);
        tile_set_free(&ms);
        snprintf(q, sizeof q, "%s/evil1.app", home);       /* privileged, not a shortcut */
        put(q, "name=E1\nexec=/bin/sh\nprivileged=yes\n");
        snprintf(q, sizeof q, "%s/evil2.app", home);       /* privileged shortcut naming another program */
        snprintf(p, sizeof p, "%s/w-abc.app", cellar);
        { char t[900]; snprintf(t, sizeof t, "name=E2\nexec=/bin/ls\nprivileged=yes\nshortcut=yes\ntarget=%s\n", p); put(q, t); }
        snprintf(q, sizeof q, "%s/evil3.app", home);       /* helper exec, but a target that is not a plain stem */
        { char t[900]; snprintf(t, sizeof t, "name=E3\nexec=/bin/sh\nprivileged=yes\nshortcut=yes\ntarget=%s/a b.app\n", cellar); snprintf(p, sizeof p, "%s/a b.app", cellar); put(p, "x"); put(q, t); }
        tile_set_init(&ms, list);
        CHECK(tile_set_scan_merged(&ms, sysd, home, true) == 2);
        tile_set_free(&ms);
        snprintf(q, sizeof q, "%s/evil1.app", home); unlink(q); snprintf(q, sizeof q, "%s/evil2.app", home); unlink(q);
        snprintf(q, sizeof q, "%s/evil3.app", home); unlink(q); unlink(p);
    }

    /* E: removable rule */
    CHECK(load_tiles(&s, home) == 2);
    CHECK(tile_set_can_remove(&s, 0) && tile_set_can_remove(&s, 1));
    char keep[700];
    snprintf(keep, sizeof keep, "%s/other.txt", home);
    put(keep, "x");
    snprintf(p, sizeof p, "%s/%s.sh", home, stem);
    put(p, "#!/bin/sh\n");
    char ordp[700], *otxt;
    snprintf(ordp, sizeof ordp, "%s/%s", home, APP_ORDER_FILE);
    snprintf(p, sizeof p, "%s\n%s\n", stem, stem2);
    put(ordp, p);
    int i0 = s.t[0].stem[0] && !strcmp(s.t[0].stem, stem) ? 0 : 1;
    CHECK(tile_set_remove(&s, i0) == 0);
    CHECK(s.n == 1);
    snprintf(p, sizeof p, "%s/%s.app", home, stem);
    CHECK(!exists(p));
    snprintf(p, sizeof p, "%s/%s.ppm", home, stem);
    CHECK(!exists(p));
    snprintf(p, sizeof p, "%s/%s.sh", home, stem);
    CHECK(!exists(p));
    CHECK(exists(keep));
    snprintf(p, sizeof p, "%s/%s.app", home, stem2);
    CHECK(exists(p));                                            /* the other shortcut stays */
    otxt = slurp(ordp);                                          /* the order file no longer lists the removed stem */
    CHECK(otxt && !strstr(otxt, stem) && strstr(otxt, stem2));
    free(otxt);
    tile_set_free(&s);

    /* N: an ordinary manifest is not removable and tile_set_remove refuses it */
    fresh();
    snprintf(p, sizeof p, "%s/plain.app", home);
    put(p, "name=Plain\nexec=/bin/sh\n");
    CHECK(load_tiles(&s, home) == 1);
    CHECK(!s.t[0].m.shortcut && !tile_set_can_remove(&s, 0));
    CHECK(tile_set_remove(&s, 0) != 0 && exists(p) && s.n == 1);
    CHECK(!tile_set_can_remove(&s, 5) && !tile_set_can_remove(&s, -1));
    tile_set_free(&s);

    /* N2: a tile that names removeverb= is removable only through the helper runner, which gets the verb and stem; the files stay;
     * a hint shows only where REMOVE is missing */
    fresh();
    snprintf(p, sizeof p, "%s/w-rm.app", home);
    put(p, "name=Added\nexec=/bin/sh\nremoveverb=wine-remove\n");
    snprintf(p, sizeof p, "%s/w-lnk.app", home);
    put(p, "name=Linked\nexec=/bin/sh\nremovehint=UNINSTALL IN WINDOWS TO REMOVE\n");
    CHECK(load_tiles(&s, home) == 2);
    int ri = !strcmp(s.t[0].stem, "w-rm") ? 0 : 1, li = 1 - ri;
    CHECK(tile_set_can_remove(&s, ri) && !tile_set_can_remove(&s, li));
    CHECK(tile_set_remove_hint(&s, ri)[0] == 0 && strstr(tile_set_remove_hint(&s, li), "WINDOWS"));
    CHECK(tile_set_remove(&s, li) != 0 && tile_set_remove(&s, ri) != 0 && s.n == 2);   /* no runner: refused */
    snprintf(p, sizeof p, "%s/w-rm.app", home);
    CHECK(tile_set_remove_with(&s, ri, fake_run) == 0 && s.n == 1 && exists(p) && !strcmp(run_verb, "wine-remove") && !strcmp(run_stem, "w-rm"));
    tile_set_free(&s);

    /* F: dead target */
    fresh();
    CHECK(shortcut_write_retro(home, "My Game", "c64", rom, pic, icon_sys, icon_fb, stem, sizeof stem) == 0);
    wine_tile("w-abc", true);
    snprintf(src, sizeof src, "%s/w-abc.app", cellar);
    CHECK(app_manifest_load(src, &wm) == 0);
    CHECK(shortcut_write_wine(home, &wm, cellar, "w-abc", stem2, sizeof stem2) == 0);
    CHECK(load_tiles(&s, home) == 2);                            /* N: both targets live */
    tile_set_free(&s);
    unlink(rom);                                                 /* the USB stick is out */
    CHECK(load_tiles(&s, home) == 1);
    tile_set_free(&s);
    snprintf(p, sizeof p, "%s/w-abc.app", cellar);                /* the game is uninstalled */
    unlink(p);
    CHECK(load_tiles(&s, home) == 0);
    tile_set_free(&s);
    put(rom, "rom");                                             /* the stick is back: the tile is back */
    CHECK(load_tiles(&s, home) == 1);
    tile_set_free(&s);

    /* G: the tile menu */
    fresh();
    wine_tile("w-abc", true);
    snprintf(src, sizeof src, "%s/w-abc.app", cellar);
    CHECK(app_manifest_load(src, &wm) == 0);
    CHECK(shortcut_write_wine(home, &wm, cellar, "w-abc", stem, sizeof stem) == 0);
    snprintf(p, sizeof p, "%s/plain.app", home);
    put(p, "name=Plain\nexec=/bin/sh\n");
    CHECK(load_tiles(&s, cellar) == 1);
    TileAct acts[6];
    int n = tile_set_menu(&s, 0, acts), has_add = 0, has_rm = 0;
    for (int k = 0; k < n; k++) { has_add += acts[k] == TILE_ACT_ADDHOME; has_rm += acts[k] == TILE_ACT_REMOVE; }
    CHECK(has_add == 1 && has_rm == 0 && acts[n - 1] == TILE_ACT_APPS && n <= 6);
    tile_set_free(&s);
    CHECK(load_tiles(&s, home) == 2);
    for (int i = 0; i < s.n; i++) {
        n = tile_set_menu(&s, i, acts);
        has_add = has_rm = 0;
        for (int k = 0; k < n; k++) { has_add += acts[k] == TILE_ACT_ADDHOME; has_rm += acts[k] == TILE_ACT_REMOVE; }
        CHECK(has_add == 0);
        CHECK(has_rm == (s.t[i].m.shortcut ? 1 : 0));
    }
    tile_set_free(&s);

    /* W: a Wine shortcut names its source tile; deleting that (the game uninstalled) hides the shortcut */
    fresh();
    wine_tile("w-abc", true);
    snprintf(src, sizeof src, "%s/w-abc.app", cellar);
    CHECK(app_manifest_load(src, &wm) == 0);
    CHECK(shortcut_write_wine(home, &wm, cellar, "w-abc", stem, sizeof stem) == 0);
    snprintf(p, sizeof p, "%s/%s.app", home, stem);
    CHECK(app_manifest_load(p, &sm) == 0);
    CHECK(unlink(src) == 0);
    CHECK(app_manifest_load(p, &sm) == -1);


    /* H: RENAME, ICON..., the icon list */
    fresh();
    CHECK(shortcut_write_retro(home, "My Game", "c64", rom, pic, icon_sys, icon_fb, stem, sizeof stem) == 0);
    CHECK(EDIT_RENAME(home, stem, "  New Name  ") == 0);
    snprintf(p, sizeof p, "%s/%s.app", home, stem);
    CHECK(app_manifest_load(p, &m) == 0);
    SAME(m.name, "New Name");
    CHECK(m.shortcut);                                /* the other keys survive */
    CHECK(m.exec_path[0] != '\0');
    CHECK(EDIT_RENAME(home, stem, "   ") != 0);       /* empty keeps the old name */
    CHECK(EDIT_RENAME(home, stem, "a\nb") != 0);
    CHECK(app_manifest_load(p, &m) == 0);
    SAME(m.name, "New Name");
    char icon_new[320];
    snprintf(icon_new, sizeof icon_new, "%s/other.ppm", root);
    put(icon_new, "P6\n1 1\n255\n\11\12\13");
    CHECK(EDIT_ICON(home, stem, icon_new) == 0);
    CHECK(app_manifest_load(p, &m) == 0);
    snprintf(p, sizeof p, "%s/%s.ppm", home, stem);
    SAME(m.icon_path, p);
    txt = slurp(p);
    CHECK(txt && strstr(txt, "\11\12\13") != NULL);
    free(txt);
    CHECK(EDIT_ICON(home, stem, "") == 0);            /* the generic window icon */
    CHECK(size_of(p) > 1000);
    CHECK(EDIT_ICON(home, stem, "/nonexistent.ppm") != 0);
    CHECK(size_of(p) > 1000);                          /* a failed copy leaves the icon alone */
    ShortcutIcon ic[SHORTCUT_ICON_MAX];
    int ni = EDIT_LIST(root, home, ic, SHORTCUT_ICON_MAX);
    CHECK(ni >= 4);                                    /* WINDOW, c64, retro_picker, other, the shortcut's own */
    SAME(ic[0].label, "WINDOW");
    bool has_c64 = false;
    for (int i = 0; i < ni; i++) if (strcmp(ic[i].label, "C64") == 0 && strcmp(ic[i].path, icon_sys) == 0) has_c64 = true;
    CHECK(has_c64);
    bool has_own = false;
    for (int i = 0; i < ni; i++) if (strcmp(ic[i].label, "New Name") == 0) has_own = true;
    CHECK(has_own);

    /* A manifest that does not fit is refused, not written with its target line cut off. */
    static char longname[1500];
    memset(longname, 'N', sizeof longname - 1);
    CHECK(shortcut_write_retro(home, longname, "c64", rom, pic, icon_sys, icon_fb, stem, sizeof stem) == -1);

    snprintf(p, sizeof p, "rm -rf '%s'", root);
    if (system(p) != 0) printf("cleanup failed\n");
    if (fails) { printf("%d FAILED\n", fails); return 1; }
    printf("shortcut_test: all passed\n");
    return 0;
}
