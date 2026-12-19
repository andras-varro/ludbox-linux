#!/bin/bash
# shellcheck disable=SC2016,SC2034,SC1090  # script text and a cut-out function are quoted on purpose
#
# win_read_test.sh - windows_apps/win.sh runs as root from the open wine-launch verb, and the tile files it reads
# (<id>.size, <id>.screen, <id>.pad) belong to the wine account. Root must not open them: a link or a FIFO there is
# followed with root's rights (or hangs it). They are read through "arca_priv wine-exec /", size-capped, regular
# files only, and winwatch is given a root-owned copy of the pad file.
#   A  wine_read: a regular file is returned and capped, a link, a FIFO and a missing file give nothing (no hang)
#   B  win.sh itself: no direct open of the tile files, the watcher gets the copy, the copy is removed on exit
# Host-only. The stub helper runs the command as the current user (it cannot drop privileges), so what it cannot see
# is the real drop; it asserts the routing and the checks inside the command.
# WIN_SRC names a different win.sh (used to count the failures against the pre-change one).

set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
WS="${WIN_SRC:-$REPO_DIR/windows_apps/win.sh}"
GREEN='\033[0;32m'; RED='\033[0;31m'; NC='\033[0m'
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
control() { local d="$1"; shift; if "$@"; then bad "$d (the assertion passed against a decoy)"; else ok "$d"; fi; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM
printf '#!/bin/sh\necho "$*" >> "%s/helper.log"\n[ "$1" = wine-exec ] || exit 9\nexec sh -c "$3"\n' "$TMP" > "$TMP/helper"
chmod +x "$TMP/helper"
awk '/^wine_read\(\) \{/,/^}/' "$WS" > "$TMP/fn.sh"
rd() { ( ARCA_PRIV="$TMP/helper"; . "$TMP/fn.sh"; wine_read "$@" ); }

mkdir -p "$TMP/apps"
printf '800x480\n' > "$TMP/apps/a.size"
head -c 5000 /dev/zero | tr '\0' 'x' > "$TMP/apps/big.pad"
ln -s "$TMP/apps/a.size" "$TMP/apps/link.size"
mkfifo "$TMP/apps/fifo.size"

check "A the function exists in win.sh" test -s "$TMP/fn.sh"
check "A a regular file is returned" test "$(rd "$TMP/apps/a.size" 32 2>/dev/null)" = 800x480
check "A the read is size-capped" test "$(rd "$TMP/apps/big.pad" 2048 2>/dev/null | wc -c)" = 2048
check "A a symlink gives nothing" test -z "$(rd "$TMP/apps/link.size" 32 2>/dev/null)"
check "A a FIFO gives nothing and does not hang" test -z "$(timeout 5 bash -c '. "$1"; ARCA_PRIV="$2"; wine_read "$3" 32' _ "$TMP/fn.sh" "$TMP/helper" "$TMP/apps/fifo.size" 2>/dev/null)"
check "A a missing file gives nothing" test -z "$(rd "$TMP/apps/none" 32 2>/dev/null)"
check "A every read went through wine-exec /" grep -q '^wine-exec / ' "$TMP/helper.log"
control "A control: the symlink target is readable directly (the check above is the function's, not the fixture's)" test -z "$(cat "$TMP/apps/link.size")"

grep -v '^[[:space:]]*#' "$WS" > "$TMP/code.sh"
control "B control: a decoy line that cats a tile file is detected" test -z "$(printf 'x=$(cat "$APPS/$2.size")\n' | grep -E 'cat "\$APPS/')"
check "B win.sh never cats a tile file directly" test -z "$(grep -E 'cat "\$APPS/' "$TMP/code.sh")"
check "B winwatch is not given the tile's own pad path" test -z "$(grep -E 'pad="\$APPS/' "$TMP/code.sh")"
check "B winwatch gets a root-owned copy" grep -q 'pad=\$padcopy' "$TMP/code.sh"
check "B the copy is removed on exit" grep -q 'rm -f "\$padcopy"' "$TMP/code.sh"

echo ""
echo "win_read_test: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
