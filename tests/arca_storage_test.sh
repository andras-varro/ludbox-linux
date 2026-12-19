#!/bin/bash
#
# arca_storage_test.sh — regression for device-files/arca-storage's filesystem choice.
#
#   A  probe_fstype names a vfat, exFAT, ext and NTFS boot sector, and "unknown" for a blank one
#   B  mount_spec maps vfat, exfat and ext to a mount type + options, and refuses ntfs and unknown
#      (the refusal is what cmd_mount reports as UNSUPPORTED), and vfat keeps its original options
#   C  cmd_mount takes its type and options from mount_spec (no hard-coded "-t vfat")
#   F  cmd_mount's mount call carries nosuid and nodev for vfat, exFAT and ext, and keeps the original options
#
# Negative control: the same assertions against the script as it was before ext and exFAT (a decoy
# with no mount_spec and "-t vfat") must FAIL; the script with nosuid,nodev removed must fail F.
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
    [ "$(spec "$s" vfat)" = "vfat noatime,utf8,shortname=mixed,flush,nosuid,nodev" ] &&
    [ "$(spec "$s" exfat)" = "exfat noatime,nosuid,nodev" ] &&
    [ "$(spec "$s" ext)" = "ext4 noatime,nosuid,nodev" ] &&
    ! spec "$s" ntfs >/dev/null && ! spec "$s" unknown >/dev/null
}
t_mountuse() {
    # shellcheck disable=SC2016  # literal text in the script, not an expansion
    fn "$1" cmd_mount | grep -q 'mount -t "\$ftype" -o "\$fopts"' && ! fn "$1" cmd_mount | grep -q 'mount -t vfat'
}

# has_medium <script> <size-in-sysfs>: an empty reader slot has size 0 and is not a stick
t_medium() {
    mkdir -p "$TMP/sys/sdx" "$TMP/sys/sdy"
    echo 0 > "$TMP/sys/sdx/size"; echo 7744512 > "$TMP/sys/sdy/size"
    m() { ARCA_SYS_BLOCK="$TMP/sys" dash -c "$(fn "$1" has_medium); has_medium \"\$2\"" _ "$1" "$2"; }
    ! m "$1" /dev/sdx && m "$1" /dev/sdy && m "$1" /dev/sdz
}
t_mediumuse() { fn "$1" stick_devices | grep -q 'has_medium'; }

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

echo "D  an empty reader slot is no stick"
check "has_medium refuses size 0, accepts a size or no size file" t_medium "$STORE"
check "stick_devices asks has_medium" t_mediumuse "$STORE"
# Decoys: the script with each new check switched off (has_medium accepts all, part_stale finds nothing).
NOMED="$TMP/nomed"; sed '/^has_medium() {$/a return 0' "$STORE" > "$NOMED"
NOSTALE="$TMP/nostale"; sed '/^part_stale() {$/a return 1' "$STORE" > "$NOSTALE"
control "a has_medium that accepts all fails" t_medium "$NOMED"


echo "E  a swapped card drops the stale mounted partition"
# stale <script> <disk-size> <part-start> <part-size> <mbr-start> <mbr-size>: part_stale on a fake disk
stale() {
    rm -rf "$TMP/e"; mkdir -p "$TMP/e/sys/sdq" "$TMP/e/sys/sdq1" "$TMP/e/dev"
    echo "$2" > "$TMP/e/sys/sdq/size"; echo "$3" > "$TMP/e/sys/sdq1/start"; echo "$4" > "$TMP/e/sys/sdq1/size"
    head -c 512 /dev/zero > "$TMP/e/dev/sdq"
    # shellcheck disable=SC2059
    printf "$(printf '\\%03o\\%03o\\%03o\\%03o' $(( $5 & 255 )) $(( ($5 >> 8) & 255 )) $(( ($5 >> 16) & 255 )) 0)$(printf '\\%03o\\%03o\\%03o\\%03o' $(( $6 & 255 )) $(( ($6 >> 8) & 255 )) $(( ($6 >> 16) & 255 )) 0)" |
        dd of="$TMP/e/dev/sdq" bs=1 seek=454 conv=notrunc 2>/dev/null
    printf '\014' | dd of="$TMP/e/dev/sdq" bs=1 seek=450 conv=notrunc 2>/dev/null
    printf '\125\252' | dd of="$TMP/e/dev/sdq" bs=1 seek=510 conv=notrunc 2>/dev/null
    ARCA_SYS_BLOCK="$TMP/e/sys" ARCA_DEV_DIR="$TMP/e/dev" dash -c "$(fn "$1" part_stale); part_stale /dev/sdq1" _ "$1"
}
t_stale() {
    stale "$1" 0 8192 100000 8192 100000 &&            # slot emptied
    stale "$1" 50000 8192 100000 8192 100000 &&        # new, smaller card
    stale "$1" 200000 8192 100000 2048 150000 &&       # same-size-or-bigger card, other layout
    ! stale "$1" 200000 8192 100000 8192 100000        # unchanged card is not stale
}
t_pruneuse() { fn "$1" prune | grep -q 'part_stale' && fn "$1" prune | grep -q 'partprobe'; }
check "part_stale: empty slot, short disk, MBR mismatch are stale; same card is not" t_stale "$STORE"
check "prune drops a stale partition and re-reads the table" t_pruneuse "$STORE"
control "a part_stale that finds nothing fails" t_stale "$NOSTALE"

echo "F  nosuid,nodev reach the mount command"
# mountopts <script> <fstype>: the -o argument cmd_mount passes to mount, for one stick of that type.
# cmd_mount runs with the stick, the probe, the mountpoint and the mount call stubbed; mount records its argv.
mountopts() {
    local drv="$TMP/drv.$2.sh" out="$TMP/margs.$2"
    rm -f "$out"
    cat > "$drv" <<'EOF'
stick_devices() { echo /dev/sdq1; }
prune() { :; }
mounted_at() { :; }
next_index() { echo 0; }
probe_fstype() { echo "$MARG_FS"; }
fat_dirty() { return 1; }
mkdir() { return 0; }
rmdir() { return 0; }
mount() { printf '%s\n' "$@" > "$MARG_OUT"; }
EOF
    { fn "$1" mount_spec; fn "$1" cmd_mount; echo cmd_mount; } >> "$drv"
    MARG_OUT="$out" MARG_FS="$2" dash "$drv" > /dev/null 2>&1
    awk 'p { print; exit } $0 == "-o" { p = 1 }' "$out" 2>/dev/null
}
# has_opt <options> <name>: the name is one comma-separated option
has_opt() { case ",$1," in *",$2,"*) return 0 ;; esac; return 1; }
t_nosuid() {
    local o
    o=$(mountopts "$1" "$2") || return 1
    has_opt "$o" nosuid && has_opt "$o" nodev && ! has_opt "$o" noexec
}
# the original options are still there (noatime, and utf8 + flush for vfat)
t_keepopts() {
    local o
    o=$(mountopts "$1" "$2") || return 1
    has_opt "$o" noatime && { [ "$2" != vfat ] || { has_opt "$o" utf8 && has_opt "$o" flush; }; }
}
# NOSUID: the script with nosuid and nodev taken out of every option list (must FAIL the check)
NOSUID="$TMP/nosuid"; sed -e 's/,nosuid,nodev"/"/' -e 's/,nosuid,nodev\([$](stick_owner)\)"/\1"/' "$STORE" > "$NOSUID"
for fs in vfat exfat ext; do
    check "$fs stick: mount gets nosuid and nodev, no noexec" t_nosuid "$STORE" "$fs"
    check "$fs stick: mount keeps its original options" t_keepopts "$STORE" "$fs"
done
control "a script without nosuid,nodev fails for vfat" t_nosuid "$NOSUID" vfat

echo "pass $PASS fail $FAIL"
[ "$FAIL" -eq 0 ]
