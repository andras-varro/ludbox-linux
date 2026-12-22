#!/bin/bash
#
# win_dev_test.sh - windows_apps/run.sh gives the Wine chroot a /dev of its own: a tmpfs holding only the nodes Wine
# and Xorg open, each bound from the unit's /dev, and never the whole host /dev (raw disks, /dev/mem, mtd, watchdog).
#
#   A  dev_setup on a fixture host /dev full of decoys (mmcblk0, sda, mem, mtd0, watchdog, loop0 ...): the only bind
#      sources are the allowed nodes and directories, no decoy is bound or appears in the chroot's /dev, the
#      chroot's /dev is its own tmpfs, devpts and a shm tmpfs are mounted, and a second call mounts nothing
#   B  a chroot /dev left by the earlier run.sh (the whole host /dev bound) is unmounted and replaced
#   C  a loop device is bound into the chroot on its own (dev_node_bind) and released again (dev_node_unbind)
#   D  run.sh's own text: no bind of the whole /dev (the line that was there is the negative control)
#
# Host-only, no root: mount and umount are stubs that append to a fake /proc/mounts and a log.
# What it cannot see: that Xorg, Wine and VirtualGL really open nothing else (device check, windows_apps/README.md),
# and that umount of a tmpfs with binds below it works on the unit's BusyBox (arca-winlab's unmount_tree does it).
# RUN_SRC names a different run.sh (used to count the failures against the pre-change one).

set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
RS="${RUN_SRC:-$REPO_DIR/windows_apps/run.sh}"

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
control() { local d="$1"; shift; if "$@"; then bad "$d (the assertion passed against a decoy)"; else ok "$d"; fi; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM

for fn in dev_mounted dev_node_bind dev_node_unbind dev_setup; do
    awk -v f="$fn" '$0 ~ "^"f"\\(\\) \\{" {p=1} p {print} p && /^}/ {p=0}' "$RS"
done > "$TMP/devfn.sh"
check "run.sh has the /dev functions" test -s "$TMP/devfn.sh"

# A host /dev: the wanted nodes and every node that must stay out.
H="$TMP/hostdev"
mkdir -p "$H/input" "$H/snd" "$H/dri" "$H/disk/by-uuid"
for n in null zero full random urandom tty console tty0 tty1 fb0 ptmx input/event0 snd/controlC0 dri/card0 \
    mmcblk0 mmcblk0p1 mmcblk0p3 sda sda1 sdb mem kmem port mtd0 mtdblock0 watchdog watchdog0 loop0 loop-control \
    vcio gpiomem hidraw0 kmsg rtc0 uinput; do
    : > "$H/$n"
done
ALLOWED='null zero full random urandom tty ptmx console tty0 tty1 fb0 input snd dri'
DECOYS='mmcblk0 mmcblk0p1 mmcblk0p3 sda sda1 sdb mem kmem port mtd0 mtdblock0 watchdog watchdog0 loop0 loop-control vcio gpiomem hidraw0 kmsg rtc0 uinput disk'

# run_dev <dir> <function and arguments>: a fresh lab root and a stubbed mount world (state kept in <dir>).
mkroot() { rm -rf "$1"; mkdir -p "$1/root/dev" "$1/root/proc"; : > "$1/mounts"; : > "$1/log"; }
runfn() {
    local d="$1"; shift
    (
        # shellcheck disable=SC2034  # R, HOSTDEV, PROC_MOUNTS: read by the functions sourced below
        R="$d/root"
        # shellcheck disable=SC2034
        HOSTDEV="$H"
        # shellcheck disable=SC2034
        PROC_MOUNTS="$d/mounts"
        mount() {
            echo "mount $*" >> "$d/log"
            local last="${*: -1}"
            case "$*" in
            *"-t tmpfs"*) echo "tmpfs $last tmpfs rw 0 0" >> "$d/mounts" ;;
            *"-t devpts"*) echo "devpts $last devpts rw 0 0" >> "$d/mounts" ;;
            *) echo "src $last none rw 0 0" >> "$d/mounts" ;;
            esac
        }
        umount() {
            echo "umount $*" >> "$d/log"
            local t="${*: -1}"
            grep -v " $t " "$d/mounts" > "$d/mounts.new"; mv "$d/mounts.new" "$d/mounts"
        }
        # shellcheck source=/dev/null
        . "$TMP/devfn.sh"
        "$@"
    )
}

# --- A ---
mkroot "$TMP/a"
runfn "$TMP/a" dev_setup
bound=$(sed -n 's/^mount --bind //p' "$TMP/a/log" | awk '{print $1}')
check "A something is bound" test -n "$bound"
badsrc=
for s in $bound; do
    case " $ALLOWED " in *" ${s#"$H"/} "*) ;; *) badsrc="$badsrc $s" ;; esac
done
check "A every bind source is an allowed node or directory (stray:${badsrc:- none})" test -z "$badsrc"
leak=
for n in $DECOYS; do
    [ -e "$TMP/a/root/dev/$n" ] && leak="$leak $n"
    case " $bound " in *" $H/$n "*) leak="$leak bound:$n" ;; esac
done
check "A no raw disk, mem, mtd or watchdog node is in the chroot's /dev (leaked:${leak:- none})" test -z "$leak"
for n in $ALLOWED; do
    check "A $n is bound" grep -q "^mount --bind $H/$n $TMP/a/root/dev/$n\$" "$TMP/a/log"
done
check "A the chroot's /dev is its own tmpfs" grep -q "^tmpfs $TMP/a/root/dev tmpfs" "$TMP/a/mounts"
check "A devpts is mounted on /dev/pts" grep -q "^devpts $TMP/a/root/dev/pts devpts" "$TMP/a/mounts"
check "A /dev/shm is a tmpfs" grep -q "^tmpfs $TMP/a/root/dev/shm tmpfs" "$TMP/a/mounts"
check "A fd and stdio links exist" test "$(readlink "$TMP/a/root/dev/fd")" = /proc/self/fd -a "$(readlink "$TMP/a/root/dev/stdout")" = /proc/self/fd/1
n1=$(wc -l < "$TMP/a/log")
runfn "$TMP/a" dev_setup
check "A a second call mounts nothing" test "$(wc -l < "$TMP/a/log")" = "$n1"
control "A control: the whole host /dev bound would leak the decoys" test -z "$(printf 'mount --bind %s %s\n' "$H" "$TMP/a/root/dev" | awk -v h="$H" '$3 == h {print}')"

# --- B ---
mkroot "$TMP/b"
printf 'devtmpfs %s devtmpfs rw 0 0\ndevpts %s devpts rw 0 0\ntmpfs %s tmpfs rw 0 0\n' "$TMP/b/root/dev" "$TMP/b/root/dev/pts" "$TMP/b/root/dev/shm" > "$TMP/b/mounts"
runfn "$TMP/b" dev_setup
check "B the old whole-/dev bind is unmounted" grep -q "^umount .*$TMP/b/root/dev\$" "$TMP/b/log"
check "B the chroot's /dev is then a tmpfs" grep -q "^tmpfs $TMP/b/root/dev tmpfs" "$TMP/b/mounts"
check "B the old bind is gone" test -z "$(grep '^devtmpfs' "$TMP/b/mounts")"

# --- C ---
mkroot "$TMP/c"
runfn "$TMP/c" dev_setup
runfn "$TMP/c" dev_node_bind "$H/loop0"
check "C a loop node is bound into the chroot" grep -q "^mount --bind $H/loop0 $TMP/c/root/dev/loop0\$" "$TMP/c/log"
runfn "$TMP/c" dev_node_unbind "$H/loop0"
check "C and unbound again" grep -q "^umount $TMP/c/root/dev/loop0\$" "$TMP/c/log"
check "C the node file is gone" test ! -e "$TMP/c/root/dev/loop0"
runfn "$TMP/c" dev_node_bind "$H/sda"
check "C a node that is not a loop device is refused" test -z "$(grep "$H/sda" "$TMP/c/log")"

# --- D ---
grep -v '^[[:space:]]*#' "$RS" > "$TMP/rcode.sh"
# shellcheck disable=SC2016  # patterns, not expansions
check "D run.sh does not bind the whole /dev" test -z "$(grep -E 'mount --bind /dev "?\$R/dev' "$TMP/rcode.sh")"
# shellcheck disable=SC2016
control "D control: the old line is detected" test -z "$(printf 'grep -q " $R/dev " /proc/mounts || mount --bind /dev "$R/dev"\n' | grep -E 'mount --bind /dev "?\$R/dev')"

echo "win_dev_test: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
