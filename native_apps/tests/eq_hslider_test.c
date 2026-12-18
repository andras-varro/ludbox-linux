/* eq_hslider_test — the equaliser widget's HORIZONTAL slider: value <-> x, clamping, step snap, touch drag/tap.
 * Written first and run against eq_panel.c before the slider existed (compile failure, every function undeclared).
 * Build (from native_apps/): see the eq_hslider_test row of tests/run-all.sh (same link list as eq_panel_test). */
#include <stdio.h>
#include "eq_panel.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
    UiRect t = { 100, 50, 201, 20 };            /* range = 200 px for 0..14: not a multiple of 14 */
    CHECK(eq_hslider_value_at(&t, 14, 100) == 0, "left end is 0");
    CHECK(eq_hslider_value_at(&t, 14, 300) == 14, "right end is max, got %d", eq_hslider_value_at(&t, 14, 300));
    CHECK(eq_hslider_value_at(&t, 14, 0) == 0 && eq_hslider_value_at(&t, 14, 9999) == 14, "clamped outside");
    CHECK(eq_hslider_value_at(&t, 14, 200) == 7, "middle is 7, got %d", eq_hslider_value_at(&t, 14, 200));
    int mono = 1, prev = 0;
    for (int x = 100; x <= 300; x++) { int v = eq_hslider_value_at(&t, 14, x); if (v < prev) mono = 0; prev = v; }
    CHECK(mono, "value never falls going right");
    for (int v = 0; v <= 14; v++)
        CHECK(eq_hslider_value_at(&t, 14, eq_hslider_x_of_value(&t, 14, v)) == v, "round trip %d", v);
    CHECK(eq_hslider_x_of_value(&t, 14, 0) == 100 && eq_hslider_x_of_value(&t, 14, 14) == 300, "end positions");
    CHECK(eq_hslider_x_of_value(&t, 14, -5) == 100 && eq_hslider_x_of_value(&t, 14, 99) == 300, "x clamps the value");
    /* snap: a finger between two steps picks the nearer one (14.28 px per step) */
    CHECK(eq_hslider_value_at(&t, 14, 100 + 7) == 0 && eq_hslider_value_at(&t, 14, 100 + 8) == 1, "snap at half a step");
    UiRect tiny = { 10, 10, 1, 10 };
    CHECK(eq_hslider_value_at(&tiny, 14, 50) == 0, "degenerate track gives 0");

    CHECK(eq_hslider_step(5, 14, 1) == 6 && eq_hslider_step(5, 14, -1) == 4, "step");
    CHECK(eq_hslider_step(14, 14, 1) == 14 && eq_hslider_step(0, 14, -1) == 0, "step clamps");
    CHECK(eq_hslider_step(99, 14, -1) == 13, "out-of-range value is clamped first");

    EqHSlider s;
    eq_hslider_init(&s, 100, 50, 201, 20, 14, 3);
    CHECK(s.value == 3 && s.vmax == 14 && !s.drag, "init");
    CHECK(!eq_hslider_touch(&s, 200, 60, false), "no touch, no change");
    CHECK(eq_hslider_touch(&s, 200, 60, true) && s.value == 7 && s.drag, "tap in the middle jumps to 7");
    CHECK(!eq_hslider_touch(&s, 200, 60, true), "held still: no change");
    CHECK(eq_hslider_touch(&s, 300, 200, true) && s.value == 14, "drag continues below the bar, clamped to max");
    CHECK(eq_hslider_touch(&s, -40, 60, true) && s.value == 0, "drag past the left end, clamped to 0");
    CHECK(!eq_hslider_touch(&s, 200, 60, false) && !s.drag, "release ends the drag, no change");
    CHECK(!eq_hslider_touch(&s, 250, 400, true) && s.value == 0 && !s.drag, "a press outside never starts a drag");
    printf("eq_hslider_test: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
