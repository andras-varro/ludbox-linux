#!/bin/bash
#
# arca_screen_mirror_test.sh — regression for device-files/screen-mirror, the boot script of the
# screen mirror.
#
#   A  key absent, off, or in a missing config: start exits 0, writes no password, starts nothing
#   B  key on with a valid password file: start leaves it untouched and starts the daemon with
#      --password-file and --www; a second start does not start another; status says running
#   C  key on with no usable password (absent, empty, first line over 8 characters): start exits
#      nonzero with one stderr line and starts nothing
#   D  stop ends the daemon and removes the pid file; status is nonzero afterwards
#   E  key on with a missing binary, a missing www or a daemon that dies: nonzero, exactly one
#      stderr line; status is nonzero
#
# Host-only, no device, no root: the daemon is a stub script, every path comes from the
# MIRROR_* environment overrides. What it cannot see: BusyBox sleep on a unit.
# Run it:
#   ./tests/arca_screen_mirror_test.sh        (from the repo root; in WSL on a Windows host)

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
INIT="$REPO_DIR/device-files/screen-mirror"

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
PASS=0
FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }

TMP=$(mktemp -d)
trap 'kill_all; rm -rf "$TMP"' EXIT INT TERM

kill_all() {
    local f
    for f in "$TMP"/*/run/screen-mirror.pid; do
        [ -f "$f" ] && kill "$(cat "$f")" 2>/dev/null
    done
    return 0
}

# fixn <name> <config line|->: a fresh root with a stub daemon that records its arguments
fixn() {
    F="$TMP/$1"
    rm -rf "$F"; mkdir -p "$F/dir/www" "$F/run"
    if [ "$2" = - ]; then : > "$F/conf"; else printf 'other=1\n%s\n' "$2" > "$F/conf"; fi
    cat > "$F/dir/arca_mirror" << 'STUB'
#!/bin/sh
echo "$*" > "$0.args"
trap 'kill $!; exit 0' TERM
sleep 300 &
wait
STUB
    chmod +x "$F/dir/arca_mirror"
}

PW=Ab3x9

# fix <name> <config line|->: fixn plus a valid password, as the Control Panel writes it
fix() {
    fixn "$@"
    ( umask 077; printf '%s\n' "$PW" > "$F/dir/password" )
}

sm() {
    MIRROR_CONFIG="$F/conf" MIRROR_DIR="$F/dir" MIRROR_RUNDIR="$F/run" "$@"
}

run() {   # run <action>: sets RC, OUT, ERR
    OUT=$(sm sh "$INIT" "$1" 2> "$F/err"); RC=$?
    ERR=$(cat "$F/err")
}

nlines() { if [ -z "$1" ]; then echo 0; else printf '%s\n' "$1" | wc -l | tr -d ' '; fi; }
mode() { stat -c %a "$1"; }

echo "A  key off"
fixn a1 -
run start
check "A1 no key: exit 0" test "$RC" -eq 0
check "A1 no key: no daemon, no password" bash -c "[ ! -e '$F/dir/password' ] && [ ! -e '$F/dir/arca_mirror.args' ]"
fixn a2 screen_mirror=off
run start
check "A2 off: exit 0, no password" bash -c "[ $RC -eq 0 ] && [ ! -e '$F/dir/password' ]"
check "A2 off: no daemon" test ! -e "$F/dir/arca_mirror.args"
fixn a3 screen_mirror=onx
run start
check "A3 any other value is off" bash -c "[ $RC -eq 0 ] && [ ! -e '$F/dir/password' ]"
fixn a4 -
rm -f "$F/conf"
run start
check "A4 no config file: exit 0" test "$RC" -eq 0

echo "B  key on, password present"
fix b1 screen_mirror=on
run start
check "B1 start exits 0 with no stderr" bash -c "[ $RC -eq 0 ] && [ -z '$ERR' ]"
check "B2 the password file is untouched" test "$(cat "$F/dir/password")" = "$PW"
check "B2 password mode is still 0600" test "$(mode "$F/dir/password")" = 600
check "B3 daemon is running" kill -0 "$(cat "$F/run/screen-mirror.pid")"
check "B3 daemon got the password file and the www dir" grep -q -- "--password-file $F/dir/password --www $F/dir/www" "$F/dir/arca_mirror.args"
P1=$(cat "$F/run/screen-mirror.pid")
run start
check "B4 a second start keeps the same daemon" test "$(cat "$F/run/screen-mirror.pid")" = "$P1"
run status
check "B5 status exits 0 when running" test "$RC" -eq 0
check "B5 status output never carries the password" bash -c "! echo '$OUT' | grep -q '$PW'"

echo "C  key on, no usable password"
fixn c1 screen_mirror=on
run start
check "C1 no password file: nonzero, exactly one stderr line" bash -c "[ $RC -ne 0 ] && [ $(nlines "$ERR") -eq 1 ]"
check "C1 no daemon, no pid file, no password created" bash -c "[ ! -e '$F/dir/arca_mirror.args' ] && [ ! -e '$F/run/screen-mirror.pid' ] && [ ! -e '$F/dir/password' ]"
: > "$F/dir/password"
run start
check "C2 empty password file: nonzero, one stderr line, no daemon" bash -c "[ $RC -ne 0 ] && [ $(nlines "$ERR") -eq 1 ] && [ ! -e '$F/dir/arca_mirror.args' ]"
printf 'abcdefghi\n' > "$F/dir/password"
run start
check "C3 first line over 8 characters: nonzero, one stderr line, no daemon" bash -c "[ $RC -ne 0 ] && [ $(nlines "$ERR") -eq 1 ] && [ ! -e '$F/dir/arca_mirror.args' ]"
printf 'abcdefgh\n' > "$F/dir/password"
run start
check "C4 exactly 8 characters starts" bash -c "[ $RC -eq 0 ] && [ -e '$F/dir/arca_mirror.args' ]"
run stop
fixn c5 screen_mirror=off
run start
check "C5 key off with no password file: exit 0, nothing started" bash -c "[ $RC -eq 0 ] && [ ! -e '$F/dir/arca_mirror.args' ]"

echo "D  stop"
fix d1 screen_mirror=on
run start
P=$(cat "$F/run/screen-mirror.pid")
run stop
check "D1 stop exits 0" test "$RC" -eq 0
check "D1 the pid file is gone" test ! -e "$F/run/screen-mirror.pid"
check "D1 the process is gone" bash -c "! kill -0 $P 2>/dev/null"
run status
check "D2 status is nonzero when stopped" test "$RC" -ne 0
run stop
check "D3 stop when stopped exits 0" test "$RC" -eq 0

echo "E  failures with the key on"
fix e1 screen_mirror=on
rm -f "$F/dir/arca_mirror"
run start
check "E1 missing binary: nonzero" test "$RC" -ne 0
check "E1 exactly one stderr line" test "$(nlines "$ERR")" -eq 1
run status
check "E1 status is nonzero" test "$RC" -ne 0
fix e2 screen_mirror=on
rmdir "$F/dir/www"
run start
check "E2 missing www: nonzero, one stderr line" bash -c "[ $RC -ne 0 ] && [ $(nlines "$ERR") -eq 1 ]"
fix e3 screen_mirror=on
printf '#!/bin/sh\necho boom >&2\nexit 3\n' > "$F/dir/arca_mirror"
run start
check "E3 a daemon that exits at once: nonzero, one stderr line" bash -c "[ $RC -ne 0 ] && [ $(nlines "$ERR") -eq 1 ]"
check "E3 no pid file is left" test ! -e "$F/run/screen-mirror.pid"
run bogus
check "E5 an unknown action is refused" test "$RC" -ne 0

echo "F  remote control key"
mkdir -p "$TMP/bin"
cat > "$TMP/bin/modprobe" << 'STUB'
#!/bin/sh
echo "$*" >> "$MIRROR_DIR/modprobe.log"
STUB
chmod +x "$TMP/bin/modprobe"
fix f1 screen_mirror=on
PATH="$TMP/bin:$PATH" run start
check "F1 control key absent: exit 0" test "$RC" -eq 0
check "F1 no --control and no modprobe" bash -c "! grep -q -- '--control' '$F/dir/arca_mirror.args' && [ ! -e '$F/dir/modprobe.log' ]"
fix f2 "screen_mirror=on
screen_mirror_control=on"
PATH="$TMP/bin:$PATH" run start
check "F2 control on: exit 0, no stderr" bash -c "[ $RC -eq 0 ] && [ -z '$ERR' ]"
check "F2 the daemon got --control after the other arguments" grep -q -- "--password-file $F/dir/password --www $F/dir/www --control" "$F/dir/arca_mirror.args"
check "F2 uinput was loaded" grep -qx "uinput" "$F/dir/modprobe.log"
fix f3 "screen_mirror=on
screen_mirror_control=onx"
PATH="$TMP/bin:$PATH" run start
check "F3 any other value is off" bash -c "! grep -q -- '--control' '$F/dir/arca_mirror.args' && [ ! -e '$F/dir/modprobe.log' ]"
fix f4 "screen_mirror=off
screen_mirror_control=on"
PATH="$TMP/bin:$PATH" run start
check "F4 control without the mirror: nothing starts" bash -c "[ $RC -eq 0 ] && [ ! -e '$F/dir/arca_mirror.args' ] && [ ! -e '$F/dir/modprobe.log' ]"
fix f5 "screen_mirror=on
screen_mirror_control=on"
mkdir -p "$TMP/nomod"
printf '#!/bin/sh\nexit 1\n' > "$TMP/nomod/modprobe"; chmod +x "$TMP/nomod/modprobe"
PATH="$TMP/nomod:$PATH" run start
check "F5 a failing modprobe is not fatal here: the daemon decides" test "$RC" -eq 0
fix f6 "screen_mirror=on
screen_mirror_control=on"
printf '#!/bin/sh\necho "no uinput" >&2\nexit 1\n' > "$F/dir/arca_mirror"
PATH="$TMP/bin:$PATH" run start
check "F6 a daemon that cannot make its devices: nonzero, one stderr line" bash -c "[ $RC -ne 0 ] && [ $(nlines "$ERR") -eq 1 ]"

echo ""
echo "$PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
