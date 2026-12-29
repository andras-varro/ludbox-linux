#!/bin/bash
#
# arca_release_test.sh — regression for release.sh: the `rm -rf "$OUT"` guard and
#                      the git provenance the bundle's NOTICE rests on.
#
# Host-only, no device, no card, no root, no network, no `gh`. Run it:
#
#   wsl.exe -e bash -lc "cd /mnt/c/work/roomwizard && ./tests/arca_release_test.sh"
#
# ── Why the script is COPIED and never sourced ──────────────────────────────
#
# release.sh defines its own ok()/info()/warn()/err(), and err() exits. Sourcing
# it would end this suite on the first refusal and overwrite the helpers below.
# So every case runs the shipped file as a program — in a temp tree, because
# SCRIPT_DIR comes from $0 and the script cd's there and sources lib/arca-bundle.sh
# and lib/arca-release.sh under `set -e` BEFORE it parses a single argument. A copy
# of the bare script dies before reading `--out`.
#
# ── Why `rm` is replaced by a tripwire ──────────────────────────────────────
#
# The guard's whole job is to refuse before the `rm -rf`. Asserting "it exited
# non-zero" cannot see the difference between a refusal and a script that wiped
# the directory and then failed for some later reason — and the defect this suite
# exists for accepted `--out /usr` straight into that `rm -rf`. So group A puts a
# fake `rm` first on PATH: it records its argv and exits 1, which aborts
# release.sh at its own `set -e`. An empty log is the assertion. That is also what
# makes a root spelling safe to exercise against a PRE-FIX copy of the script on
# this host — the guard being measured is exactly the one that would let / through.
#
# The shipped script is not modified to make this work: `rm -rf "$OUT"` is the
# only `rm` in it (measured), so the shim is a precise tripwire and nothing else.
#
# ── What each group is for ──────────────────────────────────────────────────
#
#   A  the --out guard. Every refusal asserted three ways: non-zero exit, an empty
#      tripwire log, and the message. Plus the decoy file survives — "it exited
#      non-zero" is not the claim, "it did not delete that" is.
#   B  the two paths that must be ACCEPTED, which is the half a guard suite
#      normally cannot reach: an empty directory and a re-stage over a real
#      bundle. Both fall through into the four-component ARM build loop, so this
#      group runs against a STUB component (see the hole named below). It ends in
#      a floor — a bundle that staged nothing would pass every other case here.
#   C  GIT_DIRTY, which is what the publish preflight refuses on and what
#      bundle.info records. C1 and C4 are the controls: the check must be able to
#      say "clean", or C2/C3 pass against a check hardwired to say "dirty".
#   D  the host gate: that release.sh runs it once, obeys its verdict, and skips it only
#      under --skip-tests.
#   E  --source-offer / --source-out / --image: the offer script is run under the release's
#      own tag, before the build and after the gate; NOTICE names the file only when it is
#      made; a publish attaches bundle, source file, checksum and image to one release.
#      The offer script and gh are stubs. E0 (stage without the flag) and E7c (a publish
#      without it is refused, nothing run) are the controls.
#      RELEASE_SH=<path> grades another copy; the E sweep is the second half of
#      tests/measure_release_sabotage.sh (ARCA_SAB_COPIES_ONLY=1 runs just that half).
#
# ── Seen failing ────────────────────────────────────────────────────────────
#
# `tests/measure_release_sabotage.sh` is the sweep, and every case in it produces
# failures. Measured 2026-09-07, against a green baseline of 40:
#
#   the pre-fix release.sh entire (git show ba7eded^)   11 failed
#   --out normalisation dropped                          3 failed  cases A3/A4/A5
#   the ownership check dropped                          4 failed  cases A6/A7/A10/A13
#   the quoted-glob guard restored                       30 failed
#   the --cached dirty check dropped                     2 failed  cases C3/C5
#   the post-build --cached half dropped                 1 failed  case C5 alone
#   release.sh replaced by `exit 1`                     32 failed
#   release.sh replaced by `exit 0`                     27 failed
#
# The last two are controls on THIS file rather than on release.sh. `exit 1`
# refuses everything, so a suite asserting only "it failed" would go green on it;
# `exit 0` deletes nothing and succeeds, so a suite reading only the exit status
# would go green on that. Both must fail wholesale, and do.
#
# ⚠️ Note what the sweep does NOT move: A11/A12/A14, the "and the decoy's file is
# still there" cases, keep passing under the ownership-check sabotage. The
# tripwire is why — it aborts the script in place of the `rm -rf`, so the decoy
# survives a guard that has been removed entirely. Those cases witness that the
# tripwire's own claim is true, not that the guard refused; the case above each of
# them is what carries the refusal.
#
# ── The hole, named ─────────────────────────────────────────────────────────
#
# Group B's acceptance is asserted against a stub component script, never against
# a real four-component ARM build. release.sh has no --no-build flag, so nothing
# here can see whether native_apps, vnc_client, scummvm-arca and usb_host
# actually honour `--bundle <dir>`; what it sees is that release.sh calls them
# with exactly those two arguments and consumes the bundle they leave behind.

# shellcheck source-path=SCRIPTDIR
set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
# RELEASE_SH=<path> runs every case against another copy of release.sh: that is how a
# sabotaged copy is graded (tests/measure_release_sabotage.sh), so the shipped file is never edited.
RELEASE_SH="${RELEASE_SH:-$REPO_DIR/release.sh}"
# shellcheck source=../lib/product.sh
. "$REPO_DIR/lib/product.sh"   # PRODUCT_STEM: the tarball is named from it

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'

PASS=0
FAIL=0

ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }

# assert_eq <want> <got> <description>
assert_eq() {
    if [ "$1" = "$2" ]; then ok "$3"; else bad "$3 (want '$1', got '$2')"; fi
}
exists() { if [ -e "$1" ] || [ -L "$1" ]; then ok "$2"; else bad "$2 — missing: $1"; fi; }

if [ ! -f "$RELEASE_SH" ]; then
    echo -e "  ${RED}✗${NC} no release.sh at $RELEASE_SH"
    exit 1
fi

# WSL's own filesystem, not /mnt/c: this builds and deletes directory trees, and
# DrvFs is slow enough that a file-by-file copy of a few scripts is the only kind
# worth doing across the boundary.
TMP=$(mktemp -d /tmp/arca-release-test.XXXXXX)
trap 'rm -rf "$TMP"' EXIT INT TERM

# The update asset is signed with a key generated here, per run. The real key never comes near
# this suite. Exported for every case; group G unsets it where the missing key is the point.
command -v openssl >/dev/null || { echo "  no openssl: the update asset cannot be tested"; exit 1; }
openssl genpkey -algorithm ed25519 -out "$TMP/test-key.pem" 2>/dev/null \
    || { echo "  cannot generate an ed25519 test key"; exit 1; }
export ARCA_UPDATE_SIGNING_KEY="$TMP/test-key.pem"
# ML-DSA (the second signature) needs OpenSSL >= 3.5: ARCA_OPENSSL_PREFIX=<dir with include/ lib/ bin/openssl>, else the PATH one.
SSL_CF=(); SSL_LF=(-lcrypto); SSLB=openssl
if [ -n "${ARCA_OPENSSL_PREFIX:-}" ]; then
    SSLB="$ARCA_OPENSSL_PREFIX/bin/openssl"; SSL_CF=(-I"$ARCA_OPENSSL_PREFIX/include"); SSL_LF=(-L"$ARCA_OPENSSL_PREFIX/lib" "-Wl,-rpath,$ARCA_OPENSSL_PREFIX/lib" -lcrypto)
    export LD_LIBRARY_PATH="$ARCA_OPENSSL_PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
case "$("$SSLB" version 2>/dev/null | awk '{print $2}')" in 3.[5-9]*|3.[1-9][0-9]*|[4-9].*) ;;
    *) echo "skip arca_release_test: every release is signed twice, which needs OpenSSL >= 3.5 (set ARCA_OPENSSL_PREFIX=<dir with include/ lib/ bin/openssl>)"; exit 0 ;; esac
"$SSLB" genpkey -algorithm ML-DSA-65 -out "$TMP/test-key-mldsa.pem" 2>/dev/null || { echo "  cannot generate an ML-DSA-65 test key"; exit 1; }
"$SSLB" pkey -in "$TMP/test-key-mldsa.pem" -pubout -out "$TMP/test-pub2.pem"
"$SSLB" genpkey -algorithm ML-DSA-65 -out "$TMP/other-key-mldsa.pem" 2>/dev/null; "$SSLB" pkey -in "$TMP/other-key-mldsa.pem" -pubout -out "$TMP/other-pub2.pem"
export ARCA_UPDATE_SIGNING_KEY_MLDSA="$TMP/test-key-mldsa.pem"

# ── the tripwire ────────────────────────────────────────────────────────────
SHIM="$TMP/shim"
mkdir -p "$SHIM"
cat > "$SHIM/rm" <<'RMSHIM'
#!/bin/bash
# Not an rm. Records its argv and fails, which aborts release.sh at its own
# `set -e` — so a guard that let a path through is visible as a LOGGED path
# instead of as a deleted tree.
printf '%s\n' "$*" >> "$ARCA_RM_LOG"
exit 1
RMSHIM
chmod +x "$SHIM/rm"

# ── the temp tree ───────────────────────────────────────────────────────────
# Only what release.sh sources, file by file. Never `cp -a` the repo: the card
# captures and scummvm/ are gigabytes, and a copy of a source INTO the repo is
# what once made another suite fail.
#
# The stub is the whole reason a tree is built rather than the repo used: it
# stands in for `<comp>/build-and-deploy.sh --bundle <dir>`, which is otherwise a
# four-component ARM cross-build.
build_tree() {
    local t="$1"
    mkdir -p "$t/lib" "$t/native_apps" "$t/tests"
    cp "$RELEASE_SH"                   "$t/release.sh"
    cp "$REPO_DIR/lib/arca-bundle.sh"  "$t/lib/arca-bundle.sh"
    cp "$REPO_DIR/lib/arca-release.sh" "$t/lib/arca-release.sh"
    # release.sh names its tarball and release title from lib/product.sh, which reads the
    # repo's os-release file: both ride along or the script dies before parsing an argument.
    cp "$REPO_DIR/lib/product.sh"      "$t/lib/product.sh"
    mkdir -p "$t/rootfs/board/arca"
    cp "$REPO_DIR/rootfs/board/arca/os-release" "$t/rootfs/board/arca/os-release"
    echo 1 > "$t/rootfs/board/arca/model-gen"   # the fixture is generation 1 whatever the repo is; E7g sets 2 itself
    cp "$REPO_DIR/lib/arca-model.sh" "$t/lib/arca-model.sh"
    # the Pi config.txt the --update-kernel-rpi3/-rpi4 parts carry (the card image's own file)
    mkdir -p "$t/rootfs/board/rpi4/boot"
    cp "$REPO_DIR/rootfs/board/rpi4/boot/config.txt" "$t/rootfs/board/rpi4/boot/config.txt"
    cp "$REPO_DIR/rootfs/board/rpi4/boot/cmdline.txt" "$t/rootfs/board/rpi4/boot/cmdline.txt"
    # The update asset: the plan compiler, the rules it compiles with every file they install,
    # and the signer's source. Copied from the repo, so a rules record whose source is missing
    # fails here as it would on a release.
    cp "$REPO_DIR/lib/arca-os-release.sh" "$t/lib/"
    cp "$REPO_DIR/lib/arca-payload.sh" "$t/lib/"
    cp "$REPO_DIR/LICENSE.md" "$t/"
    cp "$REPO_DIR/lib/arca-provision.sh" "$REPO_DIR/lib/arca-board.sh" "$REPO_DIR/lib/arca-identify.sh" "$t/lib/"
    mkdir -p "$t/native_apps/update" "$t/device-files"
    cp "$REPO_DIR/native_apps/update/arca_sigtool.c" "$t/native_apps/update/"
    cp "$REPO_DIR/device-files/provision-rules.conf" "$t/device-files/"
    cp "$REPO_DIR/device-files/arca-selftest" "$t/device-files/"
    awk -F'\t' '$1 == "install" && $0 !~ /^[ \t]*#/ {print $5}' "$REPO_DIR/device-files/provision-rules.conf" | sort -u | while read -r src; do
        mkdir -p "$t/$(dirname "$src")"
        cp "$REPO_DIR/$src" "$t/$src"
    done
    cat > "$t/tests/run-all.sh" <<'STUBGATE'
#!/bin/bash
# Stub for the host gate. release.sh invokes exactly:
#   bash "$SCRIPT_DIR/tests/run-all.sh"
# The real gate takes ~190 s and needs gcc, shellcheck and a git checkout, none
# of which this temp tree has — so a stub, for the same reason the component
# build script is stubbed. What group D asserts is that release.sh CALLS it and
# obeys its exit code, and the verdict is dialled in per case with
# ARCA_STUB_GATE_RC. The marker is how a case proves --skip-tests did not call it.
[ -n "${ARCA_STUB_GATE_MARKER:-}" ] && echo called >> "$ARCA_STUB_GATE_MARKER"
echo "stub host gate: exiting ${ARCA_STUB_GATE_RC:-0}"
exit "${ARCA_STUB_GATE_RC:-0}"
STUBGATE
    cat > "$t/tests/leak_gate.sh" <<'STUBLEAK'
#!/bin/bash
# Stub for the leak gate. release.sh invokes exactly:
#   bash tests/leak_gate.sh --check                 (preflight, before the build)
#   bash tests/leak_gate.sh <tarball> [<image>...]  (after the tar)
# Verdicts are dialled in with ARCA_STUB_LEAK_CHECK_RC and ARCA_STUB_LEAK_RC; the marker
# records which form was called.
if [ "${1:-}" = "--check" ]; then
    [ -z "${ARCA_STUB_LEAK_MARKER:-}" ] || echo check >> "$ARCA_STUB_LEAK_MARKER"
    echo "stub leak gate --check: exiting ${ARCA_STUB_LEAK_CHECK_RC:-0}"
    exit "${ARCA_STUB_LEAK_CHECK_RC:-0}"
fi
[ -f "${1:-}" ] || { echo "stub leak gate: first artifact is not a file: ${1:-}" >&2; exit 2; }
[ -z "${ARCA_STUB_LEAK_MARKER:-}" ] || echo "scan $#" >> "$ARCA_STUB_LEAK_MARKER"
echo "stub leak gate scan: exiting ${ARCA_STUB_LEAK_RC:-0}"
exit "${ARCA_STUB_LEAK_RC:-0}"
STUBLEAK
    cat > "$t/native_apps/build-and-deploy.sh" <<'STUBCOMP'
#!/bin/bash
# Stub. release.sh invokes exactly:
#   ( cd <comp> && bash ./build-and-deploy.sh --bundle <OUT_ABS> )
# so the argument shape is asserted here, where a change to it fails loudly
# instead of staging an empty bundle.
set -e
[ $# -eq 2 ]          || { echo "stub: expected 2 args, got $#: $*" >&2; exit 1; }
[ "$1" = "--bundle" ] || { echo "stub: expected --bundle, got '$1'" >&2; exit 1; }
[ -d "$2" ]           || { echo "stub: --bundle is not a directory: $2" >&2; exit 1; }
HERE="$(cd "$(dirname "$0")" && pwd)"
# shellcheck source=../lib/arca-bundle.sh
. "$HERE/../lib/arca-bundle.sh"
echo "stub payload" > "$HERE/payload.bin"
arca_bundle_init "$2" native_apps
arca_bundle_add  "$2" native_apps 0755 "$HERE/payload.bin" /opt/games/stub_game
[ -z "${ARCA_STUB_EXTRA_TARGET:-}" ] || arca_bundle_add "$2" native_apps 0644 "$HERE/payload.bin" "$ARCA_STUB_EXTRA_TARGET"
arca_bundle_finish "$2" native_apps >/dev/null
if [ -n "${ARCA_ORDER_LOG:-}" ]; then echo component >> "$ARCA_ORDER_LOG"; fi
echo "stub: staged 1 file"
STUBCOMP
    # Stub for rootfs/make-source-offer.sh. The real one is a 0.7 GB assembly that reads
    # caches this temp tree does not have, so what is asserted is how release.sh CALLS it
    # (argv, order) and what it does with the file it leaves. It writes the file name the
    # real script writes: <stem>-source-<tag>[-dev].tar plus .sha256, -dev when the
    # tree is dirty, measured with the same two git commands.
    mkdir -p "$t/rootfs"
    cat > "$t/rootfs/make-source-offer.sh" <<'STUBOFFER'
#!/bin/bash
set -u
HERE="$(cd "$(dirname "$0")/.." && pwd)"
# shellcheck source=../lib/product.sh
. "$HERE/lib/product.sh"
if [ -n "${ARCA_OFFER_LOG:-}" ]; then printf '%s\n' "$*" >> "$ARCA_OFFER_LOG"; fi
if [ -n "${ARCA_ORDER_LOG:-}" ]; then echo offer >> "$ARCA_ORDER_LOG"; fi
[ "${ARCA_STUB_OFFER_RC:-0}" = 0 ] || { echo "stub offer: failing as told" >&2; exit "$ARCA_STUB_OFFER_RC"; }
tag="" out=""
while [ $# -gt 0 ]; do
    case "$1" in
        --tag) tag="$2"; shift 2 ;;
        --out) out="$2"; shift 2 ;;
        --image) shift 2 ;;
        *) shift ;;
    esac
done
dev=""
if ! git -C "$HERE" diff --quiet 2>/dev/null || ! git -C "$HERE" diff --cached --quiet 2>/dev/null; then dev="-dev"; fi
[ -z "${ARCA_STUB_OFFER_NOFILE:-}" ] || exit 0
mkdir -p "$out"
echo "stub source" > "$out/${PRODUCT_STEM}-source-${tag}${dev}.tar"
echo "stub sha256  ${PRODUCT_STEM}-source-${tag}${dev}.tar" > "$out/${PRODUCT_STEM}-source-${tag}${dev}.tar.sha256"
STUBOFFER
}

# The fixture rpi4 GPU payload (the layout of rootfs/board/rpi4/build-gpu.sh's gpu-rpi4.tar), found through the
# ARCA_PAYLOAD_HOME seam so every run below has the payload release.sh now requires of an rpi4 asset.
PLR="$TMP/plroot"
plroot() {
    local p
    rm -rf "$PLR"; mkdir -p "$PLR/usr/lib/dri" "$PLR/usr/share/drirc.d" "$PLR/usr/share/doc/arca-licenses/gpu" "$PLR/opt/arca/retro/cores" "$PLR/opt/arca/retro/systems" "$PLR/opt/arca/retro/ppsspp"
    for p in usr/lib/dri/v3d_dri.so usr/lib/libEGL.so.1.0.0 usr/lib/libGLESv2.so.2.0.0 usr/lib/libdrm.so.2.124.0 usr/share/drirc.d/00-mesa-defaults.conf \
             usr/share/doc/arca-licenses/gpu/mesa-license.rst usr/share/doc/arca-licenses/gpu/libdrm-license.txt opt/arca/retro/ppsspp/compat.ini; do echo x > "$PLR/$p"; done
    ln -s libEGL.so.1.0.0 "$PLR/usr/lib/libEGL.so.1"; ln -s libGLESv2.so.2.0.0 "$PLR/usr/lib/libGLESv2.so.2"; ln -s libdrm.so.2.124.0 "$PLR/usr/lib/libdrm.so.2"
    echo x > "$PLR/opt/arca/retro/cores/x_libretro.so"; chmod 0755 "$PLR/opt/arca/retro/cores/x_libretro.so"
    printf 'core=x_libretro.so\nrequires=gles3\n' > "$PLR/opt/arca/retro/systems/x.sys"
}
PLHOME="$TMP/plhome"; mkdir -p "$PLHOME/rpi4-gpu"
plroot; (cd "$PLR" && tar -cf "$PLHOME/rpi4-gpu/gpu-rpi4.tar" --sort=name -- *)
export ARCA_PAYLOAD_HOME="$PLHOME"

TREE="$TMP/tree"
build_tree "$TREE"

# ── the canary ──────────────────────────────────────────────────────────────
# Laid out like a real root and deliberately OUTSIDE every --out used below, so a
# guard failure has somewhere visible to land instead of only showing up as a
# passing test.
CANARY="$TMP/canary"
mkdir -p "$CANARY/etc" "$CANARY/usr/lib"
echo "root:x:0:0" > "$CANARY/etc/shadow"
echo "so"         > "$CANARY/usr/lib/libX11.so.6"
canary_md5() { (cd "$CANARY" && find . -type f -exec md5sum {} + | LC_ALL=C sort | md5sum); }
CANARY_MD5=$(canary_md5)

RM_LOG="$TMP/rm.log"
OUT_TXT=""
ST=0

# run_guard <tree> [args...]   — `rm` is the tripwire; the log is truncated first.
run_guard() {
    local t="$1"; shift
    : > "$RM_LOG"
    OUT_TXT=$(cd "$t" && ARCA_RM_LOG="$RM_LOG" PATH="$SHIM:$PATH" \
        bash "$t/release.sh" --stage-only --component native_apps "$@" 2>&1)
    ST=$?
}

# run_full <tree> [args...]    — the real thing, real rm, no tripwire.
run_full() {
    local t="$1"; shift
    OUT_TXT=$(cd "$t" && bash "$t/release.sh" --stage-only --component native_apps "$@" 2>&1)
    ST=$?
}

# refuse <out-value> <message-substring> <description>
# ⚠️ The tripwire is checked BEFORE the message: a script that wiped the tree and
# then died also exits non-zero, and that is the defect, not the fix.
refuse() {
    local outv="$1" rx="$2" desc="$3"
    run_guard "$TREE" --out "$outv"
    if [ "$ST" -eq 0 ]; then
        bad "$desc — release.sh exited 0"
    elif [ -s "$RM_LOG" ]; then
        bad "$desc — it reached 'rm $(tr '\n' ' ' < "$RM_LOG")'"
    elif printf '%s\n' "$OUT_TXT" | grep -qF -e "$rx"; then
        ok "$desc"
    else
        bad "$desc — refused, but no line contained '$rx'"
        printf '%s\n' "$OUT_TXT" | tail -5 | sed 's/^/        /'
    fi
}

# ═══════════════════════════════════════════════════════════════════════════
echo ""
echo "A. release.sh --out — the guard on the rm -rf"
echo "   (rm is a tripwire here, so a root spelling that got through is logged, not run)"
# ═══════════════════════════════════════════════════════════════════════════

# A0 is the control on the harness. If the tripwire cannot fire, every refusal
# below is unfalsifiable — so it is fired deliberately, with an --out the guard
# must ACCEPT.
mkdir -p "$TMP/tripwire-probe"
run_guard "$TREE" --out "$TMP/tripwire-probe"
if [ -s "$RM_LOG" ]; then
    ok "A0 the tripwire fires on an ACCEPTED --out — group A can see a guard that let one through"
else
    bad "A0 the tripwire never fired on an accepted --out — every refusal below is unfalsifiable"
fi

refuse ""     "--out needs a value"          "A1 an empty --out is refused at parse time"
refuse "/"    "resolves to this host's root" "A2 --out / is refused"
refuse "//"   "resolves to this host's root" "A3 --out // is refused (normalises to /)"
refuse "///"  "resolves to this host's root" "A4 --out /// is refused"
refuse "/."   "resolves to this host's root" "A5 --out /. is refused"

# ⚠️ Its own case, because it normalises to '/.' and not to '/': it is caught by
# the OWNERSHIP check, a different line of the guard from the four above.
refuse "/.//" "is not empty and is not a staged bundle" \
    "A6 --out /.// is refused by the ownership check, not the root check"

refuse "/usr" "is not empty and is not a staged bundle" \
    "A7 --out /usr is refused — the reported defect"

refuse "../x"        "path containing '..'" "A8 --out ../x is refused"
refuse "$TMP/a/../b" "path containing '..'" "A9 .. anywhere in --out is refused, not just at the front"

# A decoy: a non-empty directory that is not a bundle. The assertion is that the
# FILE SURVIVES, not merely that the command failed.
DECOY="$TMP/decoy"
mkdir -p "$DECOY/sub"
echo "do not delete me" > "$DECOY/precious.txt"
echo "nor me"           > "$DECOY/sub/also.txt"
refuse "$DECOY" "is not empty and is not a staged bundle" \
    "A10 a non-empty non-bundle directory is refused"
exists "$DECOY/precious.txt" "A11 and the decoy's file is still there"
exists "$DECOY/sub/also.txt" "A12 and so is the one a level down"

# Half a bundle is not a bundle: root/ without manifest.d/ must still refuse.
HALF="$TMP/half"
mkdir -p "$HALF/root/opt"
echo "x" > "$HALF/root/opt/thing"
refuse "$HALF" "is not empty and is not a staged bundle" \
    "A13 root/ without manifest.d/ is not a bundle"
exists "$HALF/root/opt/thing" "A14 and its file survives"

# An existing regular file, not a directory.
echo "not a dir" > "$TMP/afile"
refuse "$TMP/afile" "exists and is not a directory" "A15 --out pointing at a regular file is refused"
exists "$TMP/afile" "A16 and the file survives"

# ═══════════════════════════════════════════════════════════════════════════
echo ""
echo "B. the two paths that must be ACCEPTED"
echo "   (against a stub component — see the hole named in this file's header)"
# ═══════════════════════════════════════════════════════════════════════════

EMPTY="$TMP/accept-empty"
mkdir -p "$EMPTY"
run_full "$TREE" --out "$EMPTY"
if [ "$ST" -eq 0 ]; then
    ok "B1 an EMPTY existing directory is accepted"
else
    bad "B1 an EMPTY existing directory is accepted — exited $ST"
    printf '%s\n' "$OUT_TXT" | tail -8 | sed 's/^/        /'
fi
exists "$EMPTY/root/opt/games/stub_game"    "B2 the stub's artifact is staged under root/"
exists "$EMPTY/manifest.d/native_apps.list" "B3 and its manifest was written"
exists "$EMPTY/NOTICE"                      "B4 NOTICE is written"
exists "$EMPTY/manifest.d/bundle.info"      "B5 bundle.info is written"

# The device path is $ARCA_BUNDLE_STAMP, and there is one spelling of it. Read it
# from the library rather than repeating it here, so a move of the stamp fails
# this case instead of silently passing against a stale literal.
STAMP=$(sed -n 's/^ARCA_BUNDLE_STAMP=//p' "$REPO_DIR/lib/arca-bundle.sh" | head -1 | tr -d '"')
if [ -n "$STAMP" ]; then
    ok "B6 the stamp's device path was read from lib/arca-bundle.sh ($STAMP)"
else
    bad "B6 could not read ARCA_BUNDLE_STAMP from lib/arca-bundle.sh — B7 is meaningless"
fi
exists "$EMPTY/root$STAMP" "B7 and the same bytes are staged as an installable artifact"

assert_eq "native_apps" "$(sed -n 's/^components=//p' "$EMPTY/manifest.d/bundle.info" | tr -d ' ')" \
    "B8 bundle.info names the component, and not the reserved meta manifest"

# ⚠️ The floor. A bundle that staged nothing satisfies every refusal case above
# and most of the structural ones.
B_ENTRIES=$(grep -c . "$EMPTY/manifest.d/native_apps.list" 2>/dev/null || true)
if [ "${B_ENTRIES:-0}" -ge 1 ]; then
    ok "B9 the run staged $B_ENTRIES file(s) — it did not pass by staging nothing"
else
    bad "B9 the run staged ${B_ENTRIES:-0} files, so every structural case above is vacuous"
fi

TARS=$(find "$TREE/build" -maxdepth 1 -name "${PRODUCT_STEM}-apps-*.tar.gz" 2>/dev/null | grep -c . || true)
if [ "${TARS:-0}" -ge 1 ]; then
    ok "B10 the tarball landed under the tree's own build/"
else
    bad "B10 no tarball under $TREE/build"
fi
if printf '%s\n' "$OUT_TXT" | grep -qF "Staged only"; then
    ok "B11 --stage-only ran to the end and published nothing"
else
    bad "B11 --stage-only did not reach its own closing message"
fi

# THE case the ownership check must not break: re-staging over a real bundle.
run_full "$TREE" --out "$EMPTY"
if [ "$ST" -eq 0 ]; then
    ok "B12 a re-stage over a real staged bundle is accepted"
else
    bad "B12 a re-stage over a real staged bundle is accepted — exited $ST"
    printf '%s\n' "$OUT_TXT" | tail -8 | sed 's/^/        /'
fi
exists "$EMPTY/manifest.d/native_apps.list" "B13 and the bundle is there after the re-stage"

# A path that does not exist at all.
run_full "$TREE" --out "$TMP/accept-fresh/deeper"
if [ "$ST" -eq 0 ]; then
    ok "B14 a --out that does not exist yet is created"
else
    bad "B14 a --out that does not exist yet is created — exited $ST"
fi
exists "$TMP/accept-fresh/deeper/manifest.d/native_apps.list" "B15 and staged into"

assert_eq "$CANARY_MD5" "$(canary_md5)" \
    "B16 nothing outside the --out directories was touched by any case so far"

# ═══════════════════════════════════════════════════════════════════════════
echo ""
echo "C. GIT_DIRTY — what the publish preflight refuses on, and what bundle.info records"
echo "   (--stage-only skips the preflight, so bundle.info's commit= line is the readout)"
# ═══════════════════════════════════════════════════════════════════════════

GTREE="$TMP/gtree"
build_tree "$GTREE"
(
    cd "$GTREE" || exit 1
    git init -q .
    git config user.email "test@example.invalid"
    git config user.name  "arca_release_test"
    # ⚠️ An A/B must change exactly one thing, and without this it changes two.
    # A staged run writes build/<stem>-apps-*.tar.gz and the stub's payload
    # INSIDE this fixture repo, so `git add -A` below would stage them too and
    # the next run's regenerated tarball would then read as a worktree change.
    # C4 passed by accident for that reason before this file existed: measured,
    # it went dirty under a sabotage that has nothing to do with it.
    printf 'build/\npayload.bin\n' > .gitignore
    echo "tracked" > marker.txt
    git add -A
    git commit -qm "fixture"
) > "$TMP/git-setup.log" 2>&1

if [ -d "$GTREE/.git" ]; then
    ok "C0 the fixture repo was created"
else
    bad "C0 the fixture repo was created — every case in C below is meaningless"
    sed 's/^/        /' "$TMP/git-setup.log"
fi

# dirty_of <out-dir>  -> "" for clean, " (dirty)" for dirty, read from bundle.info
dirty_of() {
    run_full "$GTREE" --out "$1"
    if [ "$ST" -ne 0 ]; then echo "STAGE-FAILED-$ST"; return; fi
    sed -n 's/^commit=[0-9a-f][0-9a-f]*//p' "$1/manifest.d/bundle.info"
}

# ⚠️ C1 is the control. Without it, C2 and C3 pass against a check hardwired to
# say "dirty" — which is exactly what deleting its first half would produce.
assert_eq "" "$(dirty_of "$TMP/g-clean")" \
    "C1 a clean tree stamps commit= with no marker"

echo "changed" >> "$GTREE/marker.txt"
assert_eq " (dirty)" "$(dirty_of "$TMP/g-worktree")" \
    "C2 an UNSTAGED modification is dirty"

git -C "$GTREE" add -A > /dev/null 2>&1
# `git diff --quiet` alone exits 0 here — it compares the worktree against the
# INDEX. This is THE case: `git add -A` then `--tag` would publish a release whose
# NOTICE offers source that is in no commit.
assert_eq " (dirty)" "$(dirty_of "$TMP/g-staged")" \
    "C3 a STAGED-but-uncommitted modification is dirty"

git -C "$GTREE" commit -qm "second" > /dev/null 2>&1
assert_eq "" "$(dirty_of "$TMP/g-committed")" \
    "C4 and committing it reads clean again — the check can still say clean"

# The other half of the same defect: the post-build re-check needs both forms too,
# or a component build that modified a tracked file publishes anyway. It is
# unreachable with --stage-only, so this one is asserted against the shipped text.
#
# ⚠️ Which part of the count is the harness: the bare string `diff --cached
# --quiet` appears THREE times in release.sh, because the comment explaining the
# fix quotes it. The `-C "$SCRIPT_DIR"` is what distinguishes the two call sites
# from the prose about them — measured, this case read 3 before the pattern was
# anchored on it.
# shellcheck disable=SC2016  # the literal $SCRIPT_DIR is the point: it is what
# distinguishes the two call sites from the comment quoting them.
BOTH=$(grep -cF 'git -C "$SCRIPT_DIR" diff --cached --quiet' "$RELEASE_SH" || true)
assert_eq "2" "${BOTH:-0}" \
    "C5 both dirty checks in the shipped script compare against HEAD as well as the index"

assert_eq "$CANARY_MD5" "$(canary_md5)" \
    "C6 the canary is still intact at the end of the run"

# ═══════════════════════════════════════════════════════════════════════════
echo ""
echo "D. the host gate — that release.sh runs it, and obeys it"
echo "   (the gate is stubbed; its verdict is dialled in per case)"
# ═══════════════════════════════════════════════════════════════════════════
# ⚠️ This group exists because the gate's own placement in release.sh was wrong
# once, and this suite is what found it. Inserted before the --out refusals, the
# call preempted them: in this temp tree the gate is reached before any --out
# case, so a non-zero verdict aborted release.sh and groups A and B reported 30
# failures with A0 declaring every refusal below it unfalsifiable. The gate now
# sits after every local refusal and immediately before the first build, and
# D1/D2 are what will notice if it ever moves back.
GATE_MARK="$TMP/gate-called.log"

: > "$GATE_MARK"
ARCA_STUB_GATE_MARKER="$GATE_MARK" ARCA_STUB_GATE_RC=1 \
    run_full "$TREE" --out "$TMP/d-fail"
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "host gate FAILED"; then
    ok "D1 a gate verdict of 1 refuses the release"
else
    bad "D1 a gate verdict of 1 must refuse the release — exit $ST"
    printf '%s\n' "$OUT_TXT" | tail -4 | sed 's/^/        /'
fi
assert_eq "0" "$([ -d "$TMP/d-fail" ] && find "$TMP/d-fail" -type f | wc -l | tr -d ' ' || echo 0)" \
    "D1b and stages no file"

: > "$GATE_MARK"
ARCA_STUB_GATE_MARKER="$GATE_MARK" ARCA_STUB_GATE_RC=2 \
    run_full "$TREE" --out "$TMP/d-harness"
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "could not judge"; then
    ok "D2 a gate verdict of 2 refuses as HARNESS ERROR, not as a failed test"
else
    bad "D2 a gate verdict of 2 must refuse with 'could not judge' — exit $ST"
    printf '%s\n' "$OUT_TXT" | tail -4 | sed 's/^/        /'
fi

: > "$GATE_MARK"
ARCA_STUB_GATE_MARKER="$GATE_MARK" ARCA_STUB_GATE_RC=0 \
    run_full "$TREE" --out "$TMP/d-pass"
assert_eq "0" "$ST" "D3 a gate verdict of 0 lets the release proceed"
assert_eq "1" "$(grep -c called "$GATE_MARK" || true)" \
    "D3b and the gate was called exactly once"

# ⚠️ The marker is the assertion, not the exit status: --skip-tests would still
# exit 0 with a gate that ran and passed, so "it did not run" needs a witness.
: > "$GATE_MARK"
ARCA_STUB_GATE_MARKER="$GATE_MARK" ARCA_STUB_GATE_RC=1 \
    run_full "$TREE" --out "$TMP/d-skip" --skip-tests
assert_eq "0" "$ST" "D4 --skip-tests proceeds even with a gate that would fail"
assert_eq "0" "$(grep -c called "$GATE_MARK" || true)" \
    "D4b and the gate was never invoked at all"

# ═══════════════════════════════════════════════════════════════════════════
echo ""
echo "F. the leak gate — preflight before the build, scan after the tar, fail closed"
echo "   (tests/leak_gate.sh is stubbed; its verdicts are dialled in per case)"
# ═══════════════════════════════════════════════════════════════════════════
LEAK_MARK="$TMP/leak-called.log"

: > "$LEAK_MARK"
ARCA_STUB_LEAK_MARKER="$LEAK_MARK" ARCA_STUB_LEAK_CHECK_RC=2 \
    run_full "$TREE" --out "$TMP/f-nodeny"
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "leak gate cannot judge"; then
    ok "F1 a missing deny file (check exit 2) refuses the release"
else
    bad "F1 a leak gate that cannot judge must refuse — exit $ST"
fi
assert_eq "0" "$([ -d "$TMP/f-nodeny" ] && find "$TMP/f-nodeny" -type f | wc -l | tr -d ' ' || echo 0)" \
    "F1b before anything is built or staged"
assert_eq "check" "$(tr '\n' ' ' < "$LEAK_MARK" | sed 's/ $//')" "F1c and only the preflight ran"

: > "$LEAK_MARK"
ARCA_STUB_LEAK_MARKER="$LEAK_MARK" ARCA_STUB_LEAK_RC=1 \
    run_full "$TREE" --out "$TMP/f-leak" --skip-tests
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "leak gate exited 1"; then
    ok "F2 a scan verdict of 1 refuses the release, even with --skip-tests"
else
    bad "F2 a leak must refuse — exit $ST"
    printf '%s\n' "$OUT_TXT" | tail -4 | sed 's/^/        /'
fi
assert_eq "0" "$([ -d "$TMP/f-leak" ] && find "$TMP/f-leak" -type f | wc -l | tr -d ' ' || echo 0)" \
    "F2b and the staged bundle is removed"
assert_eq "0" "$(find "$TREE/build" -maxdepth 1 -name '*.tar.gz' 2>/dev/null | wc -l | tr -d ' ')" "F2c and so is the tarball"

: > "$LEAK_MARK"
ARCA_STUB_LEAK_MARKER="$LEAK_MARK" ARCA_STUB_LEAK_RC=2 \
    run_full "$TREE" --out "$TMP/f-judge" --skip-tests
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "leak gate exited 2"; then
    ok "F3 a scan that could not judge (2) refuses too"
else
    bad "F3 exit 2 from the scan must refuse — exit $ST"
fi

: > "$LEAK_MARK"
ARCA_STUB_LEAK_MARKER="$LEAK_MARK" \
    run_full "$TREE" --out "$TMP/f-pass" --skip-tests
assert_eq "0" "$ST" "F4 a clean verdict lets the release stage (control for F1-F3)"
assert_eq "check scan 3" "$(tr '\n' ' ' < "$LEAK_MARK" | sed 's/ $//')" "F4b preflight, then one scan of the tarball and both update assets"
exists "$(find "$TREE/build" -maxdepth 1 -name '*.tar.gz' | head -1)" "F4c and the tarball is kept"

# ═══════════════════════════════════════════════════════════════════════════
echo ""
echo "E. the source offer — --source-offer, --source-out, --image, and the NOTICE that names the file"
echo "   (rootfs/make-source-offer.sh and gh are stubs; what is asserted is how release.sh calls them)"
# ═══════════════════════════════════════════════════════════════════════════
# The offer is GPLv2 section 3(a) source for the card image, offered from the place the image
# is published and under its tag. What can go wrong here is a release that carries the image and
# not the source, a NOTICE that offers a file the release lacks, or a tag that differs between
# the three. E0 and E7c are the controls: a stage without --source-offer must behave as before
# and a publish without it must run nothing, or the cases between them pass against a script
# that always runs the offer.
DAY=$(date -u '+%Y%m%d')
IMG="$TMP/card.img"; echo "pretend image" > "$IMG"
OFFLOG="$TMP/offer.log"; ORDLOG="$TMP/order.log"; GHLOG="$TMP/gh.log"; GHNOTES="$TMP/gh-notes.log"
GHSHIM="$TMP/ghshim"
mkdir -p "$GHSHIM"
cat > "$GHSHIM/gh" <<'GHSTUB'
#!/bin/bash
# Not gh. Records its argv and the release notes it was handed, and answers `release view`.
printf '%s\n' "$*" >> "$ARCA_GH_LOG"
prev=""
for a in "$@"; do
    if [ "$prev" = "--notes-file" ]; then cat "$a" >> "$ARCA_GH_NOTES"; fi
    prev="$a"
done
if [ "$1 $2" = "release view" ]; then echo "https://example.invalid/releases/$3"; fi
exit 0
GHSTUB
chmod +x "$GHSHIM/gh"

# A clean, pushed tree, so a publish passes the preflight: a fixture repo with a fake remote.
PTREE="$TMP/ptree"
build_tree "$PTREE"
(
    cd "$PTREE" || exit 1
    git init -q .
    git config user.email "test@example.invalid"
    git config user.name  "arca_release_test"
    printf 'build/\npayload.bin\n' > .gitignore
    git add -A
    git commit -qm "fixture"
    git remote add origin git@github.com:acme/widget.git
    git update-ref refs/remotes/origin/main HEAD
) > "$TMP/git-setup-p.log" 2>&1
if [ -n "$(git -C "$PTREE" branch -r --contains HEAD 2>/dev/null)" ]; then
    ok "E00 the publish fixture is clean and its commit is on a (fake) remote branch"
else
    bad "E00 the publish fixture has no remote branch — the publish cases below are meaningless"
fi

# run_e <tree> [args...]  — gh is the stub; the env the caller prefixes reaches the stubs.
run_e() {
    local t="$1"; shift
    OUT_TXT=$(cd "$t" && PATH="$GHSHIM:$PATH" ARCA_OFFER_LOG="$OFFLOG" ARCA_ORDER_LOG="$ORDLOG" \
        ARCA_GH_LOG="$GHLOG" ARCA_GH_NOTES="$GHNOTES" ARCA_STUB_GATE_MARKER="$GATE_MARK" \
        bash "$t/release.sh" "$@" 2>&1)
    ST=$?
}
reset_logs() { : > "$OFFLOG"; : > "$ORDLOG"; : > "$GHLOG"; : > "$GHNOTES"; : > "$GATE_MARK"; }
# notice_names <bundle dir> : the source file NOTICE names, or empty
notice_names() { grep -o "${PRODUCT_STEM}-source-[A-Za-z0-9._-]*\.tar" "$1/NOTICE" | head -n 1; }

# E0: no --source-offer: the offer is not run, and NOTICE does not name a file it lacks
reset_logs
run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e0"
assert_eq "0" "$ST" "E0 a release without --source-offer still stages"
assert_eq "0" "$(grep -c . "$OFFLOG")" "E0b and the offer script was never run"
assert_eq "" "$(notice_names "$TMP/e0")" "E0c and NOTICE names no source file"
if grep -qF "without a source file" "$TMP/e0/NOTICE"; then
    ok "E0d and NOTICE says the bundle was staged without one"
else
    bad "E0d NOTICE should say the bundle was staged without a source file"
fi

# E1: --source-offer with --stage-only
reset_logs
run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e1" --source-offer --source-out "$TMP/srcout1"
assert_eq "0" "$ST" "E1 --source-offer stages"
assert_eq "1" "$(grep -c . "$OFFLOG")" "E1b and the offer script ran exactly once"
for want in "--tag $DAY" "--allow-dev" "--out $TMP/srcout1"; do
    if grep -qF -e "$want" "$OFFLOG"; then ok "E1c the offer was called with '$want'"; else bad "E1c the offer was not called with '$want': $(cat "$OFFLOG")"; fi
done
exists "$TMP/srcout1/${PRODUCT_STEM}-source-${DAY}.tar" "E1d the source file is where --source-out said"
assert_eq "${PRODUCT_STEM}-source-${DAY}.tar" "$(notice_names "$TMP/e1")" \
    "E1e NOTICE names exactly that file, under the same tag as the bundle tarball"
if grep -qF "${PRODUCT_STEM}-source-${DAY}.tar.sha256" "$TMP/e1/NOTICE"; then
    ok "E1f and its .sha256"
else
    bad "E1f NOTICE does not name the .sha256"
fi
exists "$PTREE/build/${PRODUCT_STEM}-apps-${DAY}.tar.gz" "E1g and the bundle tarball carries the same tag stem"
assert_eq "1" "$(grep -c called "$GATE_MARK" || true)" \
    "E1h and the host gate ran (so 'the gate did not run' in E4b/E6b is a real reading)"

# E2: the offer comes before the components build
assert_eq "offer component" "$(tr '\n' ' ' < "$ORDLOG" | sed 's/ $//')" \
    "E2 the offer is assembled before the first component builds"

# E3: a dirty tree: the file written is -dev, and NOTICE names that one (TREE is not a git repo,
# which release.sh reads as dirty)
reset_logs
run_e "$TREE" --stage-only --component native_apps --out "$TMP/e3" --source-offer --source-out "$TMP/srcout3"
assert_eq "0" "$ST" "E3 --source-offer on a dirty tree stages"
NAMED="$(notice_names "$TMP/e3")"
case "$NAMED" in *-dev.tar) ok "E3b NOTICE names the -dev file of a development build" ;; *) bad "E3b expected a -dev name, got '$NAMED'" ;; esac
exists "$TMP/srcout3/$NAMED" "E3c and that file exists"

# E4..E7: refusals, all raised before the host gate and before anything is staged
reset_logs
run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e4" --image "$IMG"
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF -e "--image needs --source-offer"; then
    ok "E4 --image without --source-offer is refused"
else
    bad "E4 --image without --source-offer must be refused — exit $ST"
fi
assert_eq "000" "$(grep -c . "$GATE_MARK")$(grep -c . "$OFFLOG")$([ -e "$TMP/e4" ] && echo 1 || echo 0)" \
    "E4b and nothing ran: no gate, no offer, no staging directory"
reset_logs
run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e5" --source-offer --image "$TMP/no-such.img"
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "no such image file"; then
    ok "E5 an --image that is not a file is refused"
else
    bad "E5 a missing --image must be refused — exit $ST"
fi
reset_logs
run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e6" --source-offer --source-out "$PTREE/offer-out"
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "inside the repository"; then
    ok "E6 --source-out inside the repository is refused"
else
    bad "E6 --source-out inside the repository must be refused — exit $ST"
fi
assert_eq "00" "$(grep -c . "$GATE_MARK")$(grep -c . "$OFFLOG")" "E6b and before the host gate, not after it"
reset_logs
run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e7" --source-offer --source-out "$TMP/nope/deeper"
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "does not exist"; then
    ok "E7 a --source-out whose parent is missing is refused"
else
    bad "E7 a --source-out whose parent is missing must be refused — exit $ST"
fi

# E7b: a publish without --source-offer is refused, and nothing ran: the bundle would be
# published without the source of what it ships. --stage-only is not affected: the cases
# above it stage without --tag.
reset_logs
run_e "$PTREE" --tag v1.4 --out "$TMP/e7b" --component native_apps
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF -e "--tag needs --source-offer"; then
    ok "E7b a publish without --source-offer is refused"
else
    bad "E7b a publish without --source-offer must be refused — exit $ST"
fi
assert_eq "0000" "$(grep -c . "$GATE_MARK")$(grep -c . "$OFFLOG")$(grep -c . "$GHLOG")$([ -e "$TMP/e7b" ] && echo 1 || echo 0)" \
    "E7c and nothing ran: no gate, no offer, no gh call, no staging directory"

# E7g: a release of a later user-model generation is reached only by a flash, so a publish whose --notes lack
# the backup / flash / restore line is refused before anything runs; notes that carry it are not refused for that.
printf 'Fixes some things.\n' > "$TMP/notes-plain.md"
printf 'Back up first, flash the new image, then restore the backup.\n' > "$TMP/notes-flash.md"
echo 2 > "$PTREE/rootfs/board/arca/model-gen"
reset_logs
run_e "$PTREE" --tag v1.4 --source-offer --notes "$TMP/notes-plain.md" --out "$TMP/e7d1" --component native_apps
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF -e "units reach it only by a flash" \
   && [ "$(grep -c . "$GATE_MARK")$(grep -c . "$OFFLOG")$(grep -c . "$GHLOG")" = "000" ]; then
    ok "E7g a generation-2 publish whose notes lack backup/flash/restore is refused, nothing ran"
else
    bad "E7g a generation-2 publish with plain notes must be refused before anything runs — exit $ST"
fi
reset_logs
run_e "$PTREE" --tag v1.4 --source-offer --notes "$TMP/notes-flash.md" --out "$TMP/e7d2" --component native_apps
if printf '%s\n' "$OUT_TXT" | grep -qF -e "units reach it only by a flash"; then
    bad "E7h notes that name backup, flash and restore must pass the generation check"
else
    ok "E7h notes that name backup, flash and restore pass the generation check"
fi
git -C "$PTREE" checkout -q -- rootfs/board/arca/model-gen   # back to the committed generation: the tree must stay clean for later publishes
reset_logs
run_e "$PTREE" --tag v1.4 --source-offer --notes "$TMP/notes-plain.md" --out "$TMP/e7d3" --component native_apps
if printf '%s\n' "$OUT_TXT" | grep -qF -e "units reach it only by a flash"; then
    bad "E7i generation 1 must publish with any notes: no flash line is needed"
else
    ok "E7i generation 1 needs no flash line in the notes"
fi

# E7d: each offer input (--rootfs-build, --uboot-src, --cache) without --source-offer is refused
# before anything runs, as --image is. E7e: and nothing ran for any of the three.
reset_logs
for flag in --rootfs-build --uboot-src --cache; do
    run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e7d$flag" "$flag" "$TMP/e7d-value"
    if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF -e "$flag needs --source-offer" && [ ! -e "$TMP/e7d$flag" ]; then
        ok "E7d $flag without --source-offer is refused"
    else
        bad "E7d $flag without --source-offer must be refused — exit $ST"
    fi
done
assert_eq "000" "$(grep -c . "$GATE_MARK")$(grep -c . "$OFFLOG")$(grep -c . "$GHLOG")" \
    "E7e and nothing ran for any of the three: no gate, no offer, no gh call"
# E7g: the Wine Cellar component's source rides with it. --winlab-sources without --winlab is refused, and so is a publish
# of --winlab without --winlab-sources, each before anything runs. The message is asserted, not the exit status (an unknown option also exits non-zero).
reset_logs
mkdir -p "$TMP/e7g-wl" "$TMP/e7g-src"; : > "$TMP/e7g-wl/winlab-rpi4.tar"; echo abc123 > "$TMP/e7g-wl/winlab.id"
run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e7g1" --winlab-sources "$TMP/e7g-src"
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF -e "--winlab-sources needs --winlab" && [ ! -e "$TMP/e7g1" ]; then
    ok "E7g --winlab-sources without --winlab is refused"
else
    bad "E7g --winlab-sources without --winlab must be refused — exit $ST"
fi
run_e "$PTREE" --tag v1.4 --source-offer --out "$TMP/e7g2" --component native_apps --winlab "$TMP/e7g-wl"
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF -e "--tag with --winlab needs --winlab-sources" && [ ! -e "$TMP/e7g2" ]; then
    ok "E7g a publish of --winlab without --winlab-sources is refused"
else
    bad "E7g a publish of --winlab without --winlab-sources must be refused — exit $ST"
fi
assert_eq "000" "$(grep -c . "$GATE_MARK")$(grep -c . "$OFFLOG")$(grep -c . "$GHLOG")" \
    "E7g and nothing ran for either: no gate, no offer, no gh call"
# E7f: a value option with no value is refused, as --tag and --out are
reset_logs
run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e7f" --source-offer --cache
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF -e "--cache needs a value"; then
    ok "E7f --cache with no value is refused"
else
    bad "E7f --cache with no value must be refused — exit $ST"
fi

# E8: the gate comes first: a failing gate means the offer is never assembled
reset_logs
ARCA_STUB_GATE_MARKER="$GATE_MARK" ARCA_STUB_GATE_RC=1 \
    run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e8" --source-offer --source-out "$TMP/srcout8"
if [ "$ST" -ne 0 ]; then ok "E8 a failing gate refuses the release"; else bad "E8 a failing gate must refuse"; fi
assert_eq "0" "$(grep -c . "$OFFLOG")" "E8b and the offer was not assembled"

# E9/E10: the offer fails, or claims success and writes nothing: no component is built
reset_logs
ARCA_STUB_OFFER_RC=3 run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e9" --source-offer --source-out "$TMP/srcout9"
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "make-source-offer.sh failed"; then
    ok "E9 a failing offer script refuses the release"
else
    bad "E9 a failing offer script must refuse — exit $ST"
fi
assert_eq "offer" "$(tr '\n' ' ' < "$ORDLOG" | sed 's/ $//')" "E9b and no component was built after it"
reset_logs
ARCA_STUB_OFFER_NOFILE=1 run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e10" --source-offer --source-out "$TMP/srcout10"
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "is not there"; then
    ok "E10 an offer script that wrote no file is not taken at its word"
else
    bad "E10 a missing source file must refuse — exit $ST"
fi

# E11: images are handed to the offer, by absolute path, once each
reset_logs
run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e11" --source-offer --source-out "$TMP/srcout11" --image "$IMG"
assert_eq "0" "$ST" "E11 --image with --source-offer stages"
if grep -qF -e "--image $IMG" "$OFFLOG"; then ok "E11b the image reaches the offer script"; else bad "E11b the image did not reach the offer: $(cat "$OFFLOG")"; fi

# E12: publishing: image, bundle, source file and its checksum go to ONE `gh release create`, under
# one tag, and the offer was not asked for a development build
reset_logs
run_e "$PTREE" --tag v1.2 --out "$TMP/e12" --source-offer --source-out "$TMP/srcout12" --image "$IMG" --component native_apps
assert_eq "0" "$ST" "E12 a publish with --source-offer and --image succeeds: $OUT_TXT $(git -C "$PTREE" status --short)"
assert_eq "1" "$(grep -c '^release create v1.2 ' "$GHLOG")" "E12b one 'gh release create v1.2'"
for want in "${PRODUCT_STEM}-apps-v1.2.tar.gz" "$TMP/srcout12/${PRODUCT_STEM}-source-v1.2.tar " "$TMP/srcout12/${PRODUCT_STEM}-source-v1.2.tar.sha256" "$IMG"; do
    if grep '^release create' "$GHLOG" | grep -qF -e "$want"; then ok "E12c the release carries $(basename "$want")"; else bad "E12c the release does not carry '$want': $(cat "$GHLOG")"; fi
done
if grep -qF -e "--tag v1.2" "$OFFLOG" && ! grep -qF -e "--allow-dev" "$OFFLOG"; then
    ok "E12d the offer was built under the release's tag and is not a development build"
else
    bad "E12d expected '--tag v1.2' and no --allow-dev: $(cat "$OFFLOG")"
fi
assert_eq "${PRODUCT_STEM}-source-v1.2.tar" "$(notice_names "$TMP/e12")" "E12e NOTICE names the file the release carries"
if grep -qF "${PRODUCT_STEM}-source-v1.2.tar" "$GHNOTES" && grep -qF "card.img" "$GHNOTES"; then
    ok "E12f and the release notes name the source file and the image"
else
    bad "E12f the release notes should name both: $(cat "$GHNOTES")"
fi

# E13: the three offer inputs reach the offer script with their values, each exactly once
RB_V="$TMP/e13-rootfs"; UB_V="$TMP/e13-uboot"; CA_V="$TMP/e13-cache"
mkdir -p "$RB_V" "$UB_V" "$CA_V"
reset_logs
run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e13" --source-offer --source-out "$TMP/srcout13" \
    --rootfs-build "$RB_V" --uboot-src "$UB_V" --cache "$CA_V"
assert_eq "0" "$ST" "E13 the three offer inputs with --source-offer stage"
for pair in "--rootfs-build $RB_V" "--uboot-src $UB_V" "--cache $CA_V"; do
    flag="${pair%% *}"
    if grep -qF -e "$pair" "$OFFLOG" && [ "$(grep -o -e "$flag" "$OFFLOG" | grep -c .)" -eq 1 ]; then
        ok "E13b the offer received '$pair', exactly once"
    else
        bad "E13b the offer must receive '$pair' exactly once: $(cat "$OFFLOG")"
    fi
done

# E13c: with --source-offer and none of the three, the offer receives none of them: its own
# defaults stay in force
reset_logs
run_e "$PTREE" --stage-only --component native_apps --out "$TMP/e13c" --source-offer --source-out "$TMP/srcout13c"
assert_eq "0" "$ST" "E13c --source-offer without the inputs stages"
assert_eq "000" "$(grep -c -e '--rootfs-build' "$OFFLOG")$(grep -c -e '--uboot-src' "$OFFLOG")$(grep -c -e '--cache' "$OFFLOG")" \
    "E13d and the offer received none of the three"

assert_eq "$CANARY_MD5" "$(canary_md5)" "E14 the canary is still intact after the source-offer cases"

# ═══════════════════════════════════════════════════════════════════════════
# ═══════════════════════════════════════════════════════════════════════════
echo ""
echo "G. the update asset — ludbox-update-<board>.tar.gz, its signature, and the consumer on the other side"
echo "   (the key is generated by this suite; the verifier is the real arca_sigtool built for the host)"
# ═══════════════════════════════════════════════════════════════════════════
GTREE="$TMP/gtree"
build_tree "$GTREE"
GASSET="$GTREE/build/${PRODUCT_STEM}-update-rw20.tar.gz"
GSIG="$GASSET.sig"; GSIG2="$GASSET.sig2"
gclean() { rm -f "$GTREE"/build/*update* ; }
gcount() { find "$GTREE/build" -maxdepth 1 -name '*update*' 2>/dev/null | wc -l | tr -d ' '; }
GATE_G="$TMP/gate-g.log"
# run_g <out-name> [args...] — stages in GTREE; the stub gate's marker is recorded
run_g() {
    local o="$1"; shift
    : > "$GATE_G"
    OUT_TXT=$(cd "$GTREE" && ARCA_STUB_GATE_MARKER="$GATE_G" bash "$GTREE/release.sh" --stage-only --component native_apps --out "$TMP/$o" "$@" 2>&1)
    ST=$?
}
# run_g_nokey <out-name> [args...] — the same with no key in the environment
run_g_nokey() { local o="$1"; shift; ( unset ARCA_UPDATE_SIGNING_KEY ARCA_UPDATE_SIGNING_KEY_MLDSA; run_g "$o" "$@"; echo "$ST" > "$TMP/gk.st"; printf '%s\n' "$OUT_TXT" > "$TMP/gk.out" ); ST=$(cat "$TMP/gk.st"); OUT_TXT=$(cat "$TMP/gk.out"); }
VERIFY="$TMP/arca_sigtool"
if gcc -O1 -DARCA_SIGNER "${SSL_CF[@]}" -o "$VERIFY" "$REPO_DIR/native_apps/update/arca_sigtool.c" "${SSL_LF[@]}" 2>"$TMP/sigtool-build.log"; then
    ok "G0 the host verifier builds (the control for every signature case below)"
else
    bad "G0 cannot build arca_sigtool — the signature cases are void"
fi
openssl pkey -in "$TMP/test-key.pem" -pubout -out "$TMP/test-pub.pem" 2>/dev/null
openssl genpkey -algorithm ed25519 -out "$TMP/other-key.pem" 2>/dev/null
openssl pkey -in "$TMP/other-key.pem" -pubout -out "$TMP/other-pub.pem" 2>/dev/null

gclean
run_g g1
assert_eq "0" "$ST" "G1 a signed release stages"
exists "$GASSET" "G1b the update asset is next to the bundle tarball"
exists "$GSIG" "G1c and so is its signature"
assert_eq "64" "$(wc -c < "$GSIG" 2>/dev/null | tr -d ' ')" "G1d the signature is the raw 64 bytes"
exists "$(find "$GTREE/build" -maxdepth 1 -name "${PRODUCT_STEM}-apps-*.tar.gz" | head -1)" "G1e the bundle tarball is still produced"

GX="$TMP/gx"; mkdir -p "$GX"; tar -xzf "$GASSET" -C "$GX" 2>/dev/null
exists "$GX/update/plan" "G2 the asset carries update/plan"
exists "$GX/update/executor.sh" "G2b and update/executor.sh"
exists "$GX/update/MANIFEST.md5" "G2c and update/MANIFEST.md5"
exists "$GX/root/opt/games/stub_game" "G2d and the bundle's file under root/"
exists "$GX/root/usr/sbin/arca-update" "G2e and a file the provision rules install"
assert_eq "install	0755	/opt/games/stub_game	bundle" "$(grep -F '/opt/games/stub_game' "$GX/update/plan")" \
    "G2f the bundle's file is a plan install record with its declared mode"
assert_eq "1" "$(grep -c '^install	0755	/usr/sbin/arca-update	device-files/arca-update$' "$GX/update/plan")" \
    "G2g the plan holds the rules' own records (compiled by lib/arca-provision.sh)"
assert_eq "0" "$(awk -F'\t' 'NF != 4' "$GX/update/plan" | wc -l | tr -d ' ')" "G2h every plan line has exactly four tab-separated fields"
exists "$GX/root/usr/lib/os-release" "G2k the asset carries usr/lib/os-release, so an update moves the version"
assert_eq "1" "$(grep -c '^NAME=' "$GX/root/usr/lib/os-release" 2>/dev/null)" "G2l that file names the product"
assert_eq "1" "$(grep -c '^VERSION_ID="[^"]\{1,\}"$' "$GX/root/usr/lib/os-release" 2>/dev/null)" "G2m and carries one non-empty VERSION_ID"
assert_eq "1" "$(grep -c '^install	0644	/usr/lib/os-release	' "$GX/update/plan")" "G2n the plan installs it, mode 0644"
assert_eq "0" "$(grep -c '	/etc/os-release	' "$GX/update/plan")" "G2o and never touches /etc/os-release, which is a link on the device"
EXPECT_EXEC=$(bash -c ". '$REPO_DIR/lib/arca-provision.sh'; arca_provision_online_script" | md5sum | cut -d' ' -f1)
assert_eq "$EXPECT_EXEC" "$(md5sum < "$GX/update/executor.sh" | cut -d' ' -f1)" "G2i update/executor.sh is arca_provision_online_script's output"
assert_eq "0" "$(awk -F'\t' '$1 ~ /^link/ {l=1} l && $1 == "install" {n++} END {print n+0}' "$GX/update/plan")" "G2j no install follows a link"

( cd "$GX" && md5sum -c update/MANIFEST.md5 >"$TMP/md5g.log" 2>&1 ); rc=$?
assert_eq "0" "$rc" "G3 MANIFEST.md5 verifies against the unpacked asset"
for p in update/plan update/executor.sh root/opt/games/stub_game; do
    assert_eq "1" "$(grep -c " $p\$" "$GX/update/MANIFEST.md5")" "G3b MANIFEST.md5 covers $p"
done
assert_eq "0" "$(grep -c ' /' "$GX/update/MANIFEST.md5")" "G3c and its paths are relative to the asset root"
echo "tampered" >> "$GX/root/opt/games/stub_game"
( cd "$GX" && md5sum -c update/MANIFEST.md5 >/dev/null 2>&1 ); rc=$?
if [ "$rc" -ne 0 ]; then ok "G3d (control) a changed file fails the manifest check"; else bad "G3d a changed file still passed md5sum -c — G3 proves nothing"; fi

if [ -x "$VERIFY" ]; then
    "$VERIFY" verify "$TMP/test-pub.pem" "$GASSET" "$GSIG" >/dev/null 2>&1; rc=$?
    assert_eq "0" "$rc" "G4 the signature verifies under the matching public key"
    cp "$GASSET" "$TMP/tampered.tar.gz"; printf 'x' >> "$TMP/tampered.tar.gz"
    "$VERIFY" verify "$TMP/test-pub.pem" "$TMP/tampered.tar.gz" "$GSIG" >/dev/null 2>&1; rc=$?
    assert_eq "1" "$rc" "G4b (control) a tampered asset is refused (exit 1)"
    "$VERIFY" verify "$TMP/other-pub.pem" "$GASSET" "$GSIG" >/dev/null 2>&1; rc=$?
    assert_eq "1" "$rc" "G4c (control) another key's public half is refused (exit 1)"
fi

# reproducible metadata: one tree, one listing; another epoch changes it (the control)
G1SUM=$(tar -tvzf "$GASSET" | md5sum)
gclean; run_g g5
assert_eq "$G1SUM" "$(tar -tvzf "$GASSET" | md5sum)" "G5 two stagings of one tree give the same member list, modes, owners and times (bundle.info embeds the build date, so the bytes are not compared)"
gclean; SOURCE_DATE_EPOCH=4242 run_g g5b
if [ "$G1SUM" != "$(tar -tvzf "$GASSET" | md5sum)" ]; then ok "G5b (control) another SOURCE_DATE_EPOCH changes the asset"; else bad "G5b the epoch does not reach the asset — G5 proves nothing"; fi

# the missing key: refused before the gate and before anything is built
gclean; run_g_nokey g6
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "no update signing key"; then ok "G6 no key and no flag refuses"; else bad "G6 a missing key must refuse — exit $ST"; fi
assert_eq "0" "$(gcount)" "G6b and no unsigned asset is left behind"
assert_eq "0" "$(find "$TMP/g6" -type f 2>/dev/null | wc -l | tr -d ' ')" "G6c nothing was staged"
assert_eq "0" "$(wc -c < "$GATE_G" | tr -d ' ')" "G6d the host gate was not run after a refusal that costs nothing"
gclean; ARCA_UPDATE_SIGNING_KEY="$TMP/no-such-key.pem" run_g g6e
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "not a readable file"; then ok "G6e a key path that is not a file refuses"; else bad "G6e a bad key path must refuse — exit $ST"; fi
assert_eq "0" "$(gcount)" "G6f and leaves no asset"
gclean; ( unset ARCA_UPDATE_SIGNING_KEY_MLDSA; run_g g6g; echo "$ST" > "$TMP/g6g.st"; printf '%s\n' "$OUT_TXT" > "$TMP/g6g.out" ); ST=$(cat "$TMP/g6g.st"); OUT_TXT=$(cat "$TMP/g6g.out")
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "no ML-DSA update signing key"; then ok "G6g no ML-DSA key refuses"; else bad "G6g a missing ML-DSA key must refuse — exit $ST"; fi
assert_eq "0" "$(gcount)" "G6h and leaves no asset (refused before any build)"
gclean; ARCA_UPDATE_SIGNING_KEY_MLDSA="$TMP/no-such-key.pem" run_g g6i
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "ARCA_UPDATE_SIGNING_KEY_MLDSA is not a readable file"; then ok "G6i an unreadable ML-DSA key path refuses"; else bad "G6i exit $ST"; fi
gclean; ARCA_OPENSSL_PREFIX=/nonexistent run_g g6j
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "no OpenSSL >= 3.5"; then ok "G6j no OpenSSL >= 3.5 to sign with refuses"; else bad "G6j exit $ST"; fi
assert_eq "0" "$(gcount)" "G6k and leaves no asset"
gclean; run_g g6l
assert_eq "0" "$ST" "G6l (control) the same tree with both keys stages"
exists "$GSIG2" "G6m the .sig2 is written beside the .sig"
assert_eq "3309" "$(wc -c < "$GSIG2" 2>/dev/null | tr -d ' ')" "G6n the .sig2 is a 3309-byte ML-DSA-65 signature"
if [ -x "$VERIFY" ]; then
    "$VERIFY" verify "$TMP/test-pub2.pem" "$GASSET" "$GSIG2" >/dev/null 2>&1; assert_eq "0" "$?" "G6o the .sig2 verifies under the ML-DSA public key"
    "$VERIFY" verify "$TMP/other-pub2.pem" "$GASSET" "$GSIG2" >/dev/null 2>&1; assert_eq "1" "$?" "G6p (control) another ML-DSA key is refused"
fi

# the explicit flag: an asset, no signature, a loud warning
gclean; run_g_nokey g7 --unsigned-update
assert_eq "0" "$ST" "G7 --unsigned-update stages without a key"
exists "$GASSET" "G7b and writes the asset"
if [ ! -e "$GSIG" ]; then ok "G7c and no .sig"; else bad "G7c an unsigned release wrote a .sig"; fi
if printf '%s\n' "$OUT_TXT" | grep -qF "every device will REFUSE"; then ok "G7d and says loudly that devices will refuse it"; else bad "G7d no warning that devices refuse an unsigned asset"; fi
gclean; run_g g7e --unsigned-update
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "choose one"; then ok "G7e (control) a key AND --unsigned-update is refused"; else bad "G7e key plus --unsigned-update must refuse — exit $ST"; fi
assert_eq "0" "$(gcount)" "G7f and leaves no asset"

# a leaking asset is not signed: the (stubbed) leak gate is handed the asset, and a verdict of 1 removes it
gclean; : > "$TMP/leak-g.log"
ARCA_STUB_LEAK_MARKER="$TMP/leak-g.log" ARCA_STUB_LEAK_RC=1 run_g g8
assert_eq "0" "$(gcount)" "G8 a leak verdict removes the asset and its signature"
assert_eq "check scan 3" "$(tr '\n' ' ' < "$TMP/leak-g.log" | sed 's/ $//')" "G8b the scan was handed the tarball and both assets"

# publishing an unsigned asset is refused, nothing run
reset_logs
( unset ARCA_UPDATE_SIGNING_KEY ARCA_UPDATE_SIGNING_KEY_MLDSA; run_e "$PTREE" --tag v9.9.9 --source-offer --source-out "$TMP/srcout-g9" --unsigned-update; echo "$ST" > "$TMP/g9.st"; printf "%s
" "$OUT_TXT" > "$TMP/g9.out" ); ST=$(cat "$TMP/g9.st"); OUT_TXT=$(cat "$TMP/g9.out")
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "cannot be published"; then ok "G9 --tag with --unsigned-update is refused"; else bad "G9 an unsigned publish must refuse — exit $ST"; printf "%s
" "$OUT_TXT" | tail -3 | sed "s/^/        /"; fi
assert_eq "0" "$(wc -c < "$GHLOG" | tr -d ' ')" "G9b and gh was never called"

# ── the consumer: device-files/arca-update `run` on the asset this script produced ──
# Fakes for the fetcher, backup and reboot; the signature tool and the executor are the real ones.
gclean; run_g g10
E2E="$TMP/e2e"; mkdir -p "$E2E/srv" "$E2E/bin"
cp "$GASSET" "$GSIG" "$GSIG2" "$E2E/srv/"
# shellcheck disable=SC2016  # the fake fetcher's own ${1##*/} and $2 must stay literal
printf '#!/bin/sh\ncp "%s/srv/${1##*/}" "$2"\n' "$E2E" > "$E2E/bin/fetch"
printf '#!/bin/sh\nexit 0\n' > "$E2E/bin/backup"
printf '#!/bin/sh\ntouch "%s/rebooted"\n' "$E2E" > "$E2E/bin/reboot"
chmod +x "$E2E/bin/"*
printf 'UPDATE_REPO=acme/widget\nUPDATE_ASSET_STEM=%s-update\nUPDATE_BOARD=rw20\n' "$PRODUCT_STEM" > "$E2E/conf"
# run_update <name> <pubkey>
run_update() {
    local n="$1" pub="$2"
    mkdir -p "$E2E/$n/inst"
    # arca-update's global `sync` blocks on WSL's /mnt/c 9p mount; a no-op shim keeps the run off it.
    mkdir -p "$E2E/$n/syncbin"; printf '#!/bin/sh\nexit 0\n' > "$E2E/$n/syncbin/sync"; chmod +x "$E2E/$n/syncbin/sync"
    OUT_TXT=$(PATH="$E2E/$n/syncbin:$PATH" ARCA_UPDATE_CONF="${E2E_CONF:-$E2E/conf}" ARCA_UPDATE_STATE_DIR="$E2E/$n/st" ARCA_UPDATE_WORK="$E2E/$n/w" \
        ARCA_UPDATE_ROOT="$E2E/$n/inst" ARCA_UPDATE_FETCH="$E2E/bin/fetch" ARCA_UPDATE_SIGTOOL="$VERIFY" \
        ARCA_UPDATE_PUBKEY="$pub" ARCA_UPDATE_PUBKEY2="${PUB2:-$TMP/test-pub2.pem}" ARCA_UPDATE_BACKUP="$E2E/bin/backup" ARCA_UPDATE_REBOOT="$E2E/bin/reboot" \
        ARCA_UPDATE_APPLIED="$E2E/$n/applied" ARCA_UPDATE_TRIAL="$E2E/$n/trial" ARCA_UPDATE_BASE_URL=unused \
        sh "$REPO_DIR/device-files/arca-update" run 2>&1)
    ST=$?
}
if [ -x "$VERIFY" ] && [ -f "$GSIG" ]; then
    run_update ok "$TMP/test-pub.pem"
    assert_eq "0" "$ST" "G10 arca-update run accepts the asset release.sh produced"
    [ "$ST" -eq 0 ] || printf '%s\n' "$OUT_TXT" | sed 's/^/        /' | head -5
    assert_eq "stub payload" "$(cat "$E2E/ok/inst/opt/games/stub_game" 2>/dev/null)" "G10b the bundle's file reached the install root"
    exists "$E2E/ok/inst/usr/sbin/arca-update" "G10c and so did a file the rules install"
    exists "$E2E/rebooted" "G10d and it rebooted last"
    exists "$E2E/ok/applied" "G10e and recorded the applied signature"
    rm -f "$E2E/rebooted"
    run_update refused "$TMP/other-pub.pem"
    assert_eq "5" "$ST" "G10f (control) a different public key is refused with exit 5"
    assert_eq "0" "$(find "$E2E/refused/inst" -type f | wc -l | tr -d ' ')" "G10g and nothing was installed"
    if [ ! -e "$E2E/rebooted" ]; then ok "G10h and nothing rebooted"; else bad "G10h a refused asset rebooted"; fi
    PUB2="$TMP/other-pub2.pem" run_update refused2 "$TMP/test-pub.pem"
    assert_eq "5" "$ST" "G10i (control) the right Ed25519 key with another ML-DSA key is refused with exit 5"
    mv "$E2E/srv/${PRODUCT_STEM}-update-rw20.tar.gz.sig2" "$E2E/sig2.away"; rm -f "$E2E/rebooted"
    run_update nosig2 "$TMP/test-pub.pem"
    if [ "$ST" -ne 0 ] && [ "$(find "$E2E/nosig2/inst" -type f | wc -l | tr -d ' ')" = 0 ] && [ ! -e "$E2E/rebooted" ]; then ok "G10j a release without .sig2 installs nothing"; else bad "G10j a missing .sig2 must refuse (exit $ST)"; fi
    mv "$E2E/sig2.away" "$E2E/srv/${PRODUCT_STEM}-update-rw20.tar.gz.sig2"
else
    bad "G10 no verifier or no signature — the producer/consumer case could not run"
fi

# ── one asset per runtime board ──
GASSET_PI="$GTREE/build/${PRODUCT_STEM}-update-rpi4.tar.gz"
exists "$GASSET_PI" "G11 an rpi4 update asset is staged next to the rw20 one"
exists "$GASSET_PI.sig" "G11b and it is signed"
GXP="$TMP/gxp"; mkdir -p "$GXP"; tar -xzf "$GASSET_PI" -C "$GXP" 2>/dev/null
assert_eq "rw20" "$(cat "$GX/update/BOARD" 2>/dev/null)" "G11c the rw20 asset records its board"
assert_eq "rpi4" "$(cat "$GXP/update/BOARD" 2>/dev/null)" "G11d the rpi4 asset records its board"
assert_eq "1" "$(grep -c '/etc/modprobe.d/brcmfmac.conf' "$GXP/update/plan")" "G11e the rpi4 asset carries the rpi4 provision group"
assert_eq "0" "$(grep -c '/etc/modprobe.d/brcmfmac.conf' "$GX/update/plan")" "G11f (control) the rw20 asset does not"
assert_eq "0" "$(cd "$GXP" && md5sum -c update/MANIFEST.md5 >/dev/null 2>&1; echo $?)" "G11g the rpi4 asset's MANIFEST.md5 verifies (and covers update/BOARD)"
assert_eq "1" "$(grep -c ' update/BOARD$' "$GXP/update/MANIFEST.md5")" "G11h MANIFEST.md5 lists update/BOARD"
if [ -x "$VERIFY" ] && [ -f "$GASSET_PI.sig" ]; then
    "$VERIFY" verify "$TMP/test-pub.pem" "$GASSET_PI" "$GASSET_PI.sig" >/dev/null 2>&1; rc=$?
    assert_eq "0" "$rc" "G11i the rpi4 signature verifies under the matching public key"
    # a unit asks for its own board's name; a renamed foreign asset must be refused by the content check
    cp "$GASSET_PI" "$E2E/srv/${PRODUCT_STEM}-update-rw20.tar.gz"; cp "$GASSET_PI.sig" "$E2E/srv/${PRODUCT_STEM}-update-rw20.tar.gz.sig"; cp "$GASSET_PI.sig2" "$E2E/srv/${PRODUCT_STEM}-update-rw20.tar.gz.sig2"
    rm -f "$E2E/rebooted"
    run_update wrongboard "$TMP/test-pub.pem"
    assert_eq "9" "$ST" "G12 a validly signed rpi4 asset on an rw20 unit is refused with exit 9"
    assert_eq "0" "$(find "$E2E/wrongboard/inst" -type f | wc -l | tr -d ' ')" "G12b and nothing was installed"
    printf '%s\n' "$OUT_TXT" | grep -q "board 'rpi4', this unit is 'rw20'"; assert_eq "0" "$?" "G12c and the log names both boards"
    cp "$GASSET" "$E2E/srv/${PRODUCT_STEM}-update-rw20.tar.gz"; cp "$GSIG" "$E2E/srv/${PRODUCT_STEM}-update-rw20.tar.gz.sig"; cp "$GSIG2" "$E2E/srv/${PRODUCT_STEM}-update-rw20.tar.gz.sig2"
    # the rpi4 unit takes the rpi4 asset
    cp "$GASSET_PI" "$E2E/srv/"; cp "$GASSET_PI.sig" "$GASSET_PI.sig2" "$E2E/srv/"
    printf 'UPDATE_REPO=acme/widget\nUPDATE_ASSET_STEM=%s-update\nUPDATE_BOARD=rpi4\n' "$PRODUCT_STEM" > "$E2E/conf-rpi4"
    E2E_CONF="$E2E/conf-rpi4" run_update pi "$TMP/test-pub.pem"
    assert_eq "0" "$ST" "G12d an rpi4 unit accepts the rpi4 asset"
    exists "$E2E/pi/inst/etc/modprobe.d/brcmfmac.conf" "G12e and the rpi4 group's file reached its root"
    # side-load: the same asset from a directory, with the network path unusable
    mkdir -p "$E2E/side"; cp "$GASSET" "$GSIG" "$GSIG2" "$E2E/side/"
    mkdir -p "$E2E/sl/inst" "$E2E/sl/syncbin"; printf '#!/bin/sh\nexit 0\n' > "$E2E/sl/syncbin/sync"; chmod +x "$E2E/sl/syncbin/sync"
    OUT_TXT=$(PATH="$E2E/sl/syncbin:$PATH" ARCA_UPDATE_CONF="$E2E/conf" ARCA_UPDATE_STATE_DIR="$E2E/sl/st" ARCA_UPDATE_WORK="$E2E/sl/w" \
        ARCA_UPDATE_ROOT="$E2E/sl/inst" ARCA_UPDATE_FETCH=/nonexistent ARCA_UPDATE_SIGTOOL="$VERIFY" ARCA_UPDATE_PUBKEY="$TMP/test-pub.pem" ARCA_UPDATE_PUBKEY2="$TMP/test-pub2.pem" \
        ARCA_UPDATE_BACKUP="$E2E/bin/backup" ARCA_UPDATE_REBOOT="$E2E/bin/reboot" ARCA_UPDATE_APPLIED="$E2E/sl/applied" ARCA_UPDATE_TRIAL="$E2E/sl/trial" \
        sh "$REPO_DIR/device-files/arca-update" run --from "$E2E/side" 2>&1); ST=$?
    assert_eq "0" "$ST" "G13 arca-update run --from <dir> accepts the asset release.sh produced (no fetcher exists)"
    exists "$E2E/sl/inst/usr/sbin/arca-update" "G13b and installed it"
fi

# ═══════════════════════════════════════════════════════════════════════════
echo ""
echo "H. --update-kernel-rpi3 + --update-kernel-rpi4: the producer of the shared Pi asset's two kernel parts"
echo "   (depmod is a fake: the point is the layout and the refusals, not kmod)"
# ═══════════════════════════════════════════════════════════════════════════
HK="$TMP/hk"; HREL="6.12.61-v7"; HREL4="6.12.61-v7l"
mk_kout() {   # mk_kout DIR RELEASE [rpi3|rpi4]: what kernel/rpi4/build-image.sh --board <b> leaves in --out
    local d="$1" r="$2" fam="${3:-rpi3}" n
    rm -rf "${d:?}"; mkdir -p "$d/dtbs" "$d/modules/lib/modules/$r/kernel/drivers" "$d/modules-extra" "$d/overlays"
    echo "zimage-$r" > "$d/zImage"; echo "$r" > "$d/kernel.release"
    if [ "$fam" = rpi3 ]; then
        for n in bcm2710-rpi-3-b bcm2710-rpi-3-b-plus bcm2837-rpi-3-a-plus; do echo "dtb-$n" > "$d/dtbs/$n.dtb"; done
    else
        for n in bcm2711-rpi-4-b bcm2711-rpi-400 bcm2711-rpi-cm4; do echo "dtb-$n" > "$d/dtbs/$n.dtb"; done
    fi
    echo "ovl-$fam" > "$d/overlays/vc4-kms-v3d.dtbo"
    echo ko > "$d/modules/lib/modules/$r/kernel/drivers/x.ko"; echo ko > "$d/modules-extra/hid-xpadneo.ko"
    ln -s /nonexistent/build-host-tree "$d/modules/lib/modules/$r/build"
}
mk_kout "$HK/out3" "$HREL" rpi3
mk_kout "$HK/out4" "$HREL4" rpi4
mkdir -p "$HK/bin"
cat > "$HK/bin/depmod" <<'FAKEDEP'
#!/bin/sh
# depmod -b <base> <release>: writes a modules.dep that names every .ko it finds
b="$2"; r="$3"; shift 0
[ "$1" = -b ] && b="$2" && r="$3"
find "$b/lib/modules/$r" -name '*.ko' | sed "s|^$b/lib/modules/$r/||" > "$b/lib/modules/$r/modules.dep"
FAKEDEP
chmod +x "$HK/bin/depmod"
export ARCA_DEPMOD="$HK/bin/depmod"
gclean; run_g h1 --update-kernel-rpi3 "$HK/out3" --update-kernel-rpi4 "$HK/out4"
assert_eq "0" "$ST" "H1 both kernel flags together stage"
HX="$TMP/hx"; rm -rf "$HX"; mkdir -p "$HX"; tar -xzf "$GTREE/build/${PRODUCT_STEM}-update-rpi4.tar.gz" -C "$HX" 2>/dev/null
assert_eq "$HREL" "$(cat "$HX/update/kernel-rpi3/KERNEL" 2>/dev/null)" "H2 update/kernel-rpi3/KERNEL is the Pi 3 release"
assert_eq "$HREL4" "$(cat "$HX/update/kernel-rpi4/KERNEL" 2>/dev/null)" "H2a update/kernel-rpi4/KERNEL is the Pi 4 release"
if [ ! -e "$HX/update/KERNEL" ]; then ok "H2b no top-level update/KERNEL (an older arca-update sees an apps-only asset)"; else bad "H2b the asset still carries update/KERNEL"; fi
assert_eq "zimage-$HREL" "$(cat "$HX/update/kernel-rpi3/zImage" 2>/dev/null)" "H2c kernel-rpi3/zImage is the v7 build's"
assert_eq "zimage-$HREL4" "$(cat "$HX/update/kernel-rpi4/zImage" 2>/dev/null)" "H2d kernel-rpi4/zImage is the v7l build's"
HN=0; for f in "$HX"/update/kernel-rpi3/dtb/bcm2710-rpi-3-b.dtb "$HX"/update/kernel-rpi3/dtb/bcm2710-rpi-3-b-plus.dtb "$HX"/update/kernel-rpi3/dtb/bcm2837-rpi-3-a-plus.dtb; do if [ -f "$f" ]; then HN=$((HN + 1)); fi; done
assert_eq "3" "$HN" "H2e the three Pi 3 DTBs are in kernel-rpi3/dtb under the names the build made"
if [ ! -e "$HX/update/kernel-rpi3/dtb/bcm2837-rpi-3-b.dtb" ]; then ok "H2f (control) no bcm2837 alias of the 3 B file (the alias was for a boot chain that is gone)"; else bad "H2f a bcm2837 alias was staged"; fi
exists "$HX/update/kernel-rpi4/dtb/bcm2711-rpi-400.dtb" "H2g kernel-rpi4/dtb carries the bcm2711 DTBs"
if [ ! -e "$HX/update/kernel-rpi4/dtb/bcm2710-rpi-3-b.dtb" ] && [ ! -e "$HX/update/kernel-rpi3/dtb/bcm2711-rpi-400.dtb" ]; then ok "H2h (control) each part holds only its own family's DTBs"; else bad "H2h DTB families are mixed between the parts"; fi
exists "$HX/update/kernel-rpi4/overlays/vc4-kms-v3d.dtbo" "H2i the overlays ride in the part"
HCFG="$REPO_DIR/rootfs/board/rpi4/boot/config.txt"
if cmp -s "$HCFG" "$HX/update/kernel-rpi3/config.txt" && cmp -s "$HCFG" "$HX/update/kernel-rpi4/config.txt"; then ok "H2j both parts carry the image's config.txt byte for byte"; else bad "H2j a kernel part lacks rootfs/board/rpi4/boot/config.txt"; fi
assert_eq "1" "$(grep -c ' update/kernel-rpi4/config.txt$' "$HX/update/MANIFEST.md5")" "H4e MANIFEST.md5 lists kernel-rpi4/config.txt"
HVID=$(tr ' ' '\n' < "$REPO_DIR/rootfs/board/rpi4/boot/cmdline.txt" | grep '^video=')
assert_eq "$HVID" "$(cat "$HX/update/kernel-rpi4/args" 2>/dev/null)" "H2k kernel-rpi4/args is the video= word of the image's cmdline.txt (non-empty: $HVID)"
if [ ! -e "$HX/update/kernel-rpi3/args" ]; then ok "H2l (control) the Pi 3 part carries no args"; else bad "H2l the Pi 3 part carries an args file"; fi
assert_eq "1" "$(grep -c ' update/kernel-rpi4/args$' "$HX/update/MANIFEST.md5")" "H4f MANIFEST.md5 lists kernel-rpi4/args"
exists "$HX/root/lib/modules/$HREL/modules.dep" "H3 the v7 modules ride under root/lib/modules/<release> with a modules.dep"
exists "$HX/root/lib/modules/$HREL4/modules.dep" "H3a and the v7l modules likewise"
exists "$HX/root/lib/modules/$HREL/extra/hid-xpadneo.ko" "H3b the third-party module is under extra/ (v7)"
exists "$HX/root/lib/modules/$HREL4/extra/hid-xpadneo.ko" "H3c and (v7l)"
if [ ! -e "$HX/root/lib/modules/$HREL/build" ] && [ ! -L "$HX/root/lib/modules/$HREL/build" ] && [ ! -L "$HX/root/lib/modules/$HREL4/build" ]; then ok "H3d and the build-host symlinks are not in the asset"; else bad "H3d a module tree carries its build/ symlink"; fi
assert_eq "1" "$(grep -c ' update/kernel-rpi3/KERNEL$' "$HX/update/MANIFEST.md5")" "H4 MANIFEST.md5 lists update/kernel-rpi3/KERNEL"
assert_eq "1" "$(grep -c ' update/kernel-rpi4/zImage$' "$HX/update/MANIFEST.md5")" "H4b and kernel-rpi4/zImage"
assert_eq "1" "$(grep -c ' update/kernel-rpi4/overlays/vc4-kms-v3d.dtbo$' "$HX/update/MANIFEST.md5")" "H4c and the overlays"
assert_eq "0" "$(cd "$HX" && md5sum -c update/MANIFEST.md5 >/dev/null 2>&1; echo $?)" "H4d and the manifest verifies"
HXW="$TMP/hxw"; rm -rf "$HXW"; mkdir -p "$HXW"; tar -xzf "$GTREE/build/${PRODUCT_STEM}-update-rw20.tar.gz" -C "$HXW" 2>/dev/null
if [ ! -e "$HXW/update/KERNEL" ] && ! ls -d "$HXW"/update/kernel* >/dev/null 2>&1 && [ ! -d "$HXW/root/lib/modules" ]; then ok "H5 (control) the rw20 asset has no kernel part"; else bad "H5 the rw20 asset carries a Pi kernel"; fi
gclean; run_g h6
HX2="$TMP/hx2"; rm -rf "$HX2"; mkdir -p "$HX2"; tar -xzf "$GTREE/build/${PRODUCT_STEM}-update-rpi4.tar.gz" -C "$HX2" 2>/dev/null
if [ "$ST" -eq 0 ] && ! ls -d "$HX2"/update/kernel* >/dev/null 2>&1 && [ ! -e "$HX2/update/KERNEL" ]; then ok "H6 (control) without the options the asset is apps-only"; else bad "H6 the default asset must stay apps-only (exit $ST)"; fi
# refusals, each before anything is built or written
H_REFUSED() {   # H_REFUSED LABEL TEXT args...
    local l="$1" m="$2"; shift 2; gclean
    run_g h7 "$@"
    if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "$m" && [ "$(gcount)" = 0 ]; then ok "$l"; else bad "$l — exit $ST, no '$m' or an asset was left: $(printf '%s' "$OUT_TXT" | tail -2)"; fi
}
H_REFUSED "H7 --update-kernel-rpi3 alone is refused" "needs --update-kernel-rpi4" --update-kernel-rpi3 "$HK/out3"
H_REFUSED "H7a --update-kernel-rpi4 alone is refused" "needs --update-kernel-rpi3" --update-kernel-rpi4 "$HK/out4"
H_REFUSED "H7b the v7l build given to --update-kernel-rpi3 is refused" "not a Pi 3" --update-kernel-rpi3 "$HK/out4" --update-kernel-rpi4 "$HK/out4"
H_REFUSED "H7c the v7 build given to --update-kernel-rpi4 is refused" "not a Pi 4" --update-kernel-rpi3 "$HK/out3" --update-kernel-rpi4 "$HK/out3"
mk_kout "$HK/noxp" "$HREL4" rpi4; rm -f "$HK/noxp/modules-extra/hid-xpadneo.ko"
H_REFUSED "H7d an output without hid-xpadneo.ko is refused" "needs zImage" --update-kernel-rpi3 "$HK/out3" --update-kernel-rpi4 "$HK/noxp"
mk_kout "$HK/nodtb" "$HREL4" rpi4; rm -f "$HK/nodtb"/dtbs/*.dtb
H_REFUSED "H7e an output without DTBs is refused" "no dtbs" --update-kernel-rpi3 "$HK/out3" --update-kernel-rpi4 "$HK/nodtb"
mk_kout "$HK/norel" "$HREL" rpi3; rm -f "$HK/norel/kernel.release"
H_REFUSED "H7f an output without kernel.release is refused" "no kernel.release" --update-kernel-rpi3 "$HK/norel" --update-kernel-rpi4 "$HK/out4"
mk_kout "$HK/wrongdtb3" "$HREL" rpi4
H_REFUSED "H7g a Pi 3 part holding only bcm2711 DTBs is refused (model DTB check)" "bcm2710-" --update-kernel-rpi3 "$HK/wrongdtb3" --update-kernel-rpi4 "$HK/out4"
mk_kout "$HK/wrongdtb4" "$HREL4" rpi3
H_REFUSED "H7h a Pi 4 part holding only Pi 3 DTBs is refused (model DTB check)" "bcm2711-" --update-kernel-rpi3 "$HK/out3" --update-kernel-rpi4 "$HK/wrongdtb4"
gclean; ARCA_UPDATE_KERNEL_DIR="$HK/out3" run_g h7i --update-kernel-rpi3 "$HK/out3" --update-kernel-rpi4 "$HK/out4"
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "choose one" && [ "$(gcount)" = 0 ]; then ok "H7i the options and ARCA_UPDATE_KERNEL_DIR together are refused"; else bad "H7i both producers given must refuse — exit $ST"; fi
mv "$GTREE/rootfs/board/rpi4/boot/config.txt" "$TMP/hcfg.saved"
H_REFUSED "H7j a tree without rootfs/board/rpi4/boot/config.txt is refused" "config.txt is missing" --update-kernel-rpi3 "$HK/out3" --update-kernel-rpi4 "$HK/out4"
mv "$TMP/hcfg.saved" "$GTREE/rootfs/board/rpi4/boot/config.txt"
mv "$GTREE/rootfs/board/rpi4/boot/cmdline.txt" "$TMP/hcmd.saved"
H_REFUSED "H7k a tree without rootfs/board/rpi4/boot/cmdline.txt is refused" "has no video= word" --update-kernel-rpi3 "$HK/out3" --update-kernel-rpi4 "$HK/out4"
mv "$TMP/hcmd.saved" "$GTREE/rootfs/board/rpi4/boot/cmdline.txt"
unset ARCA_DEPMOD


echo ""
echo "H2. --update-kernel-rw20 and --update-uboot-rw20: the rw20 asset's kernel part and boot-loader part"
# ═══════════════════════════════════════════════════════════════════════════
export ARCA_DEPMOD="$HK/bin/depmod"
RK="$TMP/rk"; RREL="7.3.4-arca3"
mk_rwk() {   # mk_rwk DIR RELEASE [magic hex]: what kernel/build-image.sh leaves in --out
    local d="$1" r="$2" mg="${3:-27051956}"
    rm -rf "${d:?}"; mkdir -p "$d/modules/lib/modules/$r/kernel/drivers" "$d/modules-extra"
    { printf '%b' "$(printf '\\x%s\\x%s\\x%s\\x%s' "${mg:0:2}" "${mg:2:2}" "${mg:4:2}" "${mg:6:2}")"; echo "uimage-$r"; } > "$d/uImage-test"
    echo ko > "$d/modules/lib/modules/$r/kernel/drivers/x.ko"; echo ko > "$d/modules-extra/cy8ctmg120_ts.ko"
    ln -s /nonexistent/build-host-tree "$d/modules/lib/modules/$r/build"
}
mk_rwk "$RK/out" "$RREL"; mk_rwk "$RK/badmagic" "$RREL" 00000000; mk_rwk "$RK/two" "$RREL"; mkdir -p "$RK/two/modules/lib/modules/7.3.4-other"
mk_rwk "$RK/noimg" "$RREL"; rm -f "$RK/noimg/uImage-test"
gclean; run_g h8 --update-kernel-rw20 "$RK/out"
assert_eq "0" "$ST" "H8 --update-kernel-rw20 stages (exit)"
RX="$TMP/rx"; rm -rf "$RX"; mkdir -p "$RX"; tar -xzf "$GASSET" -C "$RX" 2>/dev/null
assert_eq "$RREL" "$(cat "$RX/root/usr/lib/arca/kernel-rw20/KERNEL" 2>/dev/null)" "H8a root/usr/lib/arca/kernel-rw20/KERNEL is the release read from the module tree"
if cmp -s "$RK/out/uImage-test" "$RX/root/usr/lib/arca/kernel-rw20/uImage"; then ok "H8b kernel-rw20/uImage is the build's uImage-test byte for byte"; else bad "H8b uImage missing or different"; fi
if cmp -s "$RK/out/uImage-test" "$RX/update/kernel-rw20/uImage" && [ "$(cat "$RX/update/kernel-rw20/KERNEL" 2>/dev/null)" = "$RREL" ]; then ok "H8c update/kernel-rw20 carries the same part"; else bad "H8c update/kernel-rw20 part missing"; fi
exists "$RX/root/lib/modules/$RREL/modules.dep" "H8d the modules ride under root/lib/modules/<release> with a modules.dep"
exists "$RX/root/lib/modules/$RREL/extra/cy8ctmg120_ts.ko" "H8e modules-extra lands in extra/"
if [ ! -e "$RX/root/lib/modules/$RREL/build" ] && [ ! -L "$RX/root/lib/modules/$RREL/build" ]; then ok "H8f the build-host symlink is not in the asset"; else bad "H8f build/ symlink shipped"; fi
if [ ! -e "$RX/update/kernel-rw20/zImage" ] && [ ! -e "$RX/update/kernel-rw20/dtb" ]; then ok "H8g (control) no zImage or dtb/ in the rw20 part"; else bad "H8g a Pi-shaped part was staged"; fi
assert_eq "1" "$(grep -c ' root/usr/lib/arca/kernel-rw20/uImage$' "$RX/update/MANIFEST.md5")" "H8h MANIFEST.md5 lists the rootfs copy of uImage"
assert_eq "1" "$(grep -c ' root/usr/lib/arca/kernel-rw20/KERNEL$' "$RX/update/MANIFEST.md5")" "H8i and KERNEL"
assert_eq "1" "$(grep -c " root/lib/modules/$RREL/modules.dep\$" "$RX/update/MANIFEST.md5")" "H8j and the module tree"
assert_eq "0" "$(cd "$RX" && md5sum -c update/MANIFEST.md5 >/dev/null 2>&1; echo $?)" "H8k and the manifest verifies"
RP="$TMP/rp"; rm -rf "$RP"; mkdir -p "$RP"; tar -xzf "$GTREE/build/${PRODUCT_STEM}-update-rpi4.tar.gz" -C "$RP" 2>/dev/null
if [ -d "$RP/update" ] && ! ls -d "$RP"/update/kernel* >/dev/null 2>&1 && [ ! -d "$RP/root/lib/modules" ] && [ ! -d "$RP/root/usr/lib/arca/kernel-rw20" ]; then ok "H8l (control) the Pi asset is unchanged: no kernel part"; else bad "H8l the rw20 kernel option reached the Pi asset"; fi
H_REFUSED "H9 an output with the wrong image magic is refused" "legacy image magic" --update-kernel-rw20 "$RK/badmagic"
H_REFUSED "H9a an output with two release directories is refused" "exactly one release" --update-kernel-rw20 "$RK/two"
H_REFUSED "H9b an output without uImage-test is refused" "no uImage-test" --update-kernel-rw20 "$RK/noimg"
gclean; ARCA_UPDATE_KERNEL_DIR="$RK" run_g h9d --update-kernel-rw20 "$RK/out"
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -qF "choose one"; then ok "H9d the option together with ARCA_UPDATE_KERNEL_DIR is refused"; else bad "H9d exit $ST"; fi
# the boot-loader part
printf 'UBOOT-IMAGE arca_uboot=7\n' > "$RK/u-boot.img"; printf 'UBOOT-IMAGE no marker\n' > "$RK/u-boot-nomark.img"
gclean; run_g h10 --update-uboot-rw20 "$RK/u-boot.img"
assert_eq "0" "$ST" "H10 --update-uboot-rw20 stages (exit)"
UX="$TMP/ux"; rm -rf "$UX"; mkdir -p "$UX"; tar -xzf "$GASSET" -C "$UX" 2>/dev/null
assert_eq "7" "$(cat "$UX/root/usr/lib/arca/bootloader-rw20/BOOTLOADER" 2>/dev/null)" "H10a BOOTLOADER is the arca_uboot id read out of the image"
if cmp -s "$RK/u-boot.img" "$UX/root/usr/lib/arca/bootloader-rw20/u-boot.img"; then ok "H10b u-boot.img is the given file byte for byte"; else bad "H10b u-boot.img missing or different"; fi
assert_eq "1" "$(grep -c ' root/usr/lib/arca/bootloader-rw20/BOOTLOADER$' "$UX/update/MANIFEST.md5")" "H10c MANIFEST.md5 covers the boot-loader part"
H_REFUSED "H10d an image without an arca_uboot marker is refused" "no arca_uboot=<id> marker" --update-uboot-rw20 "$RK/u-boot-nomark.img"
unset ARCA_DEPMOD
echo ""
echo "I. lib/arca-os-release.sh — the one generator of the device's os-release (rootfs build and update asset)"
OSG="$REPO_DIR/lib/arca-os-release.sh"
IR="$TMP/ir"; mkdir -p "$IR"
git -C "$IR" init -q . 2>/dev/null
git -C "$IR" -c user.name=t -c user.email=t@t commit -q --allow-empty -m one
git -C "$IR" -c user.name=t -c user.email=t@t tag -a v9.8.7 -m rel
OUT_I="$(sh "$OSG" "$IR" 2>/dev/null)"
assert_eq "VERSION_ID=\"v9.8.7\"" "$(printf '%s\n' "$OUT_I" | grep '^VERSION_ID=')" "I1 an annotated release tag on HEAD is the version"
assert_eq "BUILD_ID=\"v9.8.7\"" "$(printf '%s\n' "$OUT_I" | grep '^BUILD_ID=')" "I1b and the build id is the same tag"
assert_eq "$(cat "$REPO_DIR/rootfs/board/arca/os-release")" "$(printf '%s\n' "$OUT_I" | grep -v '^VERSION_ID=' | grep -v '^BUILD_ID=')" "I2 the rest is the repo's name file, unchanged"
git -C "$IR" -c user.name=t -c user.email=t@t commit -q --allow-empty -m two
git -C "$IR" -c user.name=t -c user.email=t@t tag -f v9.9 >/dev/null 2>&1   # lightweight
assert_eq "VERSION_ID=\"v9.9\"" "$(sh "$OSG" "$IR" 2>/dev/null | grep '^VERSION_ID=')" "I3 a lightweight tag counts too"
git -C "$IR" -c user.name=t -c user.email=t@t tag marker-tag >/dev/null 2>&1
echo x > "$IR/f"; git -C "$IR" add f
assert_eq "BUILD_ID=\"v9.9-dirty\"" "$(sh "$OSG" "$IR" 2>/dev/null | grep '^BUILD_ID=')" "I4 a dirty tree says so in the build id, and a non-release tag is ignored"
assert_eq "VERSION_ID=\"v9.9\"" "$(sh "$OSG" "$IR" 2>/dev/null | grep '^VERSION_ID=')" "I4b the version stays the plain release tag on a dirty tree"
git -C "$IR" -c user.name=t -c user.email=t@t commit -q -m three
OUT_I="$(sh "$OSG" "$IR" 2>/dev/null)"
assert_eq "VERSION_ID=\"v9.9\"" "$(printf '%s\n' "$OUT_I" | grep '^VERSION_ID=')" "I4c a commit past the tag still has the tag as its version (the changelog lookup key)"
if printf '%s\n' "$OUT_I" | grep -q '^BUILD_ID="v9\.9-1-g[0-9a-f]\{7,\}"$'; then ok "I4d and the build id carries the distance and the hash"; else bad "I4d build id past the tag: $(printf '%s\n' "$OUT_I" | grep '^BUILD_ID=')"; fi
mkdir -p "$TMP/norepo"
assert_eq "VERSION_ID=\"unknown\"" "$(sh "$OSG" "$TMP/norepo" 2>/dev/null | grep '^VERSION_ID=')" "I5 no repo gives unknown, never empty"
assert_eq "BUILD_ID=\"unknown\"" "$(sh "$OSG" "$TMP/norepo" 2>/dev/null | grep '^BUILD_ID=')" "I5b and the build id too"
git -C "$TMP/norepo" init -q . 2>/dev/null; git -C "$TMP/norepo" clone -q "$IR" "$TMP/ir-notag" 2>/dev/null
git -C "$TMP/ir-notag" tag -d v9.8.7 v9.9 >/dev/null 2>&1
if sh "$OSG" "$TMP/ir-notag" 2>/dev/null | grep -q '^BUILD_ID="[0-9a-f]\{7,\}"$'; then ok "I6 (control) a clone without tags has the bare hash as its build id, as the Docker build did"; else bad "I6 no-tag build id is not a hash"; fi
assert_eq "VERSION_ID=\"unknown\"" "$(sh "$OSG" "$TMP/ir-notag" 2>/dev/null | grep '^VERSION_ID=')" "I6b and no version, so no changelog position is claimed"

echo ""
echo "J. board payloads in the update asset (lib/arca-payload.sh): GPU stack and N64 core, licence documents"
# ═══════════════════════════════════════════════════════════════════════════
gclean; run_g j1
assert_eq "0" "$ST" "J1 a release with the fixture payload stages"
JP="$TMP/jp"; rm -rf "$JP"; mkdir -p "$JP"; tar -xzf "$GTREE/build/${PRODUCT_STEM}-update-rpi4.tar.gz" -C "$JP" 2>/dev/null
for f in usr/lib/dri/v3d_dri.so opt/arca/retro/cores/x_libretro.so opt/arca/retro/systems/x.sys usr/lib/libEGL.so.1 \
         usr/share/doc/arca-licenses/LICENSE.md usr/share/doc/arca-licenses/SOURCE-OFFER.txt usr/share/doc/arca-licenses/gpu/mesa-license.rst; do
    exists "$JP/root/$f" "J2 the rpi4 asset carries /$f"
done
for f in usr/lib/dri/v3d_dri.so opt/arca/retro/cores/x_libretro.so usr/share/doc/arca-licenses/LICENSE.md usr/share/doc/arca-licenses/SOURCE-OFFER.txt usr/share/doc/arca-licenses/gpu/mesa-license.rst; do
    assert_eq "1" "$(grep -c " root/$f\$" "$JP/update/MANIFEST.md5")" "J3 MANIFEST.md5 lists /$f"
done
assert_eq "0" "$(cd "$JP" && md5sum -c update/MANIFEST.md5 >/dev/null 2>&1; echo $?)" "J3b and the manifest verifies"
printf '%s\n' "$OUT_TXT" | grep -q 'Update payloads (rpi4): gpu from gpu-rpi4.tar, [0-9]* file(s)'; assert_eq "0" "$?" "J4 the receipt names the payload, its tar and the file count"
printf '%s\n' "$OUT_TXT" | grep -q 'Update payloads (rw20): none (no payload for this board)'; assert_eq "0" "$?" "J4b and says the rw20 asset has none"
grep -q 'gpu/' "$JP/root/usr/share/doc/arca-licenses/SOURCE-OFFER.txt"; assert_eq "0" "$?" "J5 the offer lists the gpu licence directory"
JW="$TMP/jw"; rm -rf "$JW"; mkdir -p "$JW"; tar -xzf "$GTREE/build/${PRODUCT_STEM}-update-rw20.tar.gz" -C "$JW" 2>/dev/null
exists "$JW/root/usr/share/doc/arca-licenses/LICENSE.md" "J6 the rw20 asset carries LICENSE.md"
exists "$JW/root/usr/share/doc/arca-licenses/SOURCE-OFFER.txt" "J6b and SOURCE-OFFER.txt"
if [ ! -e "$JW/root/usr/lib/dri" ] && [ ! -e "$JW/root/opt/arca/retro" ] && [ ! -e "$JW/root/usr/share/doc/arca-licenses/gpu" ]; then ok "J6c (control) the rw20 asset has no payload file"; else bad "J6c the rw20 asset carries payload files"; fi
if ! grep -q 'gpu/' "$JW/root/usr/share/doc/arca-licenses/SOURCE-OFFER.txt"; then ok "J6d (control) and its offer does not list gpu"; else bad "J6d the rw20 offer lists gpu"; fi

# J11: the Docker release build names its tag only through ARCA_RELEASE_TAG (TAG, the --tag value, is empty): the update's offer must
# name the source file then, as the card image's does. J11c is the control: no tag at all keeps the untagged text.
gclean; ARCA_RELEASE_TAG=v9.9.9 run_g j9
assert_eq "0" "$ST" "J11 a stage-only release under ARCA_RELEASE_TAG stages"
for b in rpi4 rw20; do
    JT="$TMP/jt-$b"; rm -rf "$JT"; mkdir -p "$JT"; tar -xzf "$GTREE/build/${PRODUCT_STEM}-update-$b.tar.gz" -C "$JT" 2>/dev/null
    if grep -qF -e "-source-v9.9.9" "$JT/root/usr/share/doc/arca-licenses/SOURCE-OFFER.txt" && ! grep -qF "without a release tag" "$JT/root/usr/share/doc/arca-licenses/SOURCE-OFFER.txt"; then ok "J11a the $b update's offer names the source file of ARCA_RELEASE_TAG"; else bad "J11a the $b update's offer is the untagged text"; fi
done
gclean; ( unset ARCA_RELEASE_TAG; run_g j9c; echo "$ST" > "$TMP/j9c.st" ); assert_eq "0" "$(cat "$TMP/j9c.st")" "J11b (control) an untagged stage-only release stages"
JT="$TMP/jt-c"; rm -rf "$JT"; mkdir -p "$JT"; tar -xzf "$GTREE/build/${PRODUCT_STEM}-update-rw20.tar.gz" -C "$JT" 2>/dev/null
if grep -qF "without a release tag" "$JT/root/usr/share/doc/arca-licenses/SOURCE-OFFER.txt"; then ok "J11c (control) with no tag the offer stays the untagged text"; else bad "J11c an untagged release names a source file"; fi

# J12: the update carries the archive tools. The files come from the wifi component's bundle artifacts (the precedent libnl follows),
# so the declaration there is what is checked; no xz/bzip2 (an older unit has them as BusyBox symlinks the update must not overwrite).
for t in /usr/bin/bsdtar /usr/lib/libarchive.so.13 /usr/lib/liblzma.so.5 /usr/lib/libbz2.so.1.0; do
    if grep -qF "|$t\"" "$REPO_DIR/wifi/build-and-deploy.sh"; then ok "J12 the bundle declares $t"; else bad "J12 the bundle does not declare $t"; fi
done
if ! grep -Eq '\|/(usr/)?s?bin/(xz|bzip2|unxz|xzcat|bunzip2)"' "$REPO_DIR/wifi/build-and-deploy.sh"; then ok "J12b (control) no BusyBox-applet name is declared"; else bad "J12b an applet name is declared"; fi

# no payload tar: refused before anything is built; --no-payload is the control
EMPTYH="$TMP/emptyhome"; mkdir -p "$EMPTYH"
gclean; ARCA_PAYLOAD_HOME="$EMPTYH" run_g j7
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -q 'no gpu payload for board rpi4' && printf '%s\n' "$OUT_TXT" | grep -q -- '--no-payload gpu' && [ "$(gcount)" = 0 ]; then ok "J7 an rpi4 release without the payload tar is refused, naming the opt-out, and stages no asset"; else bad "J7 st=$ST count=$(gcount): $(printf '%s\n' "$OUT_TXT" | tail -3)"; fi
gclean; ARCA_PAYLOAD_HOME="$EMPTYH" run_g j7b --no-payload gpu
assert_eq "0" "$ST" "J7b (control) --no-payload gpu builds without the tar"
JN="$TMP/jn"; rm -rf "$JN"; mkdir -p "$JN"; tar -xzf "$GTREE/build/${PRODUCT_STEM}-update-rpi4.tar.gz" -C "$JN" 2>/dev/null
if [ ! -e "$JN/root/usr/lib/dri" ] && [ ! -e "$JN/root/opt/arca/retro" ]; then ok "J7c and that rpi4 asset has no payload file"; else bad "J7c the opted-out asset carries payload files"; fi
printf '%s\n' "$OUT_TXT" | grep -q 'Update payloads (rpi4): none (--no-payload gpu)'; assert_eq "0" "$?" "J7d the receipt says none (--no-payload gpu)"
gclean; run_g j7e --no-payload wine
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -q 'wine: no such payload'; then ok "J7e a --no-payload name outside the table is refused"; else bad "J7e st=$ST"; fi
gclean; run_g j7f --payload wine=/x.tar
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -q 'wine: no such payload'; then ok "J7f and so is --payload"; else bad "J7f st=$ST"; fi

# a payload member arca-update would refuse: the table admits retro/roms, the rule does not
printf 'gpu\trpi4\trpi4-gpu/gpu-rpi4.tar\tx.sh\thome/root/data/retro/roms,usr/share/doc/arca-licenses/gpu\thome/root/data/retro/roms/r\\.bin\tx\n' > "$TMP/badtable"
mkdir -p "$TMP/badroot/home/root/data/retro/roms" "$TMP/badhome/rpi4-gpu"
echo x > "$TMP/badroot/home/root/data/retro/roms/r.bin"; mkdir -p "$TMP/badroot/usr/share/doc/arca-licenses/gpu"; echo x > "$TMP/badroot/usr/share/doc/arca-licenses/gpu/l"
(cd "$TMP/badroot" && tar -cf "$TMP/badhome/rpi4-gpu/gpu-rpi4.tar" --sort=name -- *)
gclean; ARCA_PAYLOAD_TABLE="$TMP/badtable" ARCA_PAYLOAD_HOME="$TMP/badhome" run_g j8
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -q 'gpu payload .* refused: .*retro/roms/r.bin, which arca-update would refuse' && [ "$(gcount)" = 0 ]; then ok "J8 a payload member outside arca-update's targets is refused by the payload check, no asset"; else bad "J8 st=$ST count=$(gcount): $(printf '%s\n' "$OUT_TXT" | tail -3)"; fi
# the asset-wide assertion on its own: the BUNDLE stages a file under /home/root/data (payload check passes)
gclean; ARCA_STUB_EXTRA_TARGET=/home/root/data/oops run_g j9
if [ "$ST" -ne 0 ] && printf '%s\n' "$OUT_TXT" | grep -q 'update asset (rw20): /home/root/data/oops is a target arca-update would refuse'; then ok "J9 a bundle file arca-update would refuse is refused by the asset-wide assertion"; else bad "J9 st=$ST: $(printf '%s\n' "$OUT_TXT" | tail -3)"; fi
gclean; ARCA_STUB_EXTRA_TARGET=/opt/arca/retro/cores/ok_libretro.so run_g j9b
assert_eq "0" "$ST" "J9b (control) a bundle file in an allowed target stages"

echo ""
echo "════════════════════════════════════════"
TOTAL=$((PASS + FAIL))
echo "  $PASS passed, $FAIL failed, $TOTAL total"

# A file that silently ran zero cases reports success as loudly as one that ran
# all of them.
if [ "$TOTAL" -lt 30 ]; then
    echo -e "  ${RED}✗ only $TOTAL cases ran — the harness itself is broken${NC}"
    exit 1
fi
if [ "$FAIL" -gt 0 ]; then
    echo -e "  ${RED}✗ $FAIL failure(s)${NC}"
    exit 1
fi
echo -e "  ${GREEN}✓ all $TOTAL cases passed${NC}"
echo ""
exit 0
