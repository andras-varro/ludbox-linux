/* launcher_priv_argv_test.c - the argv a privileged tile gets from a launcher that is not root: the helper's
 * wine-launch verb with the stem and nothing else.  The old word "launch" is no verb of the helper any more,
 * so a regression here is a tile that does nothing when tapped. */
#include "priv_argv.h"
#include "arca_priv_verbs.h"
#include <stdio.h>
#include <string.h>

static int fails, passes;
#define CHECK(c, m) do { if (c) passes++; else { fails++; printf("FAIL: %s\n", m); } } while (0)

int main(void) {
    const char *pv[4];
    PrivPlan p;
    CHECK(launcher_priv_argv("w-notepad-0a1b", pv, 4) == 3, "three words");
    CHECK(strcmp(pv[0], "arca_priv") == 0 && strcmp(pv[1], "wine-launch") == 0 && strcmp(pv[2], "w-notepad-0a1b") == 0 && pv[3] == NULL, "arca_priv wine-launch <stem>, terminated");
    /* the helper must accept exactly what the launcher builds */
    CHECK(priv_plan(3, (char *const *)pv, &p) == 0 && p.kind == PRIV_LAUNCH, "the helper accepts a 2-word call: argc 3");
    CHECK(launcher_priv_argv("refresh", pv, 4) == 3 && priv_plan(3, (char *const *)pv, &p) == 0, "a fixed stem is accepted too");
    CHECK(launcher_priv_argv("", pv, 4) == -1 && launcher_priv_argv(NULL, pv, 4) == -1, "no stem: -1, exec the binary instead");
    CHECK(launcher_priv_argv("w-x", pv, 3) == -1, "a too small vector: -1");
    /* a stem is one word of wine-launch: whatever a user-written manifest stem says, the helper never sees another verb */
    {
        static const char *bad[] = { "wine-exec", "wine-bottle", "../x", "w-a/b", "w-a b", "-x", "wine-add", "..", NULL };
        for (int i = 0; bad[i]; i++) {
            const char *q[4];
            PrivPlan pp;
            int ok = launcher_priv_argv(bad[i], q, 4) == 3 && strcmp(q[1], "wine-launch") == 0;
            int r = priv_plan(3, (char *const *)q, &pp);
            CHECK(ok && (r != 0 || pp.kind == PRIV_LAUNCH), "a hostile stem is refused or is only a wine-launch stem");
        }
    }
    printf("launcher_priv_argv_test: %d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
