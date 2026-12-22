#!/bin/bash
#
# wingl_test.sh - windows_apps/wingl.sh "year" prints the link year of a program that uses OpenGL (it, or a DLL in its
# folder or one level below, names opengl32) and no Direct3D DLL, and nothing for a Direct3D program, a stamp that is
# no link time, or a file that is not a PE image; windows_apps/winsession.sh play and run hand that year to the
# session as MESA_EXTENSION_MAX_YEAR (a shortcut tile through winentries target).
# Host-only, no device. Run from the repo root in WSL: ./tests/wingl_test.sh
# shellcheck disable=SC2016
set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
WG="${WG:-$SCRIPT_DIR/../windows_apps/wingl.sh}"
WS="${WS:-$SCRIPT_DIR/../windows_apps/winsession.sh}"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok()  { pass=$((pass+1)); echo "  PASS  $*"; }
bad() { fail=$((fail+1)); echo "  FAIL  $*"; }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

# pe <file> <link stamp> <strings>: a minimal PE image, e_lfanew 64, the file header's time stamp at 72.
le32() { printf '%b' "$(printf '\\%03o\\%03o\\%03o\\%03o' $(($1 & 255)) $(($1 >> 8 & 255)) $(($1 >> 16 & 255)) $(($1 >> 24 & 255)))"; }
pe() { { printf 'MZ'; head -c 58 /dev/zero; printf '\100\0\0\0PE\0\0\114\001\001\0'; le32 "$2"; printf '%s\0' "$3"; } > "$1"; }
Y1999=946000000; Y2003=1060000000; FIXED=708992537; LATER=4000000000
G=$T/c/Games
mkdir -p "$G/gl" "$G/gldll/ref" "$G/gld3d9" "$G/gld3d8" "$G/ddraw" "$G/fixed" "$G/later" "$G/notpe" "$G/d3d" "$G/setup"
pe "$G/gl/game.exe" $Y1999 'kernel32.dll opengl32'
pe "$G/gldll/run.exe" $Y2003 'kernel32.dll'
pe "$G/gldll/ref/render.dll" $Y2003 'OPENGL32.DLL'
pe "$G/gld3d9/game.exe" $Y2003 'opengl32.dll'
pe "$G/gld3d9/shader.dll" $Y2003 'd3d9.dll'
pe "$G/gld3d8/game.exe" $Y2003 'opengl32.dll D3D8.DLL'
pe "$G/ddraw/game.exe" $Y1999 'opengl32.dll ddraw.dll'
pe "$G/fixed/game.exe" $FIXED 'opengl32.dll'
pe "$G/later/game.exe" $LATER 'opengl32.dll'
printf 'MZ\0\0opengl32.dll\0' > "$G/notpe/game.exe"
pe "$G/d3d/game.exe" $Y2003 'd3d9.dll d3dx9_43.dll'
pe "$G/setup/game.exe" $Y1999 'opengl32'
pe "$G/setup/setup.exe" $Y1999 'd3d9.dll'

year() { sh "$WG" year "$1" 2> "$T/err"; }
check "year: a program naming opengl32 gets its link year" '[ "$(year "$G/gl/game.exe")" = 1999 ]'
check "year: a DLL one level below naming OPENGL32.DLL counts, with the year of the program" '[ "$(year "$G/gldll/run.exe")" = 2003 ]'
check "year: a DLL naming d3d9.dll makes it a Direct3D program (no limit)" '[ -z "$(year "$G/gld3d9/game.exe")" ]'
check "year: the program naming D3D8.DLL (any letter case) gets no limit" '[ -z "$(year "$G/gld3d8/game.exe")" ]'
check "year: ddraw.dll does not count as Direct3D" '[ "$(year "$G/ddraw/game.exe")" = 1999 ]'
check "year: the fixed 1992 stamp is no link time" '[ -z "$(year "$G/fixed/game.exe")" ]'
check "year: a stamp after today is no link time" '[ -z "$(year "$G/later/game.exe")" ]'
check "year: a file without a PE header gets no limit and no error" '[ -z "$(year "$G/notpe/game.exe")" ] && [ ! -s "$T/err" ]'
check "year: a Direct3D program without OpenGL gets no limit" '[ -z "$(year "$G/d3d/game.exe")" ]'
check "year: a set-up exe beside the program is not read" '[ "$(year "$G/setup/game.exe")" = 1999 ]'
sh "$WG" year "$G/none.exe" > /dev/null 2>&1
check "year: a missing program is refused" "[ $? = 1 ]"
sh "$WG" > /dev/null 2>&1
check "wingl without a verb is a usage error" "[ $? = 2 ]"

# The shipped play and run branches of winsession and its gl_year, with stubs for the session, the shortcut
# resolver and the screen record; session records the year it was started with.
branches() {
    awk '/^gl_year\(\) \{/{p=1} p{print} p&&/^}$/{exit}' "$1"
    echo 'case $1 in'
    awk '/^(play|run)\)$/{p=1} p{print} p&&/^    ;;$/{p=0}' "$1"
    echo 'esac'
}
BIN=$T/bin; A=$T/apps; mkdir -p "$BIN" "$A"
cp "$WG" "$BIN/wingl"
printf '#!/bin/sh\ncase $1 in hide) echo "$2";; target) cat "$2";; esac\n' > "$BIN/winentries"
chmod +x "$BIN/wingl" "$BIN/winentries"
printf 'exe\n%s\n' "$G/gl/game.exe" > "$A/w-gl.run"
printf 'lnk\n%s\n' "$T/gldll.lnk" > "$A/w-lnk.run"; printf '%s\n' "$G/gldll/run.exe" > "$T/gldll.lnk"
printf 'exe\n%s\n' "$G/d3d/game.exe" > "$A/w-d3d.run"
session() { echo "${MESA_EXTENSION_MAX_YEAR:-none}" > "$T/year"; }
screen_record() { :; }
# start <winsession copy> <args>: the year the session got.
start() {
    local ws=$1; shift
    branches "$ws" > "$T/branch.sh"
    rm -f "$T/year"
    export T
    ( unset MESA_EXTENSION_MAX_YEAR; export -f session screen_record; APPS=$A DRIVE_C=$T/c HOME=$T PATH="$BIN:$PATH" \
        bash "$T/branch.sh" "$@" > /dev/null 2>&1 )
    cat "$T/year" 2> /dev/null
}
check "play: an OpenGL program's tile starts with its year" '[ "$(start "$WS" play w-gl)" = 1999 ]'
check "play: a shortcut tile starts with the year of the program behind it" '[ "$(start "$WS" play w-lnk)" = 2003 ]'
check "play: a Direct3D tile starts with no limit" '[ "$(start "$WS" play w-d3d)" = none ]'
check "play: the tile keeps its year in <id>.gl" '[ "$(cat "$A/w-lnk.gl")" = 2003 ]'
# The shortcut now names the Direct3D program but is no newer than the kept year, so the year is not looked up.
printf '%s\n' "$G/d3d/game.exe" > "$T/gldll.lnk"; touch -r "$A/w-lnk.gl" "$T/gldll.lnk"
check "play: a second start takes the kept year" '[ "$(start "$WS" play w-lnk)" = 2003 ]'
touch -d 2000-01-01 "$A/w-lnk.gl"
check "play: a shortcut newer than the kept year is looked up again" '[ "$(start "$WS" play w-lnk)" = none ]'
check "run: a program run by path starts with its year" '[ "$(start "$WS" run Games/gl game.exe)" = 1999 ]'
sed '/^ *gl_year "/d' "$WS" > "$T/ws_old.sh"
check "control: a winsession without the gl_year calls starts the same tile with no limit" '[ "$(start "$T/ws_old.sh" play w-gl)" = none ]'

echo "wingl_test: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
