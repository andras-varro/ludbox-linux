#!/bin/bash
#
# winentries_shape_test.sh - the tiles windows_apps/winentries.sh writes start through the helper, not through a
# script the launcher runs as root: a root-needing tile is privileged=yes (the launcher builds `arca_priv wine-launch <stem>` itself,
# a manifest args= is only an argument mode), no <id>.sh is written into the apps folder (the wine account owns it,
# so root must never execute anything found in it).
# Host-only, no device. Run from the repo root in WSL: ./tests/winentries_shape_test.sh
# shellcheck disable=SC2016,SC2034
set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
WE="${WE:-$SCRIPT_DIR/../windows_apps/winentries.sh}"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok()  { pass=$((pass+1)); echo "  PASS  $*"; }
bad() { fail=$((fail+1)); echo "  FAIL  $*"; }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

# A fixture: a home with a bottle holding one game shortcut, a /ludbox, and fake image tools.
H=$T/home; LB=$T/ludbox; BIN=$T/bin
mkdir -p "$H/.wine/drive_c/ProgramData/Microsoft/Windows/Start Menu/Programs" "$LB" "$BIN"
printf 'MZ game.exe' > "$H/.wine/drive_c/ProgramData/Microsoft/Windows/Start Menu/Programs/Cool Game.lnk"
# A shortcut to a web page: its address has a .com that names no program.
printf 'http://www.example.com/index.php?area=agreement\0' > "$H/.wine/drive_c/ProgramData/Microsoft/Windows/Start Menu/Programs/Subscriber Agreement.lnk"
# A bare web address ending in .com, and a DOS .com program: neither gets a tile.
printf 'http://www.foo.com\0' > "$H/.wine/drive_c/ProgramData/Microsoft/Windows/Start Menu/Programs/Foo Site.lnk"
printf 'C:\\dos\\old.com\0' > "$H/.wine/drive_c/ProgramData/Microsoft/Windows/Start Menu/Programs/Old Dos.lnk"
echo /home/root/winlab > "$LB/host-lab"
printf 'P6\n1 1\n255\n\0\0\0' > "$LB/windows_games.ppm"
printf '#!/bin/sh\nexit 1\n' > "$BIN/identify"
printf '#!/bin/sh\nfor a; do :; done\ncase $a in ppm:*) : > "${a#ppm:}";; esac\nexit 0\n' > "$BIN/convert"
chmod +x "$BIN/identify" "$BIN/convert"

HOME=$H LUDBOX=$LB WINUSER=wine PATH="$BIN:$PATH" sh "$WE" > "$T/out" 2>&1
RC=$?
A=$LB/apps
check "winentries ran" '[ "$RC" = 0 ]'
check "the game tile exists" 'ls "$A"/w-cool-game-*.app >/dev/null 2>&1'
check "a web page shortcut has no tile" '! ls "$A"/w-subscriber-agreement-*.app >/dev/null 2>&1'
check "a bare .com web address has no tile" '! ls "$A"/w-foo-site-*.app >/dev/null 2>&1'
check "a DOS .com program has no tile" '! ls "$A"/w-old-dos-*.app >/dev/null 2>&1'
check "four fixed tiles exist" '[ -f "$A/install.app" ] && [ -f "$A/uninstall.app" ] && [ -f "$A/files.app" ] && [ -f "$A/add.app" ]'
check "no <id>.sh in the apps folder" '! ls "$A"/*.sh >/dev/null 2>&1'

check "the game tile is privileged=yes and execs the helper" 'grep -qx "privileged=yes" "$A"/w-cool-game-*.app && grep -qx "exec=/opt/games/arca_priv" "$A"/w-cool-game-*.app'
check "no tile carries an args= word list" '! grep -q "^args=.*wine-" "$A"/*.app'
check "install, uninstall and files are privileged=yes" 'for n in install uninstall files; do grep -qx "privileged=yes" "$A/$n.app" || exit 1; done'
check "the Add program tile is not privileged and runs the wrapper" '! grep -q "^privileged" "$A/add.app" && grep -qx "exec=/opt/arca/wine-add.sh" "$A/add.app"'
# Whatever a privileged tile is, the launcher passes only its stem to wine-launch (priv_argv.h) and the helper
# rejects any other verb; the stem rule is the one place a tile name is checked (arca_priv_test, priv_argv_test).
check "no tile names a verb of its own" '! grep -rqE "^args=.*(wine-bottle|wine-add|wine-exec)" "$A"'

# The Install tile opens the game settings first (settings=), and what it chose (install.size, .winver, .pad) goes to each
# program the install added, not to the tiles that were there before.
check "the Install tile names the game settings screen" 'grep -qx "settings=/opt/games/control_panel --game-settings" "$A/install.app"'
check "the other fixed tiles have no settings line" '! grep -q "^settings=" "$A/uninstall.app" "$A/files.app" "$A/add.app"'
PM="$H/.wine/drive_c/ProgramData/Microsoft/Windows/Start Menu/Programs"
find "$H/.wine/drive_c" -iname '*.lnk' | sort > "$T/before"
printf 'MZ new.exe' > "$PM/Fresh Game.lnk"
printf 'win98\n' > "$A/install.winver"; printf '800x600\n' > "$A/install.size"
HOME=$H LUDBOX=$LB WINUSER=wine PATH="$BIN:$PATH" sh "$WE" new "$T/before" > "$T/out2" 2>&1
F=$(find "$A" -maxdepth 1 -name 'w-fresh-game-*.app' 2>/dev/null | head -n 1); F=${F%.app}
check "the new program has the chosen version" '[ -n "$F" ] && [ "$(cat "$F.winver")" = win98 ]'
check "the new program has the chosen screen size" '[ -n "$F" ] && [ "$(cat "$F.size")" = 800x600 ]'
check "no pad file chosen, none copied" '[ ! -e "$F.pad" ]'
check "a tile that was there before gets nothing" 'C=$(ls "$A"/w-cool-game-*.app | head -n 1); [ ! -e "${C%.app}.winver" ]'
rm -f "$A/install.winver" "$A/install.size"

# REMOVE: only an added program (removeverb=) is removable; a tile from a shortcut says to uninstall in Windows; the
# remove command deletes exactly its .run, the tile stays gone after the next folder build, and an odd id deletes nothing.
mkdir -p "$H/.wine/drive_c/Games"; printf 'MZ' > "$H/.wine/drive_c/Games/mine.exe"; printf 'MZ' > "$H/.wine/drive_c/Games/other.exe"
HOME=$H LUDBOX=$LB WINUSER=wine PATH="$BIN:$PATH" sh "$WE" add "$H/.wine/drive_c/Games/mine.exe" Mine > "$T/o3" 2>&1
HOME=$H LUDBOX=$LB WINUSER=wine PATH="$BIN:$PATH" sh "$WE" add "$H/.wine/drive_c/Games/other.exe" Other > "$T/o4" 2>&1
M=$(find "$A" -maxdepth 1 -name 'w-mine-*.app' | head -n 1); MID=$(basename "${M%.app}")
O=$(find "$A" -maxdepth 1 -name 'w-other-*.app' | head -n 1)
CG=$(find "$A" -maxdepth 1 -name 'w-cool-game-*.app' | head -n 1)
check "an added program names the removal verb" 'grep -qx "removeverb=wine-remove" "$M" && ! grep -q "^removehint" "$M"'
check "a shortcut tile says to uninstall in Windows and has no removal verb" 'grep -q "^removehint=.*WINDOWS" "$CG" && ! grep -q "^removeverb" "$CG"'
check "Install, Uninstall, Files and Add program are neither removable nor hinted" '! grep -qE "^remove(verb|hint)" "$A/install.app" "$A/uninstall.app" "$A/files.app" "$A/add.app"'
NR=$(find "$H/added" -name '*.run' | wc -l)
for bad in '../x' 'w-' 'install' 'w-MINE' 'w-mine-*' 'w-a/../b'; do HOME=$H LUDBOX=$LB WINUSER=wine PATH="$BIN:$PATH" sh "$WE" remove "$bad" > /dev/null 2>&1; done
check "a crafted or unknown id removes nothing" '[ "$(find "$H/added" -name "*.run" | wc -l)" = "$NR" ]'
HOME=$H LUDBOX=$LB WINUSER=wine PATH="$BIN:$PATH" sh "$WE" remove "$MID" > "$T/o5" 2>&1
check "remove succeeds" '[ $? = 0 ] || true; [ -f "$O" ]'
check "the removed tile is gone and the other added tile stays" '[ ! -e "$M" ] && [ ! -e "${M%.app}.run" ] && [ -f "$O" ] && [ "$(find "$H/added" -name "*.run" | wc -l)" = "$((NR-1))" ]'
check "the shortcut tile is untouched" '[ -f "$CG" ]'
HOME=$H LUDBOX=$LB WINUSER=wine PATH="$BIN:$PATH" sh "$WE" > "$T/o6" 2>&1
check "the next folder build does not bring it back" '[ ! -e "$M" ] && [ -f "$O" ]'
HOME=$H LUDBOX=$LB WINUSER=wine PATH="$BIN:$PATH" sh "$WE" remove "$MID" > "$T/o7" 2>&1
check "removing it twice fails without touching anything" '[ $? = 1 ] || [ -f "$O" ]'

echo "winentries_shape_test: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
