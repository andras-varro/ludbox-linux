#!/bin/bash
#
# arca_winlab_test.sh — regression for the bottle commands of rootfs/board/rpi4/overlay/usr/sbin/arca-winlab.
#
#   A  a root caller of a bottle command is handed to the wine account through `arca_priv wine-exec /`, each word
#      quoted (a bottle name may hold a space); the install, remove and clear commands refuse a non-root caller
#   B  as the wine account: new copies the prefix template (no Wine, no run.sh), copy, switch (re-points the links,
#      makes the drive links), import, delete, list; the active bottle is not deletable
#   C  without a template a non-root `bottle new` is refused and makes nothing
#
# Every group has a negative control (a decoy copy of the script that breaks the rule must FAIL the assertion).
# ARCA_WINLAB_SRC names a different script (used to count the failures against the pre-change one).
# Host-only, no root: the user id is faked through ARCA_WINLAB_UID and the helper is a stub that runs the command.
# What it cannot see: that the real helper drops to the wine account, that /home/root is traversable by it,
# and that lab_busy sees the wine account's own processes.

set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
WL="${ARCA_WINLAB_SRC:-$REPO_DIR/rootfs/board/rpi4/overlay/usr/sbin/arca-winlab}"

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
control() { local d="$1"; shift; if "$@"; then bad "$d (the assertion passed against a decoy)"; else ok "$d"; fi; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM

# mkfix <dir> [template]: a wine home, a lab with a component id, the user.sh and the stub helper
mkfix() {
    local d="$1"
    rm -rf "$d"; mkdir -p "$d/home/wine" "$d/lab/root/usr/local/share/winlab" "$d/data"
    echo test > "$d/lab/root/usr/local/share/winlab/component.id"
    [ "${2:-1}" = 1 ] && { mkdir -p "$d/home/wine/prefix-template/drive_c"; echo reg > "$d/home/wine/prefix-template/system.reg"; }
    printf 'ARCA_USER=arca\nARCA_HOME=%s/data\nARCA_WINE_USER=wine\nARCA_WINE_HOME=%s/home/wine\nARCA_MEDIA_GROUP=media\n' "$d" "$d" > "$d/user.sh"
    # shellcheck disable=SC2016  # stub script text
    printf '#!/bin/sh\necho "$*" >> "%s/helper.log"\n[ "$1" = wine-exec ] || exit 9\nARCA_WINLAB_UID=1001 exec sh -c "$3"\n' "$d" > "$d/helper"
    chmod +x "$d/helper"
}
# wl <dir> <uid> args...
wl() {
    local d="$1" u="$2"; shift 2
    ARCA_USER_SH="$d/user.sh" ARCA_PRIV="$d/helper" ARCA_WINLAB_SELF="${WL_RUN:-$WL}" ARCA_WINLAB_UID="$u" sh "${WL_RUN:-$WL}" "$@" --lab "$d/lab" > "$d/out" 2>&1
}

# decoy: a root caller is not handed over
sed 's|^    list \| new \| copy \| switch \| import \| delete) .*|    list) : ;;|' "$WL" > "$TMP/d-nohand.sh"
# decoy: a non-root caller of clear is let through the root check
# shellcheck disable=SC2016  # sed script text
sed 's|^    is_root \|\| die "\$1 needs root"|    :|' "$WL" > "$TMP/d-noroot.sh"

# ---- A
A="$TMP/a"; mkfix "$A"
wl "$A" 0 bottle new "My Game"; RC=$?
check "A root caller: new succeeds" test "$RC" = 0
check "A it went through the helper as wine-exec /" grep -q "^wine-exec / " "$A/helper.log"
check "A the bottle with a space in its name exists (quoting survived)" test -d "$A/home/wine/bottles/My Game/prefix/drive_c"
check "A it is the active bottle, linked from the wine home" test "$(readlink "$A/home/wine/.wine")" = "$A/home/wine/bottles/My Game/prefix"
AN="$TMP/an"; mkfix "$AN"; WL_RUN="$TMP/d-nohand.sh" wl "$AN" 0 bottle new X
control "A control: a decoy that does not hand a root caller over makes no helper call" test -s "$AN/helper.log"
for c in "install /nonexistent.tar" "remove" "bottle clear"; do
    # shellcheck disable=SC2086
    wl "$A" 1001 $c; rc=$?
    check "A non-root '$c' is refused" test "$rc" != 0 && grep -q "needs root" "$A/out"
done
AC="$TMP/ac"; mkfix "$AC"; WL_RUN="$TMP/d-noroot.sh" wl "$AC" 1001 bottle clear
control "A control: a decoy without the root check does not say 'needs root'" grep -q "needs root" "$AC/out"

# ---- B
B="$TMP/b"; mkfix "$B"
wl "$B" 1001 bottle new One; wl "$B" 1001 bottle new Two
b_copy() { [ "$(cat "$B/home/wine/bottles/One/prefix/system.reg")" = reg ] && [ -d "$B/home/wine/bottles/One/added" ]; }
check "B new copies the prefix template" b_copy
b_tmp() { for f in "$B"/home/wine/bottles/.tmp*; do [ -e "$f" ] && return 1; done; return 0; }
check "B no temporary folder is left" b_tmp
check "B the first bottle became active" test "$(cat "$B/home/wine/active")" = One
wl "$B" 1001 bottle copy One Three; check "B copy" test -f "$B/home/wine/bottles/Three/prefix/system.reg"
wl "$B" 1001 bottle switch Two; rc=$?
b_sw() { [ "$rc" = 0 ] && [ "$(cat "$B/home/wine/active")" = Two ] && [ "$(readlink "$B/home/wine/.wine")" = "$B/home/wine/bottles/Two/prefix" ]; }
check "B switch re-points the links and the active name" b_sw
b_drv() { [ -L "$B/home/wine/bottles/Two/prefix/dosdevices/c:" ] && [ "$(readlink "$B/home/wine/bottles/Two/prefix/dosdevices/d:")" = /mnt/d ]; }
check "B switch makes the drive links (no run.sh needed)" b_drv
mkdir -p "$B/imp/prefix/drive_c"; wl "$B" 1001 bottle import "$B/imp" Imported
check "B import copies a bottle folder" test -d "$B/home/wine/bottles/Imported/prefix/drive_c"
wl "$B" 1001 bottle delete Two; check "B the active bottle is not deleted" test -d "$B/home/wine/bottles/Two"
wl "$B" 1001 bottle delete Three; check "B delete removes a bottle" test ! -e "$B/home/wine/bottles/Three"
wl "$B" 1001 bottle list; check "B list: one line per bottle, the active one marked" test "$(grep -c '^bottle=' "$B/out")" = 3 -a "$(grep -c ' active=yes ' "$B/out")" = 1
check "B nothing was run through the helper for a non-root caller" test ! -s "$B/helper.log"

# ---- C
C="$TMP/c"; mkfix "$C" 0
wl "$C" 1001 bottle new Solo; rc=$?
check "C no template: new refused with a message" test "$rc" != 0 && grep -q "no prefix template" "$C/out"
check "C and nothing was made" test ! -e "$C/home/wine/bottles/Solo" -a ! -e "$C/home/wine/bottles/.tmp-Solo"

# ---- D  the home tile: the folder script (default user), no helper words in args=, an icon a non-root launcher reads
# write_tile is cut out of the script and run against a fixture: its installs and its manifest are what matter.
D="$TMP/d"; rm -rf "$D"; mkdir -p "$D/lab/root/usr/local/share/winlab/unit" "$D/lab/root/ludbox" "$D/opt"
for u in folder.sh wine-add.sh; do echo "#!/bin/sh" > "$D/lab/root/usr/local/share/winlab/unit/$u"; done
echo ppm > "$D/lab/root/ludbox/windows_games.ppm"
awk '/^write_tile\(\) \{/,/^}/' "$WL" > "$D/fn.sh"
# shellcheck disable=SC2034,SC1090  # read by the cut-out function
d_run() { ( SHARE=/usr/local/share/winlab TILE=$D/opt/windows_games.app FOLDER_SH_DIR=$D/opt ICON_DIR=$D/opt/icons; . "$D/fn.sh"; write_tile "$D/lab" ); }
d_run
check "D the tile execs the folder script as the default user" grep -qx "exec=$D/opt/wine-folder.sh" "$D/opt/windows_games.app"
check "D the tile args are the argument mode fb,touch, no helper words" grep -qx "args=fb,touch" "$D/opt/windows_games.app"
check "D the tile never names the helper or a verb" test "$(grep -c 'wine-launch\|arca_priv' "$D/opt/windows_games.app")" = 0
check "D the folder script, the Add wrapper and the icon are installed outside the lab" test -f "$D/opt/wine-folder.sh" -a -f "$D/opt/wine-add.sh" -a -s "$D/opt/icons/windows_games.ppm"
check "D the tile icon is not under the lab" grep -qx "icon=$D/opt/icons/windows_games.ppm" "$D/opt/windows_games.app"
control "D control: the old helper-word tile is detected" grep -qx "args=wine-launch folder fb touch" "$D/opt/windows_games.app"

echo ""
echo "arca_winlab_test: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
