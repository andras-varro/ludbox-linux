/* Host-side regression for the update trial's state reader (common/update_trial.c).
 *
 *   cd native_apps && gcc -Wall -Wextra -I. -o build/update_trial_test \
 *       tests/update_trial_test.c common/update_trial.c && ./build/update_trial_test
 *
 * What it asserts:
 *   A  every state word parses; CR / LF / space / tab after it are ignored;
 *      empty, unknown, a prefix of a word and NULL are TRIAL_NONE;
 *   B  the state file is read from the directory the test hook names, and a
 *      missing directory or file is TRIAL_NONE;
 *   C  the banner and the Keep button are wanted for trial-passed and for no
 *      other state;
  *   D  the revert notice is read trimmed, an empty or absent one is "none",
 *      and removing it works, twice (an absent file counts as removed).
 */
#include "common/update_trial.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void put(const char *dir, const char *name, const char *text) {
    char p[300];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "w");
    if (!f) { fails++; printf("FAIL: cannot write %s\n", p); return; }
    fputs(text, f);
    fclose(f);
}

int main(void) {
    /* A — parse */
    static const struct { const char *w; UpdateTrialState s; } tab[] = {
        { "installing", TRIAL_INSTALLING }, { "pending", TRIAL_PENDING },
        { "trial-passed", TRIAL_PASSED }, { "kept", TRIAL_KEPT },
        { "reverted", TRIAL_REVERTED }, { "revert-failed", TRIAL_REVERT_FAILED },
    };
    static const char *const tails[] = { "", "\n", "\r\n", " ", " \n", "\t\r\n" };
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++)
        for (size_t t = 0; t < sizeof tails / sizeof tails[0]; t++) {
            char b[64];
            snprintf(b, sizeof b, "%s%s", tab[i].w, tails[t]);
            CHECK(update_trial_parse(b) == tab[i].s, "parse '%s' (tail %zu)", tab[i].w, t);
        }
    CHECK(update_trial_parse("") == TRIAL_NONE, "empty");
    CHECK(update_trial_parse("\n") == TRIAL_NONE, "newline only");
    CHECK(update_trial_parse("bogus\n") == TRIAL_NONE, "unknown");
    CHECK(update_trial_parse("trial") == TRIAL_NONE, "prefix of a word");
    CHECK(update_trial_parse("trial-passed-x") == TRIAL_NONE, "word plus suffix");
    CHECK(update_trial_parse("Kept") == TRIAL_NONE, "case matters");
    CHECK(update_trial_parse(NULL) == TRIAL_NONE, "NULL");

    /* B — files */
    char dir[] = "/tmp/update_trial_test_XXXXXX";
    if (!mkdtemp(dir)) { printf("mkdtemp failed\n"); return 1; }
    update_trial_set_dir(dir);
    CHECK(update_trial_read() == TRIAL_NONE, "missing state file");
    put(dir, "state", "trial-passed\n");
    CHECK(update_trial_read() == TRIAL_PASSED, "state file trial-passed");
    put(dir, "state", "reverted\r\n");
    CHECK(update_trial_read() == TRIAL_REVERTED, "state file CRLF");
    put(dir, "state", "");
    CHECK(update_trial_read() == TRIAL_NONE, "empty state file");
    update_trial_set_dir("/nonexistent/update-trial-dir");
    CHECK(update_trial_read() == TRIAL_NONE, "missing directory");
    update_trial_set_dir(dir);

    /* C — predicates */
    for (int s = TRIAL_NONE; s <= TRIAL_REVERT_FAILED; s++) {
        bool want = (s == TRIAL_PASSED);
        CHECK(update_trial_banner_wanted((UpdateTrialState)s) == want, "banner for state %d", s);
        CHECK(update_trial_keep_wanted((UpdateTrialState)s) == want, "keep for state %d", s);
    }

    /* D — notice */
    char buf[128];
    CHECK(!update_trial_read_notice(buf, sizeof buf), "no notice yet");
    CHECK(update_trial_remove_notice(), "removing an absent notice counts as gone");
    put(dir, "revert-notice", "");
    CHECK(!update_trial_read_notice(buf, sizeof buf), "empty notice is none");
    put(dir, "revert-notice", "The update was rolled back.\r\n");
    CHECK(update_trial_read_notice(buf, sizeof buf), "notice present");
    CHECK(strcmp(buf, "The update was rolled back.") == 0, "notice trimmed: '%s'", buf);
    char small[8];
    CHECK(update_trial_read_notice(small, sizeof small) && strlen(small) < sizeof small, "small buffer terminates");
    CHECK(update_trial_remove_notice(), "remove notice");
    char p[300];
    snprintf(p, sizeof p, "%s/revert-notice", dir);
    CHECK(access(p, F_OK) != 0, "notice file gone");
    CHECK(!update_trial_read_notice(buf, sizeof buf), "read after remove");
    CHECK(update_trial_remove_notice(), "second remove");

    /* Wrapping: every line at most `cols`, breaks only at spaces, old newlines kept. */
    char w[160];
    snprintf(w, sizeof w, "aaa bbb ccc"); update_trial_wrap(w, 7);
    CHECK(strcmp(w, "aaa bbb\nccc") == 0, "wrap at 7: '%s'", w);
    snprintf(w, sizeof w, "short"); update_trial_wrap(w, 32);
    CHECK(strcmp(w, "short") == 0, "short text unchanged");
    snprintf(w, sizeof w, "abcdefghij kl"); update_trial_wrap(w, 4);
    CHECK(strcmp(w, "abcdefghij\nkl") == 0, "a long word is not split: '%s'", w);
    snprintf(w, sizeof w, "ab\ncd ef"); update_trial_wrap(w, 5);
    CHECK(strcmp(w, "ab\ncd ef") == 0, "existing newline resets the line: '%s'", w);
    snprintf(w, sizeof w, "The update was reverted because the self-test failed: "
             "the sound device that was there before the update is gone.");
    update_trial_wrap(w, 32);
    int len = 0, maxlen = 0, lines = 1;
    for (const char *q = w; *q; q++) {
        if (*q == '\n') { lines++; len = 0; } else if (++len > maxlen) maxlen = len;
    }
    CHECK(maxlen <= 32 && lines == 4, "longest notice: %d lines, longest %d", lines, maxlen);

    /* E  the helper's argv for Keep: same answers as update_keep_command, no shell. */
    {
        const char *av[6];
        CHECK(update_keep_priv_argv(false, BLC_YES, av) == 3 && !strcmp(av[0], "arca_priv") &&
              !strcmp(av[1], "update") && !strcmp(av[2], "keep") && av[3] == NULL,
              "priv keep plain: ignores the answer");
        CHECK(update_keep_priv_argv(true, BLC_YES, av) == 4 && !strcmp(av[3], "--bootloader=yes") && av[4] == NULL,
              "priv keep bootloader yes");
        CHECK(update_keep_priv_argv(true, BLC_NO, av) == 4 && !strcmp(av[3], "--bootloader=no"),
              "priv keep bootloader no");
        CHECK(update_keep_priv_argv(true, BLC_CANCEL, av) == -1, "priv keep cancelled: nothing kept");
    }

    snprintf(p, sizeof p, "%s/state", dir); unlink(p);
    rmdir(dir);
    printf(fails ? "update_trial_test: %d FAILED\n" : "update_trial_test: all passed\n", fails);
    return fails ? 1 : 0;
}
