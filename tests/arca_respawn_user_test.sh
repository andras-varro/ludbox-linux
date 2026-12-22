#!/bin/bash
#
# arca_respawn_user_test.sh — regression for the respawn wrapper that device-files/arca-app writes:
# the app runs as the unprivileged user, never opens a path under the user's home as root, and a
# run of crashes ends at the root-owned rescue screen.
#
# Host-only, no device, no root. Run it:
#
#   wsl.exe -e bash -lc "cd /mnt/c/work/roomwizard && ./tests/arca_respawn_user_test.sh"
#
# WHAT IT COVERS: arca-app is run from a COPY whose /opt, /var and /usr/lib/arca paths point at a
# throwaway tree, with a STUB `su` (it logs its call, runs the script it is given, and refuses
# when told to; the script 'kill -9 -1' is only logged, because run for real it would kill every
# process of the test user), a stub arca_priv and a stub rescue binary. FAST_EXIT_SECS is cut to 1 and the
# crash back-off to 0 in the copy so the crash runs take seconds (the copy is checked for both).
#
#   A  the app's output lands in the user's app.log (written by the app, inside the user shell),
#      and not in the root-side app_stdout.log
#   B  the user's leftover processes are reaped (the stub logs it) BEFORE the app starts
#   C  `su` refusing starts nothing: no app.log, no app event; control: su WAS called
#   D  three fast exits start the rescue screen, directly as root (no su call names it)
#   E  slow exits (>= FAST_EXIT_SECS) never start it
#   G  the rescue screen's exit code: 0 retries, 1 backs off (no spin), 11 waits for the shutdown
#   F  a unit with no such user runs the app as root as before: no su call, root-side log
#
# NOT COVERED: that the real BusyBox su keeps the supplementary groups and execs in place, that
# the real `kill -9 -1` as the user is harmless to root's processes, and the rescue binary itself.
# ARCA_APP_SRC names a different arca-app (used to count the failures against the pre-change one).

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BB="${ARCA_TEST_BUSYBOX:-$HOME/busybox-new}"
if [ ! -x "$BB" ]; then
    echo "SKIP  no busybox at $BB (set ARCA_TEST_BUSYBOX)"; exit 0
fi

T="$(mktemp -d)"
SECS=$((100000 + $$))
# Cleanup kills only pids this test recorded (the app stub writes its own pid) and the wrapper
# named by the pidfile; it never matches a command line.
cleanup() {
    "$T/arca-app" stop >/dev/null 2>&1
    # shellcheck disable=SC2013  # one pid per line, written by this test: word splitting is the intent
    for p in $(cat "$T/pids" 2>/dev/null); do kill -9 "$p" 2>/dev/null; done
    [ -f "$T/var/run/arca-app.pid" ] && kill -9 "$(cat "$T/var/run/arca-app.pid")" 2>/dev/null
    rm -rf "$T"
}
trap cleanup EXIT

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
pass=0; fail=0
ok()  { pass=$((pass+1)); echo -e "  ${GREEN}PASS${NC}  $*"; }
bad() { fail=$((fail+1)); echo -e "  ${RED}FAIL${NC}  $*"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
control() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d (control)"; fi; }

mkdir -p "$T/bin" "$T/opt/arca" "$T/opt/games" "$T/var/run" "$T/var/log" "$T/etc" "$T/usr/lib/arca" "$T/home/u"
ln -s "$BB" "$T/bin/pidof"; ln -s "$BB" "$T/bin/killall"
cat > "$T/bin/start-stop-daemon" <<'SSD'
#!/bin/sh
while [ $# -gt 0 ]; do
    case "$1" in --pidfile) P=$2; shift ;; --exec) X=$2; shift ;; esac
    shift
done
"$X" >/dev/null 2>&1 &
echo $! > "$P"
SSD
cat > "$T/bin/su" <<'SU'
#!/bin/sh
# su -s /bin/sh <user> -c <script> [arg0 [arg1]]
echo "su $*" >> TDIR/su.log
[ -e TDIR/su.refuse ] && exit 1
shift 4
script=$1; shift
if [ "$script" = 'kill -9 -1' ]; then echo reap >> TDIR/events; exit 0; fi
exec sh -c "$script" "$@"
SU
cat > "$T/opt/games/arca_priv" <<'PRIV'
#!/bin/sh
exit 0
PRIV
cat > "$T/opt/games/arca_rescue" <<'RES'
#!/bin/sh
echo $$ >> TDIR/pids
echo rescue >> TDIR/events
c=$(cat TDIR/rescue.code 2>/dev/null); [ -n "$c" ] && exit "$c"
exec sleep SECSN
RES
sed -i "s#TDIR#$T#g; s#SECSN#$SECS#g" "$T/bin/su" "$T/opt/games/arca_rescue"
chmod +x "$T/bin/start-stop-daemon" "$T/bin/su" "$T/opt/games/arca_priv" "$T/opt/games/arca_rescue"
cp "$REPO_DIR/device-files/arca-user.sh" "$T/usr/lib/arca/user.sh"
export ARCA_ROOT="$T"
# the default user is named in one place (user.sh); the test follows it, never spells it
U=$(sh -c '. "$1"; printf %s "$ARCA_USER"' x "$REPO_DIR/device-files/arca-user.sh")

# shellcheck disable=SC2016  # sed pattern: the $((..)) is literal text to match in arca-app
sed -e "s#/opt/#$T/opt/#g" -e "s#/var/#$T/var/#g" -e "s#/usr/lib/arca/#$T/usr/lib/arca/#g" \
    -e "s#/proc/device-tree/compatible#$T/compat#g" \
    -e "s#^PATH=#PATH=$T/bin:#" \
    -e "s#^SU=su\$#SU=$T/bin/su#" \
    -e 's#^FAST_EXIT_SECS=5$#FAST_EXIT_SECS=1#' \
    -e 's#DELAY=\$((2 \* FAIL_COUNT))#DELAY=0#' \
    "${ARCA_APP_SRC:-$REPO_DIR/device-files/arca-app}" > "$T/arca-app"
chmod +x "$T/arca-app"
# the patched constants must be in the copy, or the crash scenarios would run at the real pace
check "the copy carries the shortened crash timing" \
    bash -c "grep -q '^FAST_EXIT_SECS=1' '$T/arca-app' && grep -q 'DELAY=0' '$T/arca-app'"

# app <body>: the configured app. It records its pid (for cleanup) and an 'app' event first.
set_app() {
    printf '#!/bin/sh\necho $$ >> %s/pids\necho app >> %s/events\n%s\n' "$T" "$T" "$1" > "$T/opt/arca/app_launcher"
    chmod +x "$T/opt/arca/app_launcher"
    echo "$T/opt/arca/app_launcher" > "$T/opt/arca/default-app"
    # the fallback is the launcher itself, so a crashing app never falls back to a different one
}
passwd_user() { echo "$U:x:1000:1000::$T/home/u:/bin/sh" > "$T/etc/passwd"; }
reset() {
    rm -f "$T/events" "$T/su.log" "$T/su.refuse" "$T/home/u/log/app.log" "$T/var/log/arca/app_stdout.log"
    rm -rf "$T/home/u/log"; touch "$T/events" "$T/su.log"
}
# waitfor <fixed string> <file> <seconds>
waitfor() {
    local i=0
    while [ "$i" -lt "$3" ]; do
        grep -qF -- "$1" "$2" 2>/dev/null && return 0
        sleep 1; i=$((i+1))
    done
    return 1
}
count() { grep -c -- "$1" "$2" 2>/dev/null || true; }
run() { timeout 60 "$T/arca-app" start >"$T/out.start" 2>&1; }
halt() { timeout 60 "$T/arca-app" stop >"$T/out.stop" 2>&1; }

# A and B: output into the user's log, reap before the app
passwd_user; reset
set_app 'echo hello-from-app; exec sleep '"$SECS"
run; waitfor hello "$T/home/u/log/app.log" 10; sleep 1
check "A the app's output is in the user's app.log" grep -q hello-from-app "$T/home/u/log/app.log"
check "A and not in the root-side app_stdout.log" bash -c "! grep -qs hello-from-app '$T/var/log/arca/app_stdout.log'"
control "A control: the app was started through su" grep -q "su -s /bin/sh $U -c" "$T/su.log"
check "B the user's leftovers are reaped first" bash -c "[ \"\$(head -1 '$T/events')\" = reap ] && grep -q '^app\$' '$T/events'"
halt

# C: su refuses
reset; touch "$T/su.refuse"; set_app 'exec sleep '"$SECS"
run; sleep 3
check "C a refusing su leaves no app.log" bash -c "[ ! -e '$T/home/u/log/app.log' ] || [ ! -s '$T/home/u/log/app.log' ]"
check "C and the app never ran" bash -c "! grep -q '^app\$' '$T/events'"
control "C control: su was asked" bash -c "[ \"\$(grep -c 'su -s /bin/sh $U -c' '$T/su.log')\" -ge 1 ]"
halt

# D: three fast exits start the rescue screen, as root, not through su
reset; set_app 'exit 1'
run; waitfor rescue "$T/events" 20
check "D three fast exits start the rescue screen" grep -q '^rescue$' "$T/events"
check "D directly, not through su" bash -c "! grep -q arca_rescue '$T/su.log'"
control "D control: the app had been started through su" bash -c "[ \"\$(grep -c 'su -s /bin/sh $U -c' '$T/su.log')\" -ge 3 ]"
halt

# E: slow exits never start it (each run lasts >= FAST_EXIT_SECS)
reset; set_app 'sleep 2'
run; sleep 12
check "E slow exits start no rescue screen" bash -c "! grep -q '^rescue\$' '$T/events'"
control "E control: the app did restart several times" bash -c "[ \"\$(grep -c '^app\$' '$T/events')\" -ge 3 ]"
halt

# G: the rescue screen's exit code decides what the loop does next (0 retry, 10/11/12 wait for
# the system to go down, anything else = the rescue screen failed: back off, never spin)
passwd_user; reset; echo 0 > "$T/rescue.code"; set_app 'exit 1'
run; sleep 8
check "G code 0: the loop retries and reaches the rescue screen again" bash -c "[ \"\$(grep -c '^rescue\$' '$T/events')\" -ge 2 ]"
halt
reset; echo 1 > "$T/rescue.code"; set_app 'exit 1'
run; waitfor rescue "$T/events" 20; sleep 5
check "G code 1: failure backs off, no second rescue run within 5 s" bash -c "[ \"\$(grep -c '^rescue\$' '$T/events')\" -eq 1 ]"
check "G and the failure is logged" grep -q 'rescue screen FAILED (code 1)' "$T/var/log/arca/respawn.log"
halt
reset; echo 11 > "$T/rescue.code"; set_app 'exit 1'
run; waitfor rescue "$T/events" 20; a=$(count '^app$' "$T/events"); sleep 5
check "G code 11: the loop only waits, no restart of anything" bash -c "[ \"\$(grep -c '^rescue\$' '$T/events')\" -eq 1 ] && [ \"\$(grep -c '^app\$' '$T/events')\" = '$a' ]"
check "G and says so" grep -q 'rescue screen exited (code 11)' "$T/var/log/arca/respawn.log"
halt
rm -f "$T/rescue.code"

# F: no such user: root runs the app as before
: > "$T/etc/passwd"; rm -f "$T/usr/lib/arca/user.sh"; reset
set_app 'echo hello-as-root; exec sleep '"$SECS"
run; waitfor hello "$T/var/log/arca/app_stdout.log" 10; sleep 1
check "F no user: the app logs to the root-side file" grep -q hello-as-root "$T/var/log/arca/app_stdout.log"
check "F and no su was called" bash -c "[ ! -s '$T/su.log' ]"
check "F and no reap" bash -c "! grep -q '^reap\$' '$T/events'"
halt

echo "arca_respawn_user_test: $pass passed, $fail failed"
[ $((pass+fail)) -ge 20 ] || { echo "FLOOR: fewer than 20 cases ran"; exit 1; }
[ "$fail" -eq 0 ]
