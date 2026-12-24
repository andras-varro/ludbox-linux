#!/bin/bash
#
# winnine_auto_test.sh - windows_apps/winnine.sh "auto" switches a program to Gallium Nine only when the program, or a
# DLL in its folder or one level below, names d3d9.dll or d3d8.dll; it leaves OpenGL programs, programs with a wrapper DLL
# of their own, and the other programs of a folder alone. "on" links d3d8to9 as d3d8.dll beside the bridge unless the
# program has a d3d8.dll of its own, and "off" removes only what "on" made. windows_apps/winentries.sh runs "auto" for
# the program behind each new tile of an install, found through the shortcut's ANSI base path.
# Host-only, no device. Run from the repo root in WSL: ./tests/winnine_auto_test.sh
# shellcheck disable=SC2016
set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
WN="${WN:-$SCRIPT_DIR/../windows_apps/winnine.sh}"
WE="${WE:-$SCRIPT_DIR/../windows_apps/winentries.sh}"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok()  { pass=$((pass+1)); echo "  PASS  $*"; }
bad() { fail=$((fail+1)); echo "  FAIL  $*"; }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

# A bottle with one program per case, a fake bridge and d3d8to9, a wine that records its arguments, and fake image tools.
H=$T/home; C=$H/.wine/drive_c; G=$C/Games; LB=$T/ludbox; BIN=$T/bin
BR=$T/bridge/d3d9-nine.dll.so
D8=$T/bridge/d3d8to9.dll
mkdir -p "$H/.wine/dosdevices" "$C/ProgramData/Microsoft/Windows/Start Menu/Programs" "$LB" "$BIN" "$T/bridge" \
    "$G/d9" "$G/d9dll/bin" "$G/gl" "$G/wrap" "$G/lnkd9" "$G/d8" "$G/own8"
ln -s ../drive_c "$H/.wine/dosdevices/c:"
: > "$BR"
: > "$D8"
printf 'MZ\0\0kernel32.dll\0d3d9.dll\0' > "$G/d9/game.exe"
printf 'MZ\0\0kernel32.dll\0' > "$G/d9dll/run.exe"
printf 'MZ\0\0D3D9.DLL\0' > "$G/d9dll/bin/render.dll"
printf 'MZ\0\0opengl32.dll\0' > "$G/gl/gl.exe"
printf 'MZ\0\0d3d9.dll\0' > "$G/gl/setup.exe"
printf 'MZ\0\0d3d9.dll\0' > "$G/wrap/w.exe"
printf 'MZ\0\0' > "$G/wrap/ddraw.dll"
printf 'MZ\0\0d3d9.dll\0' > "$G/lnkd9/play.exe"
printf 'MZ\0\0kernel32.dll\0D3D8.dll\0' > "$G/d8/game8.exe"
printf 'MZ\0\0d3d8.dll\0' > "$G/own8/own.exe"
printf 'MZ\0\0d3d9.dll\0' > "$G/own8/D3D8.DLL"
# A shortcut as Wine writes one: binary header, the ANSI base path ending in a NUL (in another letter case than the
# disk, as installers write it), then a counted UTF-16 relative path.
u16() { local s=$1; while [ -n "$s" ]; do printf '%s\0' "${s:0:1}"; s=${s:1}; done; }
{ printf 'L\0\0\0\001\024\002\0'; printf '\0C:\\GAMES\\LNKD9\\PLAY.EXE\0'; printf '\060\0'; u16 '..\..\Games\lnkd9\play.exe'; } \
    > "$C/ProgramData/Microsoft/Windows/Start Menu/Programs/Lnk Game.lnk"
export WINE_LOG=$T/wine.log
cat > "$BIN/wine" << 'EOF'
#!/bin/sh
# Records its arguments; "winepath -u" resolves a drive path without regard to letter case, as Wine does.
echo "$*" >> "$WINE_LOG"
if [ "$1" = winepath ] && [ "$2" = -u ]; then
    p=$HOME/.wine/dosdevices/$(printf '%s' "$3" | cut -c1 | tr '[:upper:]' '[:lower:]'):
    IFS='\'
    for c in ${3#?:}; do
        if [ -n "$c" ] && [ -n "$p" ]; then
            p=$(find "$p/" -mindepth 1 -maxdepth 1 -iname "$c" | head -n 1)
        fi
    done
    echo "$p"
fi
EOF
cp "$WN" "$BIN/winnine"
echo /home/root/winlab > "$LB/host-lab"
printf 'P6\n1 1\n255\n\0\0\0' > "$LB/windows_games.ppm"
printf '#!/bin/sh\nexit 1\n' > "$BIN/identify"
printf '#!/bin/sh\nfor a; do :; done\ncase $a in ppm:*) : > "${a#ppm:}";; esac\nexit 0\n' > "$BIN/convert"
chmod +x "$BIN/wine" "$BIN/winnine" "$BIN/identify" "$BIN/convert"

auto() { WINNINE_BRIDGE=$BR WINNINE_D3D8=$D8 PATH="$BIN:$PATH" sh "$WN" auto "$1"; }
wn() { WINNINE_BRIDGE=$BR WINNINE_D3D8=$D8 PATH="$BIN:$PATH" sh "$WN" "$@"; }
linked() { [ -L "$1/d3d9.dll" ] && [ "$(readlink "$1/d3d9.dll")" = "$BR" ]; }
linked8() { [ -L "$1/d3d8.dll" ] && [ "$(readlink "$1/d3d8.dll")" = "$D8" ]; }

auto "$G/d9/game.exe" > "$T/out" 2>&1
check "auto: a program that names d3d9.dll gets the bridge" 'linked "$G/d9"'
check "auto: and its d3d9 load order native,builtin" 'grep -q "AppDefaults.game.exe.DllOverrides /v d3d9 /d native,builtin" "$T/wine.log"'
auto "$G/d9dll/run.exe" > "$T/out" 2>&1
check "auto: a DLL one level below naming D3D9.DLL counts" 'linked "$G/d9dll"'
: > "$T/wine.log"
auto "$G/gl/gl.exe" > "$T/out" 2>&1
check "auto: an OpenGL program is left alone, a set-up exe beside it does not count" '! [ -e "$G/gl/d3d9.dll" ] && ! [ -e "$G/gl/d3d8.dll" ] && [ ! -s "$T/wine.log" ]'
auto "$G/wrap/w.exe" > "$T/out" 2>&1
check "auto: a program with its own ddraw.dll is left alone" '! [ -e "$G/wrap/d3d9.dll" ] && grep -q "ships its own ddraw.dll" "$T/out"'
auto "$G/d9/game.exe" > "$T/out" 2>&1
check "auto: a second run keeps the bridge" 'linked "$G/d9" && grep -q "uses Gallium Nine" "$T/out"'

: > "$T/wine.log"
auto "$G/d8/game8.exe" > "$T/out" 2>&1
check "auto: a program that names D3D8.dll gets d3d8to9 and the bridge" 'linked8 "$G/d8" && linked "$G/d8"'
check "auto: and its d3d8 and d3d9 load order native,builtin" 'grep -q "AppDefaults.game8.exe.DllOverrides /v d3d8 /d native,builtin" "$T/wine.log" && grep -q "AppDefaults.game8.exe.DllOverrides /v d3d9 /d native,builtin" "$T/wine.log"'
auto "$G/d8/game8.exe" > "$T/out" 2>&1
check "auto: a second run does not take d3d8to9 for the program's own" 'linked8 "$G/d8" && grep -q "uses Gallium Nine" "$T/out" && ! grep -q "ships its own" "$T/out"'
: > "$T/wine.log"
wn off "$G/d8/game8.exe" > "$T/out" 2>&1
check "off: removes d3d8to9, the bridge and both load orders" '! [ -e "$G/d8/d3d8.dll" ] && ! [ -e "$G/d8/d3d9.dll" ] && grep -q "game8.exe.DllOverrides /v d3d8 /f" "$T/wine.log" && grep -q "game8.exe.DllOverrides /v d3d9 /f" "$T/wine.log"'

: > "$T/wine.log"
auto "$G/own8/own.exe" > "$T/out" 2>&1
check "auto: a program with its own D3D8.DLL is left alone" '! [ -e "$G/own8/d3d9.dll" ] && grep -q "ships its own D3D8.DLL" "$T/out" && [ ! -s "$T/wine.log" ]'
wn on "$G/own8/own.exe" > "$T/out" 2>&1
check "on: a program with its own D3D8.DLL gets the bridge, its DLL stays" 'linked "$G/own8" && [ -f "$G/own8/D3D8.DLL" ] && ! [ -L "$G/own8/D3D8.DLL" ] && ! [ -e "$G/own8/d3d8.dll" ]'
check "on: and its d3d8 load order is not touched" '! grep -q "own.exe.DllOverrides /v d3d8" "$T/wine.log"'
wn off "$G/own8/own.exe" > "$T/out" 2>&1
check "off: the program's own D3D8.DLL and its d3d8 load order stay" '[ -f "$G/own8/D3D8.DLL" ] && ! [ -e "$G/own8/d3d9.dll" ] && ! grep -q "own.exe.DllOverrides /v d3d8" "$T/wine.log"'
rm -f "$D8"
wn on "$G/d9/game.exe" > "$T/out" 2>&1
check "on: refused when the lab has no d3d8to9" "[ $? = 1 ]"' && grep -q "no d3d8to9" "$T/out"'
: > "$D8"

: > "$T/before"
HOME=$H LUDBOX=$LB WINUSER=wine WINNINE_BRIDGE=$BR WINNINE_D3D8=$D8 PATH="$BIN:$PATH" sh "$WE" new "$T/before" > "$T/out" 2>&1
check "winentries new ran" "[ $? = 0 ]"
check "winentries new: the shortcut's tile exists" 'ls "$LB"/apps/w-lnk-game-*.app >/dev/null 2>&1'
check "winentries new: the program behind the shortcut gets the bridge" 'linked "$G/lnkd9"'

echo "winnine_auto_test: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
