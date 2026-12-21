/* pin_hash_test.c - the PIN rules and the salted hash (common/pin_hash.c on arca_priv/sha512crypt.c). */
#include <stdio.h>
#include <string.h>
#include "pin_hash.h"
#include "profiles.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(void)
{
    char a[PROFILE_PIN_MAX], b[PROFILE_PIN_MAX], tiny[20];

    CHECK(pin_valid("0000") && pin_valid("1111") && pin_valid("12345678") && pin_valid("0123456"));
    CHECK(!pin_valid("") && !pin_valid("123") && !pin_valid("123456789"));
    CHECK(!pin_valid("12a4") && !pin_valid("12 4") && !pin_valid("-123") && !pin_valid("12.4") && !pin_valid(NULL));

    CHECK(pin_hash("1111", a, sizeof a) == 0);
    CHECK(strncmp(a, "$6$rounds=1000$", 15) == 0);
    CHECK(strlen(a) == 15 + PIN_SALT_LEN + 1 + 86);
    CHECK(strlen(a) < PROFILE_PIN_MAX);
    CHECK(pin_verify("1111", a) == 1);
    CHECK(pin_verify("1112", a) == 0);
    CHECK(pin_verify("11110", a) == 0);
    CHECK(pin_verify("", a) == 0 && pin_verify(NULL, a) == 0);

    CHECK(pin_hash("1111", b, sizeof b) == 0);
    CHECK(strcmp(a, b) != 0);                         /* random salt */
    CHECK(pin_verify("1111", b) == 1);

    CHECK(pin_hash("12", b, sizeof b) == -1 && b[0] == '\0');   /* invalid pin refused, output cleared */
    CHECK(pin_hash("abcd", b, sizeof b) == -1);
    CHECK(pin_hash("1111", tiny, sizeof tiny) == -1);           /* does not fit */
    CHECK(pin_hash("1111", NULL, 10) == -1 && pin_hash("1111", b, 0) == -1);

    CHECK(pin_verify("1111", "") == 0 && pin_verify("1111", NULL) == 0);
    CHECK(pin_verify("1111", "garbage") == 0);
    CHECK(pin_verify("1111", "$6$") == 0 && pin_verify("1111", "$6$rounds=1000$") == 0);
    CHECK(pin_verify("1111", "$6$rounds=1000$salt$short") == 0);
    CHECK(pin_verify("1111", "$1$abcdefgh$notmine") == 0);

    if (fails) { printf("%d failure(s)\n", fails); return 1; }
    printf("pin_hash_test: all passed\n");
    return 0;
}
