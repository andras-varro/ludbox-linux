#!/bin/bash
#
# arca_perms_test.sh — regression for device-files/arca-perms, the boot script that creates the
# unprivileged app user and moves the settings into /var/lib/arca.
#
#   A  a unit that has none of it: the user and groups are made, the four state files move (a symlink stays
#      only for the two shell readers), ownership and modes are asserted, the stale lock goes
#   B  a second run changes nothing: no adduser/addgroup call, same files, same links
#   C  no user can be made (adduser fails): the state still moves, nothing is chowned to arca, exit 0
#   D  a state file that already exists is not overwritten by an old copy in /opt/games
#
# Every group has a negative control: the same assertion against a decoy script that breaks the rule must FAIL.
#
# Host-only, no device, no root (chown/chgrp/adduser/addgroup are stubs that record their calls).
# What it cannot see: that BusyBox adduser accepts those flags and that the sysfs files are writable by
# the group afterwards; only a unit shows that.

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
PERMS="$REPO_DIR/device-files/arca-perms"

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
PASS=0
FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
control() { local d="$1"; shift; if "$@"; then bad "$d (the assertion passed against a decoy)"; else ok "$d"; fi; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM

# stub <dir> <name> <body>: an executable in <dir>/bin
stub() { printf '#!/bin/sh\n%s\n' "$3" > "$1/bin/$2"; chmod +x "$1/bin/$2"; }

# mkfix <dir> [adduser-works]: an old unit, as a root tree
# shellcheck disable=SC2016  # the stub bodies are script text, expanded when the stub runs
mkfix() {
    local d="$1"
    rm -rf "$d"; mkdir -p "$d/bin" "$d/r/etc" "$d/r/opt/games" "$d/r/opt/arca/apps" "$d/r/tmp" \
        "$d/r/sys/class/leds/backlight" "$d/r/sys/devices/system/cpu/cpu0/cpufreq"
    printf 'root:x:0:0:root:/home/root:/bin/sh\n' > "$d/r/etc/passwd"
    printf 'root:x:0:\nvideo:x:44:\ninput:x:104:\naudio:x:29:\n' > "$d/r/etc/group"
    printf 'wifi=off\n' > "$d/r/opt/games/arca_config.conf"
    printf 'game_a\n' > "$d/r/opt/games/hidden_apps.list"
    printf 'game_b\ngame_c\n' > "$d/r/opt/games/app_order.list"
    printf 'list\n' > "$d/r/opt/games/grid_view"
    : > "$d/r/opt/games/scummvm.ini"; : > "$d/r/opt/games/arca_priv"
    : > "$d/r/sys/class/leds/backlight/brightness"
    : > "$d/r/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"
    : > "$d/r/tmp/.app_launcher.lock"; : > "$d/r/tmp/.other_keep"
    chmod 0644 "$d/r/sys/class/leds/backlight/brightness"
    stub "$d" chown 'echo "chown $*" >> "$0.calls"'
    stub "$d" chgrp 'echo "chgrp $*" >> "$0.calls"'
    # addgroup -g GID NAME is the only form the script uses; membership it edits in the group file itself
    stub "$d" addgroup 'echo "addgroup $*" >> "$0.calls"; [ "$1" = -g ] && echo "$3:x:$2:" >> "$ROOT/etc/group"; exit 0'
    if [ "${2:-1}" = 1 ]; then
        stub "$d" adduser 'echo "adduser $*" >> "$0.calls"; echo "arca:x:1000:1000::/home/arca:/bin/sh" >> "$ROOT/etc/passwd"'
    else
        stub "$d" adduser 'echo "adduser $*" >> "$0.calls"; exit 1'
    fi
}
# run <dir> [script]
run() {
    local d="$1" s="${2:-$PERMS}"
    ROOT="$d/r" ARCA_ROOT="$d/r" ARCA_CHOWN="$d/bin/chown" ARCA_CHGRP="$d/bin/chgrp" \
        ARCA_ADDUSER="$d/bin/adduser" ARCA_ADDGROUP="$d/bin/addgroup" ARCA_LOCKOWNER="$(id -un)" \
        dash "$s" start > "$d/out" 2> "$d/err"
    echo $? > "$d/rc"
}
calls() { cat "$1/bin"/*.calls 2> /dev/null; }
ncall() { calls "$1" | grep -c "^$2" ; }

# decoys: the rule broken in one place each
# shellcheck disable=SC2016  # the dollar signs are the script text being edited
sed 's/ && rm -f "\$GAMES\/\$f"$//' "$PERMS" > "$TMP/keep.sh"                                 # copies, never removes the old file
# shellcheck disable=SC2016
sed 's/ \&\& \[ ! -e "\$STATE\/\$f" \]; then/; then/' "$PERMS" > "$TMP/overwrite.sh"           # state file overwritten
# shellcheck disable=SC2016
sed 's/in_group "\$g" arca || //' "$PERMS" > "$TMP/regroup.sh"                                  # no membership check
# shellcheck disable=SC2016
sed 's/^        "\$CHGRP" arca "\$R\/opt\/arca\/apps"$/        :/' "$PERMS" > "$TMP/nogrp.sh"       # apps dir group not set
for f in keep overwrite regroup nogrp; do cmp -s "$PERMS" "$TMP/$f.sh" && { echo "decoy $f did not change the script"; exit 1; }; done

echo "A  an old unit"
mkfix "$TMP/a"; run "$TMP/a"
R=$TMP/a/r
a1() { [ "$(cat "$TMP/a/rc")" = 0 ] && grep -q '^arca:' "$R/etc/passwd" && grep -q '^arcapriv:x:1001' "$R/etc/group"; }
check "A1 exit 0, user arca and group arcapriv (gid 1001) exist" a1
a2() { local g; for g in video input audio arcapriv; do grep "^$g:" "$R/etc/group" | grep -q '[:,]arca\(,\|$\)' || return 1; done; }
check "A2 arca is a member of video, input, audio and arcapriv" a2
a3() { [ -f "$R/var/lib/arca/arca_config.conf" ] && [ "$(cat "$R/var/lib/arca/arca_config.conf")" = "wifi=off" ] \
    && [ -f "$R/var/lib/arca/hidden_apps.list" ] && [ -f "$R/var/lib/arca/app_order.list" ] && [ -f "$R/var/lib/arca/grid_view" ]; }
check "A3 the four state files moved into the state directory with their content" a3
a4() { [ -L "$R/opt/games/arca_config.conf" ] && [ -L "$R/opt/games/hidden_apps.list" ] \
    && [ ! -e "$R/opt/games/app_order.list" ] && [ ! -e "$R/opt/games/grid_view" ] \
    && [ "$(readlink "$R/opt/games/arca_config.conf")" = /var/lib/arca/arca_config.conf ]; }
check "A4 a symlink stays for the config and the hidden list only; the other two leave no trace" a4
control "A4c a script that copies without removing leaves a plain file at the old path" bash -c "
    d=$TMP/a4c; $(declare -f mkfix stub); $(declare -f run); TMP=$TMP PERMS=$PERMS; mkfix \$d; run \$d $TMP/keep.sh
    [ -L \$d/r/opt/games/arca_config.conf ]"
a5() { [ "$(stat -c %a "$R/var/lib/arca")" = 775 ] && [ "$(stat -c %a "$R/opt/arca/apps")" = 775 ] && [ "$(stat -c %a "$R/opt/games")" = 755 ]; }
check "A5 state dir 0775, apps dir 0775, /opt/games 0755" a5
a6() { calls "$TMP/a" | grep -qx "chown arca:arca $R/var/lib/arca" && calls "$TMP/a" | grep -qx "chown arca:arca $R/var/lib/arca/arca_config.conf" \
    && calls "$TMP/a" | grep -qx "chown arca:arca $R/opt/games/scummvm.ini" && calls "$TMP/a" | grep -qx "chown root:arcapriv $R/opt/games/arca_priv" \
    && calls "$TMP/a" | grep -qx "chgrp arca $R/opt/arca/apps" && calls "$TMP/a" | grep -qx "chgrp arca $R/sys/class/leds/backlight/brightness" \
    && calls "$TMP/a" | grep -qx "chgrp arca $R/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"; }
check "A6 ownership calls: state dir and files, scummvm.ini, the helper, apps dir group, backlight, governor" a6
a7() { [ "$(stat -c %a "$R/sys/class/leds/backlight/brightness")" = 664 ] && [ "$(stat -c %a "$R/opt/games/arca_priv")" = 4750 ]; }
check "A7 sysfs file g+w (0664) and the helper 4750" a7
a8() { [ ! -e "$R/tmp/.app_launcher.lock" ] && [ -e "$R/tmp/.other_keep" ]; }
check "A8 the stale instance lock is removed, a file that is not a lock stays" a8
a9() { ! calls "$TMP/a" | grep -q 'home/root'; }
check "A9 nothing under /home/root is touched" a9
control "A9c the apps-dir group assertion fails against a decoy that skips it" bash -c "
    d=$TMP/a9c; $(declare -f mkfix stub); $(declare -f run calls); TMP=$TMP PERMS=$PERMS; mkfix \$d; run \$d $TMP/nogrp.sh
    calls \$d | grep -qx \"chgrp arca \$d/r/opt/arca/apps\""

echo "B  second run"
cp -a "$TMP/a/r" "$TMP/a/snap"
: > "$TMP/a/bin/chown.calls"; : > "$TMP/a/bin/addgroup.calls"; : > "$TMP/a/bin/adduser.calls"
run "$TMP/a"
b1() { [ "$(cat "$TMP/a/rc")" = 0 ] && [ "$(ncall "$TMP/a" adduser)" = 0 ] && [ "$(ncall "$TMP/a" addgroup)" = 0 ]; }
check "B1 exit 0 and no adduser or addgroup call" b1
b2() { diff -r --no-dereference "$TMP/a/snap" "$R" > /dev/null; }
check "B2 the tree is unchanged (same files, links and content)" b2
b3() { [ "$(grep -o arca "$R/etc/group" | wc -l)" = 5 ]; }   # the arcapriv name, plus one member entry in each of the four groups
check "B3 arca is listed once in each of the four groups after two runs" b3
control "B1c a decoy with no membership check lists arca twice in a group" bash -c "
    d=$TMP/b1c; $(declare -f mkfix stub); $(declare -f run calls ncall); TMP=$TMP PERMS=$PERMS; mkfix \$d; run \$d; run \$d $TMP/regroup.sh
    [ \"\$(grep ^video: \$d/r/etc/group | grep -o arca | wc -l)\" = 1 ]"

echo "C  no user can be made"
mkfix "$TMP/c" 0; run "$TMP/c"
R=$TMP/c/r
c1() { [ "$(cat "$TMP/c/rc")" = 0 ] && ! grep -q '^arca:' "$R/etc/passwd" && ! calls "$TMP/c" | grep -q 'chown arca'; }
check "C1 exit 0, no arca user, nothing chowned to arca" c1
c2() { [ -f "$R/var/lib/arca/arca_config.conf" ] && [ "$(stat -c %a "$R/opt/arca/apps")" != 775 ]; }
check "C2 the state still moves and the apps dir is not opened to a group" c2

echo "D  an existing state file wins"
mkfix "$TMP/d"; mkdir -p "$TMP/d/r/var/lib/arca"; printf 'wifi=on\n' > "$TMP/d/r/var/lib/arca/arca_config.conf"; run "$TMP/d"
d1() { [ "$(cat "$TMP/d/r/var/lib/arca/arca_config.conf")" = "wifi=on" ]; }
check "D1 the config already in /var/lib/arca is not overwritten" d1
control "D1c a decoy that overwrites replaces it" bash -c "
    d=$TMP/d1c; $(declare -f mkfix stub); $(declare -f run); TMP=$TMP PERMS=$PERMS; mkfix \$d; mkdir -p \$d/r/var/lib/arca; printf 'wifi=on\n' > \$d/r/var/lib/arca/arca_config.conf; run \$d $TMP/overwrite.sh
    [ \"\$(cat \$d/r/var/lib/arca/arca_config.conf)\" = wifi=on ]"

echo
echo "passed $PASS, failed $FAIL"
[ "$FAIL" -eq 0 ]
