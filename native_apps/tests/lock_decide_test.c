/* lock_decide_test.c — host test for common/lock_decide.h.
 *
 *   cd native_apps && gcc -Wall -Wextra -I common -o build/lock_decide_test \
 *       tests/lock_decide_test.c && ./build/lock_decide_test
 */
#include <stdio.h>
#include <string.h>
#include "lock_decide.h"

static int fails;
#define EXPECT(name, got, want) do { if ((got) != (want)) { \
    printf("FAIL %s: got %d want %d\n", name, (int)(got), (int)(want)); fails++; } } while (0)
#define MIN(n) ((long long)(n) * 60000LL)

int main(void) {
    /* nothing to lock: no profiles, no active profile, the delay is OFF, no waking input */
    EXPECT("no profiles", lock_decide(0, true, 0, MIN(99)), LOCK_NONE);
    EXPECT("no active", lock_decide(2, false, 0, MIN(99)), LOCK_NONE);
    EXPECT("off", lock_decide(2, true, LOCK_MIN_OFF, MIN(9999)), LOCK_NONE);
    EXPECT("no wake", lock_decide(2, true, 5, -1), LOCK_NONE);
    EXPECT("no wake immediately", lock_decide(2, true, 0, -1), LOCK_NONE);
    /* IMMEDIATELY locks on every wake, even from a zero-length dark */
    EXPECT("immediately dark 0", lock_decide(1, true, 0, 0), LOCK_SHOW);
    EXPECT("immediately dark 1", lock_decide(1, true, 0, 1), LOCK_SHOW);
    /* boundaries: one millisecond short does not lock, the exact delay does */
    EXPECT("5 below", lock_decide(2, true, 5, MIN(5) - 1), LOCK_NONE);
    EXPECT("5 at", lock_decide(2, true, 5, MIN(5)), LOCK_SHOW);
    EXPECT("5 above", lock_decide(2, true, 5, MIN(5) + 1), LOCK_SHOW);
    EXPECT("15 below", lock_decide(2, true, 15, MIN(15) - 1), LOCK_NONE);
    EXPECT("15 at", lock_decide(2, true, 15, MIN(15)), LOCK_SHOW);
    EXPECT("15 above", lock_decide(2, true, 15, MIN(15) + 1), LOCK_SHOW);
    EXPECT("30 below", lock_decide(2, true, 30, MIN(30) - 1), LOCK_NONE);
    EXPECT("30 at", lock_decide(2, true, 30, MIN(30)), LOCK_SHOW);
    EXPECT("30 above", lock_decide(2, true, 30, MIN(30) + 1), LOCK_SHOW);
    EXPECT("5 min dark is not 15", lock_decide(2, true, 15, MIN(5)), LOCK_NONE);
    EXPECT("a day dark", lock_decide(2, true, 30, MIN(1440)), LOCK_SHOW);

    /* lock_min_valid: exactly the offered choices */
    EXPECT("valid off", lock_min_valid(-1), true);
    EXPECT("valid 0", lock_min_valid(0), true);
    EXPECT("valid 5", lock_min_valid(5), true);
    EXPECT("valid 15", lock_min_valid(15), true);
    EXPECT("valid 30", lock_min_valid(30), true);
    EXPECT("invalid -2", lock_min_valid(-2), false);
    EXPECT("invalid 1", lock_min_valid(1), false);
    EXPECT("invalid 7", lock_min_valid(7), false);
    EXPECT("invalid 31", lock_min_valid(31), false);
    EXPECT("invalid 601", lock_min_valid(601), false);

    /* lock_min_cycle: forward and back, wrapping both ways */
    EXPECT("fwd off", lock_min_cycle(-1, 1), 0);
    EXPECT("fwd 0", lock_min_cycle(0, 1), 5);
    EXPECT("fwd 5", lock_min_cycle(5, 1), 15);
    EXPECT("fwd 15", lock_min_cycle(15, 1), 30);
    EXPECT("fwd wrap", lock_min_cycle(30, 1), -1);
    EXPECT("back 30", lock_min_cycle(30, -1), 15);
    EXPECT("back 15", lock_min_cycle(15, -1), 5);
    EXPECT("back 5", lock_min_cycle(5, -1), 0);
    EXPECT("back 0", lock_min_cycle(0, -1), -1);
    EXPECT("back wrap", lock_min_cycle(-1, -1), 30);
    EXPECT("invalid fwd", lock_min_cycle(7, 1), LOCK_MIN_DEFAULT);
    EXPECT("invalid back", lock_min_cycle(7, -1), LOCK_MIN_DEFAULT);
    EXPECT("invalid -5", lock_min_cycle(-5, 1), LOCK_MIN_DEFAULT);
    /* a full lap returns to the start */
    int v = 15;
    for (int i = 0; i < LOCK_MIN_NCHOICES; i++) v = lock_min_cycle(v, 1);
    EXPECT("lap", v, 15);

    /* lock_min_label */
    EXPECT("label off", strcmp(lock_min_label(-1), "OFF"), 0);
    EXPECT("label 0", strcmp(lock_min_label(0), "IMMEDIATELY"), 0);
    EXPECT("label 5", strcmp(lock_min_label(5), "5 MIN"), 0);
    EXPECT("label 15", strcmp(lock_min_label(15), "15 MIN"), 0);
    EXPECT("label 30", strcmp(lock_min_label(30), "30 MIN"), 0);
    EXPECT("label invalid", strcmp(lock_min_label(7), "?"), 0);
    EXPECT("default", LOCK_MIN_DEFAULT, 5);
    EXPECT("nchoices", LOCK_MIN_NCHOICES, 5);

    /* the home screen: a restricted profile never gets the plain picker, whose tiles would let the child pick any
     * profile without the parent gate; it gets the lock screen, whose switch is gated.  A normal profile keeps the picker. */
    EXPECT("home restricted", lock_home_view(true), LOCK_VIEW_SCREEN);
    EXPECT("home normal", lock_home_view(false), LOCK_VIEW_PICKER);
    EXPECT("home views differ", LOCK_VIEW_SCREEN != LOCK_VIEW_PICKER, true);

    if (fails) { printf("%d failure(s)\n", fails); return 1; }
    printf("lock_decide_test: all passed\n");
    return 0;
}
