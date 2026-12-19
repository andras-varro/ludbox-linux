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
ln -s ../elsewhere/x "$D/r/opt/games/arca_priv"; ln -s ../../../../elsewhere/x "$D/r/sys/class/leds/backlight/brightness"
mkdir -p "$D/r/var/log"; ln -s ../../elsewhere "$D/r/var/log/arca"
run "$D" "$PERMS"
d_links() { ! grep -q 'arca_priv\|leds/backlight\|var/log/arca' "$D/calls" && [ "$(stat -c %a "$D/r/elsewhere/x")" = 644 ] && [ "$(stat -c %a "$D/r/elsewhere")" = 755 ]; }
check "D links are not followed (no chown/chgrp/chmod through them)" d_links
DF="$TMP/df"; mkfix "$DF"
rm "$DF/r/opt/games/arca_priv" "$DF/r/sys/class/leds/backlight/brightness"; mkdir -p "$DF/r/elsewhere" "$DF/r/var/log"; : > "$DF/r/elsewhere/x"
ln -s ../elsewhere/x "$DF/r/opt/games/arca_priv"; ln -s ../../../../elsewhere/x "$DF/r/sys/class/leds/backlight/brightness"; ln -s ../../elsewhere "$DF/r/var/log/arca"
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

echo ""
echo "arca_perms_test: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
