/* Host regression for control_panel/mirror_logic.c (the Screen Mirror page's pure text rules).
 *
 *   cd native_apps && gcc -Wall -Wextra -I. -o build/mirror_logic_test \
 *       tests/mirror_logic_test.c control_panel/mirror_logic.c && ./build/mirror_logic_test
 */
#include <stdio.h>
#include <string.h>

#include "control_panel/mirror_logic.h"

static int checks, failures;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static void test_password(void)
{
    char pw[MIRROR_PW_MAX + 1];

    CHECK(mirror_pw_parse("abcd1234\n", pw, sizeof pw) == 0 && strcmp(pw, "abcd1234") == 0);
    CHECK(mirror_pw_parse("abcd1234", pw, sizeof pw) == 0 && strcmp(pw, "abcd1234") == 0);
    CHECK(mirror_pw_parse("abcd1234\r\n", pw, sizeof pw) == 0 && strcmp(pw, "abcd1234") == 0);
    CHECK(mirror_pw_parse("x\n", pw, sizeof pw) == 0 && strcmp(pw, "x") == 0);
    CHECK(mirror_pw_parse("first\nsecond\n", pw, sizeof pw) == 0 && strcmp(pw, "first") == 0);

    CHECK(mirror_pw_parse("abcd12345\n", pw, sizeof pw) == -1 && pw[0] == '\0');   /* 9 characters */
    CHECK(mirror_pw_parse("", pw, sizeof pw) == -1);
    CHECK(mirror_pw_parse("\n", pw, sizeof pw) == -1);
    CHECK(mirror_pw_parse(NULL, pw, sizeof pw) == -1);
    CHECK(mirror_pw_parse("ab cd\n", pw, sizeof pw) == -1);                         /* blank inside */
    CHECK(mirror_pw_parse("ab\tcd\n", pw, sizeof pw) == -1);
    CHECK(mirror_pw_parse("ab\xc3\xa9\n", pw, sizeof pw) == -1);                    /* not ASCII */
    CHECK(mirror_pw_parse("abcd1234", pw, 8) == -1);                                /* out too small */
}

static void test_address(void)
{
    char s[48];

    CHECK(mirror_address("192.0.2.7", s, sizeof s) == 1 && strcmp(s, "HTTP://192.0.2.7:5800") == 0);
    CHECK(mirror_address("198.51.100.1", s, sizeof s) == 1 && strcmp(s, "HTTP://198.51.100.1:5800") == 0);
    CHECK(mirror_address("", s, sizeof s) == 0 && strcmp(s, "NO NETWORK") == 0);
    CHECK(mirror_address(NULL, s, sizeof s) == 0 && strcmp(s, "NO NETWORK") == 0);
    CHECK(mirror_address("192.0.2.7", s, 16) == 0 && strcmp(s, "NO NETWORK") == 0);   /* does not fit */
}

static void test_password_word(void)
{
    CHECK(strcmp(mirror_pw_word(MIRROR_PW_OK), "SET") == 0);
    CHECK(strcmp(mirror_pw_word(MIRROR_PW_ABSENT), "NOT SET") == 0);
    CHECK(strcmp(mirror_pw_word(MIRROR_PW_UNREADABLE), "UNREADABLE") == 0);
}

static void test_note(void)
{
    CHECK(strcmp(mirror_note(false, false, MIRROR_PW_OK), "SWITCHED OFF.") == 0);
    CHECK(strcmp(mirror_note(false, true, MIRROR_PW_OK), "SWITCHED OFF.") == 0);   /* off wins over the control key */
    CHECK(strcmp(mirror_note(true, false, MIRROR_PW_OK), "VIEW ONLY. OPEN THE ADDRESS IN A BROWSER.") == 0);
    CHECK(strcmp(mirror_note(true, true, MIRROR_PW_OK), "KEYBOARD AND MOUSE FROM THE BROWSER ACT ON THIS UNIT.") == 0);

    CHECK(strcmp(mirror_note(false, false, MIRROR_PW_ABSENT), "SET A PASSWORD TO SWITCH ON.") == 0);
    CHECK(strcmp(mirror_note(false, true, MIRROR_PW_UNREADABLE), "SET A PASSWORD TO SWITCH ON.") == 0);
    CHECK(strcmp(mirror_note(true, false, MIRROR_PW_ABSENT), "VIEW ONLY. OPEN THE ADDRESS IN A BROWSER.") == 0);   /* a running mirror keeps its note */
}

int main(void)
{
    test_password();
    test_address();
    test_password_word();
    test_note();
    printf("mirror_logic_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
