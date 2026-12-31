#!/bin/bash
# shellcheck disable=SC2016,SC2034,SC1090,SC2030,SC2031  # script text and a cut-out function are quoted on purpose
#
# win_audio_test.sh - windows_apps/win.sh audio_setup() prepares the chroot's ALSA for the wine account. win.sh runs as
# root under the privilege helper's umask 077, so what it writes is 0600 root, which Wine (the wine account) cannot
# read; and Debian's libasound2-plugin-bluez ships no configuration that defines pcm.bluealsa, so the unit's own file
# is copied into the chroot.
#   A  under umask 077 the written asound.conf is 0644 (and is absent when no resolver answers)
#   C  a "default:CARD=x" answer becomes the plughw plug on that card; when the PCM cannot be opened (--check) the
#      default is a null PCM so a 16-bit program starts silent; Bluetooth is never tried
#   D  an HDMI card whose ELD (amixer) lists no audio descriptor is no sink: null default; other PCMs are not judged
#   B  the unit's 20-bluealsa.conf is copied (0644, directory 0755) when it exists, removed when it does not,
#      and not copied through a link in the chroot
# Host-only: the function is cut out of win.sh and its absolute paths are pointed into a temp directory.
# WIN_SRC names a different win.sh (used to count the failures against a pre-fix one).

set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
WS="${WIN_SRC:-$REPO_DIR/windows_apps/win.sh}"
GREEN='\033[0;32m'; RED='\033[0;31m'; NC='\033[0m'
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM
mkdir -p "$TMP/bin" "$TMP/host" "$TMP/ab"
# amixer stub: the ELD control with the bytes in $ELD (byte 5 high nibble = audio descriptor count); ELD_FAIL makes it fail
cat > "$TMP/ab/amixer" <<'STUB'
#!/bin/sh
[ -n "$ELD_FAIL" ] && exit 1
echo "$*" > "$AMIXER_LOG"
printf "numid=5,iface=PCM,name=\"ELD\"\n  ; type=BYTES,access=r--v----,values=128\n  : values=%s\n" "$ELD"
STUB
chmod +x "$TMP/ab/amixer"
printf '#!/bin/sh\n[ "$1" = --check ] && exit "${CHECK_RC:-0}"\necho "$ANSWER"\n' > "$TMP/bin/arca-audio-pcm"; chmod +x "$TMP/bin/arca-audio-pcm"
printf 'pcm.bluealsa {\n    type plug\n}\n' > "$TMP/host/20-bluealsa.conf"
awk '/^audio_setup\(\) \{/,/^}/' "$WS" \
    | sed -e "s#/opt/games/arca-audio-pcm#$TMP/bin/arca-audio-pcm#" -e "s# /usr/bin/arca-audio-pcm##" \
          -e "s#ba_host=.*#ba_host=\$HOST_CONF#" > "$TMP/fn.sh"
check "the function exists in win.sh" test -s "$TMP/fn.sh"
# run <answer> <hostconf> : fresh chroot tree, umask 077 as the privilege helper has it
run() { R="$TMP/r"; rm -rf "$R"; mkdir -p "$R/etc"; ( umask 077; . "$TMP/fn.sh"; ANSWER="$1" HOST_CONF="$2" R="$R" CHECK_RC="${3:-0}"; export ANSWER CHECK_RC ELD AMIXER_LOG ELD_FAIL; PATH="$TMP/ab:$PATH"; audio_setup ); }
ELD_SOUND=0x10,0x00,0x06,0x00,0x67,0x10,0x00,0x00,0x00; ELD_NONE=0x10,0x00,0x06,0x00,0x67,0x00,0x00,0x00,0x00; ELD_ZERO=0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00
ELD=$ELD_SOUND; AMIXER_LOG="$TMP/amixer.log"; ELD_FAIL=
mode() { stat -c %a "$1" 2>/dev/null; }

run bluealsa "$TMP/host/none.conf"
check "A asound.conf is 0644 under umask 077" test "$(mode "$TMP/r/etc/asound.conf")" = 644
check "A asound.conf names the PCM" grep -q 'slave.pcm "bluealsa"' "$TMP/r/etc/asound.conf"
run "" "$TMP/host/none.conf"
check "A no resolver answer leaves no asound.conf" test ! -e "$TMP/r/etc/asound.conf"

run bluealsa "$TMP/host/20-bluealsa.conf"
check "B the bluealsa conf is copied" cmp -s "$TMP/host/20-bluealsa.conf" "$TMP/r/etc/alsa/conf.d/20-bluealsa.conf"
check "B the copy is 0644" test "$(mode "$TMP/r/etc/alsa/conf.d/20-bluealsa.conf")" = 644
check "B the directories are 0755" test "$(mode "$TMP/r/etc/alsa")" = 755 -a "$(mode "$TMP/r/etc/alsa/conf.d")" = 755
# a stale copy goes when the unit has no file
R="$TMP/r"; ( umask 077; . "$TMP/fn.sh"; ANSWER=bluealsa HOST_CONF="$TMP/host/none.conf" R="$R"; export ANSWER; audio_setup )
check "B a stale copy is removed when the unit has no file" test ! -e "$TMP/r/etc/alsa/conf.d/20-bluealsa.conf"
# a link in the chroot is not followed
R="$TMP/r"; rm -rf "$R"; mkdir -p "$R/etc" "$TMP/elsewhere"; ln -s "$TMP/elsewhere" "$R/etc/alsa"
( umask 077; . "$TMP/fn.sh"; ANSWER=bluealsa HOST_CONF="$TMP/host/20-bluealsa.conf" R="$R"; export ANSWER; audio_setup )
check "B nothing is written through a linked etc/alsa" test -z "$(ls -A "$TMP/elsewhere")"

run default:CARD=vc4hdmi0 "$TMP/host/none.conf"
check "C a default:CARD name becomes plughw on that card" grep -q 'slave.pcm "plughw:CARD=vc4hdmi0,DEV=0"' "$TMP/r/etc/asound.conf"
run default:CARD=vc4hdmi0 "$TMP/host/none.conf" 1
check "C an unopenable PCM gives a null default" grep -q "type null" "$TMP/r/etc/asound.conf"
check "C the null default is 0644" test "$(mode "$TMP/r/etc/asound.conf")" = 644
run bluealsa "$TMP/host/none.conf" 1
check "C bluealsa is not tried" grep -q 'slave.pcm "bluealsa"' "$TMP/r/etc/asound.conf"
run plughw:CARD=Device,DEV=0 "$TMP/host/none.conf" 0
check "C an openable PCM is kept" grep -q 'slave.pcm "plughw:CARD=Device,DEV=0"' "$TMP/r/etc/asound.conf"

# D an HDMI card whose ELD lists no audio format is no sink: the default is the null PCM
ELD=$ELD_NONE; run default:CARD=vc4hdmi0 "$TMP/host/none.conf" 0
check "D an HDMI card with no audio descriptor gives a null default" grep -q "type null" "$TMP/r/etc/asound.conf"
check "D the ELD of that card is the one asked" grep -q -- "-c vc4hdmi0 cget iface=PCM,name=ELD" "$TMP/amixer.log"
ELD=$ELD_ZERO; run default:CARD=vc4hdmi1 "$TMP/host/none.conf" 0
check "D an all-zero ELD (no monitor) gives a null default" grep -q "type null" "$TMP/r/etc/asound.conf"
ELD=$ELD_SOUND; run default:CARD=vc4hdmi0 "$TMP/host/none.conf" 0
check "D an HDMI card with an audio descriptor is kept" grep -q 'slave.pcm "plughw:CARD=vc4hdmi0,DEV=0"' "$TMP/r/etc/asound.conf"
ELD=$ELD_NONE; run bluealsa "$TMP/host/none.conf" 0
check "D bluealsa is not judged by an ELD" grep -q 'slave.pcm "bluealsa"' "$TMP/r/etc/asound.conf"
run plughw:CARD=Device,DEV=0 "$TMP/host/none.conf" 0
check "D a USB card is not judged by an ELD" grep -q 'slave.pcm "plughw:CARD=Device,DEV=0"' "$TMP/r/etc/asound.conf"
ELD_FAIL=1; run default:CARD=vc4hdmi0 "$TMP/host/none.conf" 0
check "D an amixer that fails leaves the HDMI card alone" grep -q 'slave.pcm "plughw:CARD=vc4hdmi0,DEV=0"' "$TMP/r/etc/asound.conf"
ELD_FAIL=
# E a Bluetooth sink that has just come back: an unpinned bluealsa answer is pinned to the A2DP sink BlueALSA lists, after a
# wait for it, and the choice goes to stderr (the session log)
mkdir -p "$TMP/ba"
cat > "$TMP/ba/bluealsa-aplay" <<'STUB'
#!/bin/sh
n=$(cat "$BA_COUNT" 2>/dev/null || echo 0); n=$((n + 1)); echo "$n" > "$BA_COUNT"
[ "$n" -gt "${BA_AFTER:-0}" ] && printf '%s\n' "$BA_LIST"
exit 0
STUB
printf '#!/bin/sh\nexit 0\n' > "$TMP/ba/sleep"; chmod +x "$TMP/ba/bluealsa-aplay" "$TMP/ba/sleep"
BA_SCO=$'bluealsa:DEV=00:11:22:33:44:01,PROFILE=sco,SRV=org.bluealsa\n    SPEAKER, playback\nbluealsa:DEV=00:11:22:33:44:55,PROFILE=a2dp,SRV=org.bluealsa\n    HEADSET, playback'
runE() { R="$TMP/r"; rm -rf "$R"; mkdir -p "$R/etc"; echo 0 > "$TMP/ba.count"
    ( umask 077; . "$TMP/fn.sh"; ANSWER=plug:bluealsa HOST_CONF="$TMP/host/none.conf" R="$R" CHECK_RC=0 BA_LIST="$1" BA_AFTER="${2:-0}" BA_COUNT="$TMP/ba.count" AUDIO_BT_WAIT=5
      export ANSWER CHECK_RC BA_LIST BA_AFTER BA_COUNT AUDIO_BT_WAIT; PATH="$TMP/ba:$PATH"; audio_setup ) 2> "$TMP/e.err"; }
runE "$BA_SCO"
check "E the listed A2DP sink is pinned (a SCO entry listed first is skipped)" grep -q 'slave.pcm "bluealsa:DEV=00:11:22:33:44:55,PROFILE=a2dp"' "$TMP/r/etc/asound.conf"
check "E the choice is logged on stderr" grep -q 'win.sh: audio: Bluetooth sink 00:11:22:33:44:55' "$TMP/e.err"
runE "$BA_SCO" 3
check "E an A2DP sink that appears on the 4th look is waited for" grep -q 'DEV=00:11:22:33:44:55,PROFILE=a2dp' "$TMP/r/etc/asound.conf"
runE "$BA_SCO" 99
check "E no A2DP sink within the wait leaves the default Bluetooth PCM" grep -q 'slave.pcm "bluealsa"' "$TMP/r/etc/asound.conf"
check "E ... and says so" grep -q 'no A2DP sink listed' "$TMP/e.err"
# E2 the user's selected Bluetooth sink: arca-audio-pcm run as root cannot see the arca account's settings (its home is
# root's) and answers an unpinned "plug:bluealsa", so the resolver is run AS the arca account, where it answers the pinned
# "bluealsa:DEV=<mac>,PROFILE=a2dp". That sink is the one used, however many others BlueALSA lists, and is waited for.
printf '#!/bin/sh\necho "$*" >> "$SU_LOG"\nwhile [ "$1" != -c ]; do shift; done\nshift\nexec sh -c "$1"\n' > "$TMP/ba/su"
chmod +x "$TMP/ba/su"
BA_TWO=$'bluealsa:DEV=00:11:22:33:44:55,PROFILE=a2dp,SRV=org.bluealsa\n    FIRST, playback\nbluealsa:DEV=00:11:22:33:44:99,PROFILE=a2dp,SRV=org.bluealsa\n    SECOND, playback'
runP() { # <answer> <list> [<listed after N looks>]
    R="$TMP/r"; rm -rf "$R"; mkdir -p "$R/etc"; echo 0 > "$TMP/ba.count"; : > "$TMP/su.log"
    ( umask 077; . "$TMP/fn.sh"; ANSWER="$1" HOST_CONF="$TMP/host/none.conf" R="$R" CHECK_RC=0 BA_LIST="$2" BA_AFTER="${3:-0}" BA_COUNT="$TMP/ba.count" AUDIO_BT_WAIT=5 ARCA_USER=arca SU_LOG="$TMP/su.log"
      export ANSWER CHECK_RC BA_LIST BA_AFTER BA_COUNT AUDIO_BT_WAIT SU_LOG; PATH="$TMP/ba:$PATH"; audio_setup ) 2> "$TMP/e.err"; }
runP "bluealsa:DEV=00:11:22:33:44:99,PROFILE=a2dp" "$BA_TWO"
check "E2 the selected sink (listed second of two) is the one pinned" grep -q 'slave.pcm "bluealsa:DEV=00:11:22:33:44:99,PROFILE=a2dp"' "$TMP/r/etc/asound.conf"
check "E2 the first A2DP sink is not pinned" test -z "$(grep 44:55 "$TMP/r/etc/asound.conf")"
check "E2 the choice is logged" grep -q 'win.sh: audio: Bluetooth sink 00:11:22:33:44:99' "$TMP/e.err"
check "E2 the resolver is run as the arca account" grep -q -- '-c .*arca-audio-pcm' "$TMP/su.log"
check "E2 ... as the account named ARCA_USER" grep -q ' arca -c ' "$TMP/su.log"
runP "bluealsa:DEV=00:11:22:33:44:99,PROFILE=a2dp" "$BA_TWO" 3
check "E2 the selected sink is waited for (4th look)" test "$(cat "$TMP/ba.count")" = 4
runP "bluealsa:DEV=00:11:22:33:44:99,PROFILE=a2dp" "$BA_SCO" 99
check "E2 a selected sink never listed stays pinned, not swapped for another" grep -q 'slave.pcm "bluealsa:DEV=00:11:22:33:44:99,PROFILE=a2dp"' "$TMP/r/etc/asound.conf"
check "E2 ... and says so" grep -q 'selected Bluetooth sink 00:11:22:33:44:99 not listed' "$TMP/e.err"
runP "plug:bluealsa" "$BA_TWO"
check "E2 nothing selected: the first A2DP sink is used" grep -q 'DEV=00:11:22:33:44:55,PROFILE=a2dp' "$TMP/r/etc/asound.conf"
runP "" "$BA_TWO"
check "E2 a resolver that answers nothing leaves no asound.conf" test ! -e "$TMP/r/etc/asound.conf"
run bluealsa "$TMP/host/none.conf" 0
check "E without bluealsa-aplay the default Bluetooth PCM stays" grep -q 'slave.pcm "bluealsa"' "$TMP/r/etc/asound.conf"
echo "win_audio_test: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
