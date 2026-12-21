/* pin_hash.h - a numeric PIN stored as a salted SHA-512 crypt string, "$6$rounds=1000$<16 salt>$<86 hash>".
 *
 * Only 4..8 digits exist as a PIN, so the hash cannot make a stolen file safe (10^8 guesses is minutes of work on
 * a PC); what it does is keep the PIN from being read off the card by eye, and the cost per try is kept low on
 * purpose: the lockout (pin_lock.h) is the real brake, and a Cortex-A8 must verify in well under a second.
 * The string is verified by the same constant-time routine the admin helper uses for passwords. */
#ifndef ARCA_PIN_HASH_H
#define ARCA_PIN_HASH_H
#include <stddef.h>

#define PIN_MIN_LEN 4
#define PIN_MAX_LEN 8
#define PIN_HASH_ROUNDS 1000
#define PIN_SALT_LEN 16

/* 1 when pin is PIN_MIN_LEN..PIN_MAX_LEN characters, all digits. */
int pin_valid(const char *pin);
/* Hashes pin with a fresh random salt into out (at least PROFILE_PIN_MAX bytes advisable).  0 ok, -1 invalid pin,
 * unreadable random source or out too small. */
int pin_hash(const char *pin, char *out, size_t outsz);
/* 1 when pin matches stored; 0 for a wrong pin, an invalid pin, or an empty or malformed stored string. */
int pin_verify(const char *pin, const char *stored);
#endif
