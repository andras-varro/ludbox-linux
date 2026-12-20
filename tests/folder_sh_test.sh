#!/bin/bash
#
# folder_sh_test.sh - the Wine Cellar tile's script (windows_apps/folder.sh) runs as the default user: the one root
# step (refreshing the tiles as the Wine account) is the helper's `wine-launch refresh`, the folder is the launcher's
# folder mode over the Wine account's apps directory, a failed refresh still shows the folder, and nothing in it
# reaches for the lab (root-only) or for `wine-launch folder` (which would run the UI as root).
# Host-only, no device. Run from the repo root in WSL: ./tests/folder_sh_test.sh
# shellcheck disable=SC2016,SC2034
set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
FS="${FS:-$SCRIPT_DIR/../windows_apps/folder.sh}"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok()  { pass=$((pass+1)); echo "  PASS  $*"; }
bad() { fail=$((fail+1)); echo "  FAIL  $*"; }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

LOG=$T/log; mkdir -p "$T/etc"
printf 'wine:x:1001:1001::/home/wine:-\narca:x:1000:1000::/home/arca:/bin/sh\n' > "$T/etc/passwd"
printf '#!/bin/sh\necho "user.sh" > /dev/null\nARCA_WINE_HOME=/home/wine\n' > "$T/user.sh"
printf '#!/bin/sh\necho "priv: $*" >> %s\nexit ${PRIV_RC:-0}\n' "$LOG" > "$T/priv"
printf '#!/bin/sh\necho "launcher: $*" >> %s\n' "$LOG" > "$T/launcher"
chmod +x "$T/priv" "$T/launcher"
run() { : > "$LOG"; ARCA_USER_SH=$T/user.sh ARCA_PRIV=$T/priv APP_LAUNCHER=$T/launcher WINLAB=$T/nolab sh "$FS" "$@" 2> "$T/err"; RC=$?; }

run /dev/fb0 /dev/input/touchscreen0
check "exit 0" '[ "$RC" = 0 ]'
check "the helper is asked to refresh, once, first" '[ "$(sed -n 1p "$LOG")" = "priv: wine-launch refresh" ] && [ "$(grep -c "^priv:" "$LOG")" = 1 ]'
check "the launcher gets fb, touch and the wine account's apps dir" '[ "$(sed -n 2p "$LOG")" = "launcher: /dev/fb0 /dev/input/touchscreen0 --folder /home/wine/apps Wine Cellar" ]'
check "no 'wine-launch folder' (that ran the UI as root)" '! grep -q "wine-launch folder" "$LOG"'
check "the script does not touch the root-only lab" '! grep -q "WINLAB\|run.sh" "$FS"'
PRIV_RC=3 run /dev/fb0 /dev/input/touchscreen0
check "a failed refresh still shows the folder" '[ "$RC" = 0 ] && grep -q "^launcher:" "$LOG" && [ -s "$T/err" ]'
run /dev/fb0
check "one argument: usage, exit 2, nothing run" '[ "$RC" = 2 ] && [ ! -s "$LOG" ]'
run a b c
check "three arguments: usage, exit 2" '[ "$RC" = 2 ] && [ ! -s "$LOG" ]'

echo "folder_sh_test: $pass passed, $fail failed"
[ "$fail" = 0 ]
