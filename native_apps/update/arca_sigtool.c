/*
 * arca_sigtool: the update asset's integrity check.
 *
 *   arca_sigtool verify <pubkey.pem> <file> <sig>     exit 0 only on a good signature
 *   arca_sigtool sign   <privkey.pem> <file> <sig>    host build only (-DARCA_SIGNER)
 *
 * Two key types are accepted, chosen by the PEM itself: Ed25519 (raw 64-byte signature) and
 * ML-DSA-65 (3309 bytes; needs OpenSSL >= 3.5, where it is built in). An update carries one of each
 * and arca-update demands both, so this tool stays one-key-one-signature and the policy lives there.
 * The signature is over the 32-byte SHA-256 of the file: both algorithms are one-shot in OpenSSL
 * (the whole message in memory) and the asset is >100 MB on a 234 MB device, so the file is hashed
 * in a stream and the digest is what is signed. The signature must be exactly the key's size.
 * Exit codes: 0 good, 1 signature refused, 2 usage or I/O or key error. Never "unknown".
 */
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <stdio.h>
#include <string.h>

#define SIG_MAX 4627   /* the largest ML-DSA signature (ML-DSA-87); a bigger file is never a signature */

static int hash_file(const char *path, unsigned char md[32])
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    EVP_MD_CTX *c = EVP_MD_CTX_new();
    unsigned char buf[65536];
    size_t n, total = 0;
    unsigned int mdl = 0;
    int ok = c && EVP_DigestInit_ex(c, EVP_sha256(), NULL) == 1;
    while (ok && (n = fread(buf, 1, sizeof buf, f)) > 0) {
        total += n;
        ok = EVP_DigestUpdate(c, buf, n) == 1;
    }
    if (ferror(f) || total == 0) ok = 0;            /* an empty file is never an asset */
    if (ok) ok = EVP_DigestFinal_ex(c, md, &mdl) == 1 && mdl == 32;
    EVP_MD_CTX_free(c);
    fclose(f);
    return ok ? 0 : -1;
}

/* Ed25519 on any OpenSSL; ML-DSA-65 where the library has it (3.5+). Anything else is refused,
 * so a key of another type (or another ML-DSA strength) is a key error and never a verdict. */
static int key_type_ok(EVP_PKEY *k)
{
    if (EVP_PKEY_id(k) == EVP_PKEY_ED25519) return 1;
#if OPENSSL_VERSION_NUMBER >= 0x30500000L
    if (EVP_PKEY_is_a(k, "ML-DSA-65")) return 1;
#endif
    return 0;
}

static EVP_PKEY *load_key(const char *path, int priv)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    EVP_PKEY *k = priv ? PEM_read_PrivateKey(f, NULL, NULL, NULL) : PEM_read_PUBKEY(f, NULL, NULL, NULL);
    fclose(f);
    if (k && !key_type_ok(k)) { EVP_PKEY_free(k); return NULL; }
    return k;
}

static int do_verify(const char *pub, const char *file, const char *sigp)
{
    unsigned char md[32], sig[SIG_MAX + 1];
    EVP_PKEY *k = load_key(pub, 0);
    if (!k) { fprintf(stderr, "arca_sigtool: cannot read an Ed25519 or ML-DSA-65 public key from %s\n", pub); return 2; }
    FILE *f = fopen(sigp, "rb");
    if (!f) { fprintf(stderr, "arca_sigtool: cannot open %s\n", sigp); EVP_PKEY_free(k); return 2; }
    size_t sn = fread(sig, 1, sizeof sig, f);
    fclose(f);
    if (sn != (size_t)EVP_PKEY_size(k)) { fprintf(stderr, "arca_sigtool: signature is %zu bytes, this key signs %d\n", sn, EVP_PKEY_size(k)); EVP_PKEY_free(k); return 1; }
    if (hash_file(file, md) != 0) { fprintf(stderr, "arca_sigtool: cannot hash %s (missing or empty)\n", file); EVP_PKEY_free(k); return 2; }
    EVP_MD_CTX *c = EVP_MD_CTX_new();
    int ok = c && EVP_DigestVerifyInit(c, NULL, NULL, NULL, k) == 1
             && EVP_DigestVerify(c, sig, sn, md, 32) == 1;
    EVP_MD_CTX_free(c);
    EVP_PKEY_free(k);
    if (!ok) fprintf(stderr, "arca_sigtool: signature does not match\n");
    return ok ? 0 : 1;
}

#ifdef ARCA_SIGNER
static int do_sign(const char *priv, const char *file, const char *sigp)
{
    unsigned char md[32], sig[SIG_MAX];
    size_t sl = sizeof sig;
    EVP_PKEY *k = load_key(priv, 1);
    if (!k) { fprintf(stderr, "arca_sigtool: cannot read an Ed25519 or ML-DSA-65 private key from %s\n", priv); return 2; }
    if (hash_file(file, md) != 0) { fprintf(stderr, "arca_sigtool: cannot hash %s\n", file); EVP_PKEY_free(k); return 2; }
    EVP_MD_CTX *c = EVP_MD_CTX_new();
    int ok = c && EVP_DigestSignInit(c, NULL, NULL, NULL, k) == 1
             && EVP_DigestSign(c, sig, &sl, md, 32) == 1 && sl == (size_t)EVP_PKEY_size(k);
    EVP_MD_CTX_free(c);
    EVP_PKEY_free(k);
    if (!ok) { fprintf(stderr, "arca_sigtool: signing failed\n"); return 2; }
    FILE *f = fopen(sigp, "wb");
    if (!f || fwrite(sig, 1, sl, f) != sl || fclose(f) != 0) { fprintf(stderr, "arca_sigtool: cannot write %s\n", sigp); return 2; }
    return 0;
}
#endif

int main(int argc, char **argv)
{
    if (argc == 5 && strcmp(argv[1], "verify") == 0) return do_verify(argv[2], argv[3], argv[4]);
#ifdef ARCA_SIGNER
    if (argc == 5 && strcmp(argv[1], "sign") == 0) return do_sign(argv[2], argv[3], argv[4]);
#endif
    fprintf(stderr, "usage: arca_sigtool verify <pubkey.pem> <file> <sig>\n");
    return 2;
}
