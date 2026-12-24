#!/bin/bash
#
# arca_board_test.sh — regression for lib/arca-board.sh, the boot scripts it gates, and the
# Raspberry Pi 4 boot pack under rootfs/board/rpi4/
#
# Host-only, no device, no root. Needs dash, which stands in for the device's /bin/sh. Run it:
#
#   wsl.exe -e bash -lc "cd /mnt/c/work/roomwizard && ./tests/arca_board_test.sh"
#
#   A  the compatible-list mapping under dash and bash: each board's own list, the first known string
#      deciding, newline and unterminated lists, the near misses that must stay unknown (a Pi 3, a
#      CM4S, a longer rw20 string, upper case), an empty list, arca_board_known; kernel/dts/rw20.dts
#      and, when they are built, the Pi DTBs (read with fdtget) map to their board
#   B  arca_board and arca_board_only over ARCA_BOARD_COMPAT fixtures: 0 on the board, 1 and the skip
#      line on the other board, 2 on an unknown or unreadable list and on a want that is no board
#   C  the rw20-only boot scripts (hwclock.sh, audio-enable, touch-module) under dash, with PATH stubs
#      that log every hardware call: rw20 reaches the hardware (the witness), rpi4 exits 0 without
#      it, an unknown or unreadable board and a missing helper exit non-zero without it. Negative
#      control: a copy with the gate line deleted reaches the hardware on rpi4
#   D  wiring: post-build.sh, check-rootfs.sh, the provision record and every script's default agree
#      on /usr/lib/arca/arca-board.sh; the gate is the first command after the source line;
#      ARCA_BOARDS is the set the table maps to; native_apps/common/board.c holds the same table (with
#      a fixture control); the card's PI_DTBS are the DTBs kernel/rpi4/build-image.sh builds
#   E  the Pi boot pack: the Pi inittab is the image's without the serial getty; cmdline.txt is one
#      line booting the ARCA_PART_ROLES root, with no serial console= (both cmdlines); config.txt
#      keeps its load-bearing lines; firmware.list is well-formed, pinned to commits, with a licence
#      document per source commit; the README names every destination; the rpi4 provision records
#      and the overlay's files are one set. Every check has a fixture control
#
# WHAT IT CANNOT SEE: BusyBox ash itself, a real /proc/device-tree, whether the Pi firmware boots the
# pack or applies rpi-ft5406, and what the firmware licences permit.
#
# Knobs: BOARD_LIB=<path> grades another copy of lib/arca-board.sh (the boot scripts source it too);
# ARCA_RPI4_KOUT=<dir> is the kernel/rpi4/build-image.sh out directory whose DTBs group A reads
# (default ~/rpi4-kbuild/out; absent, those cases are skipped and named).

set -u
REPO_DIR="$(cd "$(dirname "$0")/.." && pwd)"
LIB="${BOARD_LIB:-$REPO_DIR/lib/arca-board.sh}"
KOUT="${ARCA_RPI4_KOUT:-$HOME/rpi4-kbuild/out}"
PI_DIR="$REPO_DIR/rootfs/board/rpi4"
unset ARCA_BOARD_COMPAT ARCA_BOARD_LIB

RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'; NC='\033[0m'
PASS=0; FAIL=0; SKIP=0
ok()      { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad()     { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
skip()    { SKIP=$((SKIP + 1)); echo -e "  ${YELLOW}skip${NC}  $1"; }
chk()     { local rc=$?; if [ "$rc" -eq 0 ]; then ok "$1"; else bad "$1"; fi; }
harness() { echo -e "  ${RED}HARNESS ERROR${NC}: $1"; exit 2; }

for t in dash bash timeout; do
    command -v "$t" > /dev/null || harness "$t is not installed"
done
[ -f "$LIB" ] || harness "no board helper at $LIB"

T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT INT TERM

# lib SHELL INPUT FUNC ARGS...: FUNC of the helper under SHELL with INPUT on stdin; sets RC, OUT, ERR.
LIB_CALL=". \"\$1\"; shift; \"\$@\""
lib() {
    local sh="$1" in="$2"
    shift 2
    timeout 20 "$sh" -c "$LIB_CALL" sh "$LIB" "$@" < "$in" > "$T/out" 2> "$T/err"
    RC=$?
    OUT=$(cat "$T/out"); ERR=$(cat "$T/err")
}
# compat NAME TEXT: a fixture compatible file holding printf %b TEXT; prints its path.
compat() {
    printf '%b' "$2" > "$T/$1.compat"
    echo "$T/$1.compat"
}
# differs ORIGINAL COPY LABEL: a fixture edit that changed nothing is a harness error, never a pass.
differs() {
    cmp -s "$1" "$2" && harness "the fixture edit for '$3' changed nothing"
    return 0
}
RW=$(compat rw 'ti,omap3-rw20\0ti,omap3\0')
PI=$(compat pi 'raspberrypi,4-model-b\0brcm,bcm2711\0')
UNK=$(compat unk 'brcm,bcm2711\0')

maps() {      # LABEL TEXT BOARD
    lib "$SH" "$(compat a "$2")" arca_board_from_compatible
    [ "$RC" -eq 0 ] && [ "$OUT" = "$3" ] && [ -z "$ERR" ]
    chk "A $SH: $1 is $3"
}
unknown() {   # LABEL TEXT
    lib "$SH" "$(compat a "$2")" arca_board_from_compatible
    [ "$RC" -eq 1 ] && [ -z "$OUT" ] && [[ "$ERR" == "arca-board: no known board in the compatible list "* ]]
    chk "A $SH: $1 is no board"
}
only() {      # FILE WANT: arca_board_only WANT lbl with FILE as the compatible list
    ARCA_BOARD_COMPAT="$1" lib "$SH" /dev/null arca_board_only "$2" lbl
}

DTS_LIST=$(sed -n 's/^\tcompatible = "\(.*\)";$/\1/p' "$REPO_DIR/kernel/dts/rw20.dts" | head -1 | sed 's/", "/\\0/g')

for SH in dash bash; do
    echo ""
    echo "A ($SH). the compatible list names the board"
    maps "the rw20's list" 'ti,omap3-rw20\0ti,omap3\0' rw20
    maps "a Pi 4 Model B" 'raspberrypi,4-model-b\0brcm,bcm2711\0' rpi4
    maps "a Pi 400" 'raspberrypi,400\0brcm,bcm2711\0' rpi4
    maps "a CM4" 'raspberrypi,4-compute-module\0brcm,bcm2711\0' rpi4
    maps "a list whose first known string is a Pi's" 'raspberrypi,400\0ti,omap3-rw20\0' rpi4
    maps "a list whose first known string is the rw20's" 'brcm,bcm2711\0ti,omap3-rw20\0raspberrypi,400\0' rw20
    maps "a newline-separated list" 'ti,omap3-rw20\nti,omap3\n' rw20
    maps "a list whose last string has no NUL" 'brcm,bcm2711\0raspberrypi,4-model-b' rpi4
    unknown "brcm,bcm2711 alone" 'brcm,bcm2711\0'
    unknown "an empty list" ''
    maps "a Pi 3 Model B (the Pi 3 runs the rpi4 image)" 'raspberrypi,3-model-b\0brcm,bcm2837\0' rpi4
    maps "a Pi 3 Model B+" 'raspberrypi,3-model-b-plus\0brcm,bcm2837\0' rpi4
    maps "a Pi 3 Model A+" 'raspberrypi,3-model-a-plus\0brcm,bcm2837\0' rpi4
    maps "a CM3" 'raspberrypi,3-compute-module\0brcm,bcm2837\0' rpi4
    unknown "a CM4S" 'raspberrypi,4-compute-module-s\0brcm,bcm2711\0'
    unknown "a longer rw20 string" 'ti,omap3-rw20x\0ti,omap3\0'
    unknown "the rw20 string in upper case" 'TI,OMAP3-RW20\0'
    unknown "a prefix of a Pi string" 'raspberrypi,4\0'
    unknown "a generic OMAP3" 'ti,omap3\0'
    lib "$SH" "$UNK" arca_board_from_compatible
    [[ "$ERR" == *"'brcm,bcm2711'"* ]]; chk "A $SH: the refusal quotes the list it read"
    for b in rw20 rpi4; do
        lib "$SH" /dev/null arca_board_known "$b"
        [ "$RC" -eq 0 ]; chk "A $SH: arca_board_known $b"
    done
    for b in "" rpi rw2 "rw20 rpi4" RW20 rw20x "rpi4;" "rw20 " rpi4/; do
        lib "$SH" /dev/null arca_board_known "$b"
        [ "$RC" -eq 1 ]; chk "A $SH: arca_board_known refuses [$b]"
    done
    lib "$SH" "$(compat dts "$DTS_LIST\0")" arca_board_from_compatible
    [ -n "$DTS_LIST" ] && [ "$RC" -eq 0 ] && [ "$OUT" = rw20 ]; chk "A $SH: the compatible of kernel/dts/rw20.dts is rw20"
    for d in bcm2711-rpi-4-b bcm2711-rpi-400 bcm2711-rpi-cm4; do
        f="$KOUT/dtbs/$d.dtb"
        if ! command -v fdtget > /dev/null || [ ! -s "$f" ]; then
            skip "A $SH: the built $d.dtb (no fdtget, or no $f)"
            continue
        fi
        fdtget -t s "$f" / compatible | tr ' ' '\n' > "$T/dtb.compat"
        lib "$SH" "$T/dtb.compat" arca_board_from_compatible
        [ "$RC" -eq 0 ] && [ "$OUT" = rpi4 ]; chk "A $SH: the compatible of the built $d.dtb is rpi4"
    done

    echo ""
    echo "B ($SH). arca_board and arca_board_only"
    ARCA_BOARD_COMPAT="$RW" lib "$SH" /dev/null arca_board
    [ "$RC" -eq 0 ] && [ "$OUT" = rw20 ]; chk "B $SH: arca_board reads ARCA_BOARD_COMPAT (rw20)"
    ARCA_BOARD_COMPAT="$PI" lib "$SH" /dev/null arca_board
    [ "$RC" -eq 0 ] && [ "$OUT" = rpi4 ]; chk "B $SH: arca_board reads ARCA_BOARD_COMPAT (rpi4)"
    ARCA_BOARD_COMPAT="$T/absent.compat" lib "$SH" /dev/null arca_board
    [ "$RC" -eq 1 ] && [ -z "$OUT" ] && [ "$ERR" = "arca-board: cannot read $T/absent.compat" ]
    chk "B $SH: arca_board refuses an unreadable list"
    if [ -e /proc/device-tree/compatible ]; then
        skip "B $SH: the default list (this host has a /proc/device-tree)"
    else
        lib "$SH" /dev/null arca_board
        [ "$RC" -eq 1 ] && [ "$ERR" = "arca-board: cannot read /proc/device-tree/compatible" ]
        chk "B $SH: with no override arca_board reads /proc/device-tree/compatible"
    fi
    only "$RW" rw20
    [ "$RC" -eq 0 ] && [ -z "$OUT$ERR" ]; chk "B $SH: rw20 only, on rw20: 0, silent"
    only "$PI" rpi4
    [ "$RC" -eq 0 ] && [ -z "$OUT$ERR" ]; chk "B $SH: rpi4 only, on rpi4: 0, silent"
    only "$PI" rw20
    [ "$RC" -eq 1 ] && [ "$OUT" = "lbl: rw20 only, this is rpi4; skipped" ] && [ -z "$ERR" ]
    chk "B $SH: rw20 only, on rpi4: 1 and the skip line"
    only "$RW" rpi4
    [ "$RC" -eq 1 ] && [ "$OUT" = "lbl: rpi4 only, this is rw20; skipped" ]; chk "B $SH: rpi4 only, on rw20: 1 and the skip line"
    only "$UNK" rw20
    [ "$RC" -eq 2 ] && [ -z "$OUT" ] && [[ "$ERR" == *"no known board"* ]]; chk "B $SH: on an unknown board: 2, no skip line"
    only "$T/absent.compat" rw20
    [ "$RC" -eq 2 ] && [ -z "$OUT" ]; chk "B $SH: on an unreadable list: 2"
    only "$RW" rpi5
    [ "$RC" -eq 2 ] && [ "$ERR" = "arca-board: 'rpi5' is not a board (rw20 rpi4)" ]; chk "B $SH: a want that is no board: 2"
    only "$RW" "rw20 rpi4"
    [ "$RC" -eq 2 ]; chk "B $SH: a two-word want: 2"
    only "$RW" ""
    [ "$RC" -eq 2 ]; chk "B $SH: an empty want: 2"
done

# ═══════════════════════════════════════════════════════════════════════════
echo ""
echo "C. the rw20-only boot scripts under dash"
# ═══════════════════════════════════════════════════════════════════════════
mkdir -p "$T/bin"
for s in hwclock amixer insmod lsmod rmmod uname; do
    printf '%s\n' '#!/bin/sh' "echo \"$s \$*\" >> \"\$STUB_LOG\"" > "$T/bin/$s"
done
echo 'echo 6.12.0-fixture' >> "$T/bin/uname"
chmod +x "$T/bin/"*
# script SCRIPT COMPAT HELPER ARGS...: run SCRIPT under dash; sets RC, OUT, ERR and CALLS (the stub log).
script() {
    local s="$1" c="$2" l="$3"
    shift 3
    : > "$T/stub.log"
    PATH="$T/bin:$PATH" STUB_LOG="$T/stub.log" ARCA_BOARD_COMPAT="$c" ARCA_BOARD_LIB="$l" \
        timeout 20 dash "$s" "$@" < /dev/null > "$T/out" 2> "$T/err"
    RC=$?
    OUT=$(cat "$T/out"); ERR=$(cat "$T/err"); CALLS=$(cat "$T/stub.log")
}
C_ROWS=(
    "hwclock|rootfs/board/arca/overlay/etc/init.d/hwclock.sh|start|hwclock -s -u"
    "audio-enable|device-files/audio-enable||amixer -c 0 cset"
    "touch-module|device-files/touch-module|stop|rmmod cy8ctmg120_ts"
)
for row in "${C_ROWS[@]}"; do
    IFS='|' read -r label rel arg want <<< "$row"
    s="$REPO_DIR/$rel"
    dash -n "$s"; chk "C $label: dash -n"
    script "$s" "$RW" "$LIB" ${arg:+"$arg"}
    [ "$RC" -eq 0 ] && [[ "$CALLS" == *"$want"* ]]; chk "C $label: on rw20 it reaches the hardware ($want)"
    script "$s" "$PI" "$LIB" ${arg:+"$arg"}
    [ "$RC" -eq 0 ] && [ -z "$CALLS" ] && [ "$OUT" = "$label: rw20 only, this is rpi4; skipped" ]
    chk "C $label: on rpi4 it exits 0, says it skipped, and touches nothing"
    script "$s" "$UNK" "$LIB" ${arg:+"$arg"}
    [ "$RC" -eq 1 ] && [ -z "$CALLS" ]; chk "C $label: on an unknown board it exits 1 and touches nothing"
    script "$s" "$T/absent.compat" "$LIB" ${arg:+"$arg"}
    [ "$RC" -eq 1 ] && [ -z "$CALLS" ]; chk "C $label: on an unreadable list it exits 1 and touches nothing"
    script "$s" "$RW" "$T/absent-helper.sh" ${arg:+"$arg"}
    [ "$RC" -ne 0 ] && [ -z "$CALLS" ]; chk "C $label: without the helper it fails and touches nothing"
    grep -v '^arca_board_only rw20 ' "$s" > "$T/decoy"
    [ $(($(wc -l < "$s") - $(wc -l < "$T/decoy"))) -eq 1 ] || harness "the decoy of $rel did not lose exactly one line"
    script "$T/decoy" "$PI" "$LIB" ${arg:+"$arg"}
    [ -n "$CALLS" ]; chk "C $label negative control: without its gate line it reaches the hardware on rpi4"
done
script "$REPO_DIR/device-files/touch-module" "$RW" "$LIB" start
[ "$RC" -eq 0 ] && [[ "$OUT" == Touch:* ]]; chk "C touch-module: start on rw20 runs the loader (it reports; this host has no .ko)"

# ═══════════════════════════════════════════════════════════════════════════
echo ""
echo "D. wiring"
# ═══════════════════════════════════════════════════════════════════════════
INSTALL_LINE="install -D -m 0644 \"\$REPO_ROOT/lib/arca-board.sh\" \"\$TARGET/usr/lib/arca/arca-board.sh\""
grep -qxF "$INSTALL_LINE" "$REPO_DIR/rootfs/board/arca/post-build.sh"; chk "D post-build.sh installs lib/arca-board.sh as /usr/lib/arca/arca-board.sh"
grep -q '^member_has usr/lib/arca/arca-board.sh ' "$REPO_DIR/rootfs/check-rootfs.sh"; chk "D check-rootfs.sh requires usr/lib/arca/arca-board.sh"
[ "$(awk -F'\t' '$1 == "install" && $4 == "/usr/lib/arca/arca-board.sh" { print $2 " " $5 }' "$REPO_DIR/device-files/provision-rules.conf")" = "base lib/arca-board.sh" ]
chk "D one provision record installs it, in the base group, from lib/arca-board.sh"
SRC_LINE=". \"\${ARCA_BOARD_LIB:-/usr/lib/arca/arca-board.sh}\""
for row in "${C_ROWS[@]}"; do
    IFS='|' read -r label rel arg want <<< "$row"
    gate="arca_board_only rw20 $label || { [ \$? -eq 1 ] && exit 0; exit 1; }"
    grep -v '^[[:space:]]*#' "$REPO_DIR/$rel" | grep -v '^[[:space:]]*$' | head -2 > "$T/head"
    printf '%s\n%s\n' "$SRC_LINE" "$gate" | cmp -s - "$T/head"
    chk "D $label: its first two commands source the installed helper and gate on rw20"
done
# tbl_sh FILE / tbl_c FILE: the "<compatible> <board>" rows of the shell table and of board.c.
tbl_sh() {
    sed -n '/^_arca_board_of()/,/^}/p' "$1" | sed -n 's/^[[:space:]]*\([^)]*\)) echo \([a-z0-9]*\) ;;$/\1 \2/p' \
        | while read -r pats b; do printf '%s\n' "$pats" | tr '|' '\n' | sed "s/\$/ $b/"; done | LC_ALL=C sort
}
tbl_c() {
    sed -n 's/^[[:space:]]*{ "\([^"]*\)",[[:space:]]*BOARD_\([A-Z0-9]*\) },$/\1 \2/p' "$1" \
        | tr '[:upper:]' '[:lower:]' \
        | sed 's/^\(raspberrypi,3-model-b\|raspberrypi,3-model-b-plus\|raspberrypi,3-model-a-plus\|raspberrypi,3-compute-module\) rpi3$/\1 rpi4/' \
        | LC_ALL=C sort
}
# The one sanctioned difference: C tells a Pi 3 (rpi3) from a Pi 4, the shell name picks the image
# family and a Pi 3 runs the rpi4 image. tbl_c folds exactly those four rows' rpi3 to rpi4.
TBL_SH=$(tbl_sh "$LIB")
BOARDS=$(bash -c '. "$1"; echo "$ARCA_BOARDS"' sh "$LIB" | tr ' ' '\n' | LC_ALL=C sort -u)
[ -n "$TBL_SH" ] && [ "$BOARDS" = "$(echo "$TBL_SH" | cut -d' ' -f2 | LC_ALL=C sort -u)" ]
chk "D ARCA_BOARDS is the set of boards the table maps to"
BOARD_C="$REPO_DIR/native_apps/common/board.c"
if [ -f "$BOARD_C" ]; then
    [ "$(tbl_c "$BOARD_C")" = "$TBL_SH" ]; chk "D native_apps/common/board.c holds the shell table, row for row"
    grep -v '"raspberrypi,400"' "$BOARD_C" > "$T/board.c"
    differs "$BOARD_C" "$T/board.c" "board.c without the 400"
    [ "$(tbl_c "$T/board.c")" != "$TBL_SH" ]; chk "D negative control: a board.c without the 400's row is told apart"
    sed 's/^\([[:space:]]*{ "raspberrypi,3-model-b",[[:space:]]*\)BOARD_RPI3/\1BOARD_RW20/' "$BOARD_C" > "$T/board.pi3rw.c"
    differs "$BOARD_C" "$T/board.pi3rw.c" "board.c with a Pi 3 row on the rw20"
    [ "$(tbl_c "$T/board.pi3rw.c")" != "$TBL_SH" ]; chk "D negative control: a Pi 3 row mapped to the rw20 is told apart"
    sed 's/^\([[:space:]]*{ "raspberrypi,400",[[:space:]]*\)BOARD_RPI4/\1BOARD_RPI3/' "$BOARD_C" > "$T/board.400pi3.c"
    differs "$BOARD_C" "$T/board.400pi3.c" "board.c with the 400 as a Pi 3"
    [ "$(tbl_c "$T/board.400pi3.c")" != "$TBL_SH" ]; chk "D negative control: only the four Pi 3 rows may say rpi3 where the shell says rpi4"
else
    skip "D the C table (no $BOARD_C)"
fi
MCI="$REPO_DIR/rootfs/make-card-image.sh"
KB="$REPO_DIR/kernel/rpi4/build-image.sh"
# mci_dtbs FILE BOARD: the shared card's DTB list for BOARD (rpi4 is the PI_DTBS line, rpi3 the PI_DTBS3 line).
mci_dtbs() {
    if [ "$2" = rpi3 ]; then sed -n 's/^PI_DTBS3="\(.*\)"$/\1/p' "$1"
    else sed -n 's/^PI_DTBS="\(.*\)"$/\1/p' "$1"; fi
}
# kb_dtbs FILE BOARD: the DTBs build-image.sh builds for BOARD (the DTBS= line under its case label), as .dtb names.
kb_dtbs() {
    awk -v b="$2)" '$1 == b { on = 1; next } on && /^[[:space:]]*DTBS="/ { sub(/^[^"]*"/, ""); sub(/".*$/, ""); print; exit }' "$1" \
        | sed 's/\([^ ]\+\)/\1.dtb/g'
}
for b in rpi4 rpi3; do
    M=$(mci_dtbs "$MCI" $b); K=$(kb_dtbs "$KB" $b)
    [ -n "$M" ] && [ "$M" = "$K" ]; chk "D the $b card's PI_DTBS are the DTBs kernel/rpi4/build-image.sh --board $b builds"
done
[ "$(mci_dtbs "$MCI" rpi4)" != "$(mci_dtbs "$MCI" rpi3)" ]; chk "D the two boards' DTB lists differ (a single shared list would pass the loop above)"
sed '/^PI_DTBS3=/s/ bcm2837-rpi-3-a-plus.dtb//' "$MCI" > "$T/mci.dtb"
differs "$MCI" "$T/mci.dtb" "card builder without a Pi 3 DTB"
[ "$(mci_dtbs "$T/mci.dtb" rpi3)" != "$(kb_dtbs "$KB" rpi3)" ]; chk "D negative control: a card DTB list missing a Pi 3 DTB is told apart"
sed '/^        DTBS="bcm2711/s/ bcm2711-rpi-cm4//' "$KB" > "$T/kb.dtb"
differs "$KB" "$T/kb.dtb" "build-image.sh without the cm4 DTB"
[ "$(kb_dtbs "$T/kb.dtb" rpi4)" != "$(mci_dtbs "$MCI" rpi4)" ]; chk "D negative control: a build-image.sh DTB list missing a Pi 4 DTB is told apart"

# ═══════════════════════════════════════════════════════════════════════════
echo ""
echo "E. the Pi boot pack"
# ═══════════════════════════════════════════════════════════════════════════
ARCA_INITTAB="$REPO_DIR/rootfs/board/arca/overlay/etc/inittab"
PI_INITTAB="$PI_DIR/overlay/etc/inittab"
CMDLINE="$PI_DIR/boot/cmdline.txt"
CONFIG="$PI_DIR/boot/config.txt"
FWLIST="$PI_DIR/firmware.list"
README="$PI_DIR/README.md"
RULES="$REPO_DIR/device-files/provision-rules.conf"

# inittab_ok ARCA PI: the Pi's inittab is the image's without its ttyO1 getty (the mini UART is off: a console or getty on it blocks shutdown, the Pi has no ttyO1) and with the ctrlaltdel line
# on arca-ctrlaltdel (Ctrl+Alt+Del ends a Wine session on the Pi, else reboots), comments aside.
# Only those two changes are expected; any other difference fails the diff.
inittab_ok() {
    diff <(grep -v -e '^#' -e '^$' "$1" | grep -v '^ttyO1::respawn:' | sed -e 's|^::ctrlaltdel:/sbin/reboot$|::ctrlaltdel:/usr/sbin/arca-ctrlaltdel|') <(grep -v -e '^#' -e '^$' "$2") > /dev/null \
        && ! grep -q '^tty[A-Za-z0-9]*::respawn:' "$2" && ! grep -q ttyO1 "$2"
}
inittab_ok "$ARCA_INITTAB" "$PI_INITTAB"; chk "E the Pi inittab is the image's without the serial getty"
{ cat "$PI_INITTAB"; echo '::sysinit:/bin/true'; } > "$T/inittab.extra"
! inittab_ok "$ARCA_INITTAB" "$T/inittab.extra"; chk "E negative control: an inittab with an extra line"
{ cat "$PI_INITTAB"; echo 'ttyS0::respawn:/sbin/getty -L 115200 ttyS0 vt102'; } > "$T/inittab.getty"
differs "$PI_INITTAB" "$T/inittab.getty" "inittab with a getty on ttyS0"
! inittab_ok "$ARCA_INITTAB" "$T/inittab.getty"; chk "E negative control: an inittab with a getty on ttyS0"

# one_line FILE: exactly one line, newline-terminated.
one_line() { [ "$(wc -l < "$1")" -eq 1 ] && [ "$(tail -c 1 "$1" | od -An -tx1 | tr -d ' \n')" = 0a ]; }
one_line "$CMDLINE"; chk "E cmdline.txt is one line"
{ cat "$CMDLINE"; echo quiet; } > "$T/cmdline.two"
! one_line "$T/cmdline.two"; chk "E negative control: a two-line cmdline.txt"
printf '%s' "$(cat "$CMDLINE")" > "$T/cmdline.nonl"
! one_line "$T/cmdline.nonl"; chk "E negative control: a cmdline.txt with no newline"

ROOT_PART=$(bash -c '. "$1/lib/arca-identify.sh" && for r in $ARCA_PART_ROLES; do [ "${r#*:}" = root ] && echo "${r%%:*}"; done' sh "$REPO_DIR")
# root_ok FILE: one root= token, naming the ARCA_PART_ROLES root.
root_ok() { [ -n "$ROOT_PART" ] && [ "$(tr ' ' '\n' < "$1" | grep '^root=')" = "root=/dev/mmcblk0p$ROOT_PART" ]; }
root_ok "$CMDLINE"; chk "E cmdline.txt boots root=/dev/mmcblk0p$ROOT_PART, the root role of ARCA_PART_ROLES"
sed 's|root=/dev/mmcblk0p[0-9]*|root=/dev/mmcblk0p2|' "$CMDLINE" > "$T/cmdline.p2"
differs "$CMDLINE" "$T/cmdline.p2" "cmdline on p2"
! root_ok "$T/cmdline.p2"; chk "E negative control: a cmdline.txt booting p2"
sed 's|root=[^ ]* ||' "$CMDLINE" > "$T/cmdline.noroot"
differs "$CMDLINE" "$T/cmdline.noroot" "cmdline without root="
! root_ok "$T/cmdline.noroot"; chk "E negative control: a cmdline.txt with no root="

# no_serial_console FILE: no console= on a ttyS, the disabled mini UART. A kernel console that never drains
# blocks the shutdown entries' own echo to /dev/console, so poweroff hangs forever (measured on a Pi 400 and a Pi 3).
no_serial_console() { ! tr ' ' '\n' < "$1" | grep -q '^console=ttyS'; }
no_serial_console "$CMDLINE"; chk "E cmdline.txt has no console= on ttyS0 (the mini UART never drains)"
no_serial_console "$PI_DIR/boot/cmdline-pi3.txt"; chk "E cmdline-pi3.txt has no console= on ttyS0"
sed 's/^/console=ttyS0,115200 /' "$CMDLINE" > "$T/cmdline.s0"
differs "$CMDLINE" "$T/cmdline.s0" "cmdline with console=ttyS0"
! no_serial_console "$T/cmdline.s0"; chk "E negative control: a cmdline.txt with console=ttyS0"

# console_level FILE: the console loglevel the command line sets (quiet = 4, loglevel=N). The shared Pi card's one
# cmdline.txt leaves it alone; the Pi 3 has cmdline-pi3.txt (`quiet loglevel=3`, [pi3] cmdline=): a 3 B Bluetooth UART overruns on console output.
console_level() { tr ' ' '\n' < "$1" | sed -n 's/^quiet$/4/p; s/^loglevel=\([0-9]*\)$/\1/p' | tail -n 1; }
[ -z "$(console_level "$CMDLINE")" ]; chk "E the shared cmdline.txt leaves the console level alone"
sed 's/$/ loglevel=3/' "$CMDLINE" > "$T/cmdline.lvl"
[ -n "$(console_level "$T/cmdline.lvl")" ]; chk "E negative control: a cmdline.txt with loglevel=3 is seen"
CMDLINE3="$PI_DIR/boot/cmdline-pi3.txt"
one_line "$CMDLINE3"; chk "E cmdline-pi3.txt is one line"
[ "$(console_level "$CMDLINE3")" = 3 ]; chk "E cmdline-pi3.txt sets the console level 3 (quiet loglevel=3)"
root_ok "$CMDLINE3"; chk "E cmdline-pi3.txt boots the same root as cmdline.txt"
[ "$(sed 's/ video=HDMI-A-1:e$//' "$CMDLINE") quiet loglevel=3" = "$(cat "$CMDLINE3")" ]; chk "E cmdline-pi3.txt is cmdline.txt without video= plus quiet loglevel=3"

# has_video FILE: the first HDMI connector is forced on (the vc4 KMS display of the Pi 4 family, config.txt [pi4]); the Pi 3's firmware framebuffer has no connector.
has_video() { tr ' ' '\n' < "$1" | grep -qx 'video=HDMI-A-1:e'; }
has_video "$CMDLINE"; chk "E cmdline.txt forces the first HDMI connector on (video=HDMI-A-1:e)"
! has_video "$CMDLINE3"; chk "E cmdline-pi3.txt has no video= (the Pi 3 has the firmware framebuffer)"
sed 's/ video=HDMI-A-1:e//' "$CMDLINE" > "$T/cmdline.novideo"
differs "$CMDLINE" "$T/cmdline.novideo" "cmdline without video="
! has_video "$T/cmdline.novideo"; chk "E negative control: a cmdline.txt without video=HDMI-A-1:e"

# config_ok FILE: 32-bit, each model's own kernel under its [pi3]/[pi4] filter (the file's order), the UART the console is on.
config_ok() {
    local l
    for l in arm_64bit=0 enable_uart=1; do
        grep -qx "$l" "$1" || return 1
    done
    [ "$(grep -v '^#' "$1" | grep -vx -e 'dtoverlay=vc4-kms-v3d' -e 'arm_boost=1' | sed -n '/^\[pi3\]$/,/^\[all\]$/p' | tr '\n' ' ')" = "[pi3] cmdline=cmdline-pi3.txt kernel=kernel7.img [pi4] kernel=kernel7l.img [all] " ] || return 1
    # the KMS display overlay (the V3D 4.2 of the Pi 4 family) is in [pi4] and in no other section, and it is the only display overlay
    [ "$(grep -v '^#' "$1" | awk '/^\[/{s=$0} /^dtoverlay=(vc4-|v3d)/{print s " " $0}')" = "[pi4] dtoverlay=vc4-kms-v3d" ] || return 1
    # and below every dtparam: the firmware gives a dtparam that follows a dtoverlay line to that overlay (dtparam=audio=on, the headphone jack)
    [ "$(grep -v '^#' "$1" | awk '/^dtparam=/{p=NR} $0=="dtoverlay=vc4-kms-v3d"{k=NR} END{print (p > 0 && k > p)}')" = 1 ] || return 1
    # the 1.8 GHz clock is a Pi 4 family setting: once, in [pi4]
    [ "$(grep -v '^#' "$1" | awk '/^\[/{s=$0} $0=="arm_boost=1"{print s}')" = "[pi4]" ] || return 1
    # the ramoops overlay (the crash record in RAM, kernel/rpi4/arca.config pstore) is for both Pis: once, in [all]
    [ "$(grep -v '^#' "$1" | awk '/^\[/{s=$0} $0=="dtoverlay=ramoops"{print s}')" = "[all]" ]
}
config_ok "$CONFIG"; chk "E config.txt says arm_64bit=0, cmdline-pi3.txt and kernel7.img for [pi3], kernel7l.img and arm_boost=1 for [pi4], enable_uart=1"
sed 's/^kernel=kernel7l\.img$/kernel=kernel7.img/' "$CONFIG" > "$T/config.k"
differs "$CONFIG" "$T/config.k" "config with the Pi 4 on the Pi 3 kernel"
! config_ok "$T/config.k"; chk "E negative control: a config.txt giving the Pi 4 the Pi 3 kernel"
grep -v '^enable_uart=' "$CONFIG" > "$T/config.nouart"
differs "$CONFIG" "$T/config.nouart" "config without the UART"
! config_ok "$T/config.nouart"; chk "E negative control: a config.txt without enable_uart=1"
sed 's/^arm_64bit=0$/arm_64bit=1/' "$CONFIG" > "$T/config.64"
differs "$CONFIG" "$T/config.64" "config 64-bit"
! config_ok "$T/config.64"; chk "E negative control: a 64-bit config.txt"
grep -vx 'dtoverlay=ramoops' "$CONFIG" > "$T/config.noram"
differs "$CONFIG" "$T/config.noram" "config without the ramoops overlay"
! config_ok "$T/config.noram"; chk "E negative control: a config.txt without dtoverlay=ramoops"
grep -vx 'arm_boost=1' "$CONFIG" > "$T/config.noboost"
differs "$CONFIG" "$T/config.noboost" "config without arm_boost"
! config_ok "$T/config.noboost"; chk "E negative control: a config.txt without arm_boost=1"
grep -vx 'arm_boost=1' "$CONFIG" | sed 's/^disable_overscan=1$/&\narm_boost=1/' > "$T/config.boostall"
differs "$CONFIG" "$T/config.boostall" "config with arm_boost in [all]"
! config_ok "$T/config.boostall"; chk "E negative control: a config.txt with arm_boost=1 in [all] instead of [pi4]"
grep -vx 'dtoverlay=vc4-kms-v3d' "$CONFIG" | sed 's/^disable_overscan=1$/&\ndtoverlay=vc4-kms-v3d/' > "$T/config.kmsall"
differs "$CONFIG" "$T/config.kmsall" "config with the KMS overlay in [all]"
! config_ok "$T/config.kmsall"; chk "E negative control: a config.txt with dtoverlay=vc4-kms-v3d in [all] instead of [pi4]"
grep -vx 'dtoverlay=vc4-kms-v3d' "$CONFIG" | sed 's/^kernel=kernel7l\.img$/&\ndtoverlay=vc4-kms-v3d/' > "$T/config.kmsfirst"
differs "$CONFIG" "$T/config.kmsfirst" "config with the KMS overlay above the dtparams"
! config_ok "$T/config.kmsfirst"; chk "E negative control: a config.txt with dtoverlay=vc4-kms-v3d above dtparam=audio=on"
sed 's/^dtoverlay=vc4-kms-v3d$/dtoverlay=v3d-only/' "$CONFIG" > "$T/config.v3donly"
differs "$CONFIG" "$T/config.v3donly" "config with the render-node overlay"
! config_ok "$T/config.v3donly"; chk "E negative control: a config.txt on dtoverlay=v3d-only (the firmware framebuffer)"
sed 's/^dtoverlay=vc4-kms-v3d$/&\ndtoverlay=v3d-only/' "$CONFIG" > "$T/config.both"
differs "$CONFIG" "$T/config.both" "config with both display overlays"
! config_ok "$T/config.both"; chk "E negative control: a config.txt with both display overlays"

# fw_ok LIST: well-formed and pinned, carries both Pis' p1 boot files (Pi 4: start4/fixup4; Pi 3: bootcode/start/fixup), a licence document per source commit.
# Prints the first defect.
RE_P1='^p1:[A-Za-z0-9._-]+$'
RE_P3='^p3:/[A-Za-z0-9._/,-]+$'
RE_SHA='^[0-9a-f]{64}$'
RE_URL='^https://raw\.githubusercontent\.com/([^/]+/[^/]+/[0-9a-f]{40})/'
fw_ok() {
    local dest sha url extra src seen="" srcs="" docs="" s need="p1:start4.elf p1:fixup4.dat p1:bootcode.bin p1:start.elf p1:fixup.dat"
    while read -r dest sha url extra; do
        case "$dest" in ''|'#'*) continue ;; esac
        if [ -z "$url" ] || [ -n "$extra" ]; then
            echo "$dest: not three fields"; return 1
        fi
        if ! [[ "$dest" =~ $RE_P1 || "$dest" =~ $RE_P3 ]]; then
            echo "$dest: neither p1:<name> nor p3:/<path>"; return 1
        fi
        case "/${dest#p?:}/" in */../*|*/./*) echo "$dest: a . or .. component"; return 1 ;; esac
        [[ "$sha" =~ $RE_SHA ]] || { echo "$dest: the sha256 is not 64 hex digits"; return 1; }
        [[ "$url" =~ $RE_URL ]] || { echo "$dest: the url is not pinned to a commit"; return 1; }
        src="${BASH_REMATCH[1]}"
        case " $seen " in *" $dest "*) echo "$dest: listed twice"; return 1 ;; esac
        seen="$seen $dest"
        case " $srcs " in *" $src "*) ;; *) srcs="$srcs $src" ;; esac
        case "$dest" in p3:/usr/share/doc/arca-licenses/firmware/*) docs="$docs $src" ;; esac
    done < "$1"
    for s in $need; do
        case " $seen " in *" $s "*) ;; *) echo "no $s"; return 1 ;; esac
    done
    for s in $srcs; do
        case " $docs " in *" $s "*) ;; *) echo "$s: no licence document"; return 1 ;; esac
    done
}
WHY=$(fw_ok "$FWLIST"); chk "E the shared Pi firmware.list is well-formed, pinned, and has a licence document per commit${WHY:+ ($WHY)}"
# fw_bad LABEL EXPECT: the fixture $T/fw.list must fail fw_ok with EXPECT in its reason.
fw_bad() {
    differs "$FWLIST" "$T/fw.list" "$1"
    ! WHY=$(fw_ok "$T/fw.list") && [[ "$WHY" == *"$2"* ]]; chk "E negative control: firmware.list $1 ($WHY)"
}
sed -E '0,/^p1:start4\.elf /s/ ([0-9a-f]{63})[0-9a-f] / \1 /' "$FWLIST" > "$T/fw.list"; fw_bad "with a 63-digit pin" "64 hex"
sed -E '/BCM4345C0/s#(githubusercontent\.com/[^/]+/[^/]+)/[0-9a-f]{40}/#\1/master/#' "$FWLIST" > "$T/fw.list"; fw_bad "with a url on a branch" "pinned"
{ cat "$FWLIST"; grep -m1 '^p3:' "$FWLIST"; } > "$T/fw.list"; fw_bad "with a destination twice" "listed twice"
grep -v '^p1:fixup4\.dat ' "$FWLIST" > "$T/fw.list"; fw_bad "without fixup4.dat" "no p1:fixup4.dat"
grep -v 'bluez-firmware\.copyright' "$FWLIST" > "$T/fw.list"; fw_bad "without the bluez-firmware licence" "no licence document"
sed 's|^p3:/lib/firmware/brcm/BCM4345C0\.hcd |p3:/lib/../BCM4345C0.hcd |' "$FWLIST" > "$T/fw.list"; fw_bad "with a .. destination" "component"
sed 's|^p1:start4\.elf |p1:boot/start4.elf |' "$FWLIST" > "$T/fw.list"; fw_bad "with a p1 path" "neither"
grep -v '^p1:bootcode\.bin ' "$FWLIST" > "$T/fw.list"; fw_bad "without bootcode.bin (the Pi 3 half)" "no p1:bootcode.bin"
grep -v '^p1:start\.elf ' "$FWLIST" > "$T/fw.list"; fw_bad "without start.elf (the Pi 3 half)" "no p1:start.elf"
grep -v '^p1:fixup\.dat ' "$FWLIST" > "$T/fw.list"; fw_bad "without fixup.dat (the Pi 3 half)" "no p1:fixup.dat"
grep -v '^p1:start4\.elf ' "$FWLIST" > "$T/fw.list"; fw_bad "without start4.elf (the Pi 4 half)" "no p1:start4.elf"
grep -v 'firmware-nonfree\.copyright' "$FWLIST" > "$T/fw.list"; fw_bad "without the firmware-nonfree licence" "no licence document"

# readme_ok LIST README: the README names every destination (a p1 name, a p3 path).
readme_ok() {
    local dest
    while read -r dest _; do
        case "$dest" in ''|'#'*) continue ;; esac
        grep -qF "${dest#p?:}" "$2" || { echo "$dest"; return 1; }
    done < "$1"
}
WHY=$(readme_ok "$FWLIST" "$README"); chk "E rootfs/board/rpi4/README.md names every firmware destination${WHY:+ (not $WHY)}"
{ cat "$FWLIST"; echo "p3:/lib/firmware/brcm/brcmfmac-absent.bin $(printf '%064d' 0) https://example.invalid/x"; } > "$T/fw.list"
! readme_ok "$T/fw.list" "$README" > /dev/null; chk "E negative control: a destination the README does not name"

# records RULES / overlay DIR: the "<target> <source>" pairs of the rpi4 install records and of the overlay.
# arca-ctrlaltdel is the one record whose source is the generic overlay (every card image carries it);
# it is left out of the set and checked on its own below.
records() { awk -F'\t' '$1 == "install" && $2 == "rpi4" && $4 != "/usr/sbin/arca-ctrlaltdel" { print $4 " " $5 }' "$1" | LC_ALL=C sort; }
overlay() {
    (cd "$1" && find . -type f | sed 's|^\./||') | while IFS= read -r f; do
        echo "/$f rootfs/board/rpi4/overlay/$f"
    done | LC_ALL=C sort
}
REC=$(records "$RULES")
[ -n "$REC" ] && [ "$REC" = "$(overlay "$PI_DIR/overlay")" ]; chk "E the rpi4 provision records and the Pi overlay's files are one set"
awk -F'\t' '$1 == "install" && $2 == "rpi4" && $4 == "/usr/sbin/arca-ctrlaltdel" && $5 == "rootfs/board/arca/overlay/usr/sbin/arca-ctrlaltdel" { n++ } END { exit n != 1 }' "$RULES" \
    && [ -f "$REPO_DIR/rootfs/board/arca/overlay/usr/sbin/arca-ctrlaltdel" ]; chk "E the arca-ctrlaltdel record names its file in the generic overlay"
cp -r "$PI_DIR/overlay" "$T/overlay"
echo x > "$T/overlay/etc/extra"
[ "$REC" != "$(overlay "$T/overlay")" ]; chk "E negative control: an overlay file with no record"
grep -vP '^install\trpi4\t' "$RULES" > "$T/rules"
differs "$RULES" "$T/rules" "rules without the rpi4 records"
[ "$(records "$T/rules")" != "$(overlay "$PI_DIR/overlay")" ]; chk "E negative control: an overlay file whose record is gone"

# Optional cases (the built DTBs, the default list, the C table) are not in the floor:
# 29 per shell in A, 12 per shell in B, 22 in C, 8 in D, 28 in E.
TOTAL=$((PASS + FAIL))
MIN_CASES=140
echo ""
echo "  $PASS passed, $FAIL failed, $SKIP skipped"
if [ "$TOTAL" -lt "$MIN_CASES" ]; then
    echo -e "  ${RED}HARNESS ERROR${NC}: only $TOTAL cases ran, expected at least $MIN_CASES."
    exit 2
fi
[ "$FAIL" -eq 0 ] || exit 1
echo -e "  ${GREEN}all good${NC}"
