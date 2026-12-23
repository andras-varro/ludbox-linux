#!/bin/sh
# winadd.sh - add a program that has no installer to the Wine Cellar folder: copy its folder (or the
# program alone) from a USB stick or anywhere on the unit into the bottle's C: drive, then make its tile
# (winentries add in the lab chroot). A program already on C: is only given its tile. The Control Panel's
# Add program page (control_panel --wine-add) runs it; setup.sh and arca-winlab install it as
# <lab>/winadd.sh. WINLAB names the lab directory (default /home/root/winlab).
#   winadd.sh size [--file-only] <program.exe>
#       prints "need <KB> free <KB> copy yes|no": what a copy takes and what C: has free; copy no when the
#       program is on C: already
#   winadd.sh add [--file-only] <program.exe> [<name>]
#       copies, printing "progress <done KB> <total KB>" about once a second, then "added <name>"
#   winadd.sh ls <dir>
#       lists the folder as the wine account: "d <name>" or "f <name>" a line (the Add program page cannot read C: itself)
# The folder copied is the program's own folder; --file-only copies the program alone into a folder of
# its name, for a single-file program that sits in a folder of other things (a stick's root, a downloads
# folder). The copy is made beside the target under a hidden name and renamed when complete, so an
# interrupted copy never becomes a tile. A target that exists already gets a free name (-2, -3, ...).
LAB="${WINLAB:-/home/root/winlab}"
# The wine account's home: its bottle is its own, so the copy below runs as that account and the tiles it
# makes are its files. The same path is bound into the chroot.
if [ -z "${WINE_HOME:-}" ]; then
    # shellcheck source=/dev/null
    . "${ARCA_USER_SH:-/usr/lib/arca/user.sh}"
    WINE_HOME=$ARCA_WINE_HOME
fi
[ -n "$WINE_HOME" ] || { echo "winadd: no wine home" >&2; exit 1; }
DRIVE_C=$WINE_HOME/.wine/drive_c
ARCA_PRIV=${ARCA_PRIV:-/opt/games/arca_priv}
# Kept free on C: beyond the copy: the bottle's registry and the program's own first writes.
SPARE_KB=20480
# A program copy holds an exclusive flock on WINJOB_LOCK (fd 9) from its start to its end, rename and tile included: run.sh
# and win.sh refuse a session start meanwhile, which would kill it halfway. This process (root) takes it, so the copy's
# children inherit fd 9 and a cancel that kills this script leaves it held until they end. Opened READ-ONLY (flock needs no
# writable descriptor): in a sticky /tmp an O_CREAT or append open of a file the wine account made fails for root
# (fs.protected_regular), and the other way round. A missing file is made mode 666 first so the wine account can open it too.
WINJOB_LOCK=${WINJOB_LOCK:-/tmp/arca-winjob.lock}
job_hold() {
    command -v flock > /dev/null 2>&1 || return 0
    [ -e "$WINJOB_LOCK" ] || (umask 0; : >> "$WINJOB_LOCK") 2> /dev/null || true
    if [ ! -f "$WINJOB_LOCK" ] || [ -L "$WINJOB_LOCK" ] || [ ! -r "$WINJOB_LOCK" ]; then die "cannot open $WINJOB_LOCK"; fi
    exec 9< "$WINJOB_LOCK"
    flock -n 9 || die "another Wine Cellar job (a bottle or a program copy) is running; wait until it ends"
}

die() {
    echo "winadd: $*" >&2
    exit 1
}

usage() {
    echo "usage: winadd.sh size [--file-only] <program.exe> | winadd.sh add [--file-only] <program.exe> [<name>]" >&2
    exit 2
}

# as_wine <command>: a command line as the wine account (the helper drops the privileges first), no chroot.
# Every look at a path the wine account owns (C:, a program on it) goes through here, never through root's own
# test, cd, du or df: the helper checked where the program is before this script started, but the wine account
# can swap a link in that place afterwards, and root must not follow it.
as_wine() {
    "$ARCA_PRIV" wine-exec / "$1"
}

# q <word>: the word quoted for a shell.
q() {
    printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"
}

# real_dir <dir>: the real path of an existing directory (BusyBox has no realpath -m), looked up as the wine account.
real_dir() {
    as_wine "cd -P $(q "$1") 2>/dev/null && pwd"
}

cmd=${1:-}
[ $# -ge 2 ] || usage
shift
file_only=false
if [ "$1" = --file-only ]; then
    file_only=true
    shift
fi
[ $# -ge 1 ] || usage
exe=$1
name=${2:-}
if [ "$cmd" = ls ]; then
    # The entries of a folder of C: (or a stick), read as the wine account: the bottle is private to it, so the Control
    # Panel cannot list it. One "d <name>" or "f <name>" per line; dot-entries are left out.
    as_wine "cd -P $(q "$exe") 2>/dev/null || exit 1; for f in *; do [ -e \"\$f\" ] || continue; if [ -d \"\$f\" ]; then echo \"d \$f\"; else echo \"f \$f\"; fi; done" ||
        die "cannot read $exe"
    exit 0
fi
case $cmd in
size | add) ;;
*) usage ;;
esac
case $exe in
*.[eE][xX][eE]) ;;
*) die "$exe is not a .exe" ;;
esac
as_wine "[ -f $(q "$exe") ]" || die "no program $exe"
dc=$(real_dir "$DRIVE_C") || die "no C: drive at $DRIVE_C"
src_dir=$(real_dir "$(dirname "$exe")") || die "cannot read the folder of $exe"
base=$(basename "$exe")
[ -n "$name" ] || name=$(printf '%s' "$base" | sed 's/\.[eE][xX][eE]$//')

# On C: already.
on_c=false
case $src_dir/ in
"$dc"/*) on_c=true ;;
esac

if $file_only; then
    need=$(as_wine "du -sk $(q "$exe")" | cut -f1)
else
    need=$(as_wine "du -sk $(q "$src_dir")" | cut -f1)
fi
free=$(as_wine "df -kP $(q "$dc")" | awk 'NR == 2 { print $4 }')

if [ "$cmd" = size ]; then
    if $on_c; then
        echo "need 0 free $free copy no"
    else
        echo "need $need free $free copy yes"
    fi
    exit 0
fi

if $on_c; then
    target=$src_dir/$base
else
    [ "$free" -ge $((need + SPARE_KB)) ] ||
        die "not enough space on C: ($((need / 1024)) MB needed, $((free / 1024)) MB free)"
    if $file_only; then
        stem=$(printf '%s' "$base" | sed 's/\.[eE][xX][eE]$//')
    else
        stem=$(basename "$src_dir")
    fi
    case $stem in
    "" | / | . | ..) stem=$(printf '%s' "$base" | sed 's/\.[eE][xX][eE]$//') ;;
    esac
    dest=$dc/$stem
    n=2
    while as_wine "[ -e $(q "$dest") ]"; do
        dest=$dc/$stem-$n
        n=$((n + 1))
    done
    job_hold
    tmp=$dc/.arca-add-$$
    as_wine "rm -rf $(q "$tmp")"
    if $file_only; then
        as_wine "mkdir -p $(q "$tmp")" || die "cannot write to C:"
        as_wine "cp $(q "$exe") $(q "$tmp/")" &
    else
        as_wine "cp -R $(q "$src_dir") $(q "$tmp")" &
    fi
    cpid=$!
    trap 'kill $cpid 2>/dev/null; as_wine "rm -rf $(q "$tmp")"; exit 130' INT TERM HUP
    while kill -0 "$cpid" 2>/dev/null; do
        echo "progress $(as_wine "du -sk $(q "$tmp") 2>/dev/null" | cut -f1) $need"
        sleep 1
    done
    wait "$cpid"
    cst=$?
    if [ "$cst" -ne 0 ]; then
        as_wine "rm -rf $(q "$tmp")"
        die "the copy failed (is the stick still in?)"
    fi
    trap - INT TERM HUP
    echo "progress $need $need"
    as_wine "mv $(q "$tmp") $(q "$dest")" || {
        as_wine "rm -rf $(q "$tmp")"
        die "cannot rename the copy to $dest"
    }
    target=$dest/$base
fi

rel=${target#"$dc"/}
"$LAB/run.sh" "winentries add $(q "$WINE_HOME/.wine/drive_c/$rel") $(q "$name")" >&2 9<&- ||
    die "winentries could not add $rel"
echo "added $name"
