#!/bin/bash
#
# winsession_fit_test.sh - the Wine desktop of a session fills the X screen when win.sh set WIN_FIT_DESKTOP=1 (no size
# chosen, or xrandr refused it): `winsession play` writes Explorer\Desktops Default as the X screen's size, once
# (a marker holds it); a session without the flag puts the shipped 800x480 back once after a fitted one and otherwise
# makes no registry call (the RW20 path). With xsetroot installed the root pointer is set to an arrow. Runs whole against
# fake wine/xdotool/xsetroot. Host-only. Run from the repo root in WSL: ./tests/winsession_fit_test.sh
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
# wine reg add ... /v Default /d <size>: the call log gets the size.
cat > "$BIN/wine" <<'FAKE'
#!/bin/sh
[ "$1" = reg ] || exit 0
v=; while [ $# -gt 0 ]; do [ "$1" = /d ] && v=$2; shift; done
echo "$v" >> "$CALLS"
exit 0
FAKE
printf '#!/bin/sh\n[ "$1" = getdisplaygeometry ] && echo "1920 1200"\nexit 0\n' > "$BIN/xdotool"
printf '#!/bin/sh\necho "$*" >> "$ROOTLOG"\nexit 0\n' > "$BIN/xsetroot"
printf '#!/bin/sh\nshift 2\nexec "$@"\n' > "$T/vgl/vglrun"
printf '#!/bin/sh\nexit 0\n' > "$BIN/xset"
printf '#!/bin/sh\nexit 1\n' > "$BIN/pgrep"
printf '#!/bin/sh\ncase $1 in hide) echo "$2" ;; target) cat "$2" ;; esac\nexit 0\n' > "$BIN/winentries"
for c in wineserver wincd wingl; do printf '#!/bin/sh\nexit 0\n' > "$BIN/$c"; done
chmod +x "$BIN"/* "$T/vgl/vglrun"
D=$H/.wine/drive_c/Games
: > "$D/a.exe"
printf 'exe\n%s\n' "$D/a.exe" > "$T/apps/ta.run"

play() { WIN_FIT_DESKTOP=$1 CALLS="$T/calls" ROOTLOG="$T/root" HOME="$H" PATH="$BIN:$PATH" timeout 60 sh "$T/ws.sh" play ta > "$T/out" 2>&1; }
nofit() { env -u WIN_FIT_DESKTOP CALLS="$T/calls" ROOTLOG="$T/root" HOME="$H" PATH="$BIN:$PATH" timeout 60 sh "$T/ws.sh" play ta > "$T/out" 2>&1; }
: > "$T/calls"; : > "$T/root"
check "no flag, never fitted: no registry call (RW20 path)" 'nofit; [ ! -s "$T/calls" ]'
check "the root pointer is set to an arrow" 'grep -q "left_ptr" "$T/root"'
check "the flag writes the X screen's size" 'play 1; [ "$(cat "$T/calls")" = 1920x1200 ]'
check "a second fitted session makes no call" ': > "$T/calls"; play 1; [ ! -s "$T/calls" ]'
check "a session with a chosen size puts 800x480 back" 'nofit; [ "$(cat "$T/calls")" = 800x480 ]'
check "and the next one makes no call" ': > "$T/calls"; nofit; [ ! -s "$T/calls" ]'
rm -f "$BIN/xsetroot"
check "without xsetroot the session still runs" ': > "$T/calls"; play 1; [ "$(cat "$T/calls")" = 1920x1200 ]'

echo "winsession_fit_test: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
