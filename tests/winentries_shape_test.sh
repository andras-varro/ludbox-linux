#!/bin/bash
#
# winentries_shape_test.sh - the tiles windows_apps/winentries.sh writes start through the helper, not through a
# script the launcher runs as root: every manifest is exec=/opt/games/arca_priv with args=wine-launch <stem>,
# none carries privileged=, and no <id>.sh is written into the apps folder (the wine account owns that folder,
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
check "four fixed tiles exist" '[ -f "$A/install.app" ] && [ -f "$A/uninstall.app" ] && [ -f "$A/files.app" ] && [ -f "$A/add.app" ]'
check "no manifest carries privileged=" '! grep -q "^privileged" "$A"/*.app'
check "no <id>.sh in the apps folder" '! ls "$A"/*.sh >/dev/null 2>&1'
check "the game tile execs the helper" 'grep -qx "exec=/opt/games/arca_priv" "$A"/w-cool-game-*.app'
check "the game tile passes wine-launch <its own id>" 'id=$(basename "$A"/w-cool-game-*.app .app); grep -qx "args=wine-launch $id" "$A/$id.app"'
check "install, uninstall and files pass wine-launch <name>" 'for n in install uninstall files; do grep -qx "args=wine-launch $n" "$A/$n.app" && grep -qx "exec=/opt/games/arca_priv" "$A/$n.app" || exit 1; done'
check "the Add program tile needs no helper" 'grep -qx "exec=/opt/games/control_panel" "$A/add.app"'

echo "winentries_shape_test: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
