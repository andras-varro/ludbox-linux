#!/bin/bash
#
# bt_watch_test.sh — regression for device-files/bluetooth "watch" (reconnect + bluetoothd supervision)
#
# Host-only, no device, no root. Run it:
#
#   ./tests/bt_watch_test.sh   (from the repo root, in WSL)
#
# WHAT IT COVERS: the real init script's watch, run as a background process against stubs on
# PATH (dbus-monitor, dbus-send, logger), a fake sysfs, a fake bonded-device store and a fake
# bluetoothd (a copy of sleep installed under that name, so /proc/*/exe matches), all injected
# through BT_* variables. The fake dbus-monitor prints what the test appends to a file, in
# dbus-monitor's text format.
#   A  the adapter already exists at start: one reconnect pass, Connect on the bonded device
#   B  a new hci0 announced (new sysfs inode): a second pass within 1 s, not after a poll period
#   C  an announcement for a device below hci0 starts nothing
#   D  bluetoothd restarted over an unchanged hci0 (same inode, announced again): a pass
#   E  bluetoothd dies (kill -9 + NameOwnerChanged with no owner): restarted within 3 s
#   F  the restart limit: three restarts, the fourth death logs "giving up" and starts nothing
#   G  a restart that dies before taking the bus name sends no event: the delayed check restarts it
#   H  dbus-monitor killed: started again, caught up with a pass, and events still work
#   I  idle: no child process appears or changes and no CPU is used; watch() has no sleep loop
#   J  stop (TERM): the watcher, the monitor, the pass and the check are all gone, no zombie, no fifo
#   K  stop during a reconnect pass that is sleeping before a round: its sleep goes too
#   L  Connected=true on an Input1 device runs arca_btlst (stub) with its address; an audio-only
#      device and Connected=false do not; connected pads are caught up at start and after a monitor restart
#   M  one multi-line InterfacesAdded signal: one line, one pass; finished passes leave no zombie child
# NOT COVERED: the real dbus-monitor's output format (read from BlueZ/dbus sources, to be
# confirmed on a device), a real bluetoothd, a real hci0 re-creation, dbus-monitor absent.
# The same file runs against an older script with BT_SCRIPT=<path> (a control: the checks
# that need events fail against a polling watcher).

# shellcheck disable=SC2016  # until_t takes a command string that is evaluated later, on purpose
set -u
export COLUMNS=300
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BT="${BT_SCRIPT:-$SCRIPT_DIR/../device-files/bluetooth}"
T="$(mktemp -d)"
W=
cleanup() {
    [ -z "$W" ] || kill -9 "$W" 2>/dev/null
    pkill -9 -f "$T/" 2>/dev/null
    rm -rf "$T"
}
trap cleanup EXIT
PASS=0; FAIL=0
ok() { if [ "$2" = 0 ]; then PASS=$((PASS+1)); else FAIL=$((FAIL+1)); echo "FAIL  $1"; fi; }
# until_t <tenths of a second> <command>: true as soon as the command is
until_t() { local n=0; until eval "$2"; do n=$((n+1)); [ "$n" -le "$1" ] || return 1; sleep 0.1; done; }

mkdir -p "$T/bin" "$T/real" "$T/run" "$T/sys/class/bluetooth" "$T/stor/AA:AA:AA:AA:AA:AA/11:22:33:44:55:66"
: > "$T/log"; : > "$T/events"; : > "$T/connects"; : > "$T/starts"
: > "$T/connected"; : > "$T/inputdevs"; : > "$T/devnodes"; : > "$T/btlst.calls"
printf '#!/bin/sh\necho "$*" >> %s/btlst.calls\necho stub\n' "$T" > "$T/btlst"; chmod +x "$T/btlst"
cp "$(command -v sleep)" "$T/real/bluetoothd"
printf '[General]\nTrusted=true\n[LinkKey]\nKey=00\n' > "$T/stor/AA:AA:AA:AA:AA:AA/11:22:33:44:55:66/info"
printf '#!/bin/sh\necho "$*" >> %s/log\n' "$T" > "$T/bin/logger"
printf '#!/bin/sh\necho x >> %s/starts\n[ ! -e %s/crash ] || { rm -f %s/crash; exit 1; }\nexec %s/real/bluetoothd 600\n' "$T" "$T" "$T" "$T" > "$T/daemon"
cat > "$T/bin/dbus-send" <<STUB
#!/bin/sh
case "\$*" in
  *Introspect*) case "\$*" in
      *"/org/bluez/hci0 "*) cat $T/devnodes ;;
      *) for p in \$(cat $T/inputdevs); do case "\$*" in *"\$p "*) echo '<interface name="org.bluez.Input1">' ;; esac; done ;;
    esac ;;
  *Powered*) echo '   variant       boolean true' ;;
  *Address*) echo '   variant       string "AA:AA:AA:AA:AA:AA"' ;;
  *Connected*) v=false; for p in \$(cat $T/connected); do case "\$*" in *"\$p "*) v=true ;; esac; done; echo "   variant       boolean \$v" ;;
  *Device1.Connect*) echo "\$*" >> $T/connects ;;
esac
exit 0
STUB
cat > "$T/bin/dbus-monitor" <<STUB
#!/bin/sh
echo \$\$ >> $T/mon.pids
[ ! -e $T/nobus ] || exit 1
exec tail -n 0 -F $T/events
STUB
chmod +x "$T/bin/"* "$T/daemon"

hci_new() { mkdir "$T/sys/class/bluetooth/n$$"; rm -rf "$T/sys/class/bluetooth/hci0"; mv "$T/sys/class/bluetooth/n$$" "$T/sys/class/bluetooth/hci0"; }
ev_added() { # $1 = object path
    printf 'signal time=1.0 sender=:1.2 -> destination=(null destination) serial=3 path=/; interface=org.freedesktop.DBus.ObjectManager; member=InterfacesAdded\n   object path "%s"\n   array [\n      dict entry(\n         string "org.bluez.Adapter1"\n' "$1" >> "$T/events"
}
ev_gone() {
    printf 'signal time=2.0 sender=org.freedesktop.DBus -> destination=(null destination) serial=4 path=/org/freedesktop/DBus; interface=org.freedesktop.DBus; member=NameOwnerChanged\n   string "org.bluez"\n   string ":1.2"\n   string ""\n' >> "$T/events"
}
npass() { grep -c 'reconnect: hci0 appeared' "$T/log"; }
nconn() { wc -l < "$T/connects"; }
nstart() { wc -l < "$T/starts"; }
dpid() { pgrep -f "$T/real/bluetoothd"; }
kill_daemon() { pkill -9 -f "$T/real/bluetoothd"; }
descendants() { # pids below $1, one per line
    ps -eo pid=,ppid= | awk -v r="$1" '{p[$1]=$2} END {for (i in p) {x=i; while (x in p) {if (p[x]==r) {print i; break}; x=p[x]}}}' | sort -n
}
# the watcher's descendants plus the pass it started: the pass is adopted by init, so it is not one
family() { local rp; rp=$(cat "$T/run/reconnect.pid" 2>/dev/null); { descendants "$W"; [ -z "$rp" ] || { echo "$rp"; descendants "$rp"; }; } | sort -un; }
start_watch() {
    PATH="$T/bin:$PATH" BT_DAEMON="$T/daemon" BT_RUNCONF="$T/runconf" BT_WATCHPID="$T/watch.pid" \
    BT_SYSFS="$T/sys" BT_STORAGE="$T/stor" BT_RECOVER_STATE="$T/run" BT_ROUNDS="${ROUNDS_T:-0}" BT_SETTLE=0 \
    BT_VCHECK="${1:-30}" BT_MONRETRY=1 BT_LST="$T/btlst" sh "$BT" watch </dev/null >/dev/null 2>&1 &
    W=$!
}
want_pass() { until_t "$2" "[ \"\$(npass)\" -ge $1 ]"; }

# A: adapter and daemon already there at start
hci_new; ( "$T/daemon" </dev/null >/dev/null 2>&1 & ); sleep 0.3; : > "$T/starts"
start_watch
want_pass 1 30; ok "A first pass logged" $?
until_t 30 '[ "$(nconn)" -ge 1 ]'; ok "A Connect sent to the bonded device" $?
grep -q 'dev_11_22_33_44_55_66 org.bluez.Device1.Connect' "$T/connects"; ok "A Connect names the device path" $?
[ "$(nstart)" = 0 ]; ok "A running bluetoothd not restarted" $?
until_t 50 '[ -s "$T/mon.pids" ]'; ok "A monitor started" $?
sleep 0.5

# B: hci0 re-created and announced
hci_new; ev_added /org/bluez/hci0
want_pass 2 10; ok "B second pass within 1 s of the announcement" $?
until_t 10 '[ "$(nconn)" -ge 2 ]'; ok "B second Connect within 1 s" $?
a=$(grep 'appeared' "$T/log" | sed 's/.*inode //' | sort -u | wc -l)
[ "$a" = 2 ]; ok "B the two passes name different inodes" $?

# C: a device announced below hci0
n=$(npass); ev_added /org/bluez/hci0/dev_11_22_33_44_55_66; sleep 1
[ "$(npass)" = "$n" ]; ok "C device announcement starts no pass" $?

# D: bluetoothd restarted, hci0 unchanged
ev_added /org/bluez/hci0
want_pass $((n+1)) 10; ok "D announcement with unchanged hci0 starts a pass" $?

# E: bluetoothd dies
kill_daemon; ev_gone
until_t 30 '[ "$(nstart)" -ge 1 ]'; ok "E restarted within 3 s" $?
grep -q 'bluetoothd gone, restarting' "$T/log"; ok "E log line" $?
until_t 10 '[ -n "$(dpid)" ]'; ok "E a bluetoothd is running" $?

# F: restart limit (one restart so far)
for i in 2 3; do
    kill_daemon; ev_gone; until_t 30 "[ \"\$(nstart)\" -ge $i ]"
done
[ "$(nstart)" = 3 ]; ok "F three restarts made" $?
kill_daemon; ev_gone
until_t 30 'grep -q "giving up" "$T/log"'; ok "F fourth death logs giving up" $?
sleep 0.5
[ "$(nstart)" = 3 ] && [ -z "$(dpid)" ]; ok "F no fourth start" $?
[ "$(grep -c 'bluetoothd gone, restarting' "$T/log")" = 3 ]; ok "F exactly three restart lines" $?

# I: idle, with the daemon gone and the limit hit: nothing moves (pids and CPU)
d1=$(descendants "$W"); t1=$(awk '{print $14+$15}' "/proc/$W/stat"); sleep 2
d2=$(descendants "$W"); t2=$(awk '{print $14+$15}' "/proc/$W/stat")
[ "$d1" = "$d2" ]; ok "I idle: child processes unchanged over 2 s" $?
[ $((t2 - t1)) -le 1 ]; ok "I idle: watcher used $((t2 - t1)) ticks in 2 s" $?
body=$(awk '/^watch\(\) \{/,/^\}/; /^watch_loop\(\) \{/,/^\}/; /^ensure_daemon\(\) \{/,/^\}/' "$BT")
[ -n "$body" ] && ! printf '%s\n' "$body" | grep -q 'sleep 10'; ok "I no sleep 10 in watch" $?
[ -n "$body" ] && printf '%s\n' "$body" | grep -q 'dbus-monitor'; ok "I watch reads dbus-monitor" $?

# H: dbus-monitor killed
m=$(wc -l < "$T/mon.pids"); n=$(npass)
kill "$(tail -n 1 "$T/mon.pids")"
until_t 50 "[ \"\$(wc -l < $T/mon.pids)\" -gt $m ]"; ok "H monitor started again" $?
want_pass $((n+1)) 20; ok "H catch-up pass after the restart" $?
n=$(npass); sleep 0.3; ev_added /org/bluez/hci0
want_pass $((n+1)) 10; ok "H events work after the restart" $?
# bus down: the monitor exits at once, the watcher retries without spinning
touch "$T/nobus"; kill "$(tail -n 1 "$T/mon.pids")"; sleep 2.5
c=$(wc -l < "$T/mon.pids"); [ "$c" -le $((m + 6)) ]; ok "H bus down: $((c - m)) restarts in 2.5 s, no spin" $?
rm -f "$T/nobus"; m=$(wc -l < "$T/mon.pids")
until_t 40 "[ \"\$(wc -l < $T/mon.pids)\" -gt $m ]"; ok "H monitor back when the bus returns" $?

# J: stop
sleep 0.3
pre=$(family)
kill "$W"
until_t 30 '! kill -0 "$W" 2>/dev/null'; ok "J watcher exits on TERM" $?
sleep 0.3
left=0; for p in $pre; do kill -0 "$p" 2>/dev/null && left=$((left+1)); done
[ "$left" = 0 ]; ok "J no child of the watcher survives ($left)" $?
[ -z "$(pgrep -f "$T/events")" ]; ok "J monitor gone" $?
[ -z "$(ps -eo stat=,args= | awk -v t="$T" '$1 ~ /^Z/ && index($0,t)')" ]; ok "J no zombie" $?
[ ! -e "$T/run/watch.fifo" ]; ok "J fifo removed" $?
W=

# G: a restart that dies before it takes the bus name: no event, the delayed check restarts it
rm -f "$T/starts" "$T/mon.pids"; : > "$T/log"; : > "$T/starts"; : > "$T/events"; rm -rf "$T/run/"*
kill_daemon; touch "$T/crash"
start_watch 2
until_t 30 '[ "$(nstart)" -ge 1 ]'; ok "G started at once (it then dies)" $?
until_t 60 '[ "$(nstart)" -ge 2 ]'; ok "G the delayed check restarted it" $?
until_t 10 '[ -n "$(dpid)" ]'; ok "G a bluetoothd is running" $?
kill "$W"; until_t 30 '! kill -0 "$W" 2>/dev/null'; ok "G stop" $?
W=

# K: stop in the middle of a reconnect pass that is sleeping before a round: its sleep goes too
rm -f "$T/mon.pids"; : > "$T/log"; : > "$T/events"; rm -rf "$T/run/"*; hci_new
ROUNDS_T=60 start_watch
want_pass 1 30; sleep 0.5
pre=$(family)
printf "%s\n" "$pre" | xargs -r ps -o args= -p | grep -q "sleep 60"; ok "K the pass is asleep in a round wait" $?
kill "$W"; until_t 30 '! kill -0 "$W" 2>/dev/null'; sleep 0.3
left=0; for p in $pre; do kill -0 "$p" 2>/dev/null && left=$((left+1)); done
[ "$left" = 0 ]; ok "K no process of a stopped pass survives ($left)" $?
W=

# L: a pad connecting gets arca_btlst; an audio device and Connected=false do not; pads already
# connected at start (and after a monitor restart) are caught up. A decoy ServicesResolved=true
# precedes Connected in the dict, so a bare "boolean true" test would fire on it.
ev_props() { # $1 = object path, $2 = Connected value
    printf 'signal time=3.0 sender=:1.2 -> destination=(null destination) serial=9 path=%s; interface=org.freedesktop.DBus.Properties; member=PropertiesChanged\n   string "org.bluez.Device1"\n   array [\n      dict entry(\n         string "ServicesResolved"\n         variant             boolean true\n      )\n      dict entry(\n         string "Connected"\n         variant             boolean %s\n      )\n   ]\n   array [\n   ]\n' "$1" "$2" >> "$T/events"
}
ncall() { grep -c "$1" "$T/btlst.calls"; }
PAD1=/org/bluez/hci0/dev_AA_BB_CC_DD_EE_01; HS2=/org/bluez/hci0/dev_AA_BB_CC_DD_EE_02; PAD3=/org/bluez/hci0/dev_AA_BB_CC_DD_EE_03
rm -f "$T/mon.pids"; : > "$T/log"; : > "$T/events"; : > "$T/btlst.calls"; rm -rf "$T/run/"*; hci_new
printf '%s\n%s\n' "$PAD1" "$PAD3" > "$T/inputdevs"
printf '%s\n%s\n' "$HS2" "$PAD3" > "$T/connected"
printf '<node name="dev_AA_BB_CC_DD_EE_01"/>\n<node name="dev_AA_BB_CC_DD_EE_02"/>\n<node name="dev_AA_BB_CC_DD_EE_03"/>\n' > "$T/devnodes"
start_watch
until_t 50 '[ "$(ncall AA:BB:CC:DD:EE:03)" -ge 1 ]'; ok "L catch-up: the connected pad gets the tool" $?
sleep 0.5
[ "$(ncall AA:BB:CC:DD:EE:02)" = 0 ] && [ "$(ncall AA:BB:CC:DD:EE:01)" = 0 ]; ok "L catch-up: the connected headset and the unconnected pad get none" $?
until_t 50 '[ -s "$T/mon.pids" ]'; sleep 0.5
ev_props "$PAD1" true
until_t 20 '[ "$(ncall AA:BB:CC:DD:EE:01)" -ge 1 ]'; ok "L Connected=true on an Input1 device runs the tool" $?
grep -qx 'AA:BB:CC:DD:EE:01' "$T/btlst.calls"; ok "L the tool gets the bare address" $?
grep -q 'pad link AA:BB:CC:DD:EE:01: stub (exit 0)' "$T/log"; ok "L one log line with the tool output and exit" $?
n=$(wc -l < "$T/btlst.calls")
ev_props "$HS2" true; sleep 1
[ "$(wc -l < "$T/btlst.calls")" = "$n" ]; ok "L Connected=true on an audio-only device runs nothing" $?
ev_props "$PAD1" false; sleep 1
[ "$(wc -l < "$T/btlst.calls")" = "$n" ]; ok "L Connected=false on a pad runs nothing" $?
m=$(wc -l < "$T/mon.pids"); k=$(ncall AA:BB:CC:DD:EE:03)
kill "$(tail -n 1 "$T/mon.pids")"
until_t 50 "[ \"\$(wc -l < $T/mon.pids)\" -gt $m ]"; ok "L monitor started again" $?
until_t 30 "[ \"\$(ncall AA:BB:CC:DD:EE:03)\" -gt $k ]"; ok "L catch-up again after the monitor restart" $?
ev_props "$PAD1" true
until_t 20 '[ "$(ncall AA:BB:CC:DD:EE:01)" -ge 2 ]'; ok "L events work after the restart" $?
kill "$W"; until_t 30 '! kill -0 "$W" 2>/dev/null'; ok "L stop" $?
W=

# M: one multi-line InterfacesAdded signal gives one line and one pass; finished passes leave no zombie child.
# The signal is printed as dbus-monitor prints it (header, then one argument per line).
zombies() { ps -o stat= --ppid "$W" | awk '/^Z/ {n++} END {print n+0}'; }
rm -f "$T/mon.pids"; : > "$T/log"; : > "$T/events"; : > "$T/connects"; rm -rf "$T/run/"*; hci_new
: > "$T/devnodes"; : > "$T/connected"; : > "$T/inputdevs"
start_watch
want_pass 1 30; ok "M start catch-up logged one pass" $?
until_t 50 '[ -s "$T/mon.pids" ]'; sleep 0.5
for i in 1 2 3 4 5; do
    hci_new; ev_added /org/bluez/hci0
    until_t 20 "[ \"\$(npass)\" -ge $((i + 1)) ]"; sleep 1.1
done
sleep 1; np=$(npass); nz=$(zombies)
[ "$np" = 6 ]; ok "M five re-creations, one signal each: $np lines, expected 6" $?
[ "$nz" = 0 ]; ok "M no zombie child of the watcher after 6 finished passes ($nz)" $?
kill "$W"; until_t 30 '! kill -0 "$W" 2>/dev/null'; ok "M stop" $?
W=

# N: bluetoothd announces one re-created adapter in TWO InterfacesAdded signals (measured on a Pi 400:
# 1 ms apart, the second without org.bluez.Adapter1): one line and one pass per re-creation.
ev_added2() { # the second signal: same path, no Adapter1
    printf 'signal time=1.1 sender=:1.2 -> destination=(null destination) serial=4 path=/; interface=org.freedesktop.DBus.ObjectManager; member=InterfacesAdded\n   object path "%s"\n   array [\n      dict entry(\n         string "org.bluez.LEAdvertisingManager1"\n' "$1" >> "$T/events"
}
rm -f "$T/mon.pids"; : > "$T/log"; : > "$T/events"; : > "$T/connects"; rm -rf "$T/run/"*; hci_new
: > "$T/devnodes"; : > "$T/connected"; : > "$T/inputdevs"
start_watch
want_pass 1 30; ok "N start catch-up logged one pass" $?
until_t 50 '[ -s "$T/mon.pids" ]'; sleep 0.5
for i in 1 2 3; do
    hci_new; ev_added /org/bluez/hci0; ev_added2 /org/bluez/hci0
    until_t 20 "[ \"\$(npass)\" -ge $((i + 1)) ]"; sleep 1.5
done
np=$(npass)
[ "$np" = 4 ]; ok "N three re-creations, two signals each: $np lines, expected 4" $?
kill "$W"; until_t 30 '! kill -0 "$W" 2>/dev/null'; ok "N stop" $?
W=

# P: probe-watch also reads "pad-silent" lines from probe.fifo (apps write them): one probe, none within PROBE_GAP
: > "$T/probes"; : > "$T/log"; : > "$T/events"; rm -rf "$T/run/"*
printf '#!/bin/sh\necho x >> %s/probes\n' "$T" > "$T/probecmd"; chmod +x "$T/probecmd"
PATH="$T/bin:$PATH" BT_RECOVER_STATE="$T/run" BT_PROBE_CMD="$T/probecmd" BT_PROBE_GAP=60 BT_PROBE_SETTLE=0 \
    sh "$BT" probe-watch </dev/null >/dev/null 2>&1 &
W=$!
until_t 50 '[ -p "$T/run/probe.fifo" ]'; ok "P probe.fifo exists" $?
sleep 0.5
printf '\npad-silent\n' > "$T/run/probe.fifo" 2>/dev/null
until_t 30 '[ "$(wc -l < "$T/probes")" -ge 1 ]'; ok "P pad-silent sends one probe" $?
grep -q 'probe: pad' "$T/log"; ok "P distinct log line" $?
printf '\npad-silent\n' > "$T/run/probe.fifo" 2>/dev/null; sleep 1
[ "$(wc -l < "$T/probes")" = 1 ]; ok "P a second pad-silent within PROBE_GAP sends none" $?
printf '\n\n' > "$T/run/probe.fifo" 2>/dev/null; sleep 0.5
[ "$(wc -l < "$T/probes")" = 1 ]; ok "P blank lines ignored" $?
kill "$W" 2>/dev/null; until_t 30 '! kill -0 "$W" 2>/dev/null'; ok "P stop" $?
W=

echo "bt_watch_test: $PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]
