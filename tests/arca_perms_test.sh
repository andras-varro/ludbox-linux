#!/bin/bash
#
# arca_perms_test.sh — regression for device-files/arca-perms, the boot preparation for the unprivileged user.
#
#   A  a unit with the user (as the image makes it): data, log and .config/arca appear, made through su as that
#      user; /var/log/arca is root 0755; the sysfs files get the user's group and g+w; the helper is root:arcapriv 4750;
#      root chowns nothing below the user's home
#   B  a second run changes nothing (same tree, same modes)
#   C  a unit with no such user (the old model): exit 0 and nothing created, no su, no chgrp
#   D  never follows a link: a sysfs node, /var/log/arca and the helper that are links are left alone
#   E  the Windows folders (data/windows, the wine home's apps) made as their owners, group media, 2775
#
# Every group has a negative control: the same assertion against a decoy copy of the script that breaks the rule must FAIL.
# ARCA_PERMS_SRC names a different script (used to count the failures against the pre-change one).
#
# Host-only, no device, no root: su, chown and chgrp are stubs that record their calls.
# What it cannot see: that BusyBox su keeps the groups and that the sysfs files are group-writable afterwards.

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
PERMS="${ARCA_PERMS_SRC:-$REPO_DIR/device-files/arca-perms}"

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
control() { local d="$1"; shift; if "$@"; then bad "$d (the assertion passed against a decoy)"; else ok "$d"; fi; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM

# mkfix <dir> [user]: a root tree; with user=0 the passwd file has no app user
# shellcheck disable=SC2016  # the stub bodies are script text, expanded when the stub runs
mkfix() {
    local d="$1"
    rm -rf "$d"; mkdir -p "$d/bin" "$d/r/etc" "$d/r/opt/games" "$d/r/home/arca" \
        "$d/r/sys/class/leds/backlight" "$d/r/sys/devices/system/cpu/cpu0/cpufreq"
    printf 'root:x:0:0:root:/home/root:/bin/sh\n' > "$d/r/etc/passwd"
    printf 'root:x:0:\narca:x:1000:arca\narcapriv:x:100:arca\n' > "$d/r/etc/group"
    [ "${2:-1}" = 1 ] && echo "arca:x:1000:1000::/home/arca:/bin/sh" >> "$d/r/etc/passwd"
    : > "$d/r/opt/games/arca_priv"
    : > "$d/r/sys/class/leds/backlight/brightness"; : > "$d/r/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"
    chmod 0644 "$d/r/sys/class/leds/backlight/brightness"
    printf '#!/bin/sh\necho "su $*" >> "%s/calls"\nshift 3; exec sh "$@"\n' "$d" > "$d/bin/su"
    printf '#!/bin/sh\necho "chown $*" >> "%s/calls"\n' "$d" > "$d/bin/chown"
    printf '#!/bin/sh\necho "chgrp $*" >> "%s/calls"\n' "$d" > "$d/bin/chgrp"
    chmod +x "$d/bin/su" "$d/bin/chown" "$d/bin/chgrp"
    : > "$d/calls"
}
run() { # <dir> <script>
    ARCA_ROOT="$1/r" ARCA_SU="$1/bin/su" ARCA_CHOWN="$1/bin/chown" ARCA_CHGRP="$1/bin/chgrp" sh "$2" > "$1/out" 2>&1
}
snap() { (cd "$1/r" && find . | sort | while read -r f; do echo "$f $(stat -c %a "$f")"; done); }

# decoys: each breaks one rule of the script
# shellcheck disable=SC2016  # sed script text: the $ are literal patterns of the decoy edit
sed 's|"\$SU" -s /bin/sh "\$ARCA_USER" -c .mkdir -p "\$@". sh|mkdir -p|' "$PERMS" > "$TMP/d-nosu.sh"
sed 's|\[ ! -L "\$p" \] && ||; s|if \[ ! -L "\$R/var/log/arca" \]; then|if true; then|; s| && \[ ! -L "\$R/opt/games/arca_priv" \]||' "$PERMS" > "$TMP/d-follow.sh"
# shellcheck disable=SC2016  # sed script text: the $ are literal patterns of the decoy edit
sed 's|^\[ -n "\$ARCA_HOME" \] \|\| exit 0|ARCA_HOME=${ARCA_HOME:-/home/arca}|' "$PERMS" > "$TMP/d-nouser.sh"

A="$TMP/a"; mkfix "$A"; run "$A" "$PERMS"; RC=$?
a_dirs() { [ -d "$A/r/home/arca/data" ] && [ -d "$A/r/home/arca/log" ] && [ -d "$A/r/home/arca/.config/arca" ]; }
a_su() { grep -q '^su -s /bin/sh arca -c' "$A/calls"; }
a_noroothome() { ! grep -q '^chown .*/home/arca' "$A/calls"; }
a_logdir() { [ "$(stat -c %a "$A/r/var/log/arca")" = 755 ] && grep -q 'chown root:root .*/var/log/arca' "$A/calls"; }
a_sysfs() { grep -q "chgrp arca .*leds/backlight/brightness" "$A/calls" && grep -q "chgrp arca .*scaling_governor" "$A/calls" && [ "$(stat -c %a "$A/r/sys/class/leds/backlight/brightness")" = 664 ]; }
a_helper() { grep -q 'chown root:arcapriv .*arca_priv' "$A/calls" && [ "$(stat -c %a "$A/r/opt/games/arca_priv")" = 4750 ]; }
check "A exit 0" test "$RC" = 0
check "A the user's directories exist" a_dirs
check "A they were made through su as the user" a_su
check "A root chowns nothing below the user's home" a_noroothome
check "A /var/log/arca is root 0755" a_logdir
check "A sysfs files carry the user's group and g+w" a_sysfs
check "A the helper is root:arcapriv 4750" a_helper
DN="$TMP/dn"; mkfix "$DN"; run "$DN" "$TMP/d-nosu.sh"
control "A control: a decoy that skips su makes no su call" grep -q '^su ' "$DN/calls"

S1=$(snap "$A"); run "$A" "$PERMS"; S2=$(snap "$A")
check "B a second run changes nothing" test "$S1" = "$S2"

C="$TMP/c"; mkfix "$C" 0; run "$C" "$PERMS"; RCC=$?
c_none() { [ ! -e "$C/r/home/arca/data" ] && [ ! -s "$C/calls" ] && [ ! -d "$C/r/var/log/arca" ]; }
check "C no user: exit 0" test "$RCC" = 0
check "C no user: nothing created, no su, no chgrp" c_none
CD="$TMP/cd"; mkfix "$CD" 0; run "$CD" "$TMP/d-nouser.sh"
control "C control: a decoy that ignores the missing user acts" test ! -s "$CD/calls"

D="$TMP/d"; mkfix "$D"
rm "$D/r/opt/games/arca_priv" "$D/r/sys/class/leds/backlight/brightness"
mkdir -p "$D/r/elsewhere"; : > "$D/r/elsewhere/x"
ln -s ../elsewhere/x "$D/r/opt/games/arca_priv"; ln -s ../../../../../elsewhere/x "$D/r/sys/class/leds/backlight/brightness"
mkdir -p "$D/r/var/log"; ln -s ../../elsewhere "$D/r/var/log/arca"
run "$D" "$PERMS"
d_links() { ! grep -q 'arca_priv\|leds/backlight\|var/log/arca' "$D/calls" && [ "$(stat -c %a "$D/r/elsewhere/x")" = 644 ] && [ "$(stat -c %a "$D/r/elsewhere")" = 755 ]; }
check "D links are not followed (no chown/chgrp/chmod through them)" d_links
DF="$TMP/df"; mkfix "$DF"
rm "$DF/r/opt/games/arca_priv" "$DF/r/sys/class/leds/backlight/brightness"; mkdir -p "$DF/r/elsewhere" "$DF/r/var/log"; : > "$DF/r/elsewhere/x"
ln -s ../elsewhere/x "$DF/r/opt/games/arca_priv"; ln -s ../../../../../elsewhere/x "$DF/r/sys/class/leds/backlight/brightness"; ln -s ../../elsewhere "$DF/r/var/log/arca"
run "$DF" "$TMP/d-follow.sh"
control "D control: a decoy that follows links reaches the targets" test "$(stat -c %a "$DF/r/elsewhere")" = 755 -a "$(stat -c %a "$DF/r/elsewhere/x")" = 644

# E the Windows folders: with a wine account and a media group the installer folder and the tiles folder are
# made as their owners, group media, 2775; without a wine account nothing of the kind appears
mkfix_wine() { # <dir>
    mkfix "$1"
    mkdir -p "$1/r/home/wine" "$1/r/usr/lib/arca"
    cp "$REPO_DIR/device-files/arca-user.sh" "$1/r/usr/lib/arca/user.sh"
    echo "wine:x:1001:1001::/home/wine:/bin/false" >> "$1/r/etc/passwd"
    printf 'media:x:101:arca,wine\n' >> "$1/r/etc/group"
}
# shellcheck disable=SC2016  # sed script text
sed 's|^    shared_dir "\$ARCA_USER" .*||; s|^    shared_dir "\$ARCA_WINE_USER" .*||' "$PERMS" > "$TMP/d-nowin.sh"
E="$TMP/e"; mkfix_wine "$E"; run "$E" "$PERMS"
e_dirs() { [ "$(stat -c %a "$E/r/home/arca/data/windows")" = 2775 ] && [ "$(stat -c %a "$E/r/home/wine/apps")" = 2775 ]; }
e_su() { grep -q '^su -s /bin/sh wine -c' "$E/calls" && grep -q '^su -s /bin/sh arca -c' "$E/calls"; }
e_grp() { [ "$(grep -c 'chgrp media .*/data/windows\|chgrp media .*/home/wine/apps' "$E/calls")" = 2 ]; }
check "E installer folder and tiles folder exist, mode 2775" e_dirs
check "E made through su as the arca and the wine account" e_su
check "E group media set on both" e_grp
EN="$TMP/en"; mkfix_wine "$EN"; run "$EN" "$TMP/d-nowin.sh"
control "E control: a decoy that skips the folders makes none" test -d "$EN/r/home/wine/apps"
EA="$TMP/ea"; mkfix "$EA"; run "$EA" "$PERMS"
check "E no wine account: no windows folder, no apps folder" test ! -e "$A/r/home/arca/data/windows" -a ! -e "$EA/r/home/wine"

# F the one-time move of root-era user data (/home/root/data/*) to the user's data directory: everything the
# user's apps read moves; root's own state (ssh, update, clock) and the log mount point never do
RD=home/root/data
mkfix_root() { # <dir>
    mkfix "$1"
    mkdir -p "$1/r/$RD/retro/systems" "$1/r/$RD/ssh" "$1/r/$RD/update" "$1/r/home/root/log" "$1/r/$RD/photos"
    echo sys > "$1/r/$RD/retro/systems/c64.sys"; echo k > "$1/r/$RD/ssh/key"; echo u > "$1/r/$RD/update/w"
    echo 12 > "$1/r/$RD/clock"; echo L > "$1/r/home/root/log/respawn.log"; echo p > "$1/r/$RD/photos/a.jpg"
    echo "title=x" > "$1/r/$RD/customization.conf"; echo hid > "$1/r/$RD/.hidden"
}
FM=etc/arca/root-data-moved
F="$TMP/f"; mkfix_root "$F"; run "$F" "$PERMS"
f_moved() { [ "$(cat "$F/r/opt/arca/retro/systems/c64.sys")" = sys ] && [ -f "$F/r/home/arca/data/photos/a.jpg" ] && [ -f "$F/r/home/arca/data/customization.conf" ] && [ -f "$F/r/home/arca/data/.hidden" ] && [ ! -e "$F/r/$RD/retro" ] && [ ! -e "$F/r/$RD/photos" ]; }
f_system() { [ -f "$F/r/$RD/ssh/key" ] && [ -f "$F/r/$RD/update/w" ] && [ -f "$F/r/$RD/clock" ] && [ ! -e "$F/r/home/arca/data/ssh" ] && [ ! -e "$F/r/home/arca/data/update" ] && [ ! -e "$F/r/home/arca/data/clock" ]; }
f_log() { [ "$(cat "$F/r/home/root/log/respawn.log")" = L ] && [ ! -e "$F/r/home/arca/data/respawn.log" ]; }
f_chown() { grep -q '^chown -R -h arca:arca .*/home/arca/data/retro$' "$F/calls" && grep -q '^chown -R -h arca:arca .*/home/arca/data/photos$' "$F/calls"; }
f_logline() { grep -q 'moved .*retro' "$F/out" && [ "$(grep -c '^arca-perms: moved' "$F/out")" = 4 ]; }
check "F root-era data moved to the user's data directory (hidden files too)" f_moved
check "F root's own state (ssh, update, clock) stays" f_system
check "F the log mount point is untouched" f_log
check "F what moved is chowned to the user, links not followed (-R -h)" f_chown
check "F one log line per moved item" f_logline
check "F the marker is written" test -f "$F/r/$FM"
FS1=$(snap "$F"); : > "$F/calls"; run "$F" "$PERMS"
check "F a second run is a no-op (tree unchanged, no chown, no log line)" test "$(snap "$F")" = "$FS1" -a "$(grep -c '^chown -R' "$F/calls")" = 0 -a "$(grep -c 'moved' "$F/out")" = 0
sed 's|^root_data_move$||' "$PERMS" > "$TMP/d-nomove.sh"
FN="$TMP/fn"; mkfix_root "$FN"; run "$FN" "$TMP/d-nomove.sh"
control "F control: a decoy without the move leaves retro behind" test ! -e "$FN/r/$RD/retro"
# shellcheck disable=SC2016  # sed script text
sed 's|\[ -e "\$MARK" \] && return 0||' "$PERMS" > "$TMP/d-nomark.sh"
FR="$TMP/fr"; mkfix_root "$FR"; run "$FR" "$TMP/d-nomark.sh"; mkdir -p "$FR/r/$RD/retro"; echo again > "$FR/r/$RD/retro/new"; run "$FR" "$TMP/d-nomark.sh"
control "F control: a decoy without the marker moves again on a second run" test -e "$FR/r/$RD/retro/new"

# a name already in the destination is never overwritten: the old one is kept beside it
G="$TMP/g"; mkfix_root "$G"; mkdir -p "$G/r/home/arca/data/retro"; echo mine > "$G/r/home/arca/data/customization.conf"
run "$G" "$PERMS"
g_clash() { [ "$(cat "$G/r/home/arca/data/customization.conf")" = mine ] && [ "$(cat "$G/r/home/arca/data/customization.conf.root-era")" = "title=x" ] && [ "$(cat "$G/r/opt/arca/retro/systems/c64.sys")" = sys ] && [ -f "$G/r/home/arca/data/photos/a.jpg" ]; }
check "F a name already in the destination is kept, the old one moved aside as .root-era" g_clash
# shellcheck disable=SC2016  # sed script text
sed -e 's|^ *\[ -e "\$d" \] && d=.*||' -e 's|^ *if \[ -e "\$d" \] \|\| \[ -L "\$d" \]; then|            if false; then|' "$PERMS" > "$TMP/d-clobber.sh"
GC="$TMP/gc"; mkfix_root "$GC"; mkdir -p "$GC/r/home/arca/data"; echo mine > "$GC/r/home/arca/data/customization.conf"; run "$GC" "$TMP/d-clobber.sh"
control "F control: a decoy that ignores the clash overwrites the user's file" test "$(cat "$GC/r/home/arca/data/customization.conf")" = mine

# a symlink at the top level is refused, not followed
H="$TMP/h"; mkfix_root "$H"; mkdir -p "$H/r/elsewhere"; echo e > "$H/r/elsewhere/x"; ln -s ../../../elsewhere "$H/r/$RD/lnk"
run "$H" "$PERMS"
h_link() { [ -L "$H/r/$RD/lnk" ] && [ ! -e "$H/r/home/arca/data/lnk" ] && ! grep -q 'elsewhere' "$H/calls" && grep -q 'refused.*lnk' "$H/out"; }
check "F a symlink source is refused (left in place, logged, not chowned)" h_link
sed 's|\[ -L "\$s" \] \&\& {|false \&\& {|' "$PERMS" > "$TMP/d-link.sh"
HC="$TMP/hc"; mkfix_root "$HC"; mkdir -p "$HC/r/elsewhere"; ln -s ../../../elsewhere "$HC/r/$RD/lnk"; run "$HC" "$TMP/d-link.sh"
control "F control: a decoy that follows links moves the link" test -L "$HC/r/$RD/lnk"

# nothing to move (a fresh unit): silent, marker written
K="$TMP/k"; mkfix "$K"; run "$K" "$PERMS"
check "F fresh unit: no output, marker written" test ! -s "$K/out" -a -f "$K/r/$FM"


# L the shared retro folder /opt/arca/retro: cores and systems root-owned 0755, system and games setgid 2775 for the
# user's group; the shipped content of the older per-user layout moves there once (own marker), the user's games,
# saves and settings stay; a name the shared folder has wins (identical: dropped, different: kept as .old)
SH=opt/arca/retro; UD=home/arca/data/retro
mkfix_shared() { # <dir>
    mkfix "$1"
    mkdir -p "$1/r/$RD/retro/cores" "$1/r/$RD/retro/systems" "$1/r/$RD/retro/system/ep128emu" "$1/r/$RD/retro/roms/c64" "$1/r/$RD/retro/saves"
    echo core1 > "$1/r/$RD/retro/cores/a_libretro.so"; echo bios > "$1/r/$RD/retro/system/kick.rom"
    echo cfg > "$1/r/$RD/retro/system/ep128emu/c.cfg"; echo game > "$1/r/$RD/retro/roms/c64/g.d64"; echo sav > "$1/r/$RD/retro/saves/s.srm"
    [ "${2:-}" = own ] && { mkdir -p "$1/r/$UD/cores" "$1/r/$UD/systems"; echo core2 > "$1/r/$UD/cores/b_libretro.so"; echo sys2 > "$1/r/$UD/systems/x.sys"; }
    printf 'core=a_libretro.so\n' > "$1/r/$RD/retro/systems/c64.sys"
}
LM=etc/arca/retro-shared-moved
L="$TMP/l"; mkfix_shared "$L"; run "$L" "$PERMS"
l_dirs() { [ "$(stat -c %a "$L/r/$SH")" = 755 ] && [ "$(stat -c %a "$L/r/$SH/cores")" = 755 ] && [ "$(stat -c %a "$L/r/$SH/systems")" = 755 ] && [ "$(stat -c %a "$L/r/$SH/system")" = 2775 ] && [ "$(stat -c %a "$L/r/$SH/games")" = 2775 ]; }
l_own() { grep -q "^chown root:root .*/$SH/cores" "$L/calls" && grep -q "^chown root:arca .*/$SH/system" "$L/calls" && grep -q "^chown -R -h root:root .*/$SH/cores/a_libretro.so$" "$L/calls" && grep -q "^chown -R -h arca:arca .*/$SH/system/kick.rom$" "$L/calls"; }
l_moved() { [ "$(cat "$L/r/$SH/cores/a_libretro.so")" = core1 ] && [ "$(cat "$L/r/$SH/systems/c64.sys")" != "" ] && [ -f "$L/r/$SH/system/kick.rom" ] && [ -f "$L/r/$SH/system/ep128emu/c.cfg" ]; }
l_stay() { [ "$(cat "$L/r/$UD/roms/c64/g.d64")" = game ] && [ "$(cat "$L/r/$UD/saves/s.srm")" = sav ] && [ ! -e "$L/r/$UD/cores" ] && [ ! -e "$L/r/$UD/systems" ] && [ ! -e "$L/r/$UD/system" ]; }
check "L the shared folder has the modes: cores/systems 0755, system/games 2775" l_dirs
check "L cores and systems are chowned root, system to the user and group" l_own
check "L cores, systems and BIOS of both older layouts moved into the shared folder" l_moved
check "L the user's games and saves stay, the emptied source folders are gone" l_stay
check "L one log line per moved item, its own marker written" test "$(grep -c '^arca-perms: retro: moved' "$L/out")" = 4 -a -f "$L/r/$LM"
LS1=$(snap "$L"); : > "$L/calls"; run "$L" "$PERMS"
check "L a second run is a no-op (tree unchanged, no log line)" test "$(snap "$L")" = "$LS1" -a "$(grep -c 'moved' "$L/out")" = 0
LN="$TMP/ln"; mkfix_shared "$LN"; sed 's|^retro_shared_move$||' "$PERMS" > "$TMP/d-noshared.sh"; run "$LN" "$TMP/d-noshared.sh"
control "L control: a decoy without the move leaves the cores behind" test -e "$LN/r/$SH/cores/a_libretro.so"

# an existing marker from root_data_move does not stop it; a name the shared folder has wins
LC="$TMP/lc"; mkfix_shared "$LC" own; mkdir -p "$LC/r/$SH/cores"; echo core1 > "$LC/r/$SH/cores/a_libretro.so"; echo newer > "$LC/r/$SH/cores/b_libretro.so"
mkdir -p "$LC/r/etc/arca"; : > "$LC/r/$FM"; run "$LC" "$PERMS"
l_clash() { [ "$(cat "$LC/r/$SH/cores/b_libretro.so")" = newer ] && [ "$(cat "$LC/r/$UD/cores/b_libretro.so.old")" = core2 ] && [ ! -e "$LC/r/$RD/retro/cores/a_libretro.so" ] && [ "$(cat "$LC/r/$SH/cores/a_libretro.so")" = core1 ]; }
check "L a clash: identical old copy dropped, different one kept as .old, shared copy untouched" l_clash
# shellcheck disable=SC2016  # sed script text
sed 's|^ *if \[ -f "\$s" \] \&\& \[ -f "\$d" \] \&\& cmp -s "\$s" "\$d"; then|            if false; then|; s|elif mv "\$s" "\$s.old"; then|elif rm -f "$s"; then|' "$PERMS" > "$TMP/d-lclash.sh"
LD="$TMP/ld"; mkfix_shared "$LD" own; mkdir -p "$LD/r/$SH/cores"; echo newer > "$LD/r/$SH/cores/b_libretro.so"; run "$LD" "$TMP/d-lclash.sh"
control "L control: a decoy that deletes a differing old copy leaves no .old" test -e "$LD/r/$UD/cores/b_libretro.so.old"

# a symlink at the top level of a shipped folder is refused
LL="$TMP/ll"; mkfix_shared "$LL" own; mkdir -p "$LL/r/elsewhere"; echo e > "$LL/r/elsewhere/x"; ln -s ../../../../../elsewhere "$LL/r/$UD/cores/lnk"
run "$LL" "$PERMS"
l_link() { [ -L "$LL/r/$UD/cores/lnk" ] && [ ! -e "$LL/r/$SH/cores/lnk" ] && grep -q 'retro: refused.*cores/lnk' "$LL/out"; }
check "L a symlink in cores is refused: left in place and logged" l_link
sed 's|\[ -L "\$s" \] \&\& {|false \&\& {|' "$PERMS" > "$TMP/d-llink.sh"
LK="$TMP/lk"; mkfix_shared "$LK" own; mkdir -p "$LK/r/elsewhere"; ln -s ../../../../../elsewhere "$LK/r/$UD/cores/lnk"; run "$LK" "$TMP/d-llink.sh"
control "L control: a decoy that follows links moves the link" test -L "$LK/r/$UD/cores/lnk"

# a fresh unit: the folders exist, nothing is logged, the marker is written
LF="$TMP/lf"; mkfix "$LF"; run "$LF" "$PERMS"
check "L fresh unit: shared folders made, no output, marker written" test -d "$LF/r/$SH/games" -a ! -s "$LF/out" -a -f "$LF/r/$LM"
echo ""
echo "arca_perms_test: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
