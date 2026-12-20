#!/bin/bash
#
# rootfs_retro_dirs_test.sh — the card image carries the shared retro folder, made by rootfs/board/arca/post-build.sh.
#
#   A  /opt/arca/retro/{cores,systems} are 0755 and /opt/arca/retro/{system,games} are 2775 (setgid), all four present
#   B  check-rootfs.sh refuses a tar without them or with the wrong modes
#
# Negative control: a decoy hook without the folders must fail A; a tar of that tree must fail B.
# Host-only: the hook runs against a copy of the overlay in a temp tree (a Linux filesystem, since DrvFs drops chmod).
# What it cannot see: the group (the hook runs unprivileged, so chgrp is tried and its refusal tolerated; arca-perms
# sets the group on the unit) and that Buildroot's own steps leave the tree alone.

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
control() { local d="$1"; shift; if "$@"; then bad "$d (the assertion passed against a decoy)"; else ok "$d"; fi; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM

# mktree <dir> <hook>: a target holding the overlay and a minimal passwd/shadow, the hook run on it
mktree() {
    rm -rf "$1"; mkdir -p "$1/etc/ssh" "$1/etc/init.d"
    printf 'root:x:0:0:root:/root:/bin/sh\n' > "$1/etc/passwd"; printf 'root:x:::::::\n' > "$1/etc/shadow"
    cp -a "$REPO_DIR/rootfs/board/arca/overlay/." "$1/"
    sh "$2" "$1" > "$1/../hook.out" 2>&1
}
modes() { for d in cores systems system games; do printf '%s ' "$(stat -c %a "$1/opt/arca/retro/$d" 2>/dev/null)"; done; }

HOOK="$REPO_DIR/rootfs/board/arca/post-build.sh"
# the decoy sits beside the hook (it locates the overlay and users.table by its own path)
DECOY="$REPO_DIR/rootfs/board/arca/.decoy-post-build.sh"
trap 'rm -rf "$TMP" "$DECOY"' EXIT INT TERM
# shellcheck disable=SC2016  # sed script text
sed '/^RETRO=/,/^chgrp "\$RETRO_GID"/d' "$HOOK" > "$DECOY"

mktree "$TMP/a" "$HOOK"
check "A the image's retro folders: cores and systems 755, system and games 2775" test "$(modes "$TMP/a")" = "755 755 2775 2775 "
mktree "$TMP/d" "$DECOY"
control "A control: a decoy hook without the folders makes none" test "$(modes "$TMP/d")" = "755 755 2775 2775 "

CR="$REPO_DIR/rootfs/check-rootfs.sh"
(cd "$TMP/a" && tar -cf "$TMP/a.tar" --owner=0 --group=0 .)
(cd "$TMP/d" && tar -cf "$TMP/d.tar" --owner=0 --group=0 .)
check "B check-rootfs names the retro folders and passes them" bash -c "! '$CR' '$TMP/a.tar' 2>&1 | grep -a 'retro' | grep -aq FAIL"
control "B control: a tar without them fails the retro checks" bash -c "! '$CR' '$TMP/d.tar' 2>&1 | grep -a 'retro' | grep -aq FAIL"
check "B the retro checks exist (at least four lines)" test "$("$CR" "$TMP/a.tar" 2>&1 | grep -ac 'retro')" -ge 4

echo ""
echo "rootfs_retro_dirs_test: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
