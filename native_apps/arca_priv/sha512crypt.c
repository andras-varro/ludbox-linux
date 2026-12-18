/* sha512crypt.c - SHA-512 and Drepper's sha512-crypt ("$6$"), no libc crypt.  Checked against openssl
 * (tests/arca_priv_action_test.c). */
#include "sha512crypt.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct { uint64_t h[8]; uint8_t buf[128]; size_t n; uint64_t total; } Sha;

static const uint64_t K[80] = {
0x428a2f98d728ae22ULL,0x7137449123ef65cdULL,0xb5c0fbcfec4d3b2fULL,0xe9b5dba58189dbbcULL,0x3956c25bf348b538ULL,
0x59f111f1b605d019ULL,0x923f82a4af194f9bULL,0xab1c5ed5da6d8118ULL,0xd807aa98a3030242ULL,0x12835b0145706fbeULL,
0x243185be4ee4b28cULL,0x550c7dc3d5ffb4e2ULL,0x72be5d74f27b896fULL,0x80deb1fe3b1696b1ULL,0x9bdc06a725c71235ULL,
0xc19bf174cf692694ULL,0xe49b69c19ef14ad2ULL,0xefbe4786384f25e3ULL,0x0fc19dc68b8cd5b5ULL,0x240ca1cc77ac9c65ULL,
0x2de92c6f592b0275ULL,0x4a7484aa6ea6e483ULL,0x5cb0a9dcbd41fbd4ULL,0x76f988da831153b5ULL,0x983e5152ee66dfabULL,
0xa831c66d2db43210ULL,0xb00327c898fb213fULL,0xbf597fc7beef0ee4ULL,0xc6e00bf33da88fc2ULL,0xd5a79147930aa725ULL,
0x06ca6351e003826fULL,0x142929670a0e6e70ULL,0x27b70a8546d22ffcULL,0x2e1b21385c26c926ULL,0x4d2c6dfc5ac42aedULL,
0x53380d139d95b3dfULL,0x650a73548baf63deULL,0x766a0abb3c77b2a8ULL,0x81c2c92e47edaee6ULL,0x92722c851482353bULL,
0xa2bfe8a14cf10364ULL,0xa81a664bbc423001ULL,0xc24b8b70d0f89791ULL,0xc76c51a30654be30ULL,0xd192e819d6ef5218ULL,
0xd69906245565a910ULL,0xf40e35855771202aULL,0x106aa07032bbd1b8ULL,0x19a4c116b8d2d0c8ULL,0x1e376c085141ab53ULL,
0x2748774cdf8eeb99ULL,0x34b0bcb5e19b48a8ULL,0x391c0cb3c5c95a63ULL,0x4ed8aa4ae3418acbULL,0x5b9cca4f7763e373ULL,
0x682e6ff3d6b2b8a3ULL,0x748f82ee5defb2fcULL,0x78a5636f43172f60ULL,0x84c87814a1f0ab72ULL,0x8cc702081a6439ecULL,
0x90befffa23631e28ULL,0xa4506cebde82bde9ULL,0xbef9a3f7b2c67915ULL,0xc67178f2e372532bULL,0xca273eceea26619cULL,
0xd186b8c721c0c207ULL,0xeada7dd6cde0eb1eULL,0xf57d4f7fee6ed178ULL,0x06f067aa72176fbaULL,0x0a637dc5a2c898a6ULL,
0x113f9804bef90daeULL,0x1b710b35131c471bULL,0x28db77f523047d84ULL,0x32caab7b40c72493ULL,0x3c9ebe0a15c9bebcULL,
0x431d67c49c100d4cULL,0x4cc5d4becb3e42b6ULL,0x597f299cfc657e2aULL,0x5fcb6fab3ad6faecULL,0x6c44198c4a475817ULL };

#define ROR(x, n) (((x) >> (n)) | ((x) << (64 - (n))))

static void sha_init(Sha *s) {
    static const uint64_t iv[8] = { 0x6a09e667f3bcc908ULL,0xbb67ae8584caa73bULL,0x3c6ef372fe94f82bULL,0xa54ff53a5f1d36f1ULL,
        0x510e527fade682d1ULL,0x9b05688c2b3e6c1fULL,0x1f83d9abfb41bd6bULL,0x5be0cd19137e2179ULL };
    memcpy(s->h, iv, sizeof iv);
    s->n = 0;
    s->total = 0;
}

static void sha_block(Sha *s, const uint8_t *p) {
    uint64_t w[80], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; i++) {
        w[i] = 0;
        for (int j = 0; j < 8; j++) w[i] = (w[i] << 8) | p[i * 8 + j];
    }
    for (int i = 16; i < 80; i++) {
        uint64_t s0 = ROR(w[i-15], 1) ^ ROR(w[i-15], 8) ^ (w[i-15] >> 7);
        uint64_t s1 = ROR(w[i-2], 19) ^ ROR(w[i-2], 61) ^ (w[i-2] >> 6);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (int i = 0; i < 80; i++) {
        uint64_t t1 = h + (ROR(e, 14) ^ ROR(e, 18) ^ ROR(e, 41)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint64_t t2 = (ROR(a, 28) ^ ROR(a, 34) ^ ROR(a, 39)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha_add(Sha *s, const void *data, size_t len) {
    const uint8_t *p = data;
    s->total += len;
    while (len) {
        size_t k = 128 - s->n;
        if (k > len) k = len;
        memcpy(s->buf + s->n, p, k);
        s->n += k; p += k; len -= k;
        if (s->n == 128) { sha_block(s, s->buf); s->n = 0; }
    }
}

static void sha_final(Sha *s, uint8_t out[64]) {
    uint64_t bits = s->total * 8;
    uint8_t pad = 0x80, z = 0;
    sha_add(s, &pad, 1);
    while (s->n != 112) sha_add(s, &z, 1);
    for (int i = 0; i < 8; i++) sha_add(s, &z, 1);          /* high 64 bits of the length */
    for (int i = 7; i >= 0; i--) { uint8_t b = (uint8_t)(bits >> (i * 8)); sha_add(s, &b, 1); }
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 8; j++) out[i * 8 + j] = (uint8_t)(s->h[i] >> (56 - 8 * j));
}

static const char B64[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

static char *b64_triple(char *o, unsigned b2, unsigned b1, unsigned b0, int n) {
    unsigned v = (b2 << 16) | (b1 << 8) | b0;
    while (n-- > 0) { *o++ = B64[v & 63]; v >>= 6; }
    return o;
}

static int salt_ok(const char *salt) {
    size_t n = strlen(salt);
    if (n == 0 || n > 16) return 0;
    for (size_t i = 0; i < n; i++)
        if (salt[i] == '$' || salt[i] == ':' || salt[i] == '\n' || (unsigned char)salt[i] < 0x21) return 0;
    return 1;
}

int sha512crypt_with_salt(const char *pw, const char *salt, unsigned rounds, char *out, size_t cap) {
    size_t pl = pw ? strlen(pw) : 0, sl;
    if (!pw || !salt || pl > SHA512CRYPT_MAX_PW || !salt_ok(salt) || rounds < 1000 || rounds > 999999999u) return -1;
    sl = strlen(salt);
    uint8_t A[64], B[64], DP[64], DS[64], P[SHA512CRYPT_MAX_PW + 64], S[16 + 64];
    Sha c;
    sha_init(&c); sha_add(&c, pw, pl); sha_add(&c, salt, sl); sha_add(&c, pw, pl); sha_final(&c, B);
    sha_init(&c); sha_add(&c, pw, pl); sha_add(&c, salt, sl);
    for (size_t n = pl; n > 0; n -= (n > 64 ? 64 : n)) sha_add(&c, B, n > 64 ? 64 : n);
    for (size_t n = pl; n > 0; n >>= 1) { if (n & 1) sha_add(&c, B, 64); else sha_add(&c, pw, pl); }
    sha_final(&c, A);
    sha_init(&c); for (size_t i = 0; i < pl; i++) sha_add(&c, pw, pl); sha_final(&c, DP);
    for (size_t i = 0; i < pl; i++) P[i] = DP[i % 64];
    sha_init(&c); for (unsigned i = 0; i < 16u + A[0]; i++) sha_add(&c, salt, sl); sha_final(&c, DS);
    for (size_t i = 0; i < sl; i++) S[i] = DS[i % 64];
    for (unsigned i = 0; i < rounds; i++) {
        sha_init(&c);
        if (i & 1) sha_add(&c, P, pl); else sha_add(&c, A, 64);
        if (i % 3) sha_add(&c, S, sl);
        if (i % 7) sha_add(&c, P, pl);
        if (i & 1) sha_add(&c, A, 64); else sha_add(&c, P, pl);
        sha_final(&c, A);
    }
    static const uint8_t ord[21][3] = { {0,21,42},{22,43,1},{44,2,23},{3,24,45},{25,46,4},{47,5,26},{6,27,48},{28,49,7},
        {50,8,29},{9,30,51},{31,52,10},{53,11,32},{12,33,54},{34,55,13},{56,14,35},{15,36,57},{37,58,16},{59,17,38},
        {18,39,60},{40,61,19},{62,20,41} };
    char hash[96], *o = hash;
    for (int i = 0; i < 21; i++) o = b64_triple(o, A[ord[i][0]], A[ord[i][1]], A[ord[i][2]], 4);
    o = b64_triple(o, 0, 0, A[63], 2);
    *o = '\0';
    int w = rounds == SHA512CRYPT_DEFAULT_ROUNDS ? snprintf(out, cap, "$6$%s$%s", salt, hash)
                                                 : snprintf(out, cap, "$6$rounds=%u$%s$%s", rounds, salt, hash);
    volatile uint8_t *v = P; for (size_t i = 0; i < sizeof P; i++) v[i] = 0;   /* best-effort wipe */
    return (w > 0 && (size_t)w < cap) ? 0 : -1;
}

int sha512crypt_hash(const char *pw, char *out, size_t cap) {
    uint8_t r[16];
    char salt[17];
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t got = 0;
    while (got < sizeof r) { ssize_t k = read(fd, r + got, sizeof r - got); if (k <= 0) { close(fd); return -1; } got += (size_t)k; }
    close(fd);
    for (int i = 0; i < 16; i++) salt[i] = B64[r[i] & 63];
    salt[16] = '\0';
    return sha512crypt_with_salt(pw, salt, SHA512CRYPT_DEFAULT_ROUNDS, out, cap);
}

int sha512crypt_verify(const char *pw, const char *field) {
    char salt[20], calc[200];
    unsigned rounds = SHA512CRYPT_DEFAULT_ROUNDS;
    if (!pw || !field || strncmp(field, "$6$", 3) != 0) return 0;
    const char *p = field + 3;
    if (strncmp(p, "rounds=", 7) == 0) {
        char *end;
        unsigned long r = strtoul(p + 7, &end, 10);
        if (*end != '$' || r < 1000 || r > 999999999UL) return 0;
        rounds = (unsigned)r;
        p = end + 1;
    }
    const char *d = strchr(p, '$');
    if (!d || d == p || d - p > 16) return 0;
    memcpy(salt, p, (size_t)(d - p));
    salt[d - p] = '\0';
    if (sha512crypt_with_salt(pw, salt, rounds, calc, sizeof calc) != 0) return 0;
    size_t a = strlen(calc), b = strlen(field);
    unsigned diff = (unsigned)(a ^ b);
    for (size_t i = 0; i < b && i < a; i++) diff |= (unsigned)(calc[i] ^ field[i]);
    return diff == 0;
}
