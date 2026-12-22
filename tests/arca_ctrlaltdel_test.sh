#!/bin/bash
#
# arca_ctrlaltdel_test.sh - regression for rootfs/board/arca/overlay/usr/sbin/arca-ctrlaltdel, the script init
# runs on Ctrl+Alt+Del:
#   A  an Xorg process exists: it is sent TERM, reboot is NOT run, one log line.
#   B  Xorg ignores TERM: it is sent KILL afterwards, reboot is still not run.
#   C  no Xorg: reboot runs, nothing is signalled, one log line.
# Group D is the negative control: a copy that always reboots must fail A and B.
#
# pidof, xkill (kill), logger, sleep and reboot are PATH stubs; the script's /sbin/reboot is rewritten to `reboot` in a
# scratch copy (the host's own /sbin/reboot must never run). Host-only, no device, no root.
#   ./tests/arca_ctrlaltdel_test.sh   (from the repo root, in WSL)

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
SUT="$REPO_DIR/rootfs/board/arca/overlay/usr/sbin/arca-ctrlaltdel"

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
PASS=0
FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
control() { local d="$1"; shift; if "$@"; then bad "$d (the assertion passed against a decoy)"; else ok "$d"; fi; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM
STUBS="$TMP/bin"
mkdir -p "$STUBS"

# pidof prints 4242 while $STATE/xorg exists; kill removes it unless it is a TERM and $STATE/stubborn exists.
cat > "$STUBS/pidof" <<'STUB'
#!/bin/sh
[ "$1" = Xorg ] && [ -e "$STATE/xorg" ] && { echo 4242; exit 0; }
exit 1
STUB
cat > "$STUBS/xkill" <<'STUB'
#!/bin/sh
echo "kill $*" >> "$STATE/calls"
sig=$1
if [ "$sig" = -TERM ] && [ -e "$STATE/stubborn" ]; then exit 0; fi
rm -f "$STATE/xorg"
STUB
cat > "$STUBS/logger" <<'STUB'
#!/bin/sh
echo "logger $*" >> "$STATE/calls"
STUB
cat > "$STUBS/sleep" <<'STUB'
#!/bin/sh
exit 0
STUB
cat > "$STUBS/reboot" <<'STUB'
#!/bin/sh
echo "reboot" >> "$STATE/calls"
STUB
chmod +x "$STUBS"/*

# prep <script>: a copy whose /sbin/reboot is the stub, whose kill (a shell builtin, so not stubbable) is xkill, and
# whose screen pidfile and arca_cad binary point into $TMP (the device's real paths are never touched here)
prep() { sed -e "s#/sbin/reboot#reboot#" -e "s#^kill -#xkill -#" \
    -e "s#^PIDFILE=.*#PIDFILE=$TMP/arca_cad.pid#" -e "s#^CAD=.*#CAD=$TMP/arca_cad#" "$1" > "$TMP/sut.sh"; }
# run <xorg|none> [stubborn]: runs the prepared copy with fresh state; calls land in $STATE/calls; exit status in $RC
run() {
    export STATE="$TMP/state"
    rm -rf "$STATE"; mkdir -p "$STATE"; : > "$STATE/calls"
    [ "$1" = xorg ] && : > "$STATE/xorg"
    [ "${2:-}" = stubborn ] && : > "$STATE/stubborn"
    PATH="$STUBS:$PATH" sh "$TMP/sut.sh" > "$TMP/out" 2>&1
    RC=$?
}
# waitcad: arca_cad is started detached, so give its stub a moment to log the call (real sleep, not the stub)
waitcad() { i=0; while [ "$i" -lt 30 ] && ! grep -q '^cad' "$TMP/state/calls" 2>/dev/null; do /bin/sleep 0.1; i=$((i + 1)); done; }
calls() { cat "$TMP/state/calls"; }
has() { calls | grep -q -- "$1"; }
lacks() { ! has "$1"; }
nlog() { [ "$(calls | grep -c '^logger ')" -eq 1 ]; }

prep "$SUT"
echo "A  Xorg present"
run xorg
check "TERM sent to the Xorg pid" has "kill -TERM 4242"
check "reboot not run" lacks "^reboot"
check "no KILL when Xorg left on TERM" lacks "kill -KILL"
check "one log line" nlog

echo "B  Xorg ignores TERM"
run xorg stubborn
check "KILL sent after the grace" has "kill -KILL 4242"
check "reboot not run" lacks "^reboot"

echo "C  no Xorg"
run none
check "reboot run" has "^reboot"
check "nothing signalled" lacks "^kill"
check "one log line" nlog

echo "E  screen up (live pid), pidfile 10 s old: a second chord reboots"
sleep 300 & LIVE=$!
sleep 0 & DEAD=$!; wait "$DEAD"
cat > "$TMP/arca_cad" <<'STUB'
#!/bin/sh
echo "cad $*" >> "$STATE/calls"
STUB
chmod +x "$TMP/arca_cad"
prep "$SUT"
printf '%s\n' "$LIVE" > "$TMP/arca_cad.pid"; touch -d '10 seconds ago' "$TMP/arca_cad.pid"
run none
check "reboot run" has "^reboot"
check "arca_cad not started again" lacks "^cad"

echo "F  screen up (live pid), pidfile fresh: key repeat, ignored"
printf '%s\n' "$LIVE" > "$TMP/arca_cad.pid"; touch "$TMP/arca_cad.pid"
run none
check "reboot not run" lacks "^reboot"
check "arca_cad not started again" lacks "^cad"
check "logged as ignored" has "ignored"
check "exit 0" [ "$RC" -eq 0 ]

echo "G  stale pidfile (dead pid), arca_cad present: it is started, no reboot"
printf '%s\n' "$DEAD" > "$TMP/arca_cad.pid"; touch "$TMP/arca_cad.pid"
run none
waitcad
check "arca_cad started" has "^cad"
check "reboot not run" lacks "^reboot"
check "nothing signalled" lacks "^kill"
check "exit 0" [ "$RC" -eq 0 ]
kill "$LIVE" 2>/dev/null
rm -f "$TMP/arca_cad" "$TMP/arca_cad.pid"

echo "D  negative control: a copy that always reboots"
printf '#!/bin/sh\nlogger -t x always\nexec /sbin/reboot\n' > "$TMP/always.sh"
prep "$TMP/always.sh"
run xorg
control "always-reboot copy fails 'reboot not run' with Xorg up" lacks "^reboot"
control "always-reboot copy fails 'TERM sent' with Xorg up" has "kill -TERM 4242"

echo
echo "$PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
