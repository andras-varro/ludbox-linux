/* allowed_logic_test.c - the ALLOWED checklist: what is offered, what is ticked, what a tick does on disk. */
#include "../control_panel/allowed_logic.h"
#include "../common/profiles.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

static char home[256];

static void put(const char *path, const char *text, int mode) {
    char d[512];
    snprintf(d, sizeof d, "mkdir -p \"$(dirname '%s')\"", path);
    if (system(d) != 0) return;
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); }
    chmod(path, mode);
}
static int has(const char *path) { return access(path, F_OK) == 0; }
static char *slurp(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "r");
    size_t n = f ? fread(buf, 1, cap - 1, f) : 0;
    buf[n] = 0;
    if (f) fclose(f);
    return buf;
}
static int find(const AllowedItem *it, int n, const char *stem, bool pin) {
    for (int i = 0; i < n; i++) if (!strcmp(it[i].stem, stem) && it[i].pin == pin) return i;
    return -1;
}

int main(void) {
    char sys[300], mroot[300], troot[300], mpin[400], tpin[400], p[800], t[1200], buf[2048];
    snprintf(home, sizeof home, "/tmp/allowed_test_%d", (int)getpid());
    snprintf(sys, sizeof sys, "%s/sys", home);
    snprintf(mroot, sizeof mroot, "%s/profiles/p1", home);
    snprintf(troot, sizeof troot, "%s/profiles/p2", home);
    snprintf(mpin, sizeof mpin, "%s/.config/arca/launcher/apps", mroot);
    snprintf(tpin, sizeof tpin, "%s/.config/arca/launcher/apps", troot);
    profiles_set_home(home);
    char cmd[400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", home); (void)!system(cmd);

    snprintf(p, sizeof p, "%s/bin_ok", home); put(p, "#!/bin/sh\n", 0755);
    snprintf(p, sizeof p, "%s/control_panel", home); put(p, "#!/bin/sh\n", 0755);
    snprintf(p, sizeof p, "%s/bin_noexec", home); put(p, "x", 0644);
    snprintf(t, sizeof t, "name=zebra\nexec=%s/bin_ok\n", home);
    snprintf(p, sizeof p, "%s/zebra.app", sys); put(p, t, 0644);
    snprintf(t, sizeof t, "name=Apple\nexec=%s/bin_ok\n", home);
    snprintf(p, sizeof p, "%s/apple.app", sys); put(p, t, 0644);
    snprintf(t, sizeof t, "name=Settings\nexec=%s/control_panel\n", home);
    snprintf(p, sizeof p, "%s/control_panel.app", sys); put(p, t, 0644);
    snprintf(t, sizeof t, "name=Sneaky\nexec=%s/control_panel\n", home);
    snprintf(p, sizeof p, "%s/sneaky.app", sys); put(p, t, 0644);
    snprintf(t, sizeof t, "name=Root\nexec=%s/bin_ok\nprivileged=yes\n", home);
    snprintf(p, sizeof p, "%s/rooty.app", sys); put(p, t, 0644);
    snprintf(t, sizeof t, "name=Broken\nexec=%s/bin_noexec\n", home);
    snprintf(p, sizeof p, "%s/broken.app", sys); put(p, t, 0644);

    /* a retro-style pin of p1: wrapper and icon beside the manifest, a ROM outside every profile folder */
    snprintf(p, sizeof p, "%s/rom.bin", home); put(p, "ROM", 0644);
    snprintf(p, sizeof p, "%s/sc-retro-1.sh", mpin); put(p, "#!/bin/sh\necho hi\n", 0755);
    snprintf(p, sizeof p, "%s/sc-retro-1.ppm", mpin); put(p, "P6", 0644);
    snprintf(t, sizeof t, "name=Retro Game\nexec=%s/sc-retro-1.sh\nicon=%s/sc-retro-1.ppm\nshortcut=yes\ntarget=%s/rom.bin\n", mpin, mpin, home);
    snprintf(p, sizeof p, "%s/sc-retro-1.app", mpin); put(p, t, 0644);
    snprintf(t, sizeof t, "name=Sysicon\nexec=%s/bin_ok\nicon=/opt/arca/icons/x.ppm\n", home);
    snprintf(p, sizeof p, "%s/sc-sys.app", mpin); put(p, t, 0644);
    snprintf(t, sizeof t, "name=Evil\nexec=%s/control_panel\n", home);
    snprintf(p, sizeof p, "%s/evil.app", mpin); put(p, t, 0644);
    snprintf(t, sizeof t, "name=Rooty Pin\nexec=%s/bin_ok\nprivileged=yes\n", home);
    snprintf(p, sizeof p, "%s/rpin.app", mpin); put(p, t, 0644);
    snprintf(p, sizeof p, "%s/profiles/p2/marker", home); put(p, "", 0644);

    AllowedCtx c = { "p2", sys, mpin, tpin, mroot, troot, true };
    AllowedItem it[ALLOWED_ITEMS_MAX];
    int n = allowed_build(&c, it, ALLOWED_ITEMS_MAX);
    CHECK(n == 4, "A1 two system apps and two pins are listed");
    CHECK(n >= 2 && !strcmp(it[0].stem, "apple") && !strcmp(it[1].stem, "zebra"), "A2 system apps sorted by name ignoring case");
    CHECK(find(it, n, "control_panel", false) < 0 && find(it, n, "sneaky", false) < 0, "A3 a denied app, or one that hides a denied exec, is never listed");
    CHECK(find(it, n, "rooty", false) < 0 && find(it, n, "rpin", true) < 0, "A4 a privileged manifest is never listed");
    CHECK(find(it, n, "broken", false) < 0, "A5 an app whose exec is not runnable is left out");
    CHECK(find(it, n, "evil", true) < 0, "A6 a pin that execs a denied program is never listed");
    CHECK(find(it, n, "sc-retro-1", true) >= 0 && find(it, n, "sc-sys", true) >= 0, "A7 the managing profile's pins are listed");
    CHECK(n >= 4 && !it[0].on && !it[1].on && !it[2].on && !it[3].on, "A8 nothing is ticked at first");

    int z = find(it, n, "zebra", false);
    CHECK(z >= 0 && allowed_apply(&c, &it[z], true) == 0, "B1 ticking a system app succeeds");
    char al[4][PROFILE_STEM_MAX];
    CHECK(profiles_allowed_load("p2", al, 4) == 1 && !strcmp(al[0], "zebra"), "B2 the stem is in the target's allowed file");
    n = allowed_build(&c, it, ALLOWED_ITEMS_MAX);
    CHECK(it[find(it, n, "zebra", false)].on, "B3 it now reads ticked");
    CHECK(allowed_apply(&c, &it[find(it, n, "zebra", false)], false) == 0 && profiles_allowed_load("p2", al, 4) == 0, "B4 unticking removes the stem");

    int r = find(it, n, "sc-retro-1", true);
    CHECK(r >= 0 && allowed_apply(&c, &it[r], true) == 0, "C1 ticking a pin copies it");
    snprintf(p, sizeof p, "%s/sc-retro-1.app", tpin);
    CHECK(has(p), "C2 the manifest is in the target's pin directory");
    snprintf(p, sizeof p, "%s/sc-retro-1.sh", tpin); CHECK(has(p) && access(p, X_OK) == 0, "C3 the wrapper came along, executable");
    snprintf(p, sizeof p, "%s/sc-retro-1.ppm", tpin); CHECK(has(p), "C4 the icon came along");
    snprintf(p, sizeof p, "%s/sc-retro-1.app", tpin);
    slurp(p, buf, sizeof buf);
    snprintf(t, sizeof t, "exec=%s/sc-retro-1.sh\n", tpin);
    CHECK(strstr(buf, t) != NULL, "C5 exec= names the copy");
    snprintf(t, sizeof t, "icon=%s/sc-retro-1.ppm\n", tpin);
    CHECK(strstr(buf, t) != NULL, "C6 icon= names the copy");
    snprintf(t, sizeof t, "target=%s/rom.bin\n", home);
    CHECK(strstr(buf, t) != NULL && strstr(buf, "shortcut=yes") != NULL, "C7 target= and the other keys are kept");
    CHECK(!strstr(buf, "profiles/p1"), "C8 no path into the managing profile is left in the copy");
    CHECK(profiles_allowed_load("p2", al, 4) == 0, "C9 a pin stem never goes into the allowed file");
    n = allowed_build(&c, it, ALLOWED_ITEMS_MAX);
    CHECK(it[find(it, n, "sc-retro-1", true)].on, "C10 the pin reads ticked");

    /* copy reachable only once: the target edits its copy, a second tick leaves the edit alone */
    { FILE *ef = fopen(p, "a"); if (ef) { fputs("note=Edited\n", ef); fclose(ef); } }
    CHECK(allowed_apply(&c, &it[find(it, n, "sc-retro-1", true)], true) == 0, "D1 a second tick succeeds");
    CHECK(strstr(slurp(p, buf, sizeof buf), "Edited") != NULL, "D2 a second tick does not overwrite the target's file");

    /* a system icon path is left as it is */
    int s = find(it, n, "sc-sys", true);
    CHECK(allowed_apply(&c, &it[s], true) == 0, "E1 a pin with a system icon is copied");
    snprintf(p, sizeof p, "%s/sc-sys.app", tpin);
    CHECK(strstr(slurp(p, buf, sizeof buf), "icon=/opt/arca/icons/x.ppm\n") != NULL, "E2 a system icon path is unchanged");

    /* unticking removes the target's copy and only that */
    snprintf(p, sizeof p, "%s/sc-retro-1.app", tpin);
    CHECK(allowed_apply(&c, &it[find(it, n, "sc-retro-1", true)], false) == 0, "F1 unticking a pin succeeds");
    CHECK(!has(p), "F2 the target's manifest is gone");
    snprintf(p, sizeof p, "%s/sc-retro-1.sh", tpin); CHECK(!has(p), "F3 the target's wrapper is gone");
    snprintf(p, sizeof p, "%s/sc-retro-1.ppm", tpin); CHECK(!has(p), "F4 the target's icon is gone");
    snprintf(p, sizeof p, "%s/sc-retro-1.app", mpin); CHECK(has(p), "F5 the source manifest is untouched");
    snprintf(p, sizeof p, "%s/sc-retro-1.sh", mpin); CHECK(has(p), "F6 the source wrapper is untouched");
    snprintf(p, sizeof p, "%s/sc-retro-1.ppm", mpin); CHECK(has(p), "F7 the source icon is untouched");
    snprintf(p, sizeof p, "%s/rom.bin", home); CHECK(has(p), "F8 the shared ROM is untouched");
    CHECK(allowed_apply(&c, &it[find(it, n, "sc-retro-1", true)], false) == 0, "F9 unticking again is a no-op success");

    /* a denied manifest handed in directly is refused, and a bad stem */
    AllowedItem bad = { "evil", "Evil", true, false };
    CHECK(allowed_apply(&c, &bad, true) == -1, "G1 a denied pin is refused");
    snprintf(p, sizeof p, "%s/evil.app", tpin); CHECK(!has(p), "G2 and nothing is written");
    AllowedItem dots = { "../x", "x", true, false };
    CHECK(allowed_apply(&c, &dots, true) == -1, "G3 a stem with a slash is refused");

    /* H  needs_touch: the home grid's rule, on a unit with no touchscreen the app is not offered */
    snprintf(t, sizeof t, "name=Touchy\nexec=%s/bin_ok\nrequires=touch\n", home);
    snprintf(p, sizeof p, "%s/touchy.app", sys); put(p, t, 0644);
    n = allowed_build(&c, it, ALLOWED_ITEMS_MAX);
    CHECK(find(it, n, "touchy", false) >= 0, "H1 a touch app is offered on a unit with touch");
    c.has_touch = false;
    n = allowed_build(&c, it, ALLOWED_ITEMS_MAX);
    CHECK(find(it, n, "touchy", false) < 0, "H2 and left out on a unit without");
    c.has_touch = true;

    /* I  a copied pin follows the allowed list: the manager unpins the original, the copy stays listed, ticked, removable */
    r = find(it, n, "sc-retro-1", true);
    CHECK(r >= 0 && allowed_apply(&c, &it[r], true) == 0, "I1 tick the pin again");
    snprintf(p, sizeof p, "%s/sc-retro-1.app", mpin); unlink(p);
    n = allowed_build(&c, it, ALLOWED_ITEMS_MAX);
    r = find(it, n, "sc-retro-1", true);
    CHECK(r >= 0 && it[r].on, "I2 the copy is still listed, ticked, with no original");
    CHECK(r >= 0 && allowed_apply(&c, &it[r], false) == 0, "I3 unticking it removes the copy");
    snprintf(p, sizeof p, "%s/sc-retro-1.app", tpin); CHECK(!has(p), "I4 the target's manifest is gone");
    n = allowed_build(&c, it, ALLOWED_ITEMS_MAX);
    CHECK(find(it, n, "sc-retro-1", true) < 0, "I5 and the row with it");

    snprintf(cmd, sizeof cmd, "rm -rf '%s'", home); (void)!system(cmd);
    printf(fails ? "allowed_logic_test: %d FAILED\n" : "allowed_logic_test: all passed\n", fails);
    return fails != 0;
}
