/* pin_hash.c - see pin_hash.h */
#include "pin_hash.h"
#include "../arca_priv/sha512crypt.h"
#include <stdio.h>
#include <string.h>

int pin_valid(const char *pin)
{
    if (!pin) return 0;
    size_t n = strlen(pin);
    if (n < PIN_MIN_LEN || n > PIN_MAX_LEN) return 0;
    for (size_t i = 0; i < n; i++) if (pin[i] < '0' || pin[i] > '9') return 0;
    return 1;
}

static int make_salt(char *salt)
{
    static const char alpha[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    unsigned char r[PIN_SALT_LEN];
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f) return -1;
    size_t got = fread(r, 1, sizeof r, f);
    fclose(f);
    if (got != sizeof r) return -1;
    for (int i = 0; i < PIN_SALT_LEN; i++) salt[i] = alpha[r[i] & 63];   /* 64 symbols: no modulo bias */
    salt[PIN_SALT_LEN] = '\0';
    return 0;
}

int pin_hash(const char *pin, char *out, size_t outsz)
{
    char salt[PIN_SALT_LEN + 1];
    if (!out || !outsz) return -1;
    out[0] = '\0';
    if (!pin_valid(pin) || make_salt(salt) != 0) return -1;
    if (sha512crypt_with_salt(pin, salt, PIN_HASH_ROUNDS, out, outsz) != 0) { out[0] = '\0'; return -1; }
    return 0;
}

int pin_verify(const char *pin, const char *stored)
{
    if (!stored || !*stored || !pin_valid(pin)) return 0;
    return sha512crypt_verify(pin, stored) ? 1 : 0;
}
