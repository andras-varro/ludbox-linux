#!/bin/bash
#
# retro_bundle_test.sh — an image/release bundle never carries the three retro cores
#                        that embed ROMs without a redistribution grant (Enterprise,
#                        Spectrum, C64/VICE), and does carry every other core.
#
# Subject: `retro/build-and-deploy.sh --bundle <dir> --no-build`, run against a fake
# out dir of placeholder *_libretro.so files (RETRO_OUT), so no cross-build is needed.
# Checked: the bundle's manifest and its root/ tree name no excluded core, no .sys whose
# core= is excluded and nothing under an excluded core's system-dir subfolder; and each
# shipped core and .sys IS there, including each core.<board>= core (group B), a
# requires=gles3 system and its core are NOT (the Raspberry Pi 4 GPU stack carries them;
# group B, control in group E), and a core.<board> key naming no known board is refused (group D).
#
# ⚠️ NEGATIVE CONTROL: the same check is run on a sabotaged copy of the script with the
# `vice` entry removed from IMAGE_EXCLUDE. It must report a leak; a checker that has
# only ever said "clean" proves nothing.
#
# The list under test is read from the script itself (IMAGE_EXCLUDE), so the test
# cannot drift from it; the expected shipped set is read from retro/systems/*.sys.
#
# Needs bash only. Scratch is a mktemp dir, removed on exit.

set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
SUBJECT="$REPO_DIR/retro/build-and-deploy.sh"

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
# t <description> <command...>: pass when the command succeeds.
t()   { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# The excluded list, as the script declares it: one "id:core file:system subfolder" per line.
excl_lines() { sed -n '/^IMAGE_EXCLUDE=(/,/^)/p' "$1" | sed -n 's/^ *"\(.*\)"$/\1/p'; }
EXCL="$(excl_lines "$SUBJECT")"
t "A1 IMAGE_EXCLUDE is readable from the script" test -n "$EXCL"
# The three, by core file: the operator's decision, written once more here on purpose so
# that emptying the list in the script cannot make this test agree with it.
for so in ep128emu_core_libretro.so fuse_libretro.so vice_x64_libretro.so; do
    t "A2 IMAGE_EXCLUDE names $so" grep -q ":$so:" <<<"$EXCL"
done

# Fake out dir: one placeholder per core the .sys files name (core= and core.<board>=), plus the unlisted snes9x2005.
OUT="$TMP/out"; mkdir -p "$OUT"
for sys in "$REPO_DIR"/retro/systems/*.sys; do
    for c in $(sed -n 's/^core\(\.[a-z0-9]*\)\{0,1\}=//p' "$sys" | tr -d '\r'); do printf 'x\n' > "$OUT/$c"; done
done
printf 'x\n' > "$OUT/snes9x2005_libretro.so"

# stage <script> <bundle dir>: run the script's --bundle against the fake out dir.
stage() { RETRO_OUT="$OUT" bash "$1" --bundle "$2" --no-build >"$2.log" 2>&1; }

# leaks <bundle dir>: print one line per excluded thing found in the bundle.
leaks() {
    local b="$1" so sys c
    for so in ep128emu_core_libretro.so fuse_libretro.so vice_x64_libretro.so; do
        grep -q "/cores/$so\$" "$b"/manifest.d/retro.list 2>/dev/null && echo "manifest names $so"
        [ -e "$b/root/home/root/data/retro/cores/$so" ] && echo "tree holds $so"
    done
    for sys in "$REPO_DIR"/retro/systems/*.sys; do
        c=$(sed -n 's/^core=//p' "$sys" | tr -d '\r')
        case "$c" in ep128emu_core_libretro.so|fuse_libretro.so|vice_x64_libretro.so)
            [ -e "$b/root/home/root/data/retro/systems/$(basename "$sys")" ] && echo "tree holds $(basename "$sys")" ;;
        esac
    done
    [ -d "$b/root/home/root/data/retro/system/ep128emu" ] && echo "tree holds system/ep128emu"
    return 0
}

echo "B. the real script"
stage "$SUBJECT" "$TMP/b1"; b1rc=$?
t "B1 --bundle --no-build exits 0" test "$b1rc" -eq 0
[ "$b1rc" -eq 0 ] || cat "$TMP/b1.log"
L="$(leaks "$TMP/b1")"
t "B2 no excluded core, .sys or system file in the bundle (leaks: $L)" test -z "$L"

missing=""; ngles3=0; gleak=""
for sys in "$REPO_DIR"/retro/systems/*.sys; do
    c=$(sed -n 's/^core=//p' "$sys" | tr -d '\r')
    if [ "$(sed -n 's/^requires=//p' "$sys" | tr -d '\r')" = gles3 ]; then
        ngles3=$((ngles3 + 1))
        [ ! -e "$TMP/b1/root/home/root/data/retro/systems/$(basename "$sys")" ] || gleak="$gleak $(basename "$sys")"
        [ ! -e "$TMP/b1/root/home/root/data/retro/cores/$c" ] || gleak="$gleak $c"
        continue
    fi
    printf '%s\n' "$EXCL" | grep -q ":$c:" && continue
    [ -e "$TMP/b1/root/home/root/data/retro/cores/$c" ] || missing="$missing $c"
    [ -e "$TMP/b1/root/home/root/data/retro/systems/$(basename "$sys")" ] || missing="$missing $(basename "$sys")"
done
t "B3 every other core and its .sys is in the bundle (missing:$missing)" test -z "$missing"
t "B3d the systems hold at least one requires=gles3 .sys" test "$ngles3" -gt 0
t "B3e no requires=gles3 .sys or its core is in the bundle (the Raspberry Pi 4 GPU stack carries them; leaks:$gleak)" test -z "$gleak"
nboard=0; missing=""
for sys in "$REPO_DIR"/retro/systems/*.sys; do
    for c in $(sed -n 's/^core\.[a-z0-9]*=//p' "$sys" | tr -d '\r'); do
        nboard=$((nboard + 1))
        [ -e "$TMP/b1/root/home/root/data/retro/cores/$c" ] || missing="$missing $c"
    done
done
t "B3b the .sys files name at least one core.<board> core" test "$nboard" -gt 0
t "B3c every core.<board> core is in the bundle (missing:$missing)" test -z "$missing"
t "B4 retro.list and retro.md5 agree" test "$(wc -l < "$TMP/b1/manifest.d/retro.list")" -eq "$(wc -l < "$TMP/b1/manifest.d/retro.md5")"
t "B5 cores are declared 755" grep -q "^755 .*/cores/" "$TMP/b1/manifest.d/retro.list"

echo "C. negative control — vice removed from IMAGE_EXCLUDE"
SAB="$TMP/sab"; mkdir -p "$SAB/retro" "$SAB/lib"
cp "$REPO_DIR"/lib/*.sh "$SAB/lib/"
cp -r "$REPO_DIR/retro/systems" "$REPO_DIR/retro/system" "$SAB/retro/"
sed '/"vice:vice_x64_libretro.so:"/d' "$SUBJECT" > "$SAB/retro/build-and-deploy.sh"
if cmp -s "$SUBJECT" "$SAB/retro/build-and-deploy.sh"; then
    bad "C1 the sabotage changed nothing — the control is vacuous"
else
    ok "C1 the sabotaged copy differs from the script"
fi
stage "$SAB/retro/build-and-deploy.sh" "$TMP/b2" || true
L2="$(leaks "$TMP/b2")"
case "$L2" in *vice_x64*) ok "C2 the checker reports the leaked VICE core ($(printf '%s' "$L2" | tr '\n' ';'))" ;;
    *) bad "C2 the checker did not report the leaked VICE core: '$L2'" ;; esac

echo "D. a core.<board> key naming no known board is refused"
SAB3="$TMP/sab3"; mkdir -p "$SAB3/retro" "$SAB3/lib"
cp "$REPO_DIR"/lib/*.sh "$SAB3/lib/"
cp -r "$REPO_DIR/retro/systems" "$REPO_DIR/retro/system" "$REPO_DIR/retro/backup.d" "$SAB3/retro/"
cp "$SUBJECT" "$SAB3/retro/build-and-deploy.sh"
printf 'core.rpi5=snes9x2005_libretro.so\n' >> "$SAB3/retro/systems/snes.sys"
stage "$SAB3/retro/build-and-deploy.sh" "$TMP/b3"; b3rc=$?
t "D1 --bundle exits non-zero" test "$b3rc" -ne 0
t "D2 and names the key (log: $(tr '\n' ' ' < "$TMP/b3.log" | cut -c1-160))" grep -q 'core.rpi5 names no board' "$TMP/b3.log"

echo "E. negative control — the requires=gles3 skip removed"
SAB4="$TMP/sab4"; mkdir -p "$SAB4/retro" "$SAB4/lib"
cp "$REPO_DIR"/lib/*.sh "$SAB4/lib/"
cp -r "$REPO_DIR/retro/systems" "$REPO_DIR/retro/system" "$REPO_DIR/retro/backup.d" "$SAB4/retro/"
sed '/sys_needs_gles3 "[$]sys" && {/d' "$SUBJECT" > "$SAB4/retro/build-and-deploy.sh"
if cmp -s "$SUBJECT" "$SAB4/retro/build-and-deploy.sh"; then
    bad "E1 the sabotage changed nothing — the control is vacuous"
else
    ok "E1 the sabotaged copy differs from the script"
fi
stage "$SAB4/retro/build-and-deploy.sh" "$TMP/b4" || true
t "E2 the sabotaged copy stages n64.sys, which the real one leaves out" test -e "$TMP/b4/root/home/root/data/retro/systems/n64.sys"

echo ""
echo "  $PASS passed, $FAIL failed, $((PASS + FAIL)) total"
if [ "$((PASS + FAIL))" -lt 10 ]; then echo "  only $((PASS + FAIL)) cases ran — the harness is broken"; exit 1; fi
[ "$FAIL" -eq 0 ] || exit 1
exit 0
