#!/bin/bash
#
# arca_storage_test.sh — regression for device-files/arca-storage's filesystem choice.
#
#   A  probe_fstype names a vfat, exFAT, ext and NTFS boot sector, and "unknown" for a blank one
#   B  mount_spec maps vfat, exfat and ext to a mount type + options, and refuses ntfs and unknown
#      (the refusal is what cmd_mount reports as UNSUPPORTED), and vfat keeps its original options
#   C  cmd_mount takes its type and options from mount_spec (no hard-coded "-t vfat")
#
# Negative control: the same assertions against the script as it was before ext and exFAT (a decoy
# with no mount_spec and "-t vfat") must FAIL.
#
# Host-only, no device, no root. Run: ./tests/arca_storage_test.sh (WSL on a Windows host).
# What it cannot see: that a real kernel mounts the stick; only a unit with ext4 and exFAT media shows that.

set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
STORE="${ARCA_STORAGE_UNDER_TEST:-$REPO_DIR/device-files/arca-storage}"

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
control() { local d="$1"; shift; if "$@"; then bad "$d (the assertion passed against a decoy)"; else ok "$d"; fi; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM

# image <name> <offset> <bytes-printf-format>: a 4 KiB zero file with bytes at an offset
image() {
    head -c 4096 /dev/zero > "$TMP/$1"
    # shellcheck disable=SC2059  # the argument is a printf format on purpose (octal escapes)
    printf "$3" | dd of="$TMP/$1" bs=1 seek="$2" conv=notrunc 2>/dev/null
}
image vfat16 54 'FAT16'
image vfat32 82 'FAT32'
image exfat 3 'EXFAT   '
image ntfs 3 'NTFS    '
image ext 1080 '\123\357'
image blank 0 ''

# fn <script> <function>: print one top-level function of a script
fn() { awk -v f="$2" '$0 == f "() {" { p = 1 } p { print } p && $0 == "}" { exit }' "$1"; }

# probe <script> <image>: run the script's own probe_fstype on an image
probe() { dash -c "$(fn "$1" probe_fstype); probe_fstype \"\$1\"" _ "$2"; }
# spec <script> <fstype>
spec() { dash -c "$(fn "$1" mount_spec); mount_spec \"\$1\"" _ "$2" 2>/dev/null; }

t_probe() {
    [ "$(probe "$1" "$TMP/vfat16")" = vfat ] && [ "$(probe "$1" "$TMP/vfat32")" = vfat ] &&
    [ "$(probe "$1" "$TMP/exfat")" = exfat ] && [ "$(probe "$1" "$TMP/ntfs")" = ntfs ] &&
    [ "$(probe "$1" "$TMP/ext")" = ext ] && [ "$(probe "$1" "$TMP/blank")" = unknown ]
}
t_spec() {
    local s="$1"
    [ "$(spec "$s" vfat)" = "vfat noatime,utf8,shortname=mixed,flush" ] &&
    [ "$(spec "$s" exfat)" = "exfat noatime" ] &&
    [ "$(spec "$s" ext)" = "ext4 noatime" ] &&
    ! spec "$s" ntfs >/dev/null && ! spec "$s" unknown >/dev/null
}
t_mountuse() {
    # shellcheck disable=SC2016  # literal text in the script, not an expansion
    fn "$1" cmd_mount | grep -q 'mount -t "\$ftype" -o "\$fopts"' && ! fn "$1" cmd_mount | grep -q 'mount -t vfat'
}

# decoy: the script as it was before ext and exFAT
DECOY="$TMP/decoy"
# shellcheck disable=SC2016
sed -e '/^mount_spec() {/,/^}/d' \
    -e 's/mount -t "\$ftype" -o "\$fopts"/mount -t vfat -o noatime,utf8,shortname=mixed,flush/' "$STORE" > "$DECOY"

echo "A  probe_fstype"
check "boot sectors are named" t_probe "$STORE"
echo "B  mount_spec"
check "vfat, exfat, ext mount; ntfs and unknown refused" t_spec "$STORE"
control "decoy has no mount_spec" t_spec "$DECOY"
echo "C  cmd_mount uses it"
check "type and options come from mount_spec" t_mountuse "$STORE"
control "decoy hard-codes vfat" t_mountuse "$DECOY"

echo "pass $PASS fail $FAIL"
[ "$FAIL" -eq 0 ]
