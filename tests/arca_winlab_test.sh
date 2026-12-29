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
export WINJOB_LOCK="$TMP/job.lock"   # the jobs below take their lock here, never the unit path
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
check "A it went through the helper as wine-exec /" grep -q "^wine-exec / .* bottle 'new'" "$A/helper.log"
check "A the bottle with a space in its name exists (quoting survived)" test -d "$A/home/wine/bottles/My Game/prefix/drive_c"
check "A it is the active bottle, linked from the wine home" test "$(readlink "$A/home/wine/.wine")" = "$A/home/wine/bottles/My Game/prefix"
AN="$TMP/an"; mkfix "$AN"; WL_RUN="$TMP/d-nohand.sh" wl "$AN" 0 bottle new X
control "A control: a decoy that does not hand a root caller over makes no bottle helper call" grep -q "wine-exec / .* bottle 'new'" "$AN/helper.log"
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


# ---- E  a root caller never touches the wine home itself: every file operation there runs as wine
# (the stub helper logs each wine-exec; "wfs" is the script's internal as-wine entry). The functions are cut out of
# the script (everything above the dispatch) and run as the faked root. chown is a logging shim: root may not chown
# anything below the wine home, recursively or not, because wine can plant a hard link or a symlink there.
# What the stub cannot see: that the real helper drops the uid (a planted link is followed by the stub too), so these
# assert the routing, which is the property the fix adds.
# shellcheck disable=SC2016  # script text, not expanded here
sed '/^\[ \$# -ge 1 \] || die "usage: arca-winlab install/,$d' "$WL" > "$TMP/lib.sh"
mkdir -p "$TMP/shim"
# shellcheck disable=SC2016  # script text, not expanded here
printf '#!/bin/sh\necho "chown $*" >> "$CHOWN_LOG"\n' > "$TMP/shim/chown"; chmod +x "$TMP/shim/chown"
# rfn <dir> <fn> args...: run one function of the script as the faked root, chown shimmed
rfn() {
    local d="$1"; shift
    : > "$d/chown.log"; : > "$d/helper.log"
    ( ARCA_USER_SH="$d/user.sh" ARCA_PRIV="$d/helper" ARCA_WINLAB_SELF="$WL" ARCA_WINLAB_UID=0 PATH="$TMP/shim:$PATH" CHOWN_LOG="$d/chown.log" \
        sh -c '. "$1"; shift; "$@"' sh "${LIBF:-$TMP/lib.sh}" "$@" ) > "$d/out" 2>&1
}
helped() { grep -q "wine-exec / .*wfs $2" "$1/helper.log"; }
nochown() { [ ! -s "$1/chown.log" ]; }
E="$TMP/e"; mkfix "$E"
rfn "$E" set_active Two
check "E set_active as root goes through the helper as wine" helped "$E" "'set-active' 'Two'"
check "E set_active still records the name" test "$(cat "$E/home/wine/active" 2>/dev/null)" = Two
control "E control: helped() fails on a log without the call" helped "$A" "'no-such-op'"
mkdir -p "$E/home/wine/bottles/One"
rfn "$E" link_bottle "$E/lab/root" One
check "E link_bottle as root goes through the helper" helped "$E" "'link-bottle' 'One'"
check "E link_bottle as root runs no chown" nochown "$E"
check "E link_bottle made the links" test "$(readlink "$E/home/wine/.wine")" = "$E/home/wine/bottles/One/prefix"
mkdir -p "$E/home/wine/bottles/Gone/x"
rfn "$E" cellar_rm "$E/home/wine/bottles/Gone"
check "E cellar_rm as root goes through the helper" helped "$E" "'rm' '$E/home/wine/bottles/Gone'"
check "E cellar_rm deleted the folder" test ! -e "$E/home/wine/bottles/Gone"
rfn "$E" cellar_rm "/etc"; rc=$?
check "E cellar_rm outside the cellar is refused and makes no helper call" test "$rc" != 0 -a ! -s "$E/helper.log"
# the template and a new bottle (Wine itself is stubbed: make_prefix would enter the chroot)
rm -rf "$E/home/wine/prefix-template"
# shellcheck disable=SC2016  # script text, not expanded here
{ cat "$TMP/lib.sh"; echo 'make_prefix() { mkdir -p "$2/drive_c"; echo reg > "$2/system.reg"; }'; } > "$TMP/lib2.sh"
LIBF="$TMP/lib2.sh" rfn "$E" ensure_template "$E/lab"
check "E ensure_template as root: no chown at all" nochown "$E"
check "E ensure_template as root: the template promoted as wine" helped "$E" "'template-promote'"
check "E ensure_template made the template" test -f "$E/home/wine/prefix-template/system.reg"
rfn "$E" new_bottle "$E/lab" Fresh
check "E new_bottle as root: no chown at all" nochown "$E"
check "E new_bottle as root: built from the template as wine" helped "$E" "'bottle-from-template' 'Fresh'"
check "E new_bottle made the bottle" test -f "$E/home/wine/bottles/Fresh/prefix/system.reg" -a -d "$E/home/wine/bottles/Fresh/added"
# the active name and the first bottle are read as wine too (a link or a FIFO there must not reach root)
echo Fresh > "$E/home/wine/active"
rfn "$E" active_name
check "E active_name as root is read through the helper" helped "$E" "'active-name'"
check "E active_name still answers" grep -qx Fresh "$E/out"
rm -rf "$E/home/wine/bottles/Fresh" "$E/home/wine/bottles/One"; mkdir -p "$E/home/wine/bottles/bad;name"
rfn "$E" first_bottle
check "E first_bottle never hands root a name valid_name refuses" test ! -s "$E/out"
# bottle clear end to end as root (run.sh is a no-op stub)
EC="$TMP/ec"; mkfix "$EC"; printf '#!/bin/sh\nexit 0\n' > "$EC/lab/run.sh"; chmod +x "$EC/lab/run.sh"
mkdir -p "$EC/home/wine/bottles/One/prefix/drive_c"; echo old > "$EC/home/wine/bottles/One/prefix/stale"; echo One > "$EC/home/wine/active"
: > "$EC/chown.log"
PATH="$TMP/shim:$PATH" CHOWN_LOG="$EC/chown.log" wl "$EC" 0 bottle clear; rc=$?
check "E bottle clear as root succeeds" test "$rc" = 0
check "E bottle clear: the prefix is the template copy" test -f "$EC/home/wine/bottles/One/prefix/system.reg" -a ! -e "$EC/home/wine/bottles/One/prefix/stale"
check "E bottle clear: no chown, everything below the home ran as wine" nochown "$EC"
check "E bottle clear: wine did the copy" helped "$EC" "'copy-template' 'One'"
# the internal entry refuses to run as root
wl "$EC" 0 wfs rm "$EC/home/wine/bottles/One"; rc=$?
# shellcheck disable=SC2016  # script text, not expanded here
check "E wfs run as root is refused and deletes nothing" sh -c 'test "$1" != 0 -a -d "$2" && grep -q "wine account" "$3"' sh "$rc" "$EC/home/wine/bottles/One" "$EC/out"

# ---- F  boot-time hardening: the kernel refuses a link, FIFO or file in a world-writable sticky dir to the wrong owner
for k in "fs.protected_hardlinks = 1" "fs.protected_symlinks = 1" "fs.protected_fifos = 1" "fs.protected_regular = 2"; do
    check "F sysctl.conf sets $k" grep -qx "$k" "$REPO_DIR/device-files/sysctl.conf"
done
control "F control: a made-up key is not in sysctl.conf" grep -qx "fs.protected_nothing = 1" "$REPO_DIR/device-files/sysctl.conf"


# ---- G  legacy migration and the installer folder: nothing root does reaches into wine's or arca's tree
WLC=$(sed '/^\[ \$# -ge 1 \] || die "usage: arca-winlab install/,$d' "$WL")
code=$(printf '%s\n' "$WLC" | grep -v '^[[:space:]]*#')
# shellcheck disable=SC2016  # literal $ patterns, matched against the script text
check "G the migration has no root mv of the old prefix" test -z "$(grep -E 'mv "\$OLD/root' "$WL" | grep -v '^[[:space:]]*#')"
# shellcheck disable=SC2016  # literal $ patterns, matched against the script text
control "G control: a decoy root mv line is detected" test -z "$(printf '        mv "$OLD/root/root/.wine" "$b/prefix"\n' | grep -E 'mv "\$OLD/root')"
# shellcheck disable=SC2016  # literal $ patterns, matched against the script text
check "G the migration goes through wfs migrate" grep -q 'wine_fs migrate "\$migrate" "\$OLD"' "$WL"
# shellcheck disable=SC2016  # literal $ patterns, matched against the script text
check "G install runs no root mkdir of the installer folder" test -z "$(printf '%s\n' "$code" | grep -E '^\s*mkdir -p "\$DATA_DIR"')"
GD="$TMP/g"; mkfix "$GD"; mkdir -p "$GD/old/root/root/.wine/drive_c" "$GD/old/root/ludbox/added" "$GD/old/root/ludbox/desktop-held" "$GD/home/wine/bottles/M"
echo s > "$GD/old/root/root/.wine/system.reg"; echo a > "$GD/old/root/ludbox/added/f"
ln -s "$GD/outside" "$GD/home/wine/bottles/M/prefix"; mkdir -p "$GD/outside"
wl "$GD" 1001 wfs migrate M "$GD/old"
check "G wfs migrate copies the prefix and the folders as wine, replacing a planted link" test -f "$GD/home/wine/bottles/M/prefix/system.reg" -a ! -L "$GD/home/wine/bottles/M/prefix" -a -f "$GD/home/wine/bottles/M/added/f" -a ! -e "$GD/outside/system.reg"
check "G the old tree is left whole (safe_rm deletes it later)" test -f "$GD/old/root/root/.wine/system.reg"
# shellcheck disable=SC2016  # the su stub expands $3 and $1 itself
printf '#!/bin/sh\necho "$3" >> "%s/su.log"\nshift 4\nc=$1; shift\nexec sh -c "$c" "$@"\n' "$GD" > "$GD/su"; chmod +x "$GD/su"
( ARCA_USER_SH="$GD/user.sh" ARCA_WINLAB_SU="$GD/su" ARCA_WINLAB_UID=0 sh -c ". \"$TMP/lib.sh\"; DATA_DIR=\"$GD/arcahome/data/windows\"; mk_data_dir" ) > "$GD/out2" 2>&1
# shellcheck disable=SC1091  # user.sh is written by the fixture at run time
check "G mk_data_dir makes the folder through su as the default user" test -d "$GD/arcahome/data/windows" -a "$(sed -n 1p "$GD/su.log")" = "$(cd "$GD" && . ./user.sh; echo "$ARCA_USER")"
# ---- H  the wine account must reach /root/wine and must not preserve owners it cannot set (text checks on the sources)
BC="$REPO_DIR/windows_apps/build-component.sh"; RS="${ARCA_RUN_SRC:-$REPO_DIR/windows_apps/run.sh}"
h_after() { # <file> <first-pattern> <second-pattern>: the second matches on a later line than the first
    awk -v a="$2" -v b="$3" 'index($0,a){fa=NR} index($0,b)&&fa{ok=1} END{exit !ok}' "$1"
}
# shellcheck disable=SC2016  # literal shell text searched for
check "H install opens /root of the unpacked tree after the tar is extracted" h_after "$WL" 'tar -x -C "$NEW/root" -f "$TAR"' 'chmod 755 "$R/root"'
# shellcheck disable=SC2016  # literal shell text searched for
check "H the component build opens /root before it packs the tar" h_after "$BC" 'chmod 755 "$RT/root"' 'cf /out/winlab-rpi4.tar'
check "H run.sh copies otvdm without preserving ownership" test -z "$(grep -E 'cp -a .*otvdm-tree' "$RS")" -a -n "$(grep -E 'cp -R .*otvdm-tree' "$RS")"
# ---- K  --lav-src: a source is cloned from <name>.bundle when there is one; the pinned commit is still required
check "K --help lists --lav-src" test -n "$(bash "$BC" --help | grep -F -- '--lav-src DIR')"
check "K a --lav-src that is not a directory is refused, by name" test -n "$(bash "$BC" --out "$TMP/k-out" --lav-src "$TMP/k-absent" 2>&1 | grep -F "is not a directory")"
KD="$TMP/lavsrc"; rm -rf "$KD"; mkdir -p "$KD/up" "$KD/bun" "$KD/build" "$KD/x86"
git -C "$KD/up" init -q . && echo a > "$KD/up/f" && git -C "$KD/up" add f && git -C "$KD/up" -c user.name=t -c user.email=t@t commit -q -m one
KC=$(git -C "$KD/up" rev-parse HEAD); git -C "$KD/up" bundle create -q "$KD/bun/Fake.bundle" HEAD
# the function is cut out of the script with its container paths pointed at the fixture
awk '/^lav_fetch\(\) \{/{p=1} p{print} p&&/^}/{exit}' "$BC" | sed -e "s|/lavsrc|$KD/bun|g" -e "s|/build|$KD/build|g" -e "s|/x86|$KD/x86|g" > "$KD/fn.sh"
check "K the clone-and-archive function was cut out of the script" test -s "$KD/fn.sh"
check "K a bundle is cloned and the pinned commit archived" bash -c ". \"$KD/fn.sh\"; lav_fetch Fake /nonexistent-url $KC" > "$KD/ok.out" 2>&1
check "K the build records the source it took" test -n "$(grep -F "Fake from $KD/bun/Fake.bundle" "$KD/ok.out")" -a -s "$KD/x86/lav-Fake-$KC.tar.gz"
check "K a bundle without the pinned commit is refused, naming the bundle and the commit" test "$(bash -c ". \"$KD/fn.sh\"; rm -rf \"$KD/build/lav-Fake\"; lav_fetch Fake /nonexistent-url 0123456789012345678901234567890123456789" 2>&1 | grep -c "Fake.bundle lacks the pinned commit 0123456789012345678901234567890123456789")" -eq 1
# shellcheck disable=SC2016  # literal shell text searched for
control "H control: the order check fails when the chmod comes first" h_after "$WL" 'chmod 755 "$R/root"' 'tar -x -C "$NEW/root" -f "$TAR"'
# ---- I  Xorg runs as root on the root side of run.sh; every X client runs as the wine account (text checks)
XS="$REPO_DIR/windows_apps/xstart.sh"; WS="$REPO_DIR/windows_apps/winsession.sh"
WINSH="$REPO_DIR/windows_apps/win.sh"; PLAYSH="$REPO_DIR/windows_apps/play.sh"
check "I xstart writes no file under /root (the chroot's /root is not the wine account's)" test -z "$(grep -E '(^|[^a-z])/root/' "$XS")"
check "I xstart starts no X client (xdotool, xset: the socket is the readiness probe)" test -z "$(grep -E 'xdotool|xset' "$XS")"
check "I xstart logs under /var/log and keeps its pid where only root writes (/run)" test -n "$(grep -F 'LOG=/var/log/xorg.log' "$XS")" -a -n "$(grep -F '/run/xstart.pid' "$XS")"
# shellcheck disable=SC2016  # literal shell text searched for
check "I winsession starts no Xorg and signals none (the wine account cannot)" test -z "$(grep -E '^[^#]*((^|[ ;])xstart( |$)|pkill -x Xorg)' "$WS")"
check "I winsession runs the desktop centring itself, as the session's account" test -n "$(grep -E '^centre_desktops\(\)' "$WS")" -a -n "$(grep -E 'centre_desktops .*&' "$WS")"
check "I run.sh has --x: Xorg through the root chroot before the command, stopped after" test -n "$(grep -F -- '--x | --xstop)' "$RS")" -a -n "$(grep -E 'chroot_root .*xstart' "$RS")" -a -n "$(grep -E 'chroot_root .*xstart stop' "$RS")"
# shellcheck disable=SC2016  # literal shell text searched for
check "I win.sh and play.sh start the session through run.sh --x and stop Xorg on exit" test -n "$(grep -F -- '--x "$cmd"' "$WINSH")" -a -n "$(grep -F -- '--x "$cmd"' "$PLAYSH")" -a -n "$(grep -F -- '--xstop' "$WINSH")" -a -n "$(grep -F -- '--xstop' "$PLAYSH")"
# the same checks must fail against a decoy that keeps the old shape
mkdir -p "$TMP/xdecoy"; printf 'Xorg :0 -logfile /root/xorg.log >/root/xorg.out 2>&1 &\nxdotool getdisplaygeometry\n' > "$TMP/xdecoy/xstart.sh"
control "I control: the /root check fails on the old xstart" test -z "$(grep -E '(^|[^a-z])/root/' "$TMP/xdecoy/xstart.sh")"
# The CPU governor is written by root on the root side of run.sh (the wine account cannot write sysfs), saved
# before it is changed and put back on the same EXIT trap that stops Xorg, --xstop included.
# shellcheck disable=SC2016  # literal shell text searched for
check "I winsession writes no scaling_governor and holds none (the wine account cannot write it)" test -z "$(grep -E 'scaling_governor|governor_(hold|restore)|GOVERNOR' "$WS")"
check "I run.sh holds the governor after Xorg starts, as root" h_after "$RS" 'chroot_root "xstart" || exit 1' '    governor_hold'
# shellcheck disable=SC2016  # literal shell text searched for
check "I run.sh restores the governor on the same EXIT trap that stops Xorg" test -n "$(grep -E "^ *trap '(cd_watch_stop; )?(wine_kill; cd_eject; )?governor_restore; chroot_root \"xstart stop\"' EXIT" "$RS")"
# the governor functions are cut out of run.sh, with the sysfs and saved-value paths pointed at a fixture
GV="$TMP/gov"; mkdir -p "$GV"
awk '/^GOV=/{p=1} p{print} p && /^governor_restore\(\)/{r=1} r && /^}/{exit}' "$RS" \
    | sed -e "s|^GOV=.*|GOV=$GV/cur|" -e "s|^GOV_SAVED=.*|GOV_SAVED=$GV/saved|" > "$GV/lib.sh"
# gov_roundtrip: a second hold keeps the first saved value, the restore puts it back and removes the saved file,
# and a restore with no saved file does nothing
gov_roundtrip() {
    echo ondemand > "$GV/cur"; rm -f "$GV/saved"
    # shellcheck disable=SC1090  # the cut-out functions, sourced from the fixture
    ( . "$GV/lib.sh" && governor_hold && governor_hold \
        && [ "$(cat "$GV/cur")" = performance ] && [ "$(cat "$GV/saved")" = ondemand ] \
        && governor_restore && [ "$(cat "$GV/cur")" = ondemand ] && [ ! -e "$GV/saved" ] \
        && governor_restore && [ "$(cat "$GV/cur")" = ondemand ] )
}
check "I run.sh --x: hold saves the governor and writes performance; restore puts it back and removes the save" gov_roundtrip
# the same check must fail against a decoy whose hold writes nothing
# shellcheck disable=SC2016  # sed script text
sed 's|^    echo performance > "\$GOV"|    :|' "$GV/lib.sh" > "$GV/decoy.sh"
gov_decoy() {
    echo ondemand > "$GV/cur"; rm -f "$GV/saved"
    # shellcheck disable=SC1090  # the decoy's functions, sourced from the fixture
    ( . "$GV/decoy.sh" && governor_hold && [ "$(cat "$GV/cur")" = performance ] )
}
control "I control: the round trip fails when the hold writes nothing" gov_decoy
# ---- J  the CD drives' loop device and mount are root's, in run.sh --cd; wincd (the wine account's) does neither
WC="$REPO_DIR/windows_apps/wincd.sh"; WE="$REPO_DIR/windows_apps/winentries.sh"
check "J wincd runs no losetup, mount or umount (the wine account cannot)" test -z "$(grep -E '^[^#]*(losetup|(^|[ ;(])u?mount |mkdir -p .*MNT)' "$WC")"
check "J run.sh --cd mounts read-only, nosuid,nodev,noexec, iso9660 or udf only" test -n "$(grep -F -- '-r -t iso9660,udf -o ro,nosuid,nodev,noexec' "$RS")" -a -n "$(grep -F -- '--cd)' "$RS")"
check "J winsession leaves the CD drives to run.sh --cd (no wincd drives)" test -z "$(grep -E '^[^#]*wincd drives' "$WS")"
# shellcheck disable=SC2016  # literal shell text searched for
check "J win.sh and play.sh mount the discs through run.sh --cd drives and unmount through --cd eject" test -n "$(grep -F -- '--cd drives' "$WINSH")" -a -n "$(grep -F -- '--cd eject' "$WINSH")" -a -n "$(grep -F -- '--cd drives' "$PLAYSH")" -a -n "$(grep -F -- '--cd eject' "$PLAYSH")"
# shellcheck disable=SC2016  # literal shell text searched for
check "J the Wine Cellar tile icon is made at the component build, not by the wine account at run time" test -n "$(grep -F 'winentries folder-icon /ludbox/windows_games.ppm' "$BC")" -a -z "$(grep -E '^[^#]*ppm:\$LUDBOX/windows_games' "$WE")"
# shellcheck disable=SC2016  # literal shell text searched for
check "J the folder build leaves the tile manifests and icons group-readable for the launcher (the helper's umask is 077)" test -n "$(grep -E '^[^#]*chmod 0640 "\$APPS"/\*\.app "\$APPS"/\*\.ppm' "$WE")"
# shellcheck disable=SC2016  # literal shell text searched for
check "J cd_kill_tree covers the /proc/<pid>/stat redirect, not only read, so a vanished process prints nothing" test -n "$(grep -F '{ read -r ct_l < "$ct_s"; } 2> /dev/null' "$RS")"
# the root half is cut out of run.sh and run against stubs: chroot_run is the wine account's view (paths under $JR)
JD="$TMP/cdroot"; JR="$JD/root"; rm -rf "$JD"; mkdir -p "$JR/img" "$JR/dev" "$JD/bin" "$JD/st"
echo iso > "$JR/img/a.iso"; echo s > "$JR/img/secret.iso"; ln -s /etc/passwd "$JR/img/link.iso"
awk '/^CD_STATE=/{p=1} /^if \[ -n "\$CDMODE" \]/{exit} p{print}' "$RS" | sed -e "s|^CD_STATE=.*|CD_STATE=$JD/st|" -e "s|^LOOP_SYS=.*|LOOP_SYS=$JD/sys|" > "$JD/lib.sh"
for t in mount umount chown chgrp chmod; do printf '#!/bin/sh\necho "%s $*" >> "%s/log"\nexit 0\n' "$t" "$JD" > "$JD/bin/$t"; done
# losetup as the unit's BusyBox 1.37 has it: no --show; -f alone names the free device; -r DEV FILE prints nothing
cat > "$JD/bin/losetup" << LOSTUB
#!/bin/sh
echo "losetup \$*" >> "$JD/log"
case "\$*" in *--show*) echo "losetup: unrecognized option '--show'" >&2; exit 1 ;; esac
[ "\$*" = -f ] && echo /dev/loop7
exit 0
LOSTUB
printf '#!/bin/sh\nexit 1\n' > "$JD/bin/grep"
# the kernel's record of what loop7 holds (cd_mount reads it after the attach): the file the checks saw
mkdir -p "$JD/sys/loop7/loop"; printf '%s' "$(readlink -f "$JR/img/a.iso")" > "$JD/sys/loop7/loop/backing_file"
chmod +x "$JD/bin/"*
# the stub: a command text with its quoted absolute paths moved under the chroot; wincd is a stub; secret.iso is unreadable
# shellcheck disable=SC2016  # the stub's text is expanded by the sourced shell
JSTUB='chroot_run() { jc=$(printf "%s" "$1" | sed "s|'"'"'/|'"'"'$R/|g; s|wincd resolve |echo |"); case $jc in *secret.iso*"-r "*) return 1 ;; esac; sh -c "$jc" | sed "s|^$R||"; }'
# shellcheck disable=SC1090,SC2030,SC2031  # the cut-out lib is sourced from the fixture; PATH is set for the subshell only
jrun() { ( export R=$JR; export PATH="$JD/bin:$PATH"; eval "$JSTUB"; . "$1"; shift; "$@" ); }
j_img() { jrun "$JD/lib.sh" cd_image "$1"; }
j_ok() { [ "$(j_img /img/a.iso)" = /img/a.iso ]; }
j_no() { ! j_img "$1" > /dev/null 2>&1; }
check "J root side accepts a regular readable image" j_ok
check "J root side refuses a device node (/dev/sda)" j_no /dev/sda
check "J root side refuses a link (it resolves outside the chroot)" j_no /img/link.iso
check "J root side refuses an image the wine account cannot read" j_no /img/secret.iso
check "J root side refuses a missing file" j_no /img/none.iso
j_mount() { rm -f "$JD/log"; jrun "$JD/lib.sh" cd_mount i /img/a.iso > /dev/null && grep -q 'losetup -r /dev/loop7 ' "$JD/log" && grep -q 'mount -r -t iso9660,udf -o ro,nosuid,nodev,noexec /dev/loop7' "$JD/log"; }
check "J cd_mount attaches read-only and mounts with the hardening options" j_mount
# cd_mount under the privilege helper's umask 077: the mount folders must be 0755 so the wine account can traverse them
# (chmod is not stubbed here: the fixture's stub would hide the very call under test)
PM="$TMP/cdperm"; rm -rf "$PM"; mkdir -p "$PM/root/img" "$PM/bin" "$PM/st" "$PM/sys/loop7/loop"
echo iso > "$PM/root/img/a.iso"; printf '%s' "$(readlink -f "$PM/root/img/a.iso")" > "$PM/sys/loop7/loop/backing_file"
cp "$JD/bin/"* "$PM/bin/"; rm -f "$PM/bin/chmod"
sed -e "s|^CD_STATE=.*|CD_STATE=$PM/st|" -e "s|^LOOP_SYS=.*|LOOP_SYS=$PM/sys|" "$JD/lib.sh" > "$PM/lib.sh"
# shellcheck disable=SC1090,SC2030,SC2031  # the cut-out lib is sourced from the fixture
pm_run() { ( umask 077; export R=$PM/root; export PATH="$PM/bin:$PATH"; eval "$JSTUB"; . "$1"; cd_mount i /img/a.iso > /dev/null ); }
pm_modes() { rm -rf "$PM/root/mnt"; pm_run "$1"; [ "$(stat -c %a "$PM/root/mnt/cd")" = 755 ] && [ "$(stat -c %a "$PM/root/mnt/cd/i")" = 755 ]; }
check "M cd_mount under umask 077 leaves the mount folders 0755 for the wine account" pm_modes "$PM/lib.sh"
# shellcheck disable=SC2016  # literal shell text searched for
sed '/^ *chmod 0755 "\$R\/mnt\/cd"/d' "$PM/lib.sh" > "$PM/decoy.sh"
control "M control: the mode assertion fails against a cd_mount that does not chmod" pm_modes "$PM/decoy.sh"
# the decoy: a root side that skips the wine account's readability test accepts the unreadable image
sed '/\[ -r /d' "$JD/lib.sh" > "$JD/decoy.sh"
j_decoy() { ! jrun "$JD/decoy.sh" cd_image /img/secret.iso > /dev/null 2>&1; }
control "J control: the unreadable-image check fails against a root side with no readability test" j_decoy
# ---- K  a disc put in while Wine runs: wincd insert leaves a request, run.sh's root-side watcher mounts it (see J's fixture)
# The watcher functions are in the same cut-out lib as J's; wsh and wine_read (above the cut) are stubs that run as the caller.
sed 's|^CD_POLL=.*|CD_POLL=0.1|' "$JD/lib.sh" > "$JD/libk.sh"
KREQ=$JR/tmp/.wincd-req
# shellcheck disable=SC2016  # the stubs' text is expanded by the sourced shell
KSTUB='wsh() { sh -c "$1"; }; wine_read() { [ -f "$1" ] && [ ! -L "$1" ] && head -c "$2" "$1"; }'
# jk <lib> <code>: the code run with the lib sourced, the stubs in place, the wine account named
# shellcheck disable=SC1090,SC2030,SC2031  # the cut-out lib is sourced from the fixture; PATH is set for the subshell only
jk() { ( export R=$JR ARCA_WINE_USER=wine; export PATH="$JD/bin:$PATH"; eval "$JSTUB"; eval "$KSTUB"; . "$1"; eval "$2" ); }
k_req() { rm -rf "$KREQ" "$JD/log" "$JD/st/"*; mkdir -p "$KREQ"; printf '%b' "$1" > "$KREQ/req"; }
k_res() { head -c 100 "$KREQ/res" 2>/dev/null; }
k_ok() { k_req 'i\n/img/a.iso\n'; jk "$JD/libk.sh" cd_request; [ "$(k_res)" = "ok /dev/loop7" ] && [ ! -e "$KREQ/req" ] && grep -q 'mount -r -t iso9660,udf -o ro,nosuid,nodev,noexec /dev/loop7' "$JD/log" && [ "$(cat "$JD/st/i.loop")" = /dev/loop7 ]; }
check "K a request for an image is mounted on the letter and answered ok" k_ok
k_sda() { k_req 'i\n/dev/sda\n'; jk "${1:-$JD/libk.sh}" cd_request; case $(k_res) in "refused "*) ;; *) return 1 ;; esac; ! grep -q 'losetup' "$JD/log" 2>/dev/null; }
check "K a request for /dev/sda is refused with a result file and nothing is attached" k_sda
k_big() { k_req 'i\n/img/a.iso\n'; head -c 600 /dev/zero | tr '\0' x >> "$KREQ/req"; jk "$JD/libk.sh" cd_request; case $(k_res) in "refused "*) ;; *) return 1 ;; esac; ! grep -q 'losetup' "$JD/log" 2>/dev/null; }
check "K an oversize request is refused and nothing is attached" k_big
k_letter() { k_req 'z\n/img/a.iso\n'; jk "$JD/libk.sh" cd_request; case $(k_res) in "refused "*) ;; *) return 1 ;; esac; ! grep -q 'losetup' "$JD/log" 2>/dev/null; }
check "K a drive letter outside i to l is refused" k_letter
# the watcher: a request is handled while it runs, and none after the EXIT trap (or cd_watch_stop) has run
k_watch() {
    rm -rf "$KREQ" "$JD/log" "$JD/st/"*
# shellcheck disable=SC2016  # code text expanded by jk's eval
    jk "$JD/libk.sh" 'cd_watch_start; printf "i\n/img/a.iso\n" > "$R/tmp/.wincd-req/req"; n=0; while [ ! -e "$R/tmp/.wincd-req/res" ] && [ $n -lt 50 ]; do n=$((n+1)); sleep 0.1; done; head -c 100 "$R/tmp/.wincd-req/res" > "$R/../watch.res"; cd_watch_stop; [ ! -e "$R/tmp/.wincd-req" ]'
    [ "$(cat "$JD/watch.res")" = "ok /dev/loop7" ]
}
check "K the watcher answers a request while it runs and removes the request directory when stopped" k_watch
k_trap() {
    rm -f "$JD/pid" "$JD/log"
# shellcheck disable=SC2016  # code text expanded by jk's eval
    jk "$JD/libk.sh" 'trap cd_watch_stop EXIT; cd_watch_start; echo $CD_WATCH_PID > "$R/../pid"'
    kp=$(cat "$JD/pid"); [ -n "$kp" ] || return 1
    sleep 0.3
    ! kill -0 "$kp" 2>/dev/null
}
check "K the EXIT trap ends the watcher process" k_trap
k_after() {
    rm -rf "$KREQ" "$JD/log" "$JD/st/"*
# shellcheck disable=SC2016  # code text expanded by jk's eval
    jk "$JD/libk.sh" 'cd_watch_start; cd_watch_stop; mkdir -p "$R/tmp/.wincd-req"; printf "i\n/img/a.iso\n" > "$R/tmp/.wincd-req/req"; sleep 0.6'
    [ -e "$KREQ/req" ] && [ ! -e "$KREQ/res" ] && ! grep -q losetup "$JD/log" 2>/dev/null
}
check "K no request is handled after the watcher is stopped" k_after
# shellcheck disable=SC2016  # literal shell text searched for
check "K run.sh stops the watcher on the EXIT trap before it stops Xorg, and starts it after the governor" test -n "$(grep -E "^ *trap 'cd_watch_stop; wine_kill; cd_eject; governor_restore; chroot_root \"xstart stop\"' EXIT" "$RS")" -a -n "$(grep -F 'cd_watch_start ||' "$RS")"
# the decoy: a request path that skips cd_image's checks and cd_mount's link test mounts /dev/sda, so the refusal assertion must fail on it
# shellcheck disable=SC2016  # sed script text
sed -e 's|if ! cq_f=\$(cd_image "\$cq_img"); then|if ! cq_f=$cq_img; then|' -e '/^    cm_want=/,/^    fi$/c\    cm_dev=$(losetup -f); losetup -r "$cm_dev" "$R$2" || return 1' "$JD/libk.sh" > "$JD/decoyk.sh"
control "K control: the /dev/sda refusal fails against a watcher that skips the image checks" k_sda "$JD/decoyk.sh"
# ---- L  root never follows, reuses or recursively deletes anything in the wine account's tree (xstart and run.sh)
XSS="$REPO_DIR/windows_apps/xstart.sh"
# shellcheck disable=SC1090,SC2010,SC2016,SC2030,SC2031  # sourced fixtures, literal text, subshell-local variables
check "L xstart keeps the Xorg config in /run (root only), not in the wine-writable /tmp" test -z "$(grep -F '/tmp/xorg-lab' "$XSS")" -a -n "$(grep -F 'conf=/run/' "$XSS")" -a -n "$(grep -F 'rm -f "$conf"' "$XSS")"
LX="$TMP/lx"; rm -rf "$LX"; mkdir -p "$LX/t" "$LX/victim"; echo keep > "$LX/victim/f"
awk '/^x_uid=/{p=1} p{print} p&&/^}$/{exit}' "$XSS" > "$LX/xa.sh"
sed "s|^x_uid=.*|x_uid=$(id -u)|" "$LX/xa.sh" > "$LX/xa_me.sh"
# l_xlink <lib>: a link in the place of /tmp/.X11-unix is renamed aside, never followed, and its target is untouched
# shellcheck disable=SC1090,SC2010,SC2016,SC2030,SC2031  # sourced fixtures, literal text, subshell-local variables
l_xlink() { rm -rf "$LX/t"; mkdir -p "$LX/t"; ln -s "$LX/victim" "$LX/t/.X11-unix"; ( . "$1"; x_aside "$LX/t/.X11-unix" d ); [ ! -e "$LX/t/.X11-unix" ] && [ ! -L "$LX/t/.X11-unix" ] && [ -f "$LX/victim/f" ]; }
check "L xstart: a link in the place of the X socket directory is removed, not followed" l_xlink "$LX/xa_me.sh"
# a real directory that is not root's, with the account's planted link where a rename-aside would land: nothing is moved into the link's target
sed "s|^x_uid=.*|x_uid=$(( $(id -u) + 1 ))|" "$LX/xa.sh" > "$LX/xa_other.sh"
# shellcheck disable=SC1090,SC2010,SC2016,SC2030,SC2031  # sourced fixtures, literal text, subshell-local variables
l_xplant() { rm -rf "$LX/t" "$LX/victim/.X11-unix"; mkdir -p "$LX/t/.X11-unix"; echo w > "$LX/t/.X11-unix/wine-made"; ln -s "$LX/victim" "$LX/t/.X11-unix.aside.$$"; ( . "$1"; x_aside "$LX/t/.X11-unix" d ); [ ! -e "$LX/t/.X11-unix" ] && [ ! -e "$LX/victim/.X11-unix" ] && [ -f "$LX/victim/f" ]; }
check "L xstart: a planted .aside.N link to a host directory receives nothing (the wine-made entry is removed, not renamed)" l_xplant "$LX/xa_other.sh"
# shellcheck disable=SC2016  # sed script text
sed 's|^    rm -rf -- "\$1".*|    mv "$1" "$1.aside.$$" 2>/dev/null \|\| return 1|' "$LX/xa_other.sh" > "$LX/xa_mv.sh"
control "L control: the planted-link assertion fails against the rename-aside x_aside" l_xplant "$LX/xa_mv.sh"
# shellcheck disable=SC1090,SC2010,SC2016,SC2030,SC2031  # sourced fixtures, literal text, subshell-local variables
l_xown() { rm -rf "$LX/t"; mkdir -p "$LX/t/.X11-unix"; ( . "$1"; x_aside "$LX/t/.X11-unix" d ); [ -d "$LX/t/.X11-unix" ]; }
check "L xstart: a real directory of the expected owner is kept (the check is not just 'move everything')" l_xown "$LX/xa_me.sh"
# shellcheck disable=SC1090,SC2010,SC2016,SC2030,SC2031  # sourced fixtures, literal text, subshell-local variables
l_xnotroot() { [ "$(id -u)" = 0 ] && return 0; rm -rf "$LX/t"; mkdir -p "$LX/t/.X11-unix"; ( . "$1"; x_aside "$LX/t/.X11-unix" d ); [ ! -e "$LX/t/.X11-unix" ]; }
check "L xstart: a real directory not owned by root is removed" l_xnotroot "$LX/xa.sh"
printf 'x_aside() { return 0; }\n' > "$LX/xa_decoy.sh"
control "L control: the aside check fails against an x_aside that leaves the link in place" l_xlink "$LX/xa_decoy.sh"
# cd_mount: the loop device is checked against what the checks saw, after the attach
LB="$TMP/lmis"; rm -rf "$LB"; mkdir -p "$LB/sys/loop7/loop"; printf '%s' /etc/passwd > "$LB/sys/loop7/loop/backing_file"
sed "s|^LOOP_SYS=.*|LOOP_SYS=$LB/sys|" "$JD/lib.sh" > "$LB/lib.sh"
mkfifo "$JR/img/fifo.iso" 2> /dev/null
l_swap() { rm -f "$JD/log"; ! jrun "$1" cd_mount i /img/a.iso > /dev/null 2>&1 && grep -q 'losetup -d /dev/loop7' "$JD/log" && ! grep -q '^mount ' "$JD/log"; }
check "L cd_mount: a loop device whose backing file is not the checked file is detached and the mount refused" l_swap "$LB/lib.sh"
l_fifo() { rm -f "$JD/log"; ! jrun "$JD/lib.sh" cd_mount i /img/fifo.iso > /dev/null 2>&1 && ! grep -q 'losetup' "$JD/log" 2>/dev/null; }
check "L cd_mount: a FIFO is refused before root opens it" l_fifo
# shellcheck disable=SC1090,SC2010,SC2016,SC2030,SC2031  # sourced fixtures, literal text, subshell-local variables
check "L cd_mount: losetup runs under timeout when the unit has one" test -n "$(grep -F 'cm_t="timeout' "$RS")" -a -n "$(grep -F '$cm_t losetup -r "$cm_free"' "$RS")"
# shellcheck disable=SC1090,SC2010,SC2016,SC2030,SC2031  # sourced fixtures, literal text, subshell-local variables
sed -e 's| != "\$cm_want"| = "$cm_want"|' -e 's| != "\$cm_wantl"| = "$cm_wantl"|' "$LB/lib.sh" > "$LB/decoy.sh"
control "L control: the detach assertion fails against a cd_mount that does not compare the backing file" l_swap "$LB/decoy.sh"
# cd_mount: vfat/exfat report the CACHED case of a path, so the same file in another letter case is mounted; a different path is not
LU="$TMP/lcase"; rm -rf "$LU"; mkdir -p "$LU/sys/loop7/loop"
LU_up=$(readlink -f "$JR/img/a.iso" | tr '[:lower:]' '[:upper:]'); printf '%s' "$LU_up" > "$LU/sys/loop7/loop/backing_file"
sed "s|^LOOP_SYS=.*|LOOP_SYS=$LU/sys|" "$JD/lib.sh" > "$LU/lib.sh"
l_case() { rm -f "$JD/log"; [ "$LU_up" != "$(readlink -f "$JR/img/a.iso")" ] && jrun "$1" cd_mount i /img/a.iso > /dev/null 2>&1 && grep -q '^mount ' "$JD/log" && ! grep -q 'losetup -d' "$JD/log"; }
check "L cd_mount: a backing file reported in another letter case (the vfat/exfat cached name) is mounted" l_case "$LU/lib.sh"
LD="$TMP/ldiff"; rm -rf "$LD"; mkdir -p "$LD/sys/loop7/loop"; printf '%s' "$(readlink -f "$JR/img/secret.iso")" > "$LD/sys/loop7/loop/backing_file"
sed "s|^LOOP_SYS=.*|LOOP_SYS=$LD/sys|" "$JD/lib.sh" > "$LD/lib.sh"
l_other() { rm -f "$JD/log"; ! jrun "$1" cd_mount i /img/a.iso > /dev/null 2>&1 && grep -q 'losetup -d /dev/loop7' "$JD/log" && ! grep -q '^mount ' "$JD/log"; }
check "L cd_mount: a backing file at a different path is detached and refused" l_other "$LD/lib.sh"
# the EXIT trap ejects the discs; the watcher ends with its parent
check "L run.sh ejects the discs and kills the wine account's processes on the EXIT trap, and kills them before Xorg starts" test -n "$(grep -F "trap 'cd_watch_stop; wine_kill; cd_eject;" "$RS")" -a -n "$(grep -B1 -F 'chroot_root "xstart" ||' "$RS" | grep -F wine_kill)"
# shellcheck disable=SC1090,SC2010,SC2016,SC2030,SC2031  # sourced fixtures, literal text, subshell-local variables
sed 's|^ *cd_parent_ok .*||' "$JD/libk.sh" > "$JD/libk_noparent.sh"
l_parent() {
    rm -f "$JD/ppid"
# shellcheck disable=SC1090,SC2010,SC2016,SC2030,SC2031  # sourced fixtures, literal text, subshell-local variables
    ( export R=$JR ARCA_WINE_USER=wine JS="$JSTUB" KS="$KSTUB"; export PATH="$JD/bin:$PATH"
      sh -c 'eval "$JS"; eval "$KS"; . "$1"; cd_watch_start; echo $CD_WATCH_PID > "$2"' x "$1" "$JD/ppid" )
    lp=$(cat "$JD/ppid"); sleep 0.6
    if kill -0 "$lp" 2> /dev/null; then kill "$lp" 2> /dev/null; return 1; fi
    return 0
}
check "L the disc watcher ends when the shell that started it is gone" l_parent "$JD/libk.sh"
control "L control: the watcher assertion fails against a watcher that never checks its parent" l_parent "$JD/libk_noparent.sh"
# the request directory: contents deleted as the wine account, root never runs a recursive delete
check "L run.sh runs no recursive delete as root in the wine account's tree" test -z "$(grep -E '^[^#]*rm -rf' "$RS" | grep -vE 'wsh|as_w|chroot_run')"
mkdir -p "$JD/rbin"; printf '#!/bin/sh\necho ROOT >> "%s/rmlog"\nexec /bin/rm "$@"\n' "$JD" > "$JD/rbin/rm"; chmod +x "$JD/rbin/rm"
l_clear() {
    rm -rf "$JR/tmp/.wincd-req" "$JD/rmlog"; mkdir -p "$JR/tmp/.wincd-req/sub"; echo x > "$JR/tmp/.wincd-req/sub/f"
# shellcheck disable=SC1090,SC2010,SC2016,SC2030,SC2031  # sourced fixtures, literal text, subshell-local variables
    ( export R=$JR ARCA_WINE_USER=wine OPATH="$PATH"; export PATH="$JD/rbin:$JD/bin:$PATH"
# shellcheck disable=SC1090,SC2010,SC2016,SC2030,SC2031  # sourced fixtures, literal text, subshell-local variables
      eval "$JSTUB"; wsh() { PATH=$OPATH sh -c "$1"; }; . "$1"; cd_req_clear )
    [ ! -e "$JR/tmp/.wincd-req" ] && [ ! -s "$JD/rmlog" ]
}
check "L the request directory is emptied as the wine account and root only rmdirs it" l_clear "$JD/libk.sh"
# shellcheck disable=SC2016  # sed script text
sed 's|wsh "rm -rf \$(shq "\$R\$CD_REQ")"|rm -rf "$R$CD_REQ"|' "$JD/libk.sh" > "$JD/libk_rootrm.sh"
control "L control: the root-rm assertion fails against a root-side rm -rf" l_clear "$JD/libk_rootrm.sh"
# the lab directory and wine_kill
l_lab() { rm -rf "$TMP/lab3"; mkdir -p "$TMP/lab3/root"; chmod 0755 "$TMP/lab3"; awk '/^lab_private\(\) \{/{p=1} p{print} p&&/^}$/{exit}' "$RS" > "$TMP/lab3/lp.sh"
# shellcheck disable=SC1090,SC2010,SC2016,SC2030,SC2031  # sourced fixtures, literal text, subshell-local variables
    ( R=$TMP/lab3/root; ARCA_WINE_USER=$(id -un); . "$TMP/lab3/lp.sh"; lab_private ); [ "$(stat -c %a "$TMP/lab3")" = 710 ]; }
check "L run.sh makes the lab directory 0710 (root and the wine group only)" l_lab
check "L run.sh calls lab_private on every entry" test -n "$(grep -x 'lab_private' "$RS")"
awk '/^wine_kill\(\) \{/{p=1} p{print} p&&/^}$/{exit}' "$RS" > "$TMP/lx/wk.sh"
printf '#!/bin/sh\necho "$*" >> "%s/wklog"\n' "$TMP/lx" > "$TMP/lx/helper"; chmod +x "$TMP/lx/helper"
# l_wk <user> <1 when the chroot's pgrep still finds a process> [<lib>]: wine_kill with the drop helper and pgrep stubbed; its status is the result
# shellcheck disable=SC1090,SC2010,SC2016,SC2030,SC2031,SC2034  # sourced fixtures, literal text, subshell-local variables
l_wk() { rm -f "$TMP/lx/wklog"; ( ARCA_WINE_USER=$1; HELPER=$TMP/lx/helper; R=/r; ROOTMODE=; WKL=$2; chroot_root() { echo "root: $1" >> "$TMP/lx/wklog"; [ "$WKL" = 1 ]; }; . "${3:-$TMP/lx/wk.sh}"; wine_kill ) > /dev/null 2>&1; }
l_wk_ok() { id -u nobody > /dev/null 2>&1 || return 0; l_wk nobody 0 && grep -q "^wine-exec /r kill -9 -1$" "$TMP/lx/wklog" && ! grep -q pkill "$TMP/lx/wklog"; }
l_wk_left() { id -u nobody > /dev/null 2>&1 || return 0; ! l_wk nobody 1; }
l_wk_root() { l_wk root 0; [ ! -s "$TMP/lx/wklog" ]; }
check "L wine_kill kills as the wine account in one step (kill -9 -1 through the drop helper), not by a pkill snapshot" l_wk_ok
check "L wine_kill fails (so run.sh refuses to start) when a process of the account is still there after the rounds" l_wk_left
check "L wine_kill refuses uid 0" l_wk_root
check "L run.sh does not start Xorg when wine_kill fails" test -n "$(grep -B1 -F 'chroot_root "xstart" ||' "$RS" | grep -F 'wine_kill ||')"
printf 'wine_kill() { chroot_root "pkill -9 -U 1"; return 0; }\n' > "$TMP/lx/wk_old.sh"
l_wk_old() { id -u nobody > /dev/null 2>&1 || return 0; l_wk nobody 0 "$TMP/lx/wk_old.sh" && grep -q "^wine-exec /r kill -9 -1$" "$TMP/lx/wklog"; }
control "L control: the kill assertion fails against the old pkill wine_kill" l_wk_old
l_wk_old_left() { id -u nobody > /dev/null 2>&1 || return 0; ! l_wk nobody 1 "$TMP/lx/wk_old.sh"; }
control "L control: the refusal assertion fails against a wine_kill that always succeeds" l_wk_old_left
# cd_mount: a backing file that is neither the wine account's nor world-readable (a hardlink swap to a root-only file) is detached and refused
LC="$TMP/lcm"; rm -rf "$LC"; mkdir -p "$LC/sys/loop7/loop"; echo b > "$JR/img/b.iso"
printf '%s' "$(readlink -f "$JR/img/b.iso")" > "$LC/sys/loop7/loop/backing_file"
sed "s|^LOOP_SYS=.*|LOOP_SYS=$LC/sys|" "$JD/lib.sh" > "$LC/lib.sh"
# shellcheck disable=SC2016  # sed script text
sed '/^    cm_mode=/,/^    fi$/d' "$LC/lib.sh" > "$LC/decoy.sh"
# l_own <mode> <wine account name or empty> <lib>: cd_mount of b.iso at that mode
# shellcheck disable=SC1090,SC2030,SC2031  # sourced fixtures, subshell-local variables
l_own() { chmod "$1" "$JR/img/b.iso"; rm -f "$JD/log"; ( if [ -n "$2" ]; then export ARCA_WINE_USER=$2; else unset ARCA_WINE_USER; fi; jrun "$3" cd_mount i /img/b.iso > /dev/null 2>&1 ); }
l_own_deny() { ! l_own 600 "" "$1" && grep -q 'losetup -d /dev/loop7' "$JD/log" && ! grep -q '^mount ' "$JD/log"; }
check "L cd_mount: a backing file that is neither the wine account's nor world-readable is detached and refused" l_own_deny "$LC/lib.sh"
check "L cd_mount: a world-readable backing file is mounted" l_own 644 "" "$LC/lib.sh"
check "L cd_mount: a backing file the wine account owns is mounted even at mode 600" l_own 600 "$(id -un)" "$LC/lib.sh"
control "L control: the ownership assertion fails against a cd_mount with no ownership check" l_own_deny "$LC/decoy.sh"
# the watcher compares its own parent with the shell that started it (a pid that merely exists, such as 1, is not enough)
# shellcheck disable=SC1090,SC2016,SC2030,SC2031  # sourced fixtures, code text
l_wpar() { ( export R=$JR ARCA_WINE_USER=wine JS="$JSTUB" KS="$KSTUB"; export PATH="$JD/bin:$PATH"
      sh -c 'eval "$JS"; eval "$KS"; . "$1"; sleep 30 & CD_PARENT=$!; ( cd_watch ) & w=$!; sleep 0.7; kill $CD_PARENT; if kill -0 $w 2> /dev/null; then kill $w; exit 1; fi; exit 0' x "$1" ) ; }
check "L the disc watcher ends when its parent is not the shell that started it, though that pid is alive" l_wpar "$JD/libk.sh"
sed '/^ *cd_parent_ok .. exit 0$/d' "$JD/libk.sh" > "$JD/libk_nocmp.sh"
control "L control: the parent-compare assertion fails against a watcher that only checks the pid exists" l_wpar "$JD/libk_nocmp.sh"
# cd_watch_stop also kills a cd_mount that is under way, so no mount finishes after the eject
mkdir -p "$JD/bin2"; printf '#!/bin/sh\ntouch "%s/started"\nsleep 2\ntouch "%s/late"\necho /dev/loop7\n' "$JD" "$JD" > "$JD/bin2/losetup"; chmod +x "$JD/bin2/losetup"
# shellcheck disable=SC1090,SC2016,SC2030,SC2031  # sourced fixtures, code text
l_wmount() {
    rm -rf "$JD/late" "$JD/started" "$KREQ" "$JD/log" "$JD/st/"*
    ( export R=$JR ARCA_WINE_USER=wine; export PATH="$JD/bin2:$JD/bin:$PATH"; eval "$JSTUB"; eval "$KSTUB"; . "$1"
      cd_watch_start; printf 'i\n/img/a.iso\n' > "$R/tmp/.wincd-req/req"
      n=0; while [ ! -e "$JD/started" ] && [ $n -lt 40 ]; do n=$((n + 1)); sleep 0.1; done
      cd_watch_stop )
    [ -e "$JD/started" ] || return 1
    sleep 2.6
    [ ! -e "$JD/late" ] && ! grep -q '^mount ' "$JD/log" 2> /dev/null
}
check "L cd_watch_stop kills a cd_mount in progress: no attach or mount completes after it" l_wmount "$JD/libk.sh"
sed '/^ *cd_kill_tree "/d' "$JD/libk.sh" > "$JD/libk_nokill.sh"
control "L control: the in-progress assertion fails against a cd_watch_stop that kills only the watcher" l_wmount "$JD/libk_nokill.sh"
# ---- M  the disc path on the unit's BusyBox losetup (no --show), the drives surviving a session start, the loop node readable by Wine
# the attach is `losetup -f` then `losetup -r DEV FILE`; J's stub rejects --show like BusyBox, so j_mount above is the main check
# shellcheck disable=SC2016  # literal shell text searched for
check "M cd_mount does not use losetup --show" test -z "$(grep -E '^[^#]*losetup[^#]*--show' "$RS")"
# M2: the free device is taken by another attach between the two calls: the first attach is refused, the next -f names loop8
MR="$TMP/mrace"; rm -rf "$MR"; mkdir -p "$MR/bin" "$MR/sys/loop7/loop" "$MR/sys/loop8/loop"
printf '%s' "$(readlink -f "$JR/img/a.iso")" > "$MR/sys/loop7/loop/backing_file"; cp "$MR/sys/loop7/loop/backing_file" "$MR/sys/loop8/loop/backing_file"
sed "s|^LOOP_SYS=.*|LOOP_SYS=$MR/sys|" "$JD/lib.sh" > "$MR/lib.sh"
cat > "$MR/bin/losetup" << LOSTUB
#!/bin/sh
echo "losetup \$*" >> "$JD/log"
case "\$*" in
-f) n=\$(cat "$MR/n" 2>/dev/null || echo 0); echo \$((n + 1)) > "$MR/n"; [ "\$n" -lt "1" ] && echo /dev/loop7 || echo /dev/loop8 ;;
"-r /dev/loop7 "*) [ -n "\${MR_ALWAYS:-}" ] && exit 1; [ -e "$MR/failed" ] && exit 0; : > "$MR/failed"; exit 1 ;;
"-r /dev/loop8 "*) [ -n "\${MR_ALWAYS:-}" ] && exit 1; exit 0 ;;
esac
exit 0
LOSTUB
chmod +x "$MR/bin/losetup"
# shellcheck disable=SC1090,SC2030,SC2031  # sourced fixture, subshell-local variables
# shellcheck disable=SC1090,SC2016,SC2030,SC2031,SC2034,SC2155  # sourced fixtures, literal text, subshell-local variables
m_run() { rm -f "$JD/log" "$MR/n" "$MR/failed"; ( export R=$JR ARCA_WINE_USER=$(id -un); export PATH="$MR/bin:$JD/bin:$PATH"; eval "$JSTUB"; . "$1"; cd_mount i /img/a.iso ); }
m_race() { [ "$(m_run "$MR/lib.sh" 2> /dev/null)" = /dev/loop8 ] && grep -q '^mount .* /dev/loop8' "$JD/log"; }
check "M cd_mount asks for a free device again when the one it was told was taken before the attach" m_race
# shellcheck disable=SC1090,SC2016,SC2030,SC2031,SC2034,SC2155  # sourced fixtures, literal text, subshell-local variables
sed 's|^    while \[ "\$cm_n" -lt 5 \]|    while [ "$cm_n" -lt 1 ]|' "$MR/lib.sh" > "$MR/noretry.sh"
m_race_once() { [ "$(m_run "$MR/noretry.sh" 2> /dev/null)" = /dev/loop8 ]; }
control "M control: the race assertion fails against a cd_mount that tries once" m_race_once
m_never() { ! MR_ALWAYS=1 m_run "$MR/lib.sh" > /dev/null 2>&1 && ! grep -q '^mount ' "$JD/log" && [ "$(grep -c '^losetup -r ' "$JD/log")" -le 5 ]; }
check "M cd_mount gives up after a few refused attaches and mounts nothing" m_never
# BusyBox 1.37's timeout is `timeout [-s SIG] SECS PROG`; a stub that refuses the old `-t SECS` form
# shellcheck disable=SC1090,SC2016,SC2030,SC2031,SC2034,SC2155  # sourced fixtures, literal text, subshell-local variables
mkdir -p "$MR/tbin"
# shellcheck disable=SC2016  # the stub's text
printf '#!/bin/sh\necho "timeout $*" >> "%s/log"\ncase $1 in -t) exit 125 ;; esac\nshift\nexec "$@"\n' "$JD" > "$MR/tbin/timeout"; chmod +x "$MR/tbin/timeout"
# shellcheck disable=SC1090,SC2016,SC2030,SC2031,SC2034,SC2155  # sourced fixtures, literal text, subshell-local variables
m_timeout() { rm -f "$JD/log" "$MR/n" "$MR/failed"; [ "$( ( export R=$JR ARCA_WINE_USER=$(id -un); export PATH="$MR/tbin:$MR/bin:$JD/bin:$PATH"; eval "$JSTUB"; . "$MR/lib.sh"; cd_mount i /img/a.iso ) 2> /dev/null)" = /dev/loop8 ] && grep -q '^timeout 10 losetup -r' "$JD/log"; }
check "M cd_mount runs losetup under BusyBox 1.37 timeout syntax (timeout SECS losetup ...)" m_timeout
# the loop node is readable by the wine account once the image passed every check, and its old owner and mode come back on release
m_share() { m_run "$MR/lib.sh" > /dev/null 2>&1 && grep -q "^chgrp $(id -g) /dev/loop8" "$JD/log" && grep -q '^chmod 0640 /dev/loop8' "$JD/log" && [ -s "$JD/st/i.perm" ]; }
check "M cd_mount gives the wine account's group read access (0640) to the loop node after the checks" m_share
m_noshare() { l_swap "$LB/lib.sh" && ! grep -q '^ch\(grp\|mod\|own\) .*/dev/loop' "$JD/log"; }
check "M the loop node is not shared when a check detaches the image" m_noshare
# shellcheck disable=SC1090,SC2016,SC2030,SC2031,SC2034,SC2155  # sourced fixtures, literal text, subshell-local variables
m_unshare() { printf '/dev/loop8\n' > "$JD/st/i.loop"; printf '0:6:660\n' > "$JD/st/i.perm"; rm -f "$JD/log"; ( export R=$JR ARCA_WINE_USER=$(id -un); export PATH="$JD/bin:$PATH"; . "$MR/lib.sh"; cd_release i ) > /dev/null 2>&1; grep -q '^chown 0:6 /dev/loop8' "$JD/log" && grep -q '^chmod 660 /dev/loop8' "$JD/log" && grep -q '^losetup -d /dev/loop8' "$JD/log" && [ ! -e "$JD/st/i.perm" ]; }
check "M cd_release restores the loop node's owner, group and mode before detaching" m_unshare
# shellcheck disable=SC1090,SC2016,SC2030,SC2031,SC2034,SC2155  # sourced fixtures, literal text, subshell-local variables
sed 's|^    cd_share "\$1" "\$cm_dev"$||' "$MR/lib.sh" > "$MR/noshare.sh"
m_share_decoy() { m_run "$MR/noshare.sh" > /dev/null 2>&1 && grep -q '^chmod 0640 /dev/loop8' "$JD/log"; }
control "M control: the share assertion fails against a cd_mount that never shares the node" m_share_decoy
# shellcheck disable=SC1090,SC2016,SC2030,SC2031,SC2034,SC2155  # sourced fixtures, literal text, subshell-local variables
sed 's|^        cd_unshare "\$1" "\$dev"$||' "$MR/lib.sh" > "$MR/nounshare.sh"
# shellcheck disable=SC1090,SC2016,SC2030,SC2031,SC2034,SC2155  # sourced fixtures, literal text, subshell-local variables
m_unshare_decoy() { printf '/dev/loop8\n' > "$JD/st/i.loop"; printf '0:6:660\n' > "$JD/st/i.perm"; rm -f "$JD/log"; ( export R=$JR ARCA_WINE_USER=$(id -un); export PATH="$JD/bin:$PATH"; . "$MR/nounshare.sh"; cd_release i ) > /dev/null 2>&1; grep -q '^chmod 660 /dev/loop8' "$JD/log"; }
control "M control: the restore assertion fails against a cd_release that does not restore" m_unshare_decoy
# winsession: a session start keeps the drives run.sh --cd drives made (stop_wine); only stop unlinks them
WSD="$TMP/wsd"; rm -rf "$WSD"; mkdir -p "$WSD"
awk '/^stop_wine\(\) \{/{p=1} p{print} /^stop\(\) \{/{q=1} q&&/^}$/{exit}' "$WS" > "$WSD/stop.sh"
# shellcheck disable=SC1090,SC2016,SC2030,SC2031,SC2034,SC2155  # sourced fixtures, literal text, subshell-local variables
m_stop() { ( INSTALL_MARK=$WSD/mark; wineserver() { echo wineserver >> "$WSD/log"; }; wincd() { echo "wincd $*" >> "$WSD/log"; }; . "$1"; rm -f "$WSD/log"; "$2"; if [ "$3" = keep ]; then ! grep -q '^wincd eject' "$WSD/log" && grep -q '^wineserver' "$WSD/log"; else grep -q '^wincd eject' "$WSD/log"; fi ); }
check "M stop_wine (the session start) kills Wine and leaves the CD drive links alone" m_stop "$WSD/stop.sh" stop_wine keep
check "M stop (the session end) unlinks the discs" m_stop "$WSD/stop.sh" stop drop
m_sess_first() { [ "$(awk '/^session\(\) \{/{p=1;next} p&&NF{print $1; exit}' "$WS")" = stop_wine ]; }
check "M session starts with stop_wine, not the stop that ejects" m_sess_first
sed '/^session() {/,/^}/s/^    stop_wine$/    stop/' "$WS" > "$WSD/ws_old.sh"
m_sess_old() { [ "$(awk '/^session\(\) \{/{p=1;next} p&&NF{print $1; exit}' "$WSD/ws_old.sh")" = stop_wine ]; }
control "M control: the session-start assertion fails against a session that calls stop first" m_sess_old
# ---- N  remove --delete-bottles stays out of the wine home as root; the busy check resolves the lab path and sees root's sessions
# nrun <dir> <uid> <lab> args...: like wl, but with the lab named by the caller and a fake /proc root for lab_busy
nrun() {
    local d="$1" u="$2" lab="$3"; shift 3
    ARCA_WINLAB_PROC="$d/proc" ARCA_USER_SH="$d/user.sh" ARCA_PRIV="$d/helper" ARCA_WINLAB_SELF="${WL_RUN:-$WL}" ARCA_WINLAB_UID="$u" sh "${WL_RUN:-$WL}" "$@" --lab "$lab" > "$d/out" 2>&1
}
# mkbusy <dir>: a fake /proc with one process whose root is the lab's chroot (a root-owned Xorg that the wine account could not read)
mkbusy() { mkdir -p "$1/proc/4242"; ln -s "$(cd "$1/lab" && pwd -P)/root" "$1/proc/4242/root"; }
N1="$TMP/n1"; mkfix "$N1"; wl "$N1" 1001 bottle new One; wl "$N1" 1001 bottle new Two
ln -s "$N1/lab" "$N1/labalias"; mkbusy "$N1"
nrun "$N1" 0 "$N1/labalias" bottle switch Two; RC=$?
check "N a root caller's switch is refused while a session runs, though the lab is named through a link" test "$RC" != 0
check "N the refusal changed nothing: One is still active" test "$(cat "$N1/home/wine/active")" = One
nrun "$N1" 0 "$N1/labalias" bottle delete Two; RC=$?
check "N a root caller's delete is refused while a session runs" test "$RC" != 0 -a -d "$N1/home/wine/bottles/Two"
nrun "$N1" 0 "$N1/labalias" bottle new Three; RC=$?
check "N a root caller's new is refused while a session runs" test "$RC" != 0 -a ! -d "$N1/home/wine/bottles/Three"
rm -rf "$N1/proc/4242"
nrun "$N1" 0 "$N1/labalias" bottle switch Two; RC=$?
check "N control: with no session the same switch goes through" test "$RC" = 0 -a "$(cat "$N1/home/wine/active")" = Two
NJ="$TMP/n2"; mkfix "$NJ"; mkbusy "$NJ"
nrun "$NJ" 1001 "$NJ/lab" bottle new One; RC=$?
check "N a wine-account switch with the lab path given plainly still sees the session" test "$RC" != 0
# remove --delete-bottles
N3="$TMP/n3"; mkfix "$N3"; wl "$N3" 1001 bottle new One; wl "$N3" 1001 bottle new Two
mkdir -p "$N3/home/wine/added"; : > "$N3/home/wine/keep-me"
nrun "$N3" 0 "$N3/lab" remove --delete-bottles; RC=$?
check "N remove --delete-bottles succeeds" test "$RC" = 0
check "N it removed the bottles, the template and the links (no dangling link is left)" test ! -e "$N3/home/wine/bottles" -a ! -e "$N3/home/wine/prefix-template" -a ! -L "$N3/home/wine/.wine" -a ! -L "$N3/home/wine/added" -a ! -L "$N3/home/wine/desktop-held" -a ! -e "$N3/home/wine/active"
check "N the wine home itself is never removed" test -d "$N3/home/wine"
check "N the deletes inside the home went through the helper as the wine account" grep -q "wine-exec / .* wfs 'purge'" "$N3/helper.log"
N4="$TMP/n4"; mkfix "$N4"; wl "$N4" 1001 bottle new One; rm -rf "$N4/home/wine/prefix-template" ; mkdir -p "$N4/home/wine/prefix-template/drive_c"
nrun "$N4" 0 "$N4/lab" remove; RC=$?
check "N control: remove without --delete-bottles keeps the bottles and the template" test "$RC" = 0 -a -d "$N4/home/wine/bottles/One" -a -d "$N4/home/wine/prefix-template"

# ---- O  a Control Panel job holds a flock; a session start refuses meanwhile and leaves the job alone
OT=$(mktemp -d); trap 'rm -rf "$TMP" "$OT"' EXIT INT TERM; OL="$OT/o.lock"
WS="$REPO_DIR/windows_apps/winadd.sh"; WINSH="$REPO_DIR/windows_apps/win.sh"; PLAYSH="$REPO_DIR/windows_apps/play.sh"
# o_hold <lock> <seconds>: a job that holds the lock; prints its pid after the lock is taken
o_hold() { rm -f "$OT/o.pid"; ( exec 9>> "$1"; flock -n 9 || exit 1; sh -c 'echo $$ > "$0"; exec sleep "$1"' "$OT/o.pid" "$2" ) & n=0; while [ ! -s "$OT/o.pid" ] && [ $n -lt 30 ]; do n=$((n + 1)); sleep 0.1; done; }
o_busy_refuses() { rm -f "$OT/o.pid" "$OL"; o_hold "$OL" 20; pid=$(cat "$OT/o.pid"); WINJOB_LOCK=$OL sh "$RS" --job-busy 2> "$OT/o.err"; rc=$?; kill -0 "$pid" 2> /dev/null; alive=$?; kill "$pid" 2> /dev/null; wait 2> /dev/null; [ $rc = 75 ] && [ $alive = 0 ] && grep -q 'job' "$OT/o.err"; }
check "O run.sh --job-busy exits 75 with a message while a job holds the lock, and the job is untouched" o_busy_refuses
o_idle_ok() { rm -f "$OL"; WINJOB_LOCK=$OL sh "$RS" --job-busy 2> /dev/null && : > "$OL" && WINJOB_LOCK=$OL sh "$RS" --job-busy 2> /dev/null; }
check "O run.sh --job-busy is 0 with no lock file and with a lock file nobody holds (a crashed job leaves nothing stale)" o_idle_ok
# shellcheck disable=SC2016  # the sh -c text is expanded by that shell
check "O a job lock that is a link is never opened" sh -c 'rm -f "$1"; ln -s /dev/null "$1"; WINJOB_LOCK=$1 sh "$2" --job-busy' x "$OL" "$RS"
# the bottle jobs hold it and refuse a second one without touching the first one's work
o_wl_holds() { rm -f "$OL"; OB="$OT/ob"; mkfix "$OB"; WINJOB_LOCK=$OL wl "$OB" 0 bottle new One; WINJOB_LOCK=$OL wl "$OB" 0 bottle new Two; rc=$?
    o_hold "$OL" 20; pid=$(cat "$OT/o.pid"); WINJOB_LOCK=$OL wl "$OB" 0 bottle new Three; rc3=$?; kill -0 "$pid" 2> /dev/null; alive=$?; kill "$pid" 2> /dev/null; wait 2> /dev/null
    [ $rc = 0 ] && [ $rc3 != 0 ] && [ $alive = 0 ] && grep -q 'another Wine Cellar job' "$OB/out" && [ ! -e "$OB/home/wine/bottles/Three" ]; }
check "O arca-winlab bottle new takes the lock (a second job is refused, the first is untouched) and runs when it is free" o_wl_holds
# shellcheck disable=SC2016  # the sh -c text is expanded by that shell
check "O the lock is held for the job's life: it is free again once arca-winlab has ended" sh -c 'WINJOB_LOCK=$1 sh "$2" --job-busy' x "$OL" "$RS"
# shellcheck disable=SC2016  # the sh -c text is expanded by that shell
check "O win.sh and play.sh ask run.sh --job-busy before they take the framebuffer or set the restore trap" sh -c 'for f in "$@"; do awk "/--job-busy/{j=NR} /^trap restore EXIT/{t=NR} END{exit !(j && t && j<t)}" "$f" || exit 1; done' x "$WINSH" "$PLAYSH"
# a lock file the OTHER account made: this account cannot write it (sticky /tmp, fs.protected_regular: an O_CREAT or append open fails). Mode 0444 models it.
o_hold_ro() { rm -f "$OT/o.pid"; ( exec 9< "$1"; flock -n 9 || exit 1; sh -c 'echo $$ > "$0"; exec sleep "$1"' "$OT/o.pid" "$2" ) & n=0; while [ ! -s "$OT/o.pid" ] && [ $n -lt 30 ]; do n=$((n + 1)); sleep 0.1; done; }
o_foreign() { rm -f "$OL"; OB="$OT/of"; mkfix "$OB"; : > "$OL"; chmod 444 "$OL"; WINJOB_LOCK=$OL wl "$OB" 0 bottle new One; rc=$?; chmod 644 "$OL"
    [ $rc = 0 ] && [ -d "$OB/home/wine/bottles/One" ]; }
check "O a job still takes the lock when the file is one this account cannot write (made by the other account)" o_foreign
o_foreign_held() { rm -f "$OL"; OB="$OT/of2"; mkfix "$OB"; : > "$OL"; chmod 444 "$OL"; o_hold_ro "$OL" 20; pid=$(cat "$OT/o.pid"); WINJOB_LOCK=$OL wl "$OB" 0 bottle new One; rc=$?; kill "$pid" 2> /dev/null; wait 2> /dev/null; chmod 644 "$OL"
    [ $rc != 0 ] && grep -q 'another Wine Cellar job' "$OB/out"; }
check "O on that file a held lock is still refused (the lock is real, not skipped)" o_foreign_held
o_created() { rm -f "$OL"; OB="$OT/of3"; mkfix "$OB"; WINJOB_LOCK=$OL wl "$OB" 0 bottle new One; [ -f "$OL" ] && [ "$(stat -c %a "$OL")" = 666 ]; }
check "O a lock file this job creates is mode 666, so the other account can open it" o_created
check "O winadd.sh takes the lock itself (see winadd_test group J)" test -n "$(grep -F 'job_hold' "$WS")"
check "O the launcher shows a notice for exit status 75 of a privileged tile" grep -q 'WEXITSTATUS(status) == 75' "$REPO_DIR/native_apps/app_launcher/app_launcher.c"
# A privileged tile's exec= only names the helper: a launcher running as root must take the wine-launch path too.
o_no_root_guard() { ! grep 'app->privileged' "$1" | grep -q 'geteuid'; }
check "O the launcher starts a privileged tile through wine-launch whether or not it runs as root" o_no_root_guard "$REPO_DIR/native_apps/app_launcher/app_launcher.c"
printf '%s\n' '        if (app->privileged && geteuid() != 0 && launcher_priv_argv(stem, pv, 4) > 0) {' > "$TMP/root-guard-decoy.c"
control "O control: a root guard on the privileged branch is seen" o_no_root_guard "$TMP/root-guard-decoy.c"

echo ""
echo "arca_winlab_test: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
