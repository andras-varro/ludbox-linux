#!/bin/bash
#
# arca_app_test.sh — regression for device-files/arca-app (the respawn wrapper's start/stop)
#
# Host-only, no device, no root. Run it:
#
#   wsl.exe -e bash -lc "cd /mnt/c/work/roomwizard && ./tests/arca_app_test.sh"
#
# WHAT IT COVERS: the init script is run from a COPY whose /opt and /var paths point at a
# throwaway tree, with a start-stop-daemon shim and the REAL device busybox applets (the
# WSL home busybox, 1.35 - same applet set as the device's 1.37 for these purposes) on PATH
# for pidof and killall.  The app is a sleeper.
#
#   A  start leaves exactly one respawn wrapper
#   B  a second start leaves still exactly one (busybox pidof has no -x, so the old guard
#      never fired: measured on a test unit as two wrapper loops after one deploy)
#   C  stop leaves no wrapper, and nothing restarts the app afterwards
#   D  stop also reaches a wrapper the pidfile does not name (an orphan of an earlier start)
#
# NOT COVERED: app_pids() (it matches /proc/*/exe, and a shell-script app's exe is the
# shell), and the real start-stop-daemon.  The count at the end includes a floor.

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BB="${ARCA_TEST_BUSYBOX:-$HOME/busybox-new}"
if [ ! -x "$BB" ]; then
    echo "SKIP  no busybox at $BB (set ARCA_TEST_BUSYBOX)"; exit 0
fi

T="$(mktemp -d)"
SECS=$((100000 + $$))   # a duration no other sleeper on the host has: the app is found by it
cleanup() {
    for p in /proc/[0-9]*; do
        case "$(tr '\0' ' ' < "$p/cmdline" 2>/dev/null)" in
            *"$T"*|"sleep $SECS "*) kill -9 "${p#/proc/}" 2>/dev/null ;;
        esac
    done
    rm -rf "$T"
}
trap cleanup EXIT

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
pass=0; fail=0
ok()  { pass=$((pass+1)); echo -e "  ${GREEN}PASS${NC}  $*"; }
bad() { fail=$((fail+1)); echo -e "  ${RED}FAIL${NC}  $*"; }
assert_eq() { if [ "$1" = "$2" ]; then ok "$3"; else bad "$3 (want '$2', got '$1')"; fi; }

mkdir -p "$T/bin" "$T/opt/arca" "$T/var/run" "$T/var/log"
ln -s "$BB" "$T/bin/pidof"; ln -s "$BB" "$T/bin/killall"
cat > "$T/bin/start-stop-daemon" <<'SSD'
#!/bin/sh
# shim: --start --background --make-pidfile --pidfile P --exec X
while [ $# -gt 0 ]; do
    case "$1" in --pidfile) P=$2; shift ;; --exec) X=$2; shift ;; esac
    shift
done
"$X" >/dev/null 2>&1 &
echo $! > "$P"
SSD
chmod +x "$T/bin/start-stop-daemon"
printf '#!/bin/sh\nexec sleep %s\n' "$SECS" > "$T/opt/arca/app_launcher"; chmod +x "$T/opt/arca/app_launcher"
echo "$T/opt/arca/app_launcher" > "$T/opt/arca/default-app"
sed -e "s#/opt/#$T/opt/#g" -e "s#/var/#$T/var/#g" \
    -e "s#/proc/device-tree/compatible#$T/compat#g" \
    -e "s#/sys/class/drm/#$T/sys/class/drm/#g" \
    -e "s#^PATH=#PATH=$T/bin:#" "${ARCA_APP_SRC:-$REPO_DIR/device-files/arca-app}" > "$T/arca-app"
chmod +x "$T/arca-app"

loops() {
    local n=0 p
    for p in /proc/[0-9]*; do
        case " $(tr '\0' ' ' < "$p/cmdline" 2>/dev/null)" in
            *" $T/opt/arca/respawn.sh "*) n=$((n+1)) ;;
        esac
    done
    echo "$n"
}
apps() {
    local n=0 p
    for p in /proc/[0-9]*; do
        case "$(tr '\0' ' ' < "$p/cmdline" 2>/dev/null)" in
            "sleep $SECS ") n=$((n+1)) ;;
        esac
    done
    echo "$n"
}

timeout 60 "$T/arca-app" start >"$T/out1" 2>&1; sleep 1
assert_eq "$(loops)" 1 "A start leaves one wrapper"
timeout 60 "$T/arca-app" start >"$T/out2" 2>&1; sleep 1
assert_eq "$(loops)" 1 "B a second start leaves one wrapper"
timeout 60 "$T/arca-app" stop >"$T/out3" 2>&1
assert_eq "$(loops)" 0 "C stop leaves no wrapper"
sleep 4
assert_eq "$(loops)/$(apps)" "0/0" "C2 nothing restarted the app afterwards"

timeout 60 "$T/arca-app" start >"$T/out4" 2>&1; sleep 1
rm -f "$T/var/run/arca-app.pid"
timeout 60 "$T/arca-app" stop >"$T/out5" 2>&1
assert_eq "$(loops)" 0 "D stop reaches a wrapper the pidfile does not name"
sleep 3
assert_eq "$(apps)" 0 "D2 and its app is gone"

# E  arcamond, the Monitor history daemon in /opt/games, is not an app: stop leaves it running.
# It is a copy of sleep, so its exe is the path under $T/opt/games, as on the device.
exe_count() {
    local n=0 p
    for p in /proc/[0-9]*; do
        [ "$(readlink "$p/exe" 2>/dev/null)" = "$1" ] && n=$((n+1))
    done
    echo "$n"
}
mkdir -p "$T/opt/games"
cp "$(command -v sleep)" "$T/opt/games/arcamond"
"$T/opt/games/arcamond" 600 >/dev/null 2>&1 &
sleep 1
timeout 60 "$T/arca-app" start >"$T/out6" 2>&1; sleep 1
timeout 60 "$T/arca-app" stop >"$T/out7" 2>&1
assert_eq "$(exe_count "$T/opt/games/arcamond")" 1 "E stop leaves arcamond running"

# G  two restarts issued together leave one wrapper and one app: start/stop/restart share a lock.
#    Unlocked, both stopped, both started, and two wrappers remained.
timeout 60 "$T/arca-app" start >"$T/outg0" 2>&1; sleep 1
timeout 60 "$T/arca-app" restart >"$T/outg1" 2>&1 &
p1=$!
timeout 60 "$T/arca-app" restart >"$T/outg2" 2>&1 &
p2=$!
wait "$p1" "$p2"
sleep 3
assert_eq "$(loops)/$(apps)" "1/1" "G two concurrent restarts leave one wrapper and one app"
timeout 60 "$T/arca-app" stop >"$T/outg3" 2>&1
sleep 2
assert_eq "$(loops)/$(apps)" "0/0" "G2 and stop clears them (the lock was not inherited by the wrapper)"

# F  on a Pi (board file names raspberrypi) with the firmware framebuffer (no drm HDMI connector) a
#    dead app is followed by an fbset back to the boot mode; off a Pi (no such file) it is not run,
#    and on a Pi with a vc4 KMS connector it is not run either. The app is killed, so the
#    wrapper sees the exit exactly as it does after a crash.
cat > "$T/bin/fbset" <<'FBS'
#!/bin/sh
echo "$*" >> "$FBLOG"
FBS
sed -i "s#\$FBLOG#$T/fbset.log#" "$T/bin/fbset"; chmod +x "$T/bin/fbset"
kill_app() { for p in /proc/[0-9]*; do [ "$(tr '\0' ' ' < "$p/cmdline" 2>/dev/null)" = "sleep $SECS " ] && kill -9 "${p#/proc/}"; done; }
printf 'raspberrypi,4-model-b\0brcm,bcm2711\0' > "$T/compat"
timeout 60 "$T/arca-app" start >"$T/out8" 2>&1; sleep 1
kill_app; sleep 2
assert_eq "$(head -1 "$T/fbset.log" 2>/dev/null)" "-g 800 480 800 480 32" "F fbset to the boot mode after the app dies on a Pi"
timeout 60 "$T/arca-app" stop >"$T/out9" 2>&1; sleep 1
rm -f "$T/compat" "$T/fbset.log"
timeout 60 "$T/arca-app" start >"$T/out10" 2>&1; sleep 1
kill_app; sleep 2
assert_eq "$( { wc -l < "$T/fbset.log" || echo 0; } 2>/dev/null | tr -d " ")" 0 "F2 no fbset off a Pi"
timeout 60 "$T/arca-app" stop >"$T/out11" 2>&1
printf 'raspberrypi,4-model-b\0brcm,bcm2711\0' > "$T/compat"
mkdir -p "$T/sys/class/drm/card1-HDMI-A-1"
timeout 60 "$T/arca-app" start >"$T/out12" 2>&1; sleep 1
kill_app; sleep 2
assert_eq "$( { wc -l < "$T/fbset.log" || echo 0; } 2>/dev/null | tr -d " ")" 0 "F3 no fbset on a Pi with a vc4 KMS connector"
timeout 60 "$T/arca-app" stop >"$T/out13" 2>&1

echo "passed $pass, failed $fail"
[ $((pass+fail)) -ge 10 ] || { echo "FLOOR: fewer than 10 cases ran"; exit 1; }
[ "$fail" -eq 0 ]
