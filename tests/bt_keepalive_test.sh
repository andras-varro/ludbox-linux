#!/bin/bash
# Host test of device-files/bluetooth's speaker keep-alive: "keepalive-sinks" (which BlueALSA
# A2DP sinks are idle, parsed from a real GetManagedObjects reply, MACs replaced) and
# "keepalive-watch" (setting off -> never plays; on -> one burst per idle sink; a sink that
# is Running -> never plays; the burst is raw S16 stereo 48 kHz, one second, quiet).
# NOT COVERED: a real speaker's silence detector (inferred, not measured), a real aplay and
# bluealsa, the D-Bus reply of a unit with two sinks (the fixture has one sink and is
# duplicated here), whether the burst keeps a speaker awake.
set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BT="${BT_SCRIPT:-$SCRIPT_DIR/../device-files/bluetooth}"
FIX="$SCRIPT_DIR/fixtures/bluealsa_managed_objects.txt"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
PASS=0; FAIL=0
ok() { if [ "$2" = 0 ]; then PASS=$((PASS+1)); else FAIL=$((FAIL+1)); echo "FAIL  $1"; fi; }

MAC=00:11:22:33:44:55
# the same reply with the A2DP sink running, and with a second device (idle) appended
sed '/a2dpsrc\/sink/,$ s/boolean false/boolean true/' "$FIX" > "$T/running.txt"
sed 's/00_11_22_33_44_55/00_11_22_33_44_66/g' "$FIX" | sed -n '/a2dpsrc\/sink/,$p' > "$T/second.tail"

# 1. the parser
out=$(sh "$BT" keepalive-sinks < "$FIX" 2>&1)
[ "$out" = "$MAC" ]; ok "idle fixture lists exactly the a2dp sink ($out)" $?
out=$(sh "$BT" keepalive-sinks < "$T/running.txt" 2>&1)
[ -z "$out" ]; ok "a Running=true sink is not listed ($out)" $?
out=$(sh "$BT" keepalive-sinks < /dev/null 2>&1)
[ -z "$out" ]; ok "empty reply lists nothing" $?
# hfp sinks are idle in the fixture and must never be listed (only a2dpsrc/sink is)
out=$(sh "$BT" keepalive-sinks < "$FIX" | wc -l | tr -d ' ')
[ "$out" = 1 ]; ok "hfpag sinks/sources are ignored ($out line)" $?

# 2. the loop, against stubs
mkdir -p "$T/bin"
cat > "$T/bin/dbus-send" <<STUB
#!/bin/sh
echo "\$*" >> "$T/dbus.calls"
cat "\$(cat "$T/reply")"
STUB
cat > "$T/bin/aplay" <<STUB
#!/bin/sh
echo "\$*" >> "$T/aplay.calls"
wc -c > "$T/aplay.bytes.\$\$"
STUB
chmod +x "$T/bin/dbus-send" "$T/bin/aplay"
run() { # <config text or ""> <reply file>
  : > "$T/dbus.calls"; : > "$T/aplay.calls"; rm -f "$T"/aplay.bytes.*
  if [ -n "$1" ]; then printf '%s\n' "$1" > "$T/conf"; else rm -f "$T/conf"; fi
  echo "$2" > "$T/reply"
  PATH="$T/bin:$PATH" BT_CONFIG="$T/conf" BT_AUDIO_PCM="$T/bin/arca-audio-pcm" ARCA_USER_SH=/nonexistent BT_ONESHOT=1 BT_KA_INTERVAL=0 BT_KA_BURST_CAP=5 \
    sh "$BT" keepalive-watch >/dev/null 2>&1
}
nplay() { wc -l < "$T/aplay.calls" | tr -d ' '; }

run "" "$FIX"
[ "$(nplay)" = 0 ]; ok "no config file: no burst" $?
run "bt_keepalive=off" "$FIX"
[ "$(nplay)" = 0 ]; ok "bt_keepalive=off: no burst" $?
run "bt_keepalive=on" "$T/running.txt"
[ "$(nplay)" = 0 ]; ok "on, sink Running: no burst" $?
run "bt_keepalive=on" "$FIX"
[ "$(nplay)" = 1 ]; r=$?; n=$(nplay); ok "on, idle sink: one burst ($n)" $r
grep -q -- "-D bluealsa:DEV=$MAC,PROFILE=a2dp" "$T/aplay.calls"; ok "burst targets the sinks bluealsa PCM" $?
grep -q -- '-t raw' "$T/aplay.calls" && grep -q -- '-f S16_LE' "$T/aplay.calls" && grep -q -- '-r 48000' "$T/aplay.calls" && grep -q -- '-c 2' "$T/aplay.calls"; ok "burst is raw S16_LE 48000 Hz stereo" $?
b=$(cat "$T"/aplay.bytes.* 2>/dev/null | tr -d ' ')
[ "$b" = 192000 ]; ok "burst is exactly one second ($b bytes)" $?
# amplitude: every 16-bit sample is within +-64 (-54 dBFS or quieter)
cat "$T"/aplay.bytes.* >/dev/null 2>&1
cat "$FIX" "$T/second.tail" > "$T/two.txt"
run "bt_keepalive=on" "$T/two.txt"
[ "$(nplay)" = 2 ]; r=$?; n=$(nplay); ok "two idle sinks: two bursts ($n)" $r
run "bt_keepalive=on
bt_keepalive=off" "$FIX"
[ "$(nplay)" = 0 ]; ok "the last occurrence of the key wins" $?
# AUDIO ENABLED comes from the resolver stub: it prints whatever $T/user holds ("null" = audio off).
printf '#!/bin/sh\ncat "%s/user"\n' "$T" > "$T/bin/arca-audio-pcm"; chmod +x "$T/bin/arca-audio-pcm"
echo null > "$T/user"
run "bt_keepalive=on" "$FIX"
[ "$(nplay)" = 0 ]; ok "AUDIO ENABLED off (resolver prints null): no burst" $?
echo "bluealsa:DEV=$MAC,PROFILE=a2dp" > "$T/user"
run "bt_keepalive=on" "$FIX"
[ "$(nplay)" = 1 ]; ok "resolver names a device: one burst" $?
rm -f "$T/user" "$T/bin/arca-audio-pcm"

# 2b. an aplay that never ends is killed after the cap, and the loop goes on
printf '#!/bin/sh\necho x >> %s/hang.calls\nexec sleep 30\n' "$T" > "$T/bin/aplay"
: > "$T/hang.calls"
printf 'bt_keepalive=on\n' > "$T/conf"; echo "$FIX" > "$T/reply"
s=$(date +%s)
PATH="$T/bin:$PATH" BT_CONFIG="$T/conf" BT_ONESHOT=1 BT_KA_BURST_CAP=2 sh "$BT" keepalive-watch >/dev/null 2>&1
e=$(( $(date +%s) - s ))
[ "$e" -ge 2 ] && [ "$e" -le 8 ]; ok "a hung burst is cut after the cap, not 30 s ($e s)" $?

# 3. the signal itself: samples are small
sh "$BT" keepalive-signal > "$T/sig.raw" 2>/dev/null
[ "$(wc -c < "$T/sig.raw" | tr -d ' ')" = 192000 ]; ok "keepalive-signal is 192000 bytes" $?
max=$(od -An -v -t d2 -w2 "$T/sig.raw" | awk '{ v = $1 < 0 ? -$1 : $1; if (v > m) m = v } END { print m + 0 }')
[ "$max" -gt 0 ] && [ "$max" -le 64 ]; ok "signal peak is nonzero and at most 64 of 32768 ($max)" $?

echo "bt_keepalive_test: $PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]
