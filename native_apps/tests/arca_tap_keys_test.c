/* Host regression for the pure half of arca_tap key / type (arca_tap/tap_keys.h).
 *
 *   cd native_apps && gcc -Wall -Wextra -I. -I common -o build/arca_tap_keys_test \
 *       tests/arca_tap_keys_test.c && ./build/arca_tap_keys_test
 *
 * What it asserts:
 *   A  kernel names resolve case-insensitively, BTN_A == BTN_SOUTH, KEY_*
 *      is keyboard and BTN_* is pad; an unknown name and the removed short
 *      aliases ("down", "a", "enter") are refused with the name in the message;
 *   B  chords: press order, reverse release, ":MS" on the chord, "," sequences,
 *      several arguments, mixed keyboard+pad sets both device flags, limits;
 *   C  text: "Ab1!" is shift-chords where needed, '<' is KEY_COMMA+Shift (the
 *      first table match, not KEY_102ND), '\n' is Enter, a UTF-8 byte or an
 *      empty-able bad character is refused and names the character.
 * "Failing before" = compile against a stub tap_keys.h whose lookup returns -1
 * and whose parse/type return -1: every check that expects success fails. */
#include "arca_tap/tap_keys.h"

#include <stdio.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static int ev(const TapChord *c, int *code, int *val) {
    bool pad[2 * TAPK_CHORD_MAX];
    return tapk_chord_events(c, code, pad, val);
}

int main(void) {
    static TapSeq s;
    char err[96];
    bool pad;

    /* A */
    CHECK(tapk_lookup("KEY_A", &pad) == KEY_A && !pad);
    CHECK(tapk_lookup("key_a", &pad) == KEY_A);
    CHECK(tapk_lookup("Key_Enter", &pad) == KEY_ENTER);
    CHECK(tapk_lookup("BTN_A", &pad) == BTN_SOUTH && pad);
    CHECK(tapk_lookup("btn_south", &pad) == tapk_lookup("BTN_A", NULL));
    CHECK(tapk_lookup("BTN_DPAD_UP", &pad) == BTN_DPAD_UP && pad);
    CHECK(tapk_lookup("KEY_F12", NULL) == KEY_F12);
    CHECK(tapk_lookup("KEY_NOSUCH", NULL) == -1);
    CHECK(tapk_lookup("down", NULL) == -1);
    CHECK(tapk_lookup("a", NULL) == -1);
    memset(&s, 0, sizeof(s));
    err[0] = 0;
    CHECK(tapk_parse("down", &s, err, sizeof(err)) == -1);
    CHECK(strstr(err, "'down'") != NULL);
    memset(&s, 0, sizeof(s));
    CHECK(tapk_parse("KEY_A,KEY_NOPE", &s, err, sizeof(err)) == -1 && strstr(err, "KEY_NOPE"));

    /* B */
    memset(&s, 0, sizeof(s));
    CHECK(tapk_parse("KEY_LEFTCTRL+key_c:500", &s, err, sizeof(err)) == 0);
    CHECK(s.n == 1 && s.c[0].n == 2 && s.c[0].ms == 500);
    CHECK(s.want_kb && !s.want_pad);
    int code[12], val[12];
    CHECK(ev(&s.c[0], code, val) == 4);
    CHECK(code[0] == KEY_LEFTCTRL && val[0] == 1 && code[1] == KEY_C && val[1] == 1);
    CHECK(code[2] == KEY_C && val[2] == 0 && code[3] == KEY_LEFTCTRL && val[3] == 0);

    memset(&s, 0, sizeof(s));
    CHECK(tapk_parse("KEY_UP,BTN_SOUTH:80", &s, err, sizeof(err)) == 0);
    CHECK(tapk_parse("KEY_ESC", &s, err, sizeof(err)) == 0);
    CHECK(s.n == 3 && s.c[0].ms == TAPK_DEFAULT_MS && s.c[1].ms == 80 && s.c[2].code[0] == KEY_ESC);
    CHECK(s.want_kb && s.want_pad && s.c[1].pad[0] && !s.c[0].pad[0]);

    memset(&s, 0, sizeof(s));
    CHECK(tapk_parse("KEY_A+KEY_B+KEY_C+KEY_D+KEY_E+KEY_F+KEY_G", &s, err, sizeof(err)) == -1);
    memset(&s, 0, sizeof(s));
    CHECK(tapk_parse("KEY_A+", &s, err, sizeof(err)) == 0 && s.c[0].n == 1);   /* strtok skips the empty piece */
    memset(&s, 0, sizeof(s));
    CHECK(tapk_parse(",", &s, err, sizeof(err)) == 0 && s.n == 0);
    memset(&s, 0, sizeof(s));
    for (int i = 0; i < TAPK_MAX_STEPS; i++) CHECK(tapk_parse("KEY_A", &s, err, sizeof(err)) == 0);
    CHECK(tapk_parse("KEY_A", &s, err, sizeof(err)) == -1 && strstr(err, "too many"));

    /* C */
    memset(&s, 0, sizeof(s));
    CHECK(tapk_type("Ab1!", 0, &s, err, sizeof(err)) == 0);
    CHECK(s.n == 4 && s.want_kb && !s.want_pad);
    CHECK(s.c[0].n == 2 && s.c[0].code[0] == KEY_LEFTSHIFT && s.c[0].code[1] == KEY_A);
    CHECK(s.c[1].n == 1 && s.c[1].code[0] == KEY_B);
    CHECK(s.c[2].n == 1 && s.c[2].code[0] == KEY_1);
    CHECK(s.c[3].n == 2 && s.c[3].code[0] == KEY_LEFTSHIFT && s.c[3].code[1] == KEY_1);
    CHECK(s.c[0].ms == TAPK_DEFAULT_MS);
    CHECK(ev(&s.c[0], code, val) == 4 && code[2] == KEY_A && code[3] == KEY_LEFTSHIFT && val[3] == 0);

    memset(&s, 0, sizeof(s));
    CHECK(tapk_type("<", 40, &s, err, sizeof(err)) == 0);
    CHECK(s.n == 1 && s.c[0].n == 2 && s.c[0].code[1] == KEY_COMMA && s.c[0].code[0] == KEY_LEFTSHIFT && s.c[0].ms == 40);
    memset(&s, 0, sizeof(s));
    CHECK(tapk_type(" a\n.", 0, &s, err, sizeof(err)) == 0);
    CHECK(s.n == 4 && s.c[0].code[0] == KEY_SPACE && s.c[2].code[0] == KEY_ENTER && s.c[3].code[0] == KEY_DOT);
    memset(&s, 0, sizeof(s));
    CHECK(tapk_type("ab\xc3\xa9", 0, &s, err, sizeof(err)) == -1 && strstr(err, "0xc3"));
    memset(&s, 0, sizeof(s));
    CHECK(tapk_type("a\x01", 0, &s, err, sizeof(err)) == -1);

    /* D: BTN_DPAD_* reaches apps as a hat axis (gamepad.c reads no BTN_DPAD_*) */
    {
        int axis = -1, pv = 0;
        CHECK(tapk_dpad_hat(BTN_DPAD_LEFT, &axis, &pv) && axis == ABS_HAT0X && pv == -1);
        CHECK(tapk_dpad_hat(BTN_DPAD_RIGHT, &axis, &pv) && axis == ABS_HAT0X && pv == 1);
        CHECK(tapk_dpad_hat(BTN_DPAD_UP, &axis, &pv) && axis == ABS_HAT0Y && pv == -1);
        CHECK(tapk_dpad_hat(BTN_DPAD_DOWN, &axis, &pv) && axis == ABS_HAT0Y && pv == 1);
        CHECK(!tapk_dpad_hat(BTN_SOUTH, &axis, &pv));
    }

    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
