#!/bin/bash
#
# winsession_fit_test.sh - the Wine desktop of a session is the X screen's size at every start: `winsession play` writes
# Explorer\Desktops Default as the X screen's size (whatever size win.sh chose, or the unit's when none) unless the
# bottle's own user.reg already holds it, so a size chosen later, a changed screen and a second bottle are all applied.
# With xsetroot installed the root pointer is set to an arrow. Runs whole against fake wine/xdotool/xsetroot.
# Host-only. Run from the repo root in WSL: ./tests/winsession_fit_test.sh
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
# wine reg add ... /v Default /d <size>: the call log gets the size, the bottle's user.reg the key (as the wineserver saves it).
cat > "$BIN/wine" <<'FAKE'
#!/bin/sh
[ "$1" = reg ] || exit 0
v=; while [ $# -gt 0 ]; do [ "$1" = /d ] && v=$2; shift; done
echo "$v" >> "$CALLS"
printf '[Software\\\\Wine\\\\Explorer\\\\Desktops] 1798174353\n#time=1\n"Default"="%s"\n\n' "$v" > "$HOME/.wine/user.reg"
exit 0
FAKE
printf '#!/bin/sh\n[ "$1" = getdisplaygeometry ] && echo "$GEO"\nexit 0\n' > "$BIN/xdotool"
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

play() { GEO=${1:-1920 1200} CALLS="$T/calls" ROOTLOG="$T/root" HOME="$H" PATH="$BIN:$PATH" timeout 60 sh "$T/ws.sh" play ta > "$T/out" 2>&1; }
: > "$T/calls"; : > "$T/root"
check "a bottle with no size recorded gets the screen's size" 'play; [ "$(cat "$T/calls")" = 1920x1200 ]'
check "the root pointer is set to an arrow" 'grep -q "left_ptr" "$T/root"'
check "the same screen again makes no call" ': > "$T/calls"; play; [ ! -s "$T/calls" ]'
check "a chosen smaller screen is applied to the desktop" 'play "1024 768"; [ "$(cat "$T/calls")" = 1024x768 ]'
check "and so is going back to the larger one" ': > "$T/calls"; play; [ "$(cat "$T/calls")" = 1920x1200 ]'
check "another bottle with a stale size is written too" ': > "$T/calls"; printf "[Software\\\\\\\\Wine\\\\\\\\Explorer\\\\\\\\Desktops] 1\n\"Default\"=\"800x480\"\n\n" > "$H/.wine/user.reg"; play; [ "$(cat "$T/calls")" = 1920x1200 ]'
check "no readable geometry leaves the registry alone" ': > "$T/calls"; play " "; [ ! -s "$T/calls" ]'
rm -f "$BIN/xsetroot"
check "without xsetroot the session still runs" ': > "$T/calls"; play "1280 800"; [ "$(cat "$T/calls")" = 1280x800 ]'

# 16-bit programs: an NE executable gets <id>.w16 and, with no <id>.size, one xrandr to 1024x768 on its first session;
# a PE (32-bit) program, a DOS one, and a tile with its own size are left alone.
printf '#!/bin/sh\necho "$*" >> "$XRLOG"\nexit 0\n' > "$BIN/xrandr"; chmod +x "$BIN/xrandr"
# mkexe <file> <2 bytes at e_lfanew>: MZ, e_lfanew = 0x80, the signature there
mkexe() { { printf 'MZ'; head -c 58 /dev/zero; printf '\200\000\000\000'; head -c 64 /dev/zero; printf '%s' "$2"; head -c 32 /dev/zero; } > "$1"; }
mkexe "$D/ne.exe" NE; mkexe "$D/pe.exe" PE; mkexe "$D/le.exe" LE; printf 'not an exe at all' > "$D/dos.exe"
play16() { printf 'exe\n%s\n' "$D/$1" > "$T/apps/ta.run"; : > "$T/xr"; XRLOG="$T/xr" play "${2:-1920 1200}"; }
rm -f "$T/apps/ta.size" "$T/apps/ta.w16"
check "a 16-bit program with no size: marker written" 'play16 ne.exe; [ "$(cat "$T/apps/ta.w16")" = 16 ]'
check "a 16-bit program with no size: first session goes to 1024x768" '[ "$(cat "$T/xr")" = "-s 1024x768" ]'
check "a 16-bit program already on 1024x768 makes no xrandr call" 'play16 ne.exe "1024 768"; [ ! -s "$T/xr" ]'
rm -f "$T/apps/ta.w16"
check "control: a PE program gets no marker and no xrandr call" 'play16 pe.exe; [ ! -e "$T/apps/ta.w16" ] && [ ! -s "$T/xr" ]'
check "control: an LE program is not 16-bit Windows" 'play16 le.exe; [ ! -e "$T/apps/ta.w16" ] && [ ! -s "$T/xr" ]'
check "control: a non-MZ file is not 16-bit" 'play16 dos.exe; [ ! -e "$T/apps/ta.w16" ] && [ ! -s "$T/xr" ]'
echo 1280x768 > "$T/apps/ta.size"
check "a 16-bit program with its own size keeps it (marker yes, xrandr no)" 'play16 ne.exe; [ "$(cat "$T/apps/ta.w16")" = 16 ] && [ ! -s "$T/xr" ]'
rm -f "$T/apps/ta.size"
check "a program that stops being 16-bit loses its marker" 'play16 pe.exe; [ ! -e "$T/apps/ta.w16" ]'

echo "winsession_fit_test: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
