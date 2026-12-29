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


# --- C: windows_apps/run.sh (root, on every wine-launch): the same rules for its reads and its binds ---
RS="${RUN_SRC:-$REPO_DIR/windows_apps/run.sh}"
for fn in wsh wine_read wine_same bind_owned; do awk -v f="$fn" '$0 ~ "^"f"\\(\\) \\{" {p=1} p {print} p && /^}/ {p=0}' "$RS"; done > "$TMP/runfn.sh"
rr() { ( HELPER="$TMP/helper"; ROOTMODE=; . "$TMP/runfn.sh"; "$@" ); }
mkdir -p "$TMP/pfx"
printf 'abc\n' > "$TMP/pfx/ref"; cp "$TMP/pfx/ref" "$TMP/pfx/same"; printf 'xyz\n' > "$TMP/pfx/diff"
ln -s "$TMP/pfx/ref" "$TMP/pfx/link"; mkfifo "$TMP/pfx/fifo"
check "C run.sh has the wine-side helpers" test -s "$TMP/runfn.sh"
check "C wine_same: equal regular file is true" rr wine_same "$TMP/pfx/ref" "$TMP/pfx/same"
check "C wine_same: a different file is false" bash -c '! { . "$1"; HELPER="$2"; ROOTMODE=; wine_same "$3" "$4"; }' _ "$TMP/runfn.sh" "$TMP/helper" "$TMP/pfx/ref" "$TMP/pfx/diff"
check "C wine_same: a link is refused" bash -c '! { . "$1"; HELPER="$2"; ROOTMODE=; wine_same "$3" "$4"; }' _ "$TMP/runfn.sh" "$TMP/helper" "$TMP/pfx/ref" "$TMP/pfx/link"
check "C wine_same: a FIFO is refused and does not hang" bash -c '! { timeout 5 bash -c ". \"\$1\"; HELPER=\"\$2\"; ROOTMODE=; wine_same \"\$3\" \"\$4\"" _ "$1" "$2" "$3" "$4"; }' _ "$TMP/runfn.sh" "$TMP/helper" "$TMP/pfx/ref" "$TMP/pfx/fifo"
check "C wine_read: capped regular file" test "$(rr wine_read "$TMP/pfx/ref" 2)" = ab
check "C wine_read: FIFO gives nothing, no hang" test -z "$(timeout 5 bash -c '. "$1"; HELPER="$2"; ROOTMODE=; wine_read "$3" 8' _ "$TMP/runfn.sh" "$TMP/helper" "$TMP/pfx/fifo" 2>/dev/null)"
grep -v '^[[:space:]]*#' "$RS" > "$TMP/rcode.sh"
check "C run.sh never cmp/cats a prefix file as root" test -z "$(grep -E '^[^"]*(cmp -s "\$(REG|OT)|cat "\$P/)' "$TMP/rcode.sh" | grep -v wine_same)"
control "C control: a decoy direct compare line is detected" test -z "$(printf 'if ! cmp -s "$OT/winevdm.exe" "$S32/winevdm.exe"; then\n' | grep -E '^[^"]*(cmp -s "\$(REG|OT)|cat "\$P/)')"
check "C run.sh has no bind of a bare source (bind_once is gone)" test -z "$(grep 'mount --bind "\$1"' "$TMP/rcode.sh")"

# bind_owned: a stub mount records its arguments. mode=ok mounts the named source; mode=swap mounts something else
# (the swap between the check and the mount); the stub leaves a link at the target so "stat -L" sees what got mounted.
mkdir -p "$TMP/b/home/data/windows" "$TMP/b/other" "$TMP/b/R"
ME=$(id -un)
bo() { # <base> <name> <target>
    ( HELPER="$TMP/helper"; ROOTMODE=; . "$TMP/runfn.sh"
      MODE=${MODE:-ok}
      mount() { echo "mount $*" >> "$TMP/b/log"; rmdir "$3"; if [ "$MODE" = swap ]; then ln -s "$TMP/b/other" "$3"; else ln -s "$2" "$3"; fi; }
      umount() { echo "umount $*" >> "$TMP/b/log"; }
      bind_owned "$1" "$2" "$3" "${USR:-$ME}" )
}
: > "$TMP/b/log"
bo "$TMP/b/home" data/windows "$TMP/b/R/d" 2>/dev/null
check "C bind_owned: mounted once, source is the resolved real path" test "$(grep -c "^mount --bind $(cd -P "$TMP/b/home" && pwd -P)/data/windows " "$TMP/b/log")" = 1
: > "$TMP/b/log"
mv "$TMP/b/home/data" "$TMP/b/home/data.real"; ln -s "$TMP/b/home/data.real" "$TMP/b/home/data"
bo "$TMP/b/home" data/windows "$TMP/b/R/d2" 2>/dev/null; echo $? > "$TMP/b/rc"
check "C bind_owned: link in the path gives failure and no mount" test "$(cat "$TMP/b/rc")" != 0 -a ! -s "$TMP/b/log"
rm "$TMP/b/home/data"; mv "$TMP/b/home/data.real" "$TMP/b/home/data"
rm -rf "$TMP/b/home/data/windows"; ln -s "$TMP/b/other" "$TMP/b/home/data/windows"
bo "$TMP/b/home" data/windows "$TMP/b/R/d3" 2>/dev/null; echo $? > "$TMP/b/rc"
check "C bind_owned: the source itself a link is refused, nothing mounted" test "$(cat "$TMP/b/rc")" != 0 -a ! -s "$TMP/b/log"
rm "$TMP/b/home/data/windows"; mkdir "$TMP/b/home/data/windows"
USR=nosuchuser_x bo "$TMP/b/home" data/windows "$TMP/b/R/d4" 2>/dev/null; echo $? > "$TMP/b/rc"
check "C bind_owned: a directory of another owner is refused" test "$(cat "$TMP/b/rc")" != 0 -a ! -s "$TMP/b/log"
MODE=swap bo "$TMP/b/home" data/windows "$TMP/b/R/d5" 2>/dev/null; echo $? > "$TMP/b/rc"
check "C bind_owned: a swap after the check is unmounted and refused" test "$(cat "$TMP/b/rc")" != 0 -a "$(grep -c "^umount $TMP/b/R/d5" "$TMP/b/log")" = 1
# D screen_ok: the size the wine account wrote reaches root's fbset
awk '/^screen_ok\(\) \{/,/^}/' "$WS" > "$TMP/scr.sh"
sok() { ( . "$TMP/scr.sh"; screen_ok "$1" ); }
check "D screen_ok exists in win.sh" test -s "$TMP/scr.sh"
check "D 800x480 is accepted" sok 800x480
check "D 4096x4096 is the upper bound, accepted" sok 4096x4096
control "D 99999x99999 is refused" sok 99999x99999
control "D 4097x480 is refused" sok 4097x480
control "D 0x480 is refused" sok 0x480
control "D a second line is refused" sok "$(printf '800x480\nfoo')"
control "D a second matching line is refused" sok "$(printf '800x480\n1x1')"
control "D a trailing word is refused" sok "800x480 x"
control "D an empty value is refused" sok ""
control "D 800x is refused" sok 800x
control "D 8x4x2 is refused" sok 8x4x2
check "D control: a good value after a bad one still passes (the function keeps no state)" sok 640x480
# E the tile's screen choice (win.sh play): .size, then 1024x768 for a 16-bit program (<id>.w16), then .screen, then the probe
awk '/^    screen=\$\(wine_read "\$APPS\/\$2.size"/{p=1} /^    ;;/{p=0} p' "$WS" > "$TMP/pick.sh"
mkdir -p "$TMP/e"
pick() { ( APPS="$TMP/e"; PROBE_SCREEN=1280x768; WIN16_SCREEN=1024x768; . "$TMP/scr.sh"
    wine_read() { [ -f "$1" ] && head -c "$2" "$1"; }; screen=; set -- play t; . "$TMP/pick.sh"; echo "$screen" ); }
check "E the choice block is extracted from win.sh" test -s "$TMP/pick.sh"
rm -f "$TMP/e"/t.*
check "E nothing recorded: the probe size" test "$(pick)" = 1280x768
printf '1920x1200\n' > "$TMP/e/t.screen"
check "E a recorded size is used" test "$(pick)" = 1920x1200
printf '16\n' > "$TMP/e/t.w16"
check "E a 16-bit program gets 1024x768 over the recorded size" test "$(pick)" = 1024x768
printf '800x600\n' > "$TMP/e/t.size"
check "E a 16-bit program keeps the tile's own size" test "$(pick)" = 800x600
printf 'full\n' > "$TMP/e/t.size"; printf '1920x1200\n' > "$TMP/e/t.screen"
check "E full: the unit's own size (no size set) over .w16 and .screen" test -z "$(pick)"
printf 'full' > "$TMP/e/t.size"
check "E full without a newline is the same" test -z "$(pick)"
printf 'fullx\n' > "$TMP/e/t.size"
check "E a word that is not full is no size: falls to the 16-bit size" test "$(pick)" = 1024x768
printf '800x600\n' > "$TMP/e/t.size"
rm -f "$TMP/e"/t.*; printf '1920x1200\n' > "$TMP/e/t.screen"; printf '32\n' > "$TMP/e/t.w16"
control "E a marker that is not 16 changes nothing" test "$(pick)" = 1024x768

echo ""
echo "win_read_test: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
