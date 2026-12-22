#!/bin/bash
#
# winsession_version_test.sh - `winsession play <id>` gives a tile its own Windows version: with <id>.winver it writes
# the AppDefaults Version key named by the program's full path (C: for drive_c, the drive letter of a dosdevices
# link otherwise), and with the file gone (or holding a name outside the list) it removes the key it wrote last time.
# A tile that never had one makes no registry call. The script runs whole against a fake wine whose registry is a
# file of "<key> <value>" lines. Host-only, no device. Run from the repo root in WSL: ./tests/winsession_version_test.sh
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
# The registry is the file $T/reg, one "<AppDefaults key> <value>" line per Version value; $T/calls counts reg calls.
cat > "$BIN/wine" <<'FAKE'
#!/bin/sh
[ "$1" = reg ] || exit 0
printf "%s\n" "$*" >> "$CALLS"
op=$2; k=$3; v=
while [ $# -gt 0 ]; do [ "$1" = /d ] && v=$2; shift; done
k=${k#HKCU\\Software\\Wine\\AppDefaults\\}
case $op in
add) grep -v "^$k " "$REG" > "$REG.n" 2>/dev/null; echo "$k $v" >> "$REG.n"; mv "$REG.n" "$REG" ;;
delete) grep -v "^$k " "$REG" > "$REG.n" 2>/dev/null; mv "$REG.n" "$REG" ;;
esac
exit 0
FAKE
printf '#!/bin/sh\nshift 2\nexec "$@"\n' > "$T/vgl/vglrun"
printf '#!/bin/sh\nexit 0\n' > "$BIN/xset"
printf '#!/bin/sh\nexit 1\n' > "$BIN/pgrep"
# winentries: hide prints the path it is given; target prints the program a shortcut stands for.
cat > "$BIN/winentries" <<'FAKE'
#!/bin/sh
case $1 in hide) echo "$2" ;; target) cat "$2" ;; esac
exit 0
FAKE
for c in wineserver wincd xdotool wingl; do printf '#!/bin/sh\nexit 0\n' > "$BIN/$c"; done
chmod +x "$BIN"/* "$T/vgl/vglrun"
D=$H/.wine/drive_c/Games
: > "$D/a.exe"; : > "$T/stick/b.exe"; echo "$D/a.exe" > "$D/a.lnk"
printf 'exe\n%s\n' "$D/a.exe" > "$T/apps/ta.run"
printf 'exe\n%s\n' "$T/stick/b.exe" > "$T/apps/tb.run"
printf 'lnk\n%s\n' "$D/a.lnk" > "$T/apps/tl.run"

# play <id>: one session of the tile; the registry file and call log persist between calls.
play() { REG=$T/reg CALLS=$T/calls HOME=$H PATH="$BIN:$PATH" timeout 60 sh "$T/ws.sh" play "$1" > "$T/out" 2>&1; }
: > "$T/reg"; : > "$T/calls"
KA='c:/Games/a.exe'
check "a tile with no .winver makes no registry call" 'play ta; [ ! -s "$T/calls" ] && [ ! -s "$T/reg" ]'
echo win98 > "$T/apps/ta.winver"
check "win98 writes the program's full-path key" 'play ta; grep -qx "$KA win98" "$T/reg"'
check "another tile's program keeps the common version (no key)" 'play tl; ! grep -q "^e:" "$T/reg"; [ "$(wc -l < "$T/reg")" -eq 1 ]'
echo winxp > "$T/apps/ta.winver"
check "a changed choice replaces the value" 'play ta; grep -qx "$KA winxp" "$T/reg" && [ "$(wc -l < "$T/reg")" -eq 1 ]'
echo win2k > "$T/apps/tb.winver"
check "a program on a stick is keyed by its drive letter (D: is the stick here)" 'play tb; grep -qx "d:/b.exe win2k" "$T/reg"'
check "the other tile keeps its key" 'grep -qx "$KA winxp" "$T/reg"'
rm -f "$T/apps/ta.winver"
check "back on the default removes the key it wrote" 'play ta; ! grep -q "^c:/Games/a.exe " "$T/reg" && grep -qx "d:/b.exe win2k" "$T/reg"'
check "and the record is gone, so the next start makes no call" ': > "$T/calls"; play ta; [ ! -s "$T/calls" ]'
echo win10 > "$T/apps/tl.winver"
check "a shortcut tile is keyed by its target program" 'play tl; grep -qx "$KA win10" "$T/reg"'
echo vista > "$T/apps/tl.winver"
check "a name outside the list counts as the default" 'play tl; ! grep -q "^c:/Games/a.exe " "$T/reg"'

echo "winsession_version_test: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
