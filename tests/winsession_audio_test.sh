#!/bin/bash
#
# winsession_audio_test.sh - `winsession play <id>` with <id>.audio (resampler=linear, FAST SOUND MIXING on the Game
# settings page) sets the bottle-wide HKCU\Software\Wine\DirectSound value Resampler=linear for the session and
# deletes it when the program ends; with no file (or other content) it sets nothing. A session killed before the end
# leaves the value, and the next start of a tile without the file removes it. A tile that never used it makes no
# registry call. Runs whole against a fake wine whose registry is a file of "<key> <name>=<value>" lines.
# Host-only, no device. Run from the repo root in WSL: ./tests/winsession_audio_test.sh
# shellcheck disable=SC2016,SC2034
set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
WS="${WS:-$SCRIPT_DIR/../windows_apps/winsession.sh}"
T="$(mktemp -d)"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok()  { pass=$((pass+1)); echo "  PASS  $*"; }
bad() { fail=$((fail+1)); echo "  FAIL  $*"; }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

BIN=$T/bin; H=$T/home; mkdir -p "$BIN" "$H/.wine/dosdevices" "$H/.wine/drive_c/Games" "$T/apps" "$T/vgl" "$T/stick"
sed -e "s#/tmp/#$T/#g" -e "s#/mnt/d#$T/stick#g" -e "s#/opt/VirtualGL/bin/vglrun#$T/vgl/vglrun#" -e "s#^APPS=.*#APPS=$T/apps#" "$WS" > "$T/ws.sh"
# The fake wine: `reg add|delete <key> /v <name> [/d <value>] /f` edits $REG; a plain run (the game) records
# the registry it saw in $SEEN, which is how the test knows the value was there while the program ran.
cat > "$BIN/wine" <<'FAKE'
#!/bin/sh
if [ "$1" != reg ]; then cat "$REG" > "$SEEN"; exit 0; fi
printf "%s\n" "$*" >> "$CALLS"
op=$2; k=$3; n=; v=
while [ $# -gt 0 ]; do [ "$1" = /v ] && n=$2; [ "$1" = /d ] && v=$2; shift; done
while IFS= read -r l; do case $l in "$k $n="*) ;; *) echo "$l" ;; esac; done < "$REG" > "$REG.n"
[ "$op" = add ] && echo "$k $n=$v" >> "$REG.n"
mv "$REG.n" "$REG"
exit 0
FAKE
printf '#!/bin/sh\nshift 2\nexec "$@"\n' > "$T/vgl/vglrun"
printf '#!/bin/sh\nexit 0\n' > "$BIN/xset"
printf '#!/bin/sh\nexit 1\n' > "$BIN/pgrep"
cat > "$BIN/winentries" <<'FAKE'
#!/bin/sh
case $1 in hide) echo "$2" ;; target) cat "$2" ;; esac
exit 0
FAKE
for c in wineserver wincd xdotool wingl; do printf '#!/bin/sh\nexit 0\n' > "$BIN/$c"; done
chmod +x "$BIN"/* "$T/vgl/vglrun"
D=$H/.wine/drive_c/Games
: > "$D/a.exe"; : > "$D/b.exe"
printf 'exe\n%s\n' "$D/a.exe" > "$T/apps/ta.run"
printf 'exe\n%s\n' "$D/b.exe" > "$T/apps/tb.run"

play() { REG=$T/reg CALLS=$T/calls SEEN=$T/seen HOME=$H PATH="$BIN:$PATH" timeout 60 sh "$T/ws.sh" play "$1" > "$T/out" 2>&1; }
: > "$T/reg"; : > "$T/calls"; : > "$T/seen"
K='HKCU\Software\Wine\DirectSound'
check "a tile with no .audio makes no registry call" 'play ta; [ ! -s "$T/calls" ] && [ ! -s "$T/reg" ]'
echo resampler=linear > "$T/apps/ta.audio"
check "on: the program runs with Resampler=linear in the bottle" 'play ta; grep -qxF "$K Resampler=linear" "$T/seen"'
check "on: the value is gone again when the program ends" '[ ! -s "$T/reg" ]'
check "off for another tile: the value was not there for it" ': > "$T/seen"; play tb; [ ! -s "$T/seen" ]'
echo garbage > "$T/apps/ta.audio"
check "other content counts as off" ': > "$T/calls"; play ta; [ ! -s "$T/calls" ] && [ ! -s "$T/reg" ]'
echo resampler=linear > "$T/apps/ta.audio"
# a session killed before its end: value and mark stay
sed 's#^    audio_clear$#    :#' "$T/ws.sh" > "$T/ws-crash.sh"
check "a session killed before its end leaves the value" 'cp "$T/ws.sh" "$T/ws.keep"; cp "$T/ws-crash.sh" "$T/ws.sh"; play ta; cp "$T/ws.keep" "$T/ws.sh"; grep -qxF "$K Resampler=linear" "$T/reg"'
rm -f "$T/apps/ta.audio"
check "the next start without the file removes it" 'play ta; [ ! -s "$T/reg" ]'
check "and the start after that makes no call" ': > "$T/calls"; play ta; [ ! -s "$T/calls" ]'

echo "winsession_audio_test: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
