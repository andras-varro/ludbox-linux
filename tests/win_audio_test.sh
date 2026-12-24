#!/bin/bash
# shellcheck disable=SC2016,SC2034,SC1090  # script text and a cut-out function are quoted on purpose
#
# win_audio_test.sh - windows_apps/win.sh audio_setup() prepares the chroot's ALSA for the wine account. win.sh runs as
# root under the privilege helper's umask 077, so what it writes is 0600 root, which Wine (the wine account) cannot
# read; and Debian's libasound2-plugin-bluez ships no configuration that defines pcm.bluealsa, so the unit's own file
# is copied into the chroot.
#   A  under umask 077 the written asound.conf is 0644 (and is absent when no resolver answers)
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
mkdir -p "$TMP/bin" "$TMP/host"
printf '#!/bin/sh\necho "$ANSWER"\n' > "$TMP/bin/arca-audio-pcm"; chmod +x "$TMP/bin/arca-audio-pcm"
printf 'pcm.bluealsa {\n    type plug\n}\n' > "$TMP/host/20-bluealsa.conf"
awk '/^audio_setup\(\) \{/,/^}/' "$WS" \
    | sed -e "s#/opt/games/arca-audio-pcm#$TMP/bin/arca-audio-pcm#" -e "s# /usr/bin/arca-audio-pcm##" \
          -e "s#ba_host=.*#ba_host=\$HOST_CONF#" > "$TMP/fn.sh"
check "the function exists in win.sh" test -s "$TMP/fn.sh"
# run <answer> <hostconf> : fresh chroot tree, umask 077 as the privilege helper has it
run() { R="$TMP/r"; rm -rf "$R"; mkdir -p "$R/etc"; ( umask 077; . "$TMP/fn.sh"; ANSWER="$1" HOST_CONF="$2" R="$R"; export ANSWER; audio_setup ); }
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

echo "win_audio_test: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
