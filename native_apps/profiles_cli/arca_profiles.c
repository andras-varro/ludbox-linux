/* arca_profiles: admin and test tool for the profile registry (common/profiles.c).  Not a launcher tile.
 *   arca_profiles [--home DIR] list
 *   arca_profiles [--home DIR] add NAME [--first NAME] [--avatar N] [--restricted]
 *   arca_profiles [--home DIR] delete ID [--active ID]
 *   arca_profiles [--home DIR] rename ID NAME
 *   arca_profiles [--home DIR] show ID
 * The first add migrates the account's per-person data into p1, named by --first (default "Player 1"). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "profiles.h"

static int fail(const char *what, int rc) { fprintf(stderr, "arca_profiles: %s failed (%d)\n", what, rc); return 1; }

static int usage(void)
{
    fputs("usage: arca_profiles [--home DIR] list | add NAME [--first NAME] [--avatar N] [--restricted]\n"
          "                    | delete ID [--active ID] | rename ID NAME | show ID\n", stderr);
    return 2;
}

int main(int argc, char **argv)
{
    int a = 1;
    if (a + 1 < argc && !strcmp(argv[a], "--home")) { profiles_set_home(argv[a + 1]); a += 2; }
    if (a >= argc) return usage();
    const char *cmd = argv[a++];
    ProfileRegistry reg;
    int lr = profiles_load(&reg);
    if (lr < 0) return fail("load", lr);

    if (!strcmp(cmd, "list")) {
        if (lr == 1) { puts("no profiles"); return 0; }
        printf("next_id=%d\n", reg.next_id);
        for (int i = 0; i < reg.count; i++)
            printf("%s\t%s\t%d\t%s\n", reg.p[i].id, reg.p[i].name, reg.p[i].avatar, reg.p[i].kind == PROFILE_RESTRICTED ? "restricted" : "normal");
        return 0;
    }
    if (!strcmp(cmd, "add")) {
        if (a >= argc) return usage();
        const char *name = argv[a++], *first = "Player 1";
        int avatar = 2;
        ProfileKind kind = PROFILE_NORMAL;
        for (; a < argc; a++) {
            if (!strcmp(argv[a], "--first") && a + 1 < argc) first = argv[++a];
            else if (!strcmp(argv[a], "--avatar") && a + 1 < argc) avatar = atoi(argv[++a]);
            else if (!strcmp(argv[a], "--restricted")) kind = PROFILE_RESTRICTED;
            else return usage();
        }
        char id[8];
        int rc = profiles_add(name, avatar, kind, first, id, sizeof id);
        if (rc) return fail("add", rc);
        puts(id);
        return 0;
    }
    if (!strcmp(cmd, "delete")) {
        if (a >= argc) return usage();
        const char *id = argv[a++], *active = NULL;
        if (a + 1 < argc && !strcmp(argv[a], "--active")) active = argv[a + 1];
        int rc = profiles_delete(id, active);
        return rc ? fail("delete", rc) : 0;
    }
    if (!strcmp(cmd, "rename")) {
        if (a + 1 >= argc) return usage();
        int rc = profiles_set_name(argv[a], argv[a + 1]);
        return rc ? fail("rename", rc) : 0;
    }
    if (!strcmp(cmd, "show")) {
        if (a >= argc) return usage();
        const Profile *p = profiles_find(&reg, argv[a]);
        if (!p) return fail("show", PROFILES_E_NOT_FOUND);
        ProfileConf c;
        profiles_conf_load(p->id, &c);
        printf("id=%s\nname=%s\navatar=%d\nkind=%s\npin=%s\nidle_min=%d\npin_fails=%d\n", p->id, p->name, p->avatar,
               p->kind == PROFILE_RESTRICTED ? "restricted" : "normal", c.pin[0] ? "set" : "none", c.idle_min, c.pin_fails);
        return 0;
    }
    return usage();
}
