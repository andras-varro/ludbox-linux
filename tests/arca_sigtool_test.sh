#!/usr/bin/env bash
# Host test for native_apps/update/arca_sigtool.c: accepts a good Ed25519 and ML-DSA-65 signature,
# refuses a flipped byte, a wrong key, a truncated and an empty signature, an empty file,
# a missing file. ARCA_SIGTOOL=<path> substitutes the tool (the sabotage run uses a
# verifier that always says yes, and every refusal case then fails).
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
T="$(mktemp -d /tmp/arca-sigtool.XXXXXX)"; trap 'rm -rf "$T"' EXIT
fail=0; pass=0
ok()  { echo "  PASS $1"; pass=$((pass+1)); }
bad() { echo "  FAIL $1"; fail=$((fail+1)); }

TOOL="${ARCA_SIGTOOL:-$T/arca_sigtool}"
# An OpenSSL >= 3.5 carries ML-DSA. ARCA_OPENSSL_PREFIX=<dir with include/ lib/ bin/openssl> picks one
# (the tool is then built and run against it, Ed25519 cases included); otherwise the PATH openssl is used.
SSL_CF=(); SSL_LF=(-lcrypto); OSSL=openssl; MLDSA=0
if [ -n "${ARCA_OPENSSL_PREFIX:-}" ]; then
    P="$ARCA_OPENSSL_PREFIX"; OSSL="$P/bin/openssl"
    SSL_CF=(-I"$P/include"); SSL_LF=(-L"$P/lib" "-Wl,-rpath,$P/lib" -lcrypto)
    export LD_LIBRARY_PATH="$P/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
command -v "$OSSL" >/dev/null || { echo "FAIL: no openssl"; exit 1; }
case "$("$OSSL" version | awk '{print $2}')" in 3.[5-9]*|3.[1-9][0-9]*|[4-9].*) MLDSA=1 ;; esac
if [ -z "${ARCA_SIGTOOL:-}" ]; then
    gcc -O1 -Wall -Wextra -DARCA_SIGNER "${SSL_CF[@]}" -o "$TOOL" "$ROOT/native_apps/update/arca_sigtool.c" "${SSL_LF[@]}" \
        || { echo "FAIL: build"; exit 1; }
fi
openssl() { "$OSSL" "$@"; }

openssl genpkey -algorithm ed25519 -out "$T/k1.pem" 2>/dev/null
openssl genpkey -algorithm ed25519 -out "$T/k2.pem" 2>/dev/null
openssl pkey -in "$T/k1.pem" -pubout -out "$T/p1.pem"
openssl pkey -in "$T/k2.pem" -pubout -out "$T/p2.pem"
head -c 300000 /dev/urandom > "$T/asset"
"$TOOL" sign "$T/k1.pem" "$T/asset" "$T/asset.sig" 2>/dev/null || [ -n "${ARCA_SIGTOOL:-}" ] \
    || { echo "FAIL: sign"; exit 1; }
[ -n "${ARCA_SIGTOOL:-}" ] && head -c 64 /dev/urandom > "$T/asset.sig"

expect() { # name want cmd...
    local name="$1" want="$2"; shift 2
    "$@" >/dev/null 2>&1; local rc=$?
    if [ "$want" = 0 ] && [ $rc -eq 0 ]; then ok "$name"
    elif [ "$want" != 0 ] && [ $rc -ne 0 ]; then ok "$name (rc=$rc)"
    else bad "$name (rc=$rc, want $want)"; fi
}

[ -n "${ARCA_SIGTOOL:-}" ] || expect "good signature accepted" 0 "$TOOL" verify "$T/p1.pem" "$T/asset" "$T/asset.sig"
# The asset is random: write 0xAA where the byte already is 0x55, or the "flip" is a no-op one run in 256.
flipb='\x55'; [ "$(od -An -tx1 -j1000 -N1 "$T/asset" | tr -d ' ')" = 55 ] && flipb='\xaa'
cp "$T/asset" "$T/flip"; printf "%b" "$flipb" | dd of="$T/flip" bs=1 seek=1000 conv=notrunc 2>/dev/null
cmp -s "$T/asset" "$T/flip" && bad "harness: the flipped copy equals the asset"
expect "flipped byte in the asset refused" 1 "$TOOL" verify "$T/p1.pem" "$T/flip" "$T/asset.sig"
flipb='\x55'; [ "$(od -An -tx1 -j5 -N1 "$T/asset.sig" | tr -d ' ')" = 55 ] && flipb='\xaa'
cp "$T/asset.sig" "$T/sigflip"; printf "%b" "$flipb" | dd of="$T/sigflip" bs=1 seek=5 conv=notrunc 2>/dev/null
expect "flipped byte in the signature refused" 1 "$TOOL" verify "$T/p1.pem" "$T/asset" "$T/sigflip"
expect "wrong key refused" 1 "$TOOL" verify "$T/p2.pem" "$T/asset" "$T/asset.sig"
head -c 63 "$T/asset.sig" > "$T/trunc"
expect "truncated signature refused" 1 "$TOOL" verify "$T/p1.pem" "$T/asset" "$T/trunc"
: > "$T/empty"
expect "empty signature refused" 1 "$TOOL" verify "$T/p1.pem" "$T/asset" "$T/empty"
expect "empty file refused" 1 "$TOOL" verify "$T/p1.pem" "$T/empty" "$T/asset.sig"
expect "missing file refused" 1 "$TOOL" verify "$T/p1.pem" "$T/nonexistent" "$T/asset.sig"
expect "missing key refused" 1 "$TOOL" verify "$T/nokey.pem" "$T/asset" "$T/asset.sig"
echo "key with leading comment:"
{ echo "# a comment"; cat "$T/p1.pem"; } > "$T/p1c.pem"
[ -n "${ARCA_SIGTOOL:-}" ] || expect "commented pubkey file accepted" 0 "$TOOL" verify "$T/p1c.pem" "$T/asset" "$T/asset.sig"
DEV="$ROOT/device-files/update-pubkey.pem"
expect "the committed release key does not verify a foreign signature" 1 "$TOOL" verify "$DEV" "$T/asset" "$T/asset.sig"
echo "ML-DSA-65 (the second signature of an update):"
if [ "$MLDSA" = 1 ]; then
    openssl genpkey -algorithm ML-DSA-65 -out "$T/m1.pem" 2>/dev/null
    openssl genpkey -algorithm ML-DSA-65 -out "$T/m2.pem" 2>/dev/null
    openssl genpkey -algorithm ML-DSA-44 -out "$T/m44.pem" 2>/dev/null
    openssl pkey -in "$T/m1.pem" -pubout -out "$T/mp1.pem"
    openssl pkey -in "$T/m2.pem" -pubout -out "$T/mp2.pem"
    openssl pkey -in "$T/m44.pem" -pubout -out "$T/mp44.pem"
    "$TOOL" sign "$T/m1.pem" "$T/asset" "$T/asset.sig2" 2>/dev/null || [ -n "${ARCA_SIGTOOL:-}" ] \
        || { echo "FAIL: ML-DSA sign"; exit 1; }
    [ -n "${ARCA_SIGTOOL:-}" ] && head -c 3309 /dev/urandom > "$T/asset.sig2"
    [ -n "${ARCA_SIGTOOL:-}" ] || [ "$(wc -c < "$T/asset.sig2")" = 3309 ] || bad "harness: the ML-DSA-65 signature is not 3309 bytes"
    [ -n "${ARCA_SIGTOOL:-}" ] || expect "ML-DSA: good signature accepted" 0 "$TOOL" verify "$T/mp1.pem" "$T/asset" "$T/asset.sig2"
    expect "ML-DSA: flipped byte in the asset refused" 1 "$TOOL" verify "$T/mp1.pem" "$T/flip" "$T/asset.sig2"
    flipb='\x55'; [ "$(od -An -tx1 -j7 -N1 "$T/asset.sig2" | tr -d ' ')" = 55 ] && flipb='\xaa'
    cp "$T/asset.sig2" "$T/msigflip"; printf "%b" "$flipb" | dd of="$T/msigflip" bs=1 seek=7 conv=notrunc 2>/dev/null
    expect "ML-DSA: flipped byte in the signature refused" 1 "$TOOL" verify "$T/mp1.pem" "$T/asset" "$T/msigflip"
    expect "ML-DSA: wrong key refused" 1 "$TOOL" verify "$T/mp2.pem" "$T/asset" "$T/asset.sig2"
    head -c 3308 "$T/asset.sig2" > "$T/mtrunc"
    expect "ML-DSA: truncated signature refused" 1 "$TOOL" verify "$T/mp1.pem" "$T/asset" "$T/mtrunc"
    expect "ML-DSA: empty signature refused" 1 "$TOOL" verify "$T/mp1.pem" "$T/asset" "$T/empty"
    expect "ML-DSA: empty file refused" 1 "$TOOL" verify "$T/mp1.pem" "$T/empty" "$T/asset.sig2"
    expect "ML-DSA: an Ed25519 signature under an ML-DSA key refused" 1 "$TOOL" verify "$T/mp1.pem" "$T/asset" "$T/asset.sig"
    expect "ML-DSA: an ML-DSA signature under an Ed25519 key refused" 1 "$TOOL" verify "$T/p1.pem" "$T/asset" "$T/asset.sig2"
    expect "ML-DSA-44 key refused (only -65 is accepted)" 1 "$TOOL" verify "$T/mp44.pem" "$T/asset" "$T/asset.sig2"
    expect "the committed ML-DSA release key does not verify a foreign signature" 1 "$TOOL" verify "$ROOT/device-files/update-pubkey-mldsa.pem" "$T/asset" "$T/asset.sig2"
else
    echo "skip ML-DSA cases: need OpenSSL >= 3.5 (set ARCA_OPENSSL_PREFIX=<dir with include/ lib/ bin/openssl>)"
fi
echo
echo "  $pass passed, $fail failed"
if [ $fail -eq 0 ]; then echo "arca_sigtool_test: PASS"; else echo "arca_sigtool_test: $fail FAILED"; fi
exit $((fail>0))
