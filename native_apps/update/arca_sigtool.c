/*
 * arca_sigtool: the update asset's integrity check.
 *
 *   arca_sigtool verify <pubkey.pem> <file> <sig>     exit 0 only on a good signature
 *   arca_sigtool sign   <privkey.pem> <file> <sig>    host build only (-DARCA_SIGNER)
 *
 * The signature is a raw 64-byte Ed25519 signature over the 32-byte SHA-256 of the file.
 * Ed25519 in OpenSSL is one-shot (the whole message in memory); the asset is >100 MB on a
 * 234 MB device, so the file is hashed in a stream and the digest is what is signed.
 * Exit codes: 0 good, 1 signature refused, 2 usage or I/O or key error. Never "unknown".
 */
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <stdio.h>
#include <string.h>

#define SIG_LEN 64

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

static EVP_PKEY *load_key(const char *path, int priv)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    EVP_PKEY *k = priv ? PEM_read_PrivateKey(f, NULL, NULL, NULL) : PEM_read_PUBKEY(f, NULL, NULL, NULL);
    fclose(f);
    if (k && EVP_PKEY_id(k) != EVP_PKEY_ED25519) { EVP_PKEY_free(k); return NULL; }
    return k;
}

static int do_verify(const char *pub, const char *file, const char *sigp)
{
    unsigned char md[32], sig[SIG_LEN + 1];
    EVP_PKEY *k = load_key(pub, 0);
    if (!k) { fprintf(stderr, "arca_sigtool: cannot read an Ed25519 public key from %s\n", pub); return 2; }
    FILE *f = fopen(sigp, "rb");
    if (!f) { fprintf(stderr, "arca_sigtool: cannot open %s\n", sigp); EVP_PKEY_free(k); return 2; }
    size_t sn = fread(sig, 1, sizeof sig, f);
    fclose(f);
    if (sn != SIG_LEN) { fprintf(stderr, "arca_sigtool: signature is %zu bytes, want %d\n", sn, SIG_LEN); EVP_PKEY_free(k); return 1; }
    if (hash_file(file, md) != 0) { fprintf(stderr, "arca_sigtool: cannot hash %s (missing or empty)\n", file); EVP_PKEY_free(k); return 2; }
    EVP_MD_CTX *c = EVP_MD_CTX_new();
    int ok = c && EVP_DigestVerifyInit(c, NULL, NULL, NULL, k) == 1
             && EVP_DigestVerify(c, sig, SIG_LEN, md, 32) == 1;
    EVP_MD_CTX_free(c);
    EVP_PKEY_free(k);
    if (!ok) fprintf(stderr, "arca_sigtool: signature does not match\n");
    return ok ? 0 : 1;
}

#ifdef ARCA_SIGNER
static int do_sign(const char *priv, const char *file, const char *sigp)
{
    unsigned char md[32], sig[SIG_LEN];
    size_t sl = sizeof sig;
    EVP_PKEY *k = load_key(priv, 1);
    if (!k) { fprintf(stderr, "arca_sigtool: cannot read an Ed25519 private key from %s\n", priv); return 2; }
    if (hash_file(file, md) != 0) { fprintf(stderr, "arca_sigtool: cannot hash %s\n", file); EVP_PKEY_free(k); return 2; }
    EVP_MD_CTX *c = EVP_MD_CTX_new();
    int ok = c && EVP_DigestSignInit(c, NULL, NULL, NULL, k) == 1
             && EVP_DigestSign(c, sig, &sl, md, 32) == 1 && sl == SIG_LEN;
    EVP_MD_CTX_free(c);
    EVP_PKEY_free(k);
    if (!ok) { fprintf(stderr, "arca_sigtool: signing failed\n"); return 2; }
    FILE *f = fopen(sigp, "wb");
    if (!f || fwrite(sig, 1, SIG_LEN, f) != SIG_LEN || fclose(f) != 0) { fprintf(stderr, "arca_sigtool: cannot write %s\n", sigp); return 2; }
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
