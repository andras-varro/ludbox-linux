/* sha512crypt.h - the "$6$" password hash, in-process, so the static setuid helper needs no libcrypt. */
#ifndef ARCA_SHA512CRYPT_H
#define ARCA_SHA512CRYPT_H
#include <stddef.h>

#define SHA512CRYPT_DEFAULT_ROUNDS 5000
#define SHA512CRYPT_MAX_PW 255

/* Writes "$6$<salt>$<hash>" (rounds omitted when it is the default) to out; 0 ok, -1 bad input or small buffer. */
int sha512crypt_with_salt(const char *pw, const char *salt, unsigned rounds, char *out, size_t cap);
/* Same with a fresh 16-character salt from /dev/urandom. */
int sha512crypt_hash(const char *pw, char *out, size_t cap);
/* 1 when pw hashes to the stored "$6$..." field (constant-time compare), else 0. */
int sha512crypt_verify(const char *pw, const char *field);
#endif
