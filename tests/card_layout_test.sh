#!/bin/bash
#
# card_layout_test.sh — the card layout rootfs/make-card-image.sh builds is the layout
# lib/arca-identify.sh recognises, and a U-Boot built for another layout is refused.
#
# Host-only, no device, no SD card, no root. Run it:
#
#   wsl.exe -e bash -lc "cd /mnt/c/work/roomwizard && ./tests/card_layout_test.sh"
#
# The layout (one table, lib/arca-identify.sh ARCA_LAYOUT): MBR, three primaries.
#   p1  FAT boot, start 63, 144522 sectors, type c, bootable
#   p2  log, start 147456, 2097152 sectors (1 GiB), type 83
#   p3  root (+ /home/root/data as a plain directory), start 2244608, 1441792 sectors,
#       type 83, the LAST partition and the growable one
#
# GROUPS
#   A  arithmetic and text, no tool needed (the non-skippable floor):
#        the numbers above as HARD-CODED literals compared with the lib, so a wrong lib
#        constant cannot agree with itself; 8192-sector alignment of p2/p3; adjacency,
#        no overlap; ARCA_PART_ROLES, fstab and the U-Boot source agree on p2 and p3;
#        and TEXT gates over make-card-image.sh (it defines no table of its own, it calls
#        the lib's two functions, no EBR / swap / p5 code is left, the U-Boot refusal sits
#        ahead of the root check). A text gate shows what the script says, not what it does.
#   B  the arca_uboot_root_ok function over printf fixtures, and the real u-boot.img from
#        uboot/build.sh when ~/rw-uboot-out has one (a real-artifact control: whatever it
#        carries is graded against a grep of the file, so a stale p6 build must be refused).
#   C  make-card-image.sh DRIVEN as a program: a --uboot (or --uenv) for the wrong root
#        partition is refused, exit 1, a message naming mmcblk0p, and no image file is
#        created. The refusal precedes the root check, so this needs no root; the p3 fixture
#        is the control for the p6 one (it gets past the refusal and dies at the NEXT stage:
#        "run as root", or, as root, "no rootfs tar" -- the tar never exists, so this suite
#        cannot start a build even when run as root).
#   C3 --board: an unknown board and the options of the other board are refused, exit 2; for
#        --board rpi4, an incomplete --kernel-out (kernel.release, zImage magic, a DTB, the touch
#        overlay, an overlay config.txt loads, a module, the module tree of that release), a firmware
#        directory whose blobs are missing or do not match their pins, a malformed firmware.list, a
#        cmdline.txt that does not boot p3 and a GPU payload (--gpu) that is missing, not a tar, has
#        a member outside its directories or with "..", or lacks the V3D driver, the Mesa licence
#        text or a system file are
#        each refused before the root check, with no image; --gpu and --no-gpu on any other board,
#        and together, exit 2. The list, cmdline and blob cases run a copy of the script in a
#        fixture tree with three small fixture blobs; complete fixture inputs (with a fixture
#        payload, and with --no-gpu) are the control. A second control runs the shipped list over
#        the downloaded blobs when they are there (skipped otherwise).
#   C4 arca_payload_install (lib/arca-payload.sh) on fixture rootfs trees: the payload's files and
#        links land with their modes, directories the rootfs has keep theirs; a file the rootfs
#        has, a rootfs link where the payload has a directory, a link out of its directory, a
#        sticky or set-id mode, a FIFO and a system naming a missing core are each refused.
#   D  sfdisk on SPARSE FILES (needs sfdisk; skipped, labelled, when it is absent): the
#        table arca_layout_sfdisk_script prints, written by sfdisk, reads back as the
#        literal oracle rows and is accepted by arca_is_card_disk; negative controls: the
#        old seven-partition table and a vendor 8 GB table are rejected, p3 grown to 3x is
#        accepted, p2 start +2 is rejected, a table truncated to two entries is rejected.
#
# WHAT IT CANNOT SEE: the loop-device half of make-card-image.sh (losetup, mke2fs, the fill,
# the bundle install, fsck) needs root and is checked only by building a real image; for
# --board rpi4 that is the p1 copy, the firmware and module install on p3, the call of gpu_install
# and the payload as root, the board group of the provision plan and the overlay check, and
# whether a Pi boots the card at all.
#
# Environment knobs (both for the sabotage sweep): MCI=<path> grades another copy of
# make-card-image.sh (its lib/ is found beside it: <dir>/../lib), ARCA_IDENTIFY_LIB=<path>
# another arca-identify.sh for the in-process cases. CARD_LAYOUT_NO_SFDISK=1 behaves as if
# sfdisk were absent (to measure the lower floor). ARCA_RPI4_FIRMWARE=<dir> is the downloaded
# Pi firmware (default ~/arca-rpi4-dl/firmware).

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
MCI="${MCI:-$REPO_DIR/rootfs/make-card-image.sh}"
LIB="${ARCA_IDENTIFY_LIB:-$REPO_DIR/lib/arca-identify.sh}"

# shellcheck disable=SC1090
. "$LIB" || { echo "cannot source $LIB"; exit 2; }

RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'; NC='\033[0m'
PASS=0; FAIL=0; SKIP=0
ok()      { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad()     { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
skipped() { SKIP=$((SKIP + 1)); echo -e "  ${YELLOW}skip${NC}  $1 — $2"; }
expect_eq() { if [ "$1" = "$2" ]; then ok "$3"; else bad "$3 (expected '$1', got '$2')"; fi; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM

if [ -f "$MCI" ]; then :; else echo "no $MCI"; exit 2; fi

# ── A. arithmetic and text ──────────────────────────────────────────────────

echo ""
echo "A. the layout, as literals"

# The oracle: typed here from the design, never derived from the lib.
ORACLE_LAYOUT="1:63:144522:c 2:147456:2097152:83 3:2244608:1441792:83"
expect_eq "$ORACLE_LAYOUT" "$ARCA_LAYOUT" "ARCA_LAYOUT is the three-partition table"
expect_eq "3686400" "$(arca_layout_end)" "the image ends at sector 3686400"
expect_eq "3" "${ARCA_LAYOUT_GROW:-}" "p3 is the growable partition"
expect_eq "3" "$(echo "$ARCA_LAYOUT" | wc -w | tr -d ' ')" "exactly three entries (no extended container, no p4)"
expect_eq "" "$(echo "$ARCA_LAYOUT" | tr ' ' '\n' | awk -F: '$4=="5"||$4=="f"||$4=="82"')" "no extended partition and no swap in the table"

P2START=$(echo "$ARCA_LAYOUT" | tr ' ' '\n' | awk -F: '$1==2{print $2}')
P2SIZE=$(echo "$ARCA_LAYOUT" | tr ' ' '\n' | awk -F: '$1==2{print $3}')
P3START=$(echo "$ARCA_LAYOUT" | tr ' ' '\n' | awk -F: '$1==3{print $2}')
P3SIZE=$(echo "$ARCA_LAYOUT" | tr ' ' '\n' | awk -F: '$1==3{print $3}')
P1END=$((63 + 144522))
if [ $((P2START % 8192)) -eq 0 ] && [ $((P3START % 8192)) -eq 0 ]; then ok "p2 and p3 start on 4 MiB (8192-sector) boundaries"; else bad "p2 start $P2START / p3 start $P3START not multiples of 8192"; fi
if [ $((P2SIZE % 8192)) -eq 0 ]; then ok "p2 size is a multiple of 8192 (so p3 is aligned too)"; else bad "p2 size $P2SIZE not a multiple of 8192"; fi
if [ "$P1END" -le "$P2START" ]; then ok "p2 starts after p1 ends (sector $P1END)"; else bad "p2 overlaps p1"; fi
expect_eq "$P3START" "$((P2START + P2SIZE))" "p3 starts exactly where p2 ends (no overlap, no gap)"
expect_eq "$(arca_layout_end)" "$((P3START + P3SIZE))" "p3 is the last partition: it ends at the image end"
expect_eq "3 2" "$(echo "$ARCA_PART_ROLES" | tr ' ' '\n' | awk -F: '{printf "%s%s", (NR>1?" ":""), $1}')" "ARCA_PART_ROLES numbers are 3 (root) and 2 (log)"
expect_eq "3:root 2:log" "$ARCA_PART_ROLES" "ARCA_PART_ROLES names root on p3 and log on p2"
if echo "$ARCA_PART_ROLES" | tr ' ' '\n' | awk -F: '$1==1{f=1} END{exit f?0:1}'; then bad "p1 must not be in ARCA_PART_ROLES"; else ok "p1 is not in ARCA_PART_ROLES"; fi

# fstab, role table and the U-Boot source name the same two partitions.
FSTAB="$REPO_DIR/rootfs/board/arca/overlay/etc/fstab"
if [ ! -f "$FSTAB" ]; then
    bad "no $FSTAB"
else
    expect_eq "/dev/mmcblk0p2" "$(awk '$1!~/^#/ && $2=="/home/root/log"{print $1}' "$FSTAB")" "fstab mounts p2 on /home/root/log"
    expect_eq "" "$(awk '$1!~/^#/ && $2=="/home/root/data"{print $1}' "$FSTAB")" "fstab has no /home/root/data mount (data is a directory on root)"
    expect_eq "/dev/mmcblk0p2" "$(awk '$1~/^\/dev\/mmcblk/{print $1}' "$FSTAB" | sort -u | tr '\n' ' ' | sed 's/ $//')" "fstab names no partition but p2 (root is the kernel's root=)"
fi
UB_PATCH="$REPO_DIR/uboot/rw20-board.patch"
if [ -f "$UB_PATCH" ]; then
    expect_eq "sysroot=/dev/mmcblk0p3 rw" "$(grep -a -o 'sysroot=/dev/mmcblk0p[0-9]* rw' "$UB_PATCH" | sort -u | tr '\n' ';' | sed 's/;$//')" "uboot/rw20-board.patch boots root=/dev/mmcblk0p3 (the root of ARCA_PART_ROLES)"
else
    bad "no $UB_PATCH"
fi
if [ -f "$REPO_DIR/uboot/uEnv.txt" ]; then
    expect_eq "" "$(grep -o 'root=/dev/mmcblk0p[0-9]*' "$REPO_DIR/uboot/uEnv.txt" | grep -v 'p3$')" "uboot/uEnv.txt names no root= but p3"
    expect_eq "1" "$(grep -c '^optargs=.*omap2fb\.vrfb=y' "$REPO_DIR/uboot/uEnv.txt")" "uboot/uEnv.txt has an uncommented optargs= line with omap2fb.vrfb=y (the card builder copies it to p1 verbatim)"
else
    bad "no uboot/uEnv.txt"
fi

echo ""
echo "A. make-card-image.sh, text gates"

if grep -q '^LAYOUT=' "$MCI"; then bad "make-card-image.sh defines a LAYOUT= of its own (the table has one home)"; else ok "make-card-image.sh defines no LAYOUT= of its own"; fi
if grep -q 'arca_layout_sfdisk_script' "$MCI"; then ok "make-card-image.sh writes the table with arca_layout_sfdisk_script"; else bad "make-card-image.sh does not call arca_layout_sfdisk_script"; fi
if grep -qF "DISK_SECT=\$(arca_layout_end)" "$MCI"; then ok "make-card-image.sh takes its size from arca_layout_end"; else bad "make-card-image.sh does not size the image with arca_layout_end"; fi
for dead in write_ebr EXT_START mkswap arca-spare 'lay 4' 'lay 7'; do
    if grep -qF -- "$dead" "$MCI"; then bad "make-card-image.sh still carries '$dead' (extended-partition, swap or p5 code)"; else ok "make-card-image.sh carries no '$dead'"; fi
done
if grep -qF "mke2fs -F -q -t \"\$1\" -b 4096" "$MCI"; then ok "mkext passes -b 4096 (the default flips to 1 KiB below 512 MiB)"; else bad "mkext does not pass -b 4096"; fi
if grep -qF 'root:3 log:2' "$MCI" && ! grep -qF 'data:2' "$MCI"; then ok "the bundle mounts are root:3 and log:2, with no data mount"; else bad "the bundle mounts are not exactly root:3 log:2"; fi

UB_CALL=$(grep -nE '^[[:space:]]*arca_uboot_root_ok ' "$MCI" | head -1 | cut -d: -f1)
ID_LINE=$(grep -nF 'id -u)" -eq 0' "$MCI" | head -1 | cut -d: -f1)
BLK_LINE=$(grep -n 'is a block device' "$MCI" | head -1 | cut -d: -f1)
if [ -n "$UB_CALL" ] && [ -n "$ID_LINE" ] && [ "$UB_CALL" -lt "$ID_LINE" ]; then
    ok "the U-Boot refusal (line $UB_CALL) precedes the root check (line $ID_LINE), so it fires without root"
else
    bad "the U-Boot refusal does not precede the root check (refusal ${UB_CALL:-absent}, id -u ${ID_LINE:-absent})"
fi
if [ -n "$UB_CALL" ] && [ -n "$BLK_LINE" ] && [ "$UB_CALL" -lt "$BLK_LINE" ]; then
    ok "the U-Boot refusal precedes the block-device loop"
else
    bad "the U-Boot refusal does not precede the block-device loop"
fi

# ── B. arca_uboot_root_ok ───────────────────────────────────────────────────

echo ""
echo "B. arca_uboot_root_ok over fixtures"

UB="$TMP/ub"; mkdir -p "$UB"
printf 'junk\0sysroot=/dev/mmcblk0p3 rw\0sysrootfstype=ext4 rootwait\0' > "$UB/p3.bin"
printf 'junk\0sysroot=/dev/mmcblk0p6 rw\0sysrootfstype=ext4 rootwait\0' > "$UB/p6.bin"
printf 'junk\0sysroot=/dev/mmcblk0p3 rw\0more\0sysroot=/dev/mmcblk0p6 rw\0' > "$UB/p3-then-p6.bin"
printf 'junk with no root string at all\0' > "$UB/none.bin"
: > "$UB/empty.bin"

if arca_uboot_root_ok "$UB/p3.bin" 2> "$TMP/e"; then ok "a u-boot.img booting mmcblk0p3 is accepted"; else bad "p3 fixture refused: $(cat "$TMP/e")"; fi
if arca_uboot_root_ok "$UB/p3-then-p6.bin" 2> "$TMP/e"; then ok "p3 first with a stray later p6 string: accepted (the first match decides)"; else bad "p3-then-p6 refused: $(cat "$TMP/e")"; fi
if arca_uboot_root_ok "$UB/p6.bin" 2> "$TMP/e"; then
    bad "a u-boot.img booting mmcblk0p6 was accepted"
elif grep -q 'mmcblk0p6' "$TMP/e" && grep -q 'p3' "$TMP/e"; then
    ok "a u-boot.img booting mmcblk0p6 is refused, and the message names p6 and p3"
else
    bad "p6 fixture refused with the wrong message: $(cat "$TMP/e")"
fi
if arca_uboot_root_ok "$UB/none.bin" 2> "$TMP/e"; then bad "a file with no sysroot= string was accepted"; elif grep -q "no 'sysroot" "$TMP/e"; then ok "no sysroot= string: refused, with its own message"; else bad "no-sysroot refused with the wrong message: $(cat "$TMP/e")"; fi
if arca_uboot_root_ok "$UB/empty.bin" 2> "$TMP/e"; then bad "an empty file was accepted"; else ok "an empty file is refused"; fi
if arca_uboot_root_ok "$UB/missing.bin" 2> "$TMP/e"; then bad "a missing file was accepted"; elif grep -q 'not found' "$TMP/e"; then ok "a missing file is refused as not found"; else bad "missing refused with the wrong message: $(cat "$TMP/e")"; fi

# The real artefact, when it is there: graded against a grep of the file itself.
UBOUT="${ARCA_UBOOT_OUT:-$HOME/rw-uboot-out}/u-boot.img"
if [ ! -f "$UBOUT" ]; then
    skipped "real u-boot.img" "$UBOUT not present"
elif grep -aq 'sysroot=/dev/mmcblk0p3 rw' "$UBOUT"; then
    if arca_uboot_root_ok "$UBOUT" 2> "$TMP/e"; then ok "the real u-boot.img carries p3 and is accepted"; else bad "the real u-boot.img carries p3 but was refused: $(cat "$TMP/e")"; fi
elif grep -aq 'sysroot=/dev/mmcblk0p6 rw' "$UBOUT"; then
    if arca_uboot_root_ok "$UBOUT" 2> "$TMP/e"; then bad "the real u-boot.img carries p6 (not rebuilt) and was ACCEPTED"; else ok "the real u-boot.img still carries p6 and is refused (rebuild it with uboot/build.sh)"; fi
else
    skipped "real u-boot.img" "$UBOUT carries no sysroot= string either way"
fi
# The kept copy of the pre-layout build, when it is there: a real p6 artefact, so the refusal is
# seen on bytes uboot/build.sh made and not only on a printf fixture.
UBOLD="${ARCA_UBOOT_OUT:-$HOME/rw-uboot-out}/u-boot-p6-old.img"
if [ ! -f "$UBOLD" ]; then
    skipped "old p6 u-boot.img" "$UBOLD not present"
elif ! grep -aq 'sysroot=/dev/mmcblk0p6 rw' "$UBOLD"; then
    skipped "old p6 u-boot.img" "$UBOLD does not carry p6, so it is no control"
elif arca_uboot_root_ok "$UBOLD" 2> "$TMP/e"; then
    bad "the real p6 u-boot.img was ACCEPTED"
else
    ok "the real p6 u-boot.img is refused"
fi

# ── C. make-card-image.sh as a program ──────────────────────────────────────

echo ""
echo "C. make-card-image.sh refuses a boot chain for another layout"

NEVER="$TMP/never.img"
# drive <args...>: stdout/stderr to files, status in DRC; the tar never exists.
drive() { rm -f "$NEVER"; bash "$MCI" --no-modules "$@" > "$TMP/out" 2> "$TMP/err" < /dev/null; DRC=$?; }
# passes_refusal: the run got PAST the layout refusals (and died at a later, unrelated stage).
passes_refusal() { [ "$DRC" -eq 1 ] && ! grep -q 'card layout has its root\|bootargs' "$TMP/err" && grep -q 'run as root\|no rootfs tar' "$TMP/err" && [ ! -e "$NEVER" ]; }

printf '#bootargs=console=ttyO1 root=/dev/mmcblk0p6 rw rootwait\n# comment only\n' > "$TMP/uenv-comment-p6.txt"
printf 'kernel=uImage-system\nbootargs=console=ttyO1 root=/dev/mmcblk0p6 rw rootwait\n' > "$TMP/uenv-live-p6.txt"
printf 'kernel=uImage-system\nbootargs=console=ttyO1 root=/dev/mmcblk0p3 rw rootwait\n' > "$TMP/uenv-live-p3.txt"
printf 'kernel=uImage-system\nbootargs=console=ttyO1 rw rootwait\n' > "$TMP/uenv-live-noroot.txt"

drive --mlo m --uboot "$UB/p6.bin" --kernel k a.tar "$NEVER"
if [ "$DRC" -eq 1 ] && grep -q 'mmcblk0p' "$TMP/err" && [ ! -e "$NEVER" ]; then ok "--uboot booting p6: exit 1, stderr names mmcblk0p, no image created"; else bad "p6 --uboot: rc $DRC, image exists: $([ -e "$NEVER" ] && echo yes || echo no): $(cat "$TMP/err")"; fi
drive --mlo m --uboot "$UB/p3.bin" --kernel k a.tar "$NEVER"
if passes_refusal; then ok "--uboot booting p3 (the control) gets past the refusal: $(tail -n 1 "$TMP/err" | cut -c1-60)"; else bad "p3 --uboot did not reach the later stage: rc $DRC: $(cat "$TMP/err")"; fi
drive --mlo m --uboot "$UB/none.bin" --kernel k a.tar "$NEVER"
if [ "$DRC" -eq 1 ] && grep -q "sysroot" "$TMP/err" && [ ! -e "$NEVER" ]; then ok "--uboot with no sysroot= string is refused"; else bad "no-sysroot --uboot: rc $DRC: $(cat "$TMP/err")"; fi
drive --mlo m --uboot "$UB/missing.bin" --kernel k a.tar "$NEVER"
if [ "$DRC" -eq 1 ] && grep -q 'not found' "$TMP/err" && [ ! -e "$NEVER" ]; then ok "a missing --uboot file is refused"; else bad "missing --uboot: rc $DRC: $(cat "$TMP/err")"; fi

drive --mlo m --uboot "$UB/p3.bin" --kernel k --uenv "$TMP/uenv-live-p6.txt" a.tar "$NEVER"
if [ "$DRC" -eq 1 ] && grep -q 'mmcblk0p6' "$TMP/err" && grep -q 'bootargs' "$TMP/err" && [ ! -e "$NEVER" ]; then ok "an uncommented bootargs= with root=p6 in --uenv is refused"; else bad "live p6 uenv: rc $DRC: $(cat "$TMP/err")"; fi
drive --mlo m --uboot "$UB/p3.bin" --kernel k --uenv "$TMP/uenv-live-noroot.txt" a.tar "$NEVER"
if [ "$DRC" -eq 1 ] && grep -q 'bootargs' "$TMP/err" && [ ! -e "$NEVER" ]; then ok "an uncommented bootargs= with no root= is refused"; else bad "live no-root uenv: rc $DRC: $(cat "$TMP/err")"; fi
drive --mlo m --uboot "$UB/p3.bin" --kernel k --uenv "$TMP/uenv-live-p3.txt" a.tar "$NEVER"
if passes_refusal; then ok "an uncommented bootargs= with root=p3 passes (control)"; else bad "live p3 uenv: rc $DRC: $(cat "$TMP/err")"; fi
drive --mlo m --uboot "$UB/p3.bin" --kernel k --uenv "$TMP/uenv-comment-p6.txt" a.tar "$NEVER"
if passes_refusal; then ok "a COMMENTED bootargs= naming p6 passes (control: only live lines count)"; else bad "commented p6 uenv: rc $DRC: $(cat "$TMP/err")"; fi
if [ -f "$REPO_DIR/uboot/uEnv.txt" ]; then
    drive --mlo m --uboot "$UB/p3.bin" --kernel k --uenv "$REPO_DIR/uboot/uEnv.txt" a.tar "$NEVER"
    if passes_refusal; then ok "the shipped uboot/uEnv.txt passes the refusal"; else bad "shipped uEnv.txt: rc $DRC: $(cat "$TMP/err")"; fi
fi

echo ""
echo "C2. make-card-image.sh refuses an image without the in-tree module tree"
# drive_raw: like drive, but WITHOUT the --no-modules that drive prepends.
drive_raw() { rm -f "$NEVER"; bash "$MCI" "$@" > "$TMP/out" 2> "$TMP/err" < /dev/null; DRC=$?; }
MT="$TMP/mt"; mkdir -p "$MT/empty" "$MT/partial/lib/modules/7.3.4-arca5/kernel/drivers" "$MT/full/lib/modules/7.3.4-arca5/kernel/drivers"
for m in btusb xpad usb-storage snd-usb-audio; do : > "$MT/full/lib/modules/7.3.4-arca5/kernel/drivers/$m.ko"; done
: > "$MT/partial/lib/modules/7.3.4-arca5/kernel/drivers/btusb.ko"
COMMON="--mlo m --uboot $UB/p3.bin --kernel k"
# shellcheck disable=SC2086
drive_raw $COMMON a.tar "$NEVER"
if [ "$DRC" -eq 2 ] && grep -q 'modules-tree' "$TMP/err" && [ ! -e "$NEVER" ]; then ok "no --modules-tree and no --no-modules: refused (exit 2)"; else bad "no module flag: rc $DRC: $(cat "$TMP/err")"; fi
# shellcheck disable=SC2086
drive_raw $COMMON --no-modules --modules-tree "$MT/full" a.tar "$NEVER"
if [ "$DRC" -eq 2 ] && grep -q 'exclude each other' "$TMP/err"; then ok "--modules-tree with --no-modules: refused"; else bad "both flags: rc $DRC: $(cat "$TMP/err")"; fi
# shellcheck disable=SC2086
drive_raw $COMMON --modules-tree "$MT/empty" a.tar "$NEVER"
if [ "$DRC" -eq 1 ] && grep -q 'holds no module tree' "$TMP/err"; then ok "an empty --modules-tree is refused"; else bad "empty tree: rc $DRC: $(cat "$TMP/err")"; fi
# shellcheck disable=SC2086
drive_raw $COMMON --modules-tree "$MT/partial" a.tar "$NEVER"
if [ "$DRC" -eq 1 ] && grep -q 'has no xpad.ko' "$TMP/err"; then ok "a tree missing xpad.ko is refused"; else bad "partial tree: rc $DRC: $(cat "$TMP/err")"; fi
# shellcheck disable=SC2086
drive_raw $COMMON --no-modules a.tar "$NEVER"
if passes_refusal; then ok "--no-modules gets past the module checks (control)"; else bad "--no-modules: rc $DRC: $(cat "$TMP/err")"; fi
if command -v depmod > /dev/null 2>&1 || command -v /sbin/depmod > /dev/null 2>&1; then
    # shellcheck disable=SC2086
    drive_raw $COMMON --modules-tree "$MT/full" a.tar "$NEVER"
    if passes_refusal; then ok "a complete --modules-tree (lib/modules/7.3.4-arca5 under it) passes (control)"; else bad "full tree: rc $DRC: $(cat "$TMP/err")"; fi
else
    skipped "complete --modules-tree control" "depmod not installed"
fi

echo ""
echo "C3. make-card-image.sh --board rpi4 refuses an incomplete Pi boot chain"
# refuses_with <rc> <text> <label>: the last drive exited <rc>, said <text> on stderr, and made no image.
refuses_with() { if [ "$DRC" -eq "$1" ] && grep -qF -- "$2" "$TMP/err" && [ ! -e "$NEVER" ]; then ok "$3"; else bad "$3: rc $DRC: $(cat "$TMP/err")"; fi; }
HAVE_DEPMOD=no
if command -v depmod > /dev/null 2>&1 || command -v /sbin/depmod > /dev/null 2>&1; then HAVE_DEPMOD=yes; fi

# KO: a complete fixture --kernel-out (the layout of kernel/rpi4/build-image.sh's out directory).
KO="$TMP/kout"; KR=6.12.0-v7l
mkdir -p "$KO/dtbs" "$KO/overlays" "$KO/modules/lib/modules/$KR/kernel/drivers"
echo "$KR" > "$KO/kernel.release"
# An ARM zImage carries 0x016f2818 at offset 0x24, little-endian.
{ head -c 36 /dev/zero; printf '\030\050\157\001'; head -c 24 /dev/zero; } > "$KO/zImage"
for d in bcm2711-rpi-4-b bcm2711-rpi-400 bcm2711-rpi-cm4; do echo dtb > "$KO/dtbs/$d.dtb"; done
echo dtbo > "$KO/overlays/rpi-ft5406.dtbo"
echo dtbo > "$KO/overlays/vc4-kms-v3d.dtbo"
echo dtbo > "$KO/overlays/ramoops.dtbo"
for m in btusb xpad usb-storage snd-usb-audio snd-bcm2835 brcmfmac hci_uart; do : > "$KO/modules/lib/modules/$KR/kernel/drivers/$m.ko"; done
kocase() { rm -rf "$TMP/ko2"; cp -r "$KO" "$TMP/ko2"; }
# K3: the Pi 3 kernel out directory (kernel/rpi4/build-image.sh --board rpi3: release -v7, the three Pi 3 DTBs).
K3="$TMP/kout3"; K3R=6.12.0-v7
rm -rf "$K3"; cp -r "$KO" "$K3"; rm -rf "$K3/dtbs" "$K3/modules" "$K3/kernel.release"
mkdir -p "$K3/dtbs" "$K3/modules/lib/modules/$K3R/kernel/drivers"; echo "$K3R" > "$K3/kernel.release"
for d in bcm2710-rpi-3-b bcm2710-rpi-3-b-plus bcm2837-rpi-3-a-plus; do echo dtb > "$K3/dtbs/$d.dtb"; done
for m in btusb xpad usb-storage snd-usb-audio snd-bcm2835 brcmfmac hci_uart; do : > "$K3/modules/lib/modules/$K3R/kernel/drivers/$m.ko"; done

# GR: a fixture GPU payload tree (the layout of rootfs/board/rpi4/build-gpu.sh's gpu-rpi4.tar);
# gputar <tar> packs its top-level entries, never ".".
GR="$TMP/gpuroot"
gpuroot() {
    local p
    rm -rf "$GR"; mkdir -p "$GR/usr/lib/dri" "$GR/usr/share/drirc.d" "$GR/usr/share/doc/arca-licenses/gpu" "$GR/opt/arca/retro/cores" "$GR/opt/arca/retro/systems"
    for p in usr/lib/dri/v3d_dri.so usr/lib/libEGL.so.1.0.0 usr/lib/libGLESv2.so.2.0.0 usr/lib/libdrm.so.2.124.0 usr/share/drirc.d/00-mesa-defaults.conf \
             usr/share/doc/arca-licenses/gpu/mesa-license.rst usr/share/doc/arca-licenses/gpu/libdrm-license.txt; do echo x > "$GR/$p"; done
    ln -s libEGL.so.1.0.0 "$GR/usr/lib/libEGL.so.1"; ln -s libGLESv2.so.2.0.0 "$GR/usr/lib/libGLESv2.so.2"; ln -s libdrm.so.2.124.0 "$GR/usr/lib/libdrm.so.2"
    echo x > "$GR/opt/arca/retro/cores/x_libretro.so"; chmod 0755 "$GR/opt/arca/retro/cores/x_libretro.so"
    printf 'core=x_libretro.so\nrequires=gles3\n' > "$GR/opt/arca/retro/systems/x.sys"; chmod 0644 "$GR/opt/arca/retro/systems/x.sys"
    # the cores and systems the shipped build-gpu.sh names (arca_payload_check requires them)
    for p in mupen64plus_next flycast ppsspp; do echo x > "$GR/opt/arca/retro/cores/${p}_libretro.so"; chmod 0755 "$GR/opt/arca/retro/cores/${p}_libretro.so"; done
    printf 'core=mupen64plus_next_libretro.so\nrequires=gles3\n' > "$GR/opt/arca/retro/systems/n64.sys"; printf 'core=flycast_libretro.so\nrequires=gles3\n' > "$GR/opt/arca/retro/systems/dreamcast.sys"
    printf 'core=ppsspp_libretro.so\nrequires=gles3\n' > "$GR/opt/arca/retro/systems/psp.sys"
    # PPSSPP's data files (the core reads them through the <system dir>/PPSSPP link retro_main makes), and its licence texts
    mkdir -p "$GR/opt/arca/retro/ppsspp/flash0/font" "$GR/opt/arca/retro/ppsspp/vfpu"
    for p in compat.ini langregion.ini flash0/font/f.pgf vfpu/v.dat; do echo x > "$GR/opt/arca/retro/ppsspp/$p"; done
    echo x > "$GR/usr/share/doc/arca-licenses/gpu/ppsspp-LICENSE.txt"
}
gputar() { (cd "$GR" && tar -cf "$1" --sort=name -- *); }
GPUF="$TMP/gpu.tar"; gpuroot; gputar "$GPUF"

# PT: a copy of the script beside the libs it sources and the shipped Pi boot pack, with a
# firmware.list over three small fixture blobs, so the control needs no download.
MCID="$(cd "$(dirname "$MCI")" && pwd)"
PT="$TMP/pitree"; PMCI="$PT/rootfs/make-card-image.sh"; PFW="$PT/rootfs/board/rpi4/firmware.list"
mkdir -p "$PT/rootfs/board/rpi4/boot" "$PT/lib"
cp "$MCI" "$PMCI"
cp "$MCID/../lib/arca-board.sh" "$MCID/../lib/arca-identify.sh" "$MCID/../lib/arca-payload.sh" "$PT/lib/"
cp "$MCID/board/rpi4/boot/config.txt" "$MCID/board/rpi4/boot/cmdline.txt" "$MCID/board/rpi4/boot/cmdline-pi3.txt" "$PT/rootfs/board/rpi4/boot/"
FWF="$TMP/fwfix"; mkdir -p "$FWF"
fwblob() { local s; printf '%s\n' "$1" > "$TMP/blob"; s=$(sha256sum "$TMP/blob" | cut -d' ' -f1); mv "$TMP/blob" "$FWF/$s"; echo "$s"; }
S_START=$(fwblob start4); S_FIXUP=$(fwblob fixup4); S_BT=$(fwblob bt)
S_BC=$(fwblob bootcode); S_ST=$(fwblob start); S_FX=$(fwblob fixup)
U=https://example.invalid/blob
P1START="p1:start4.elf $S_START $U"; P1FIXUP="p1:fixup4.dat $S_FIXUP $U"; P3BT="p3:/lib/firmware/brcm/BCM4345C0.hcd $S_BT $U"
P3BC="p1:bootcode.bin $S_BC $U"; P3ST="p1:start.elf $S_ST $U"; P3FX="p1:fixup.dat $S_FX $U"
# The Pi 3 firmware is on every list unless a case uses fwlist_only.
fwlist() { printf '%s\n' "# fixture" "$P3BC" "$P3ST" "$P3FX" "$@" > "$PFW"; }
fwlist_only() { printf '%s\n' "# fixture" "$@" > "$PFW"; }
fwlist "$P1START" "$P1FIXUP" "$P3BT"
# pi <args...>: the fixture tree's copy, for --board rpi4, with the Pi 3 kernel K3 (or K3X) as --kernel-out-rpi3.
pi() { rm -f "$NEVER"; bash "$PMCI" --board rpi4 --kernel-out-rpi3 "${K3X:-$K3}" "$@" > "$TMP/out" 2> "$TMP/err" < /dev/null; DRC=$?; }

drive_raw --board x86 a.tar "$NEVER"; refuses_with 2 "--board takes one of: rw20 rpi4" "an unknown --board is refused (exit 2), naming the boards"
drive_raw --board "rw20 rpi4" a.tar "$NEVER"; refuses_with 2 "--board takes one of" "a --board of two words is refused"
drive_raw --board rpi4 a.tar "$NEVER"; refuses_with 2 "needs --kernel-out" "--board rpi4 without --kernel-out is refused"
drive_raw --board=rpi4 a.tar "$NEVER"; refuses_with 2 "needs --kernel-out" "--board=rpi4 is the same option"
drive_raw --board rpi4 --kernel-out "$KO" --mlo m a.tar "$NEVER"; refuses_with 2 "are for --board rw20" "--board rpi4 with --mlo is refused"
drive_raw --board rpi4 --kernel-out "$KO" --no-modules a.tar "$NEVER"; refuses_with 2 "are for --board rw20" "--board rpi4 with --no-modules is refused"
drive_raw --board rpi4 --kernel-out "$KO" --modules-tree "$MT/full" a.tar "$NEVER"; refuses_with 2 "are for --board rw20" "--board rpi4 with --modules-tree is refused"
# shellcheck disable=SC2086
drive $COMMON --kernel-out "$KO" a.tar "$NEVER"; refuses_with 2 "are for --board rpi4" "the default (rw20) card with --kernel-out is refused"
# shellcheck disable=SC2086
drive $COMMON --board rw20 --firmware "$FWF" a.tar "$NEVER"; refuses_with 2 "are for --board rpi4" "--board rw20 with --firmware is refused"

if [ "$HAVE_DEPMOD" = yes ]; then
    pi --kernel-out "$KO" --firmware "$FWF" --gpu "$GPUF" a.tar "$NEVER"
    if passes_refusal; then ok "a complete --kernel-out, pinned firmware and a GPU payload pass the Pi checks (control)"; else bad "complete Pi inputs: rc $DRC: $(cat "$TMP/err")"; fi
    pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
    if passes_refusal; then ok "--no-gpu passes the Pi checks without a GPU payload (control)"; else bad "--no-gpu: rc $DRC: $(cat "$TMP/err")"; fi
else
    skipped "complete Pi inputs control" "depmod not installed"
fi
kocase; rm "$TMP/ko2/overlays/vc4-kms-v3d.dtbo"; pi --kernel-out "$TMP/ko2" --firmware "$FWF" --gpu "$GPUF" a.tar "$NEVER"
refuses_with 1 "loads vc4-kms-v3d, and --kernel-out $TMP/ko2 has no overlays/vc4-kms-v3d.dtbo" "negative control: a --kernel-out without the overlay config.txt loads is refused"
kocase; rm "$TMP/ko2/kernel.release"; pi --kernel-out "$TMP/ko2" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "has no kernel.release" "a --kernel-out without kernel.release is refused"
kocase; echo 'not/a release' > "$TMP/ko2/kernel.release"; pi --kernel-out "$TMP/ko2" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "is not a kernel release" "a kernel.release that is no release string is refused"
kocase; printf 'not a kernel, long enough to reach offset 0x24 .......' > "$TMP/ko2/zImage"; pi --kernel-out "$TMP/ko2" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "is not an ARM zImage" "a zImage without the ARM magic is refused"
kocase; rm "$TMP/ko2/dtbs/bcm2711-rpi-400.dtb"; pi --kernel-out "$TMP/ko2" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "has no dtbs/bcm2711-rpi-400.dtb" "a --kernel-out without the Pi 400 DTB is refused"
kocase; rm "$TMP/ko2/overlays/rpi-ft5406.dtbo"; pi --kernel-out "$TMP/ko2" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "has no overlays/rpi-ft5406.dtbo" "a --kernel-out without the touch overlay is refused"
kocase; rm "$TMP/ko2/modules/lib/modules/$KR/kernel/drivers/brcmfmac.ko"; pi --kernel-out "$TMP/ko2" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "has no brcmfmac.ko" "a module tree without brcmfmac.ko is refused"
kocase; echo 6.12.0-other-v7l > "$TMP/ko2/kernel.release"; pi --kernel-out "$TMP/ko2" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "holds no 6.12.0-other-v7l module tree" "a module tree for another release than kernel.release is refused"

pi --kernel-out "$KO" --firmware "$TMP/no-such-fw" --no-gpu a.tar "$NEVER"
refuses_with 1 "no firmware directory" "a missing --firmware directory is refused"
rm -rf "$TMP/fw2"; cp -r "$FWF" "$TMP/fw2"; echo tampered > "$TMP/fw2/$S_BT"; pi --kernel-out "$KO" --firmware "$TMP/fw2" --no-gpu a.tar "$NEVER"
refuses_with 1 "does not hash to its pin" "a blob whose bytes do not match its pin is refused"
rm -rf "$TMP/fw2"; cp -r "$FWF" "$TMP/fw2"; rm "$TMP/fw2/$S_FIXUP"; pi --kernel-out "$KO" --firmware "$TMP/fw2" --no-gpu a.tar "$NEVER"
refuses_with 1 "no $TMP/fw2/$S_FIXUP for p1:fixup4.dat" "a pinned blob absent from --firmware is refused"
drive_raw --board rpi4 --kernel-out "$KO" --kernel-out-rpi3 "$K3" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "for p1:start4.elf (run rootfs/board/rpi4/fetch-firmware.sh)" "the shipped firmware.list over a directory without its blobs is refused"

fwlist "$P1START" "$P1FIXUP" "p1:overlays/x.dtbo $S_BT $U"; pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "is not a file name on p1" "a p1: destination with a directory is refused"
fwlist "$P1START" "$P1FIXUP" "p3:/lib/../etc/shadow $S_BT $U"; pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "leaves the root" "a p3: destination with .. is refused"
fwlist "$P1START" "$P1FIXUP" "p3:lib/firmware/x $S_BT $U"; pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "is neither p1:<name> nor p3:/<path>" "a relative p3: destination is refused"
fwlist "$P1START" "$P1FIXUP" "p3:/lib/firmware/x ${S_BT%?} $U"; pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "malformed line for p3:/lib/firmware/x" "a pin of 63 hex digits is refused"
fwlist "$P1START" "$P1FIXUP" "p3:/lib/firmware/x $S_BT"; pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "malformed line for p3:/lib/firmware/x" "a line without its URL is refused"
fwlist "$P1START" "$P3BT"; pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "puts no fixup4.dat on p1" "a list without fixup4.dat is refused"
fwlist "$P1START" "$P1FIXUP" "$P3BT"
# The shared card: --board rpi3 is gone, --kernel-out-rpi3 is required and checked like --kernel-out, both kernels and
# both firmware sets are required, config.txt names both kernels, and no U-Boot file is part of a Pi card.
drive_raw --board rpi3 --kernel-out "$KO" --kernel-out-rpi3 "$K3" --firmware "$FWF" a.tar "$NEVER"
refuses_with 2 "there is no --board rpi3" "--board rpi3 is refused (exit 2): one card serves both Pis"
drive_raw --board rpi4 --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 2 "--kernel-out-rpi3" "--board rpi4 without --kernel-out-rpi3 is refused (exit 2)"
drive_raw --board rpi4 --kernel-out-rpi3 "$K3" --firmware "$FWF" a.tar "$NEVER"
refuses_with 2 "--kernel-out-rpi3" "--board rpi4 with only --kernel-out-rpi3 is refused (exit 2)"
# shellcheck disable=SC2086
drive $COMMON --kernel-out-rpi3 "$K3" a.tar "$NEVER"; refuses_with 2 "are for --board rpi4" "the default (rw20) card with --kernel-out-rpi3 is refused"
pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
if passes_refusal; then ok "both kernels and both firmware sets pass the Pi checks (control)"; else bad "shared card inputs: rc $DRC: $(cat "$TMP/err")"; fi
K3X="$KO" pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "is release 6.12.0-v7l, not a -v7 kernel" "a -v7l kernel as --kernel-out-rpi3 is refused"
pi --kernel-out "$K3" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "is release 6.12.0-v7, not a -v7l kernel" "a -v7 kernel as --kernel-out is refused"
rm -rf "$TMP/ko3"; cp -r "$K3" "$TMP/ko3"; rm "$TMP/ko3/dtbs/bcm2710-rpi-3-b.dtb"; K3X="$TMP/ko3" pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "has no dtbs/bcm2710-rpi-3-b.dtb" "a --kernel-out-rpi3 without the Pi 3 Model B DTB is refused"
rm -rf "$TMP/ko3"; cp -r "$K3" "$TMP/ko3"; printf 'not a kernel, long enough to reach offset 0x24 .......' > "$TMP/ko3/zImage"; K3X="$TMP/ko3" pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "is not an ARM zImage" "a --kernel-out-rpi3 whose zImage is not an ARM kernel is refused"
rm -rf "$TMP/ko3"; cp -r "$K3" "$TMP/ko3"; rm "$TMP/ko3/modules/lib/modules/$K3R/kernel/drivers/brcmfmac.ko"; K3X="$TMP/ko3" pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "has no brcmfmac.ko" "a --kernel-out-rpi3 module tree without brcmfmac.ko is refused"
for f in bootcode.bin start.elf fixup.dat start4.elf fixup4.dat; do
    fwlist_only "$P1START" "$P1FIXUP" "$P3BC" "$P3ST" "$P3FX" "$P3BT"
    sed -i "/^p1:$f /d" "$PFW"
    pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
    refuses_with 1 "puts no $f on p1" "a list without $f is refused: the one card carries both firmware sets"
done
fwlist "$P1START" "$P1FIXUP" "$P3BT"
CFGP="$PT/rootfs/board/rpi4/boot/config.txt"; cp "$CFGP" "$TMP/config-pi.keep"
grep -vx 'kernel=kernel7.img' "$TMP/config-pi.keep" > "$CFGP"; ! cmp -s "$TMP/config-pi.keep" "$CFGP" || bad "sabotage did not change config.txt"
pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "does not say kernel=kernel7.img" "a config.txt that does not name the Pi 3 kernel is refused"
grep -vx 'kernel=kernel7l.img' "$TMP/config-pi.keep" > "$CFGP"; ! cmp -s "$TMP/config-pi.keep" "$CFGP" || bad "sabotage did not change config.txt"
pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "does not say kernel=kernel7l.img" "a config.txt that does not name the Pi 4 kernel is refused"
cp "$TMP/config-pi.keep" "$CFGP"
# The shipped config.txt: [pi3] and [pi4] select the kernel, no U-Boot.
SHIPCFG="$MCID/board/rpi4/boot/config.txt"
if awk '/^\[pi3\]/{s=3;next} /^\[pi4\]/{s=4;next} /^\[all\]/{s=0;next} s==3&&/^kernel=kernel7\.img$/{a=1} s==4&&/^kernel=kernel7l\.img$/{b=1} END{exit !(a&&b)}' "$SHIPCFG" && ! grep -q 'u-boot' "$SHIPCFG"; then
    ok "the shipped config.txt picks kernel7.img under [pi3] and kernel7l.img under [pi4], with no U-Boot"
else bad "shipped config.txt: [pi3]/[pi4] kernel lines missing or U-Boot present"; fi
if [ ! -e "$MCID/board/rpi3" ] && ! grep -qE 'u-boot\.bin|boot\.scr|kernel=u-boot' "$MCI"; then
    ok "no rootfs/board/rpi3 pack and no u-boot.bin / boot.scr in the card builder"
else bad "rootfs/board/rpi3 or u-boot.bin/boot.scr still present in the Pi path"; fi

CMDL="$PT/rootfs/board/rpi4/boot/cmdline.txt"; cp "$CMDL" "$TMP/cmdline.keep"
sed 's|root=/dev/mmcblk0p3|root=/dev/mmcblk0p2|' "$TMP/cmdline.keep" > "$CMDL"; pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "not root=/dev/mmcblk0p3" "a cmdline.txt booting p2 is refused"
sed 's| root=/dev/mmcblk0p3||' "$TMP/cmdline.keep" > "$CMDL"; pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "has [no root=]" "a cmdline.txt without root= is refused"
{ cat "$TMP/cmdline.keep"; echo "quiet"; } > "$CMDL"; pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "is not exactly one line" "a cmdline.txt of two lines is refused (the firmware reads the first)"
cp "$TMP/cmdline.keep" "$CMDL"
# The Pi 3's own command line (quiet loglevel=3 against the Bluetooth UART overrun on a 3 B): named under [pi3], one line, same root=.
C3="$PT/rootfs/board/rpi4/boot/cmdline-pi3.txt"; cp "$C3" "$TMP/cmdline3.keep"
{ cat "$TMP/cmdline3.keep"; echo "quiet"; } > "$C3"; pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "cmdline-pi3.txt is not exactly one line" "a two-line cmdline-pi3.txt is refused"
sed 's|root=/dev/mmcblk0p3|root=/dev/mmcblk0p2|' "$TMP/cmdline3.keep" > "$C3"; pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "another root= than cmdline.txt" "a cmdline-pi3.txt with another root= is refused"
cp "$TMP/cmdline3.keep" "$C3"
grep -vx 'cmdline=cmdline-pi3.txt' "$TMP/config-pi.keep" > "$CFGP"; ! cmp -s "$TMP/config-pi.keep" "$CFGP" || bad "sabotage did not change config.txt"
pi --kernel-out "$KO" --firmware "$FWF" --no-gpu a.tar "$NEVER"
refuses_with 1 "does not say cmdline=cmdline-pi3.txt" "a config.txt that does not select the Pi 3 command line is refused"
cp "$TMP/config-pi.keep" "$CFGP"
SHIP3="$MCID/board/rpi4/boot/cmdline-pi3.txt"
if awk '/^\[pi3\]/{s=3;next} /^\[/{s=0;next} s==3&&/^cmdline=cmdline-pi3\.txt$/{a=1} END{exit !a}' "$SHIPCFG" && grep -qw quiet "$SHIP3" && grep -qx 'loglevel=3' <(tr ' ' '\n' < "$SHIP3") && ! grep -qw quiet "$MCID/board/rpi4/boot/cmdline.txt"; then
    ok "the shipped [pi3] selects cmdline-pi3.txt (quiet loglevel=3); the Pi 4's cmdline.txt stays loud"
else bad "shipped [pi3] cmdline= / cmdline-pi3.txt content wrong"; fi

# --gpu is a Raspberry Pi 4 option only; the payload's listing is judged before the root check.
# shellcheck disable=SC2086
drive $COMMON --gpu "$GPUF" a.tar "$NEVER"; refuses_with 2 "are for --board rpi4" "the default (rw20) card with --gpu is refused"
# shellcheck disable=SC2086
drive $COMMON --no-gpu a.tar "$NEVER"; refuses_with 2 "are for --board rpi4" "the default (rw20) card with --no-gpu is refused"
pi --kernel-out "$KO" --firmware "$FWF" --gpu "$GPUF" --no-gpu a.tar "$NEVER"; refuses_with 2 "exclude each other" "--gpu with --no-gpu is refused"
HOME="$TMP/nohome" SUDO_USER="" pi --kernel-out "$KO" --firmware "$FWF" a.tar "$NEVER"
refuses_with 1 "no gpu payload $TMP/nohome/rpi4-gpu/gpu-rpi4.tar" "--board rpi4 without --gpu takes ~/rpi4-gpu/gpu-rpi4.tar and refuses when it is absent"
pi --kernel-out "$KO" --firmware "$FWF" --gpu "$TMP/no-such.tar" a.tar "$NEVER"; refuses_with 1 "no gpu payload $TMP/no-such.tar" "a missing --gpu payload is refused"
echo 'not a tar' > "$TMP/notar.tar"; pi --kernel-out "$KO" --firmware "$FWF" --gpu "$TMP/notar.tar" a.tar "$NEVER"
refuses_with 1 "is not a readable tar" "a --gpu that is no tar is refused"
gpuroot; mkdir -p "$GR/etc"; echo x > "$GR/etc/passwd"; gputar "$TMP/g2.tar"; pi --kernel-out "$KO" --firmware "$FWF" --gpu "$TMP/g2.tar" a.tar "$NEVER"
refuses_with 1 "outside the gpu payload's directories: etc/" "a payload member outside its directories is refused"
gpuroot; mkdir -p "$GR/usr/lib/dri/sub"; echo x > "$GR/usr/lib/dri/sub/x"; gputar "$TMP/g2.tar"; pi --kernel-out "$KO" --firmware "$FWF" --gpu "$TMP/g2.tar" a.tar "$NEVER"
refuses_with 1 "outside the gpu payload's directories: usr/lib/dri/sub/" "a payload member two levels down is refused"
gpuroot; mkdir -p "$GR/opt/arca/retro/ppsspp/other"; echo x > "$GR/opt/arca/retro/ppsspp/other/x"; gputar "$TMP/g2.tar"; pi --kernel-out "$KO" --firmware "$FWF" --gpu "$TMP/g2.tar" a.tar "$NEVER"
refuses_with 1 "outside the gpu payload's directories: opt/arca/retro/ppsspp/other/" "a PPSSPP directory the payload does not name is refused"
gpuroot; rm "$GR/opt/arca/retro/ppsspp/compat.ini"; gputar "$TMP/g2.tar"; pi --kernel-out "$KO" --firmware "$FWF" --gpu "$TMP/g2.tar" a.tar "$NEVER"
refuses_with 1 "has no opt/arca/retro/ppsspp/compat.ini" "a payload without PPSSPP's compat.ini is refused"
gpuroot; (cd "$GR" && tar -cf "$TMP/g2.tar" --sort=name --transform 's|^usr/lib/libdrm\.so\.2\.124\.0$|usr/lib/../../etc/x|' -- *)
pi --kernel-out "$KO" --firmware "$FWF" --gpu "$TMP/g2.tar" a.tar "$NEVER"
refuses_with 1 "has a member with a . or .. component" "a payload member with .. is refused"
gpuroot; rm "$GR/usr/lib/dri/v3d_dri.so"; gputar "$TMP/g2.tar"; pi --kernel-out "$KO" --firmware "$FWF" --gpu "$TMP/g2.tar" a.tar "$NEVER"
refuses_with 1 "has no usr/lib/dri/v3d_dri.so" "a payload without the V3D driver is refused"
gpuroot; rm "$GR/usr/share/doc/arca-licenses/gpu/mesa-license.rst"; gputar "$TMP/g2.tar"; pi --kernel-out "$KO" --firmware "$FWF" --gpu "$TMP/g2.tar" a.tar "$NEVER"
refuses_with 1 "has no usr/share/doc/arca-licenses/gpu/mesa-license.rst" "a payload without the Mesa licence text is refused"
gpuroot; mkdir -p "$GR/usr/share/doc/other"; echo x > "$GR/usr/share/doc/other/x"; gputar "$TMP/g2.tar"; pi --kernel-out "$KO" --firmware "$FWF" --gpu "$TMP/g2.tar" a.tar "$NEVER"
refuses_with 1 "outside the gpu payload's directories: usr/share/doc/other/" "a payload document outside its licence directory is refused"
gpuroot; rm "$GR"/opt/arca/retro/systems/*.sys; gputar "$TMP/g2.tar"; pi --kernel-out "$KO" --firmware "$FWF" --gpu "$TMP/g2.tar" a.tar "$NEVER"
refuses_with 1 "has no opt/arca/retro/systems/[^/]*.sys" "a payload without a system file is refused"
# The shipped list over the downloaded blobs, when they are there (fetch-firmware.sh's default directory).
RFW="${ARCA_RPI4_FIRMWARE:-$HOME/arca-rpi4-dl/firmware}"
if [ ! -d "$RFW" ]; then
    skipped "shipped firmware.list control" "$RFW not present (rootfs/board/rpi4/fetch-firmware.sh)"
elif [ "$HAVE_DEPMOD" = no ]; then
    skipped "shipped firmware.list control" "depmod not installed"
else
    drive_raw --board rpi4 --kernel-out "$KO" --kernel-out-rpi3 "$K3" --firmware "$RFW" --gpu "$GPUF" a.tar "$NEVER"
    if passes_refusal; then ok "the shipped firmware.list and cmdline.txt pass against the downloaded blobs (control)"; else bad "shipped list over $RFW: rc $DRC: $(cat "$TMP/err")"; fi
fi

echo ""
echo "C4. arca_payload_install (lib/arca-payload.sh), onto fixture rootfs trees"
GI="$TMP/gpu_install.sh"
cp "$MCID/../lib/arca-payload.sh" "$GI"
# gi <tar> <root>: run the extracted function; GN is what it printed, GRC its status, stderr in $TMP/err.
gi() { GN=$(bash -c '. "$1"; arca_payload_install "$2" "$3" "$4"' _ "$GI" "$1" "$2" "$TMP/gstage" 2> "$TMP/err"); GRC=$?; }
# rootfix: a rootfs with the directories p3 has, one of them in a mode the payload must not change.
RR="$TMP/rr"
rootfix() { rm -rf "$RR" "$TMP/gstage"; mkdir -p "$RR/usr/lib" "$RR/usr/share" "$RR/home/root/data"; chmod 0750 "$RR/usr/lib"; }
# gi_refuses <text> <label>: the last gi failed and said <text>. t <label> <command...>: passes when the command succeeds.
gi_refuses() { if [ "$GRC" -ne 0 ] && grep -qF -- "$1" "$TMP/err"; then ok "$2"; else bad "$2: rc $GRC: $(cat "$TMP/err")"; fi; }
t() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
if [ ! -s "$GI" ]; then
    bad "C4 $GI is empty"
else
    gpuroot; gputar "$TMP/g4.tar"; rootfix; gi "$TMP/g4.tar" "$RR"
    t "C4a the payload installs (rc $GRC: $(cat "$TMP/err"))" test "$GRC" -eq 0
    t "C4b it counts the files and links it copied (printed '$GN')" test "$GN" = 23
    t "C4c the V3D driver is there" test -f "$RR/usr/lib/dri/v3d_dri.so"
    t "C4d a library link stays a link to its sibling" test "$(readlink "$RR/usr/lib/libEGL.so.1")" = libEGL.so.1.0.0
    t "C4e the core keeps mode 0755 and the system file 0644" test "$(stat -c %a "$RR/opt/arca/retro/cores/x_libretro.so"):$(stat -c %a "$RR/opt/arca/retro/systems/x.sys")" = 755:644
    t "C4f a directory the rootfs has keeps its mode" test "$(stat -c %a "$RR/usr/lib")" = 750
    t "C4g a directory the rootfs lacks is created 0755" test "$(stat -c %a "$RR/usr/lib/dri")" = 755
    t "C4h the staging directory is removed" test ! -e "$TMP/gstage"
    rootfix; echo keep > "$RR/usr/lib/libdrm.so.2"; gi "$TMP/g4.tar" "$RR"
    gi_refuses "the rootfs already has /usr/lib/libdrm.so.2" "C4i a payload file the rootfs already has is refused"
    t "C4j and the rootfs file is untouched" test "$(cat "$RR/usr/lib/libdrm.so.2")" = keep
    rootfix; mkdir -p "$TMP/elsewhere" "$RR/opt/arca"; ln -s "$TMP/elsewhere" "$RR/opt/arca/retro"; gi "$TMP/g4.tar" "$RR"
    gi_refuses "the rootfs has /opt/arca/retro, and it is not a directory" "C4k a rootfs link where the payload has a directory is refused"
    t "C4l and nothing was written through it" test -z "$(ls -A "$TMP/elsewhere")"
    gpuroot; ln -s /etc/passwd "$GR/usr/lib/libx.so.1"; gputar "$TMP/g5.tar"; rootfix; gi "$TMP/g5.tar" "$RR"
    gi_refuses "links out of their directory: ./usr/lib/libx.so.1" "C4m a payload link out of its directory is refused"
    gpuroot; chmod 1755 "$GR/usr/share/drirc.d"; gputar "$TMP/g5.tar"; rootfix; gi "$TMP/g5.tar" "$RR"
    if [ "$(id -u)" -eq 0 ]; then
        gi_refuses "set-id or sticky modes" "C4n a payload directory with the sticky bit is refused"
        t "C4o a refused payload leaves the rootfs as it was" test -z "$(find "$RR" -mindepth 1 ! -type d)"
    else
        skipped "C4n/C4o sticky-bit refusal" "root-only: a non-root tar -x strips the sticky bit the fixture needs, so arca_payload_install never sees it"
    fi
    gpuroot; mkfifo "$GR/usr/lib/fifo"; gputar "$TMP/g5.tar"; rootfix; gi "$TMP/g5.tar" "$RR"
    gi_refuses "special files" "C4p a payload with a FIFO is refused"
    gpuroot; sed -i 's/^core=.*/core=y_libretro.so/' "$GR/opt/arca/retro/systems/x.sys"; gputar "$TMP/g5.tar"; rootfix; gi "$TMP/g5.tar" "$RR"
    gi_refuses "x.sys names core y_libretro.so, which the payload does not carry" "C4q a system whose core the payload lacks is refused"
fi

# ── D. sfdisk on sparse files ───────────────────────────────────────────────

echo ""
echo "D. the partition table, written by sfdisk into sparse files"

if [ "${CARD_LAYOUT_NO_SFDISK:-0}" = 1 ] || ! command -v sfdisk > /dev/null 2>&1; then
    HAVE_SFDISK=no
    skipped "sparse-file partition tables" "sfdisk not installed (or CARD_LAYOUT_NO_SFDISK=1)"
else
    HAVE_SFDISK=yes
fi

if [ "$HAVE_SFDISK" = yes ]; then
    # table_of <image>: "<n>:<start>:<size>:<type>" per entry, " boot" on the active one.
    table_of() {
        sfdisk -d "$1" 2> /dev/null | awk '
            $0 ~ /^[^ ]+[0-9] *:/ {
                n = $1; sub(/^.*[^0-9]/, "", n)
                match($0, /start= *[0-9]+/); s = substr($0, RSTART, RLENGTH); gsub(/[^0-9]/, "", s)
                match($0, /size= *[0-9]+/);  z = substr($0, RSTART, RLENGTH); gsub(/[^0-9]/, "", z)
                match($0, /type=[0-9a-f]+/); t = substr($0, RSTART + 5, RLENGTH - 5)
                printf "%s:%s:%s:%s%s\n", n, s, z, t, ($0 ~ /bootable/ ? " boot" : "")
            }' | tr '\n' ' ' | sed 's/ $//'
    }
    # build_table <image> <sfdisk script> [size]: a sparse file, then sfdisk. No root, no loop device.
    build_table() {
        local img="$1" table="$2" size="${3:-}"
        rm -f "$img"
        if [ -n "$size" ]; then truncate -s "$size" "$img"; else truncate -s $(($(arca_layout_end) * 512)) "$img"; fi
        printf '%s\n' "$table" | sfdisk --no-reread --no-tell-kernel "$img" > /dev/null 2>&1
    }
    expect_disk() {
        local want="$1" dev="$2" desc="$3" got
        if arca_is_card_disk "$dev"; then got=yes; else got=no; fi
        if [ "$got" = "$want" ]; then ok "$desc"; else bad "$desc (expected $want, got $got)"; fi
    }

    # table_case <yes|no> <image> <table> <size or ""> <description>
    table_case() {
        if build_table "$2" "$3" "$4"; then
            expect_disk "$1" "$2" "$5"
        else
            bad "$5 (sfdisk could not write the table)"
        fi
    }

    ORACLE_ROWS="1:63:144522:c boot 2:147456:2097152:83 3:2244608:1441792:83"
    IMG="$TMP/layout.img"
    if build_table "$IMG" "$(arca_layout_sfdisk_script)"; then
        expect_eq "$ORACLE_ROWS" "$(table_of "$IMG")" "the table arca_layout_sfdisk_script prints reads back as the literal rows (three entries, p1 bootable)"
        expect_disk yes "$IMG" "arca_is_card_disk accepts the table the builder writes"
        expect_eq "0" "$(dd if="$IMG" bs=512 skip=1 count=62 status=none | tr -d '\000' | wc -c | tr -d ' ')" "sectors 1..62 are zero"
        expect_eq "$(( $(arca_layout_end) * 512 ))" "$(stat -c %s "$IMG")" "the image file is exactly arca_layout_end sectors"
        ALL_ROLES_OK=yes
        for role in $ARCA_PART_ROLES; do
            table_of "$IMG" | tr ' ' '\n' | grep -q "^${role%%:*}:" || ALL_ROLES_OK=no
        done
        expect_eq "yes" "$ALL_ROLES_OK" "every partition number in ARCA_PART_ROLES exists in the table"
        expect_eq "2244608:1441792" "$(table_of "$IMG" | tr ' ' '\n' | awk -F: '$1==3{print $2 ":" $3}')" "p3 reads back start 2244608, size 1441792"
    else
        bad "sfdisk could not write arca_layout_sfdisk_script's table"
    fi

    ARCA_TABLE='label: dos
1 : start=63, size=144522, type=c, bootable
2 : start=147456, size=2097152, type=83
3 : start=2244608, size=1441792, type=83'
    if build_table "$TMP/lit.img" "$ARCA_TABLE"; then
        expect_disk yes "$TMP/lit.img" "the literal three-partition table is accepted"
    else
        bad "sfdisk could not write the literal table"
    fi

    # Negative controls: each differs from the accepted table in one respect.
    GROWN="${ARCA_TABLE/size=1441792/size=3145728}"
    table_case yes "$TMP/grown.img" "$GROWN" "4G" "p3 grown to 3x (same start) is accepted"
    P2MOVED="${ARCA_TABLE/start=147456/start=147454}"
    table_case no "$TMP/p2moved.img" "$P2MOVED" "" "p2 start -2 sectors is rejected (+2 overlaps p3, which newer sfdisk refuses to write)"
    # Shrunk by the same 2 sectors: newer sfdisk refuses a partition that ends past the image.
    P3MOVED="${ARCA_TABLE/start=2244608, size=1441792/start=2244610, size=1441790}"
    table_case no "$TMP/p3moved.img" "$P3MOVED" "" "p3 start +2 sectors is rejected (its start is pinned)"
    TWO='label: dos
1 : start=63, size=144522, type=c, bootable
2 : start=147456, size=2097152, type=83'
    table_case no "$TMP/two.img" "$TWO" "" "a table truncated to two entries is rejected"
    OLD7='label: dos
1 : start=63, size=144522, type=c, bootable
2 : start=144585, size=514080, type=83
3 : start=658665, size=498015, type=83
4 : start=1156680, size=5462100, type=5
5 : start=1156743, size=2939832, type=83
6 : start=4096638, size=2008062, type=83
7 : start=6104763, size=514017, type=82'
    table_case no "$TMP/old7.img" "$OLD7" "4G" "the old seven-partition table is rejected"
    VENDOR8='label: dos
1 : start=63, size=144522, type=c, bootable
2 : start=144585, size=514080, type=83
3 : start=658665, size=498015, type=83
4 : start=1156680, size=12000000, type=5
5 : start=1156743, size=2939832, type=83
6 : start=4096638, size=2008062, type=83
7 : start=6104763, size=6000000, type=82'
    table_case no "$TMP/vendor8.img" "$VENDOR8" "8G" "a vendor-style 8 GB table is rejected"
fi

# ── E. check-rootfs.sh: which dangling rc links are allowed ─────────────────
# A link in rc0.d/rc6.d may dangle in the Buildroot tarball only when a provision-rules install record
# supplies its target; the finished tree (--tree) allows no dangling link at all.

echo ""
echo "E. check-rootfs.sh rc links: dangling only where a rule installs the target"

CR="$REPO_DIR/rootfs/check-rootfs.sh"
mkrc() { # <dir> <rc0.d link name> <target name>: a tree with one script, one resolving link per rc dir
    local t="$1"
    rm -rf "$t"; mkdir -p "$t/etc/init.d" "$t/etc/rcS.d" "$t/etc/rc5.d" "$t/etc/rc0.d" "$t/etc/rc6.d"
    printf '#!/bin/sh\n' > "$t/etc/init.d/real"; chmod 755 "$t/etc/init.d/real"
    for d in rcS.d rc5.d rc0.d rc6.d; do ln -s ../init.d/real "$t/etc/$d/S01real"; done
    ln -s "../init.d/$3" "$t/etc/rc0.d/$2"
}
printf 'install\tbluetooth\t0755\t/etc/init.d/bluetooth\tdevice-files/bluetooth\tnote\n' > "$TMP/rules.conf"
rc_line() { RULES="$TMP/rules.conf" bash "$CR" "$1" 2> /dev/null | grep 'every etc/rc0.d link' | cut -c1-4; }

mkrc "$TMP/e1" K05bluetooth bluetooth;  tar -C "$TMP/e1" -cf "$TMP/e1.tar" .
expect_eq "PASS" "$(rc_line "$TMP/e1.tar")" "tarball: K05bluetooth dangling, a rule installs /etc/init.d/bluetooth: allowed"
mkrc "$TMP/e2" K99nothing nothing;      tar -C "$TMP/e2" -cf "$TMP/e2.tar" .
expect_eq "FAIL" "$(rc_line "$TMP/e2.tar")" "tarball: a dangling link no rule installs still fails (negative control)"
mkrc "$TMP/e3" K05bluetooth bluetooth;  : > "$TMP/e3/etc/init.d/bluetooth"; tar -C "$TMP/e3" -cf "$TMP/e3.tar" .
expect_eq "FAIL" "$(rc_line "$TMP/e3.tar")" "tarball: a present but non-executable target still fails (the exemption is for absent targets only)"
printf 'unlink\tusb\t-\t/etc/init.d/bluetooth\t-\tnote\n' > "$TMP/rules.conf"
expect_eq "FAIL" "$(rc_line "$TMP/e1.tar")" "tarball: a rule that is not an install record does not exempt the link (negative control)"
printf 'install\tbluetooth\t0755\t/etc/init.d/bluetooth\tdevice-files/bluetooth\tnote\n' > "$TMP/rules.conf"
bash "$CR" --tree "$TMP/e1" > /dev/null 2>&1; expect_eq "1" "$?" "--tree: the same dangling K05bluetooth fails on a finished tree, whatever the rules say"
printf '#!/bin/sh\n' > "$TMP/e1/etc/init.d/bluetooth"; chmod 755 "$TMP/e1/etc/init.d/bluetooth"
bash "$CR" --tree "$TMP/e1" > /dev/null 2>&1; expect_eq "0" "$?" "--tree: passes once the script is installed"

# ── result, including a check on the harness ────────────────────────────────

echo ""
TOTAL=$((PASS + FAIL))
echo "  $PASS passed, $FAIL failed, $SKIP skipped"

# A harness that runs nothing reports success. Counted by RUNNING the file (the real u-boot.img
# case is skippable and not counted): MIN_FULL with sfdisk, MIN_NOSFDISK without it, because
# otherwise fixing a missing tool just trades a skip for a red harness error.
MIN_FULL=94
MIN_NOSFDISK=81
MIN_CASES=$MIN_FULL
[ "$HAVE_SFDISK" = no ] && MIN_CASES=$MIN_NOSFDISK
if [ "$TOTAL" -lt "$MIN_CASES" ]; then
    echo -e "  ${RED}HARNESS ERROR${NC}: only $TOTAL cases ran, expected at least $MIN_CASES."
    echo "  Cases were skipped that cannot be skipped, or the file was truncated."
    exit 2
fi

if [ "$FAIL" -gt 0 ]; then
    exit 1
fi
echo -e "  ${GREEN}all good${NC}"
