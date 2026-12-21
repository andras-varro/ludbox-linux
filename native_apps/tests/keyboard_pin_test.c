/* Host regression for the digits-only PIN layout of common/keyboard.c
 * (KB_LAYOUT_PIN).  keyboard.c is #included so the statics are reachable;
 * run-all.sh lists the row.
 *
 * Asserts: the physical keyboard types digits only (letters, marks, space and
 * Shift-ed digits add nothing), the on-screen key table holds each digit 0-9
 * exactly once and nothing else, and OK is allowed only for KB_PIN_MIN..KB_PIN_MAX
 * digits.  Fails to compile against the pre-change source (no KB_LAYOUT_PIN).
 * Cannot see: the drawing (greyed OK, the hint line) or the blocking loop. */
#include "../common/keyboard.c"

static int fails, checks;
#define CHECK(cond) do { checks++; if (!(cond)) { fails++; \
    printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

static char T(int code, bool shift) {
    GamepadKeyEv k = { code, shift, false, false };
    return kb_typed_char(KB_LAYOUT_PIN, &k);
}

int main(void) {
    CHECK(T(KEY_0, false) == '0');
    CHECK(T(KEY_1, false) == '1');
    CHECK(T(KEY_5, false) == '5');
    CHECK(T(KEY_9, false) == '9');
    CHECK(T(KEY_KP7, false) == '7');
    CHECK(T(KEY_A, false) == 0);
    CHECK(T(KEY_Z, true) == 0);
    CHECK(T(KEY_SPACE, false) == 0);
    CHECK(T(KEY_MINUS, false) == 0);
    CHECK(T(KEY_DOT, false) == 0);
    CHECK(T(KEY_2, true) == 0);              /* Shift-2 is '@' */
    CHECK(T(KEY_LEFTSHIFT, false) == 0);

    const char **keys = kb_letter_keys(KB_LAYOUT_PIN, true, true);
    int seen[256] = {0}, total = 0;
    for (int r = 0; r < kb_row_count(keys); r++)
        for (int c = 0; c < kb_col_count(keys); c++)
            if (kb_cell_ok(keys, KB_LAYOUT_PIN, r, c)) { seen[(unsigned char)keys[r][c]]++; total++; }
    CHECK(total == 10);
    for (int d = '0'; d <= '9'; d++) CHECK(seen[d] == 1);

    for (int n = 0; n <= KB_PIN_MAX + 1; n++)
        CHECK(kb_ok_allowed(KB_LAYOUT_PIN, n) == (n >= KB_PIN_MIN && n <= KB_PIN_MAX));
    CHECK(kb_ok_allowed(KB_LAYOUT_FULL, 0));       /* other layouts: unchanged */
    CHECK(kb_ok_allowed(KB_LAYOUT_ALPHA, 1));
    CHECK(kb_max_len(KB_LAYOUT_PIN, 20) == KB_PIN_MAX);
    CHECK(kb_max_len(KB_LAYOUT_PIN, 6) == 6);
    CHECK(kb_max_len(KB_LAYOUT_FULL, 20) == 20);

    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
