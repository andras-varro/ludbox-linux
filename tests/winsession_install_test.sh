#!/bin/bash
#
# winsession_install_test.sh - `winsession install` reports Windows ME for the session and puts the prefix's own
# Windows version back afterwards. A session killed before that restore leaves the prefix at winme and the saved
# original in the version file: the next install must keep that file, or it records winme as the original and
# restores winme for good. A version chosen on the Install tile (install.winver) replaces winme. The script runs whole against a fake wine whose registry is one file.
# Host-only, no device. Run from the repo root in WSL: ./tests/winsession_install_test.sh
# shellcheck disable=SC2016,SC2034
set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
WS="${WS:-$SCRIPT_DIR/../windows_apps/winsession.sh}"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok()  { pass=$((pass+1)); echo "  PASS  $*"; }
bad() { fail=$((fail+1)); echo "  FAIL  $*"; }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

BIN=$T/bin; H=$T/home; mkdir -p "$BIN" "$H/.wine/dosdevices" "$H/.wine/drive_c" "$T/apps" "$T/vgl"
# The script with its fixed paths moved under $T.
sed -e "s#/tmp/#$T/#g" -e "s#/opt/VirtualGL/bin/vglrun#$T/vgl/vglrun#" -e "s#^APPS=.*#APPS=$T/apps#" "$WS" > "$T/ws.sh"
# The registry is the file $T/reg: the one Version value of HKCU\Software\Wine.
cat > "$BIN/wine" <<'FAKE'
#!/bin/sh
[ "$1" = reg ] || exit 0
case $2 in
query) [ -s "$REG" ] && printf '    Version    REG_SZ    %s\r\n' "$(cat "$REG")"; exit 0 ;;
add) while [ $# -gt 0 ]; do [ "$1" = /d ] && cat_v=$2; shift; done; echo "$cat_v" > "$REG"; echo "$cat_v" >> "$REG.hist" ;;
delete) : > "$REG" ;;
esac
exit 0
FAKE
printf '#!/bin/sh\nshift 2\nexec "$@"\n' > "$T/vgl/vglrun"
printf '#!/bin/sh\nn=$(cat "%s/xn" 2>/dev/null || echo 0)\necho $((n+1)) > "%s/xn"\n[ "$n" = 0 ]\n' "$T" "$T" > "$BIN/xset"
printf '#!/bin/sh\nexit 1\n' > "$BIN/pgrep"
for c in wineserver wincd winentries xdotool; do printf '#!/bin/sh\nexit 0\n' > "$BIN/$c"; done
chmod +x "$BIN"/* "$T/vgl/vglrun"

# run_install <registry before> <saved version file or empty for none>: one install; prints the registry after.
run_install() {
    rm -f "$T/xn" "$T/reg.hist" "$T/winsession-version"
    printf '%s' "$1" > "$T/reg"
    [ -z "$2" ] || echo "    Version    REG_SZ    $2" > "$T/winsession-version"
    REG=$T/reg HOME=$H PATH="$BIN:$PATH" timeout 60 sh "$T/ws.sh" install > "$T/out" 2>&1
    cat "$T/reg"
}

# A normal install: the prefix is at win10, the session reports winme, then win10 comes back.
check "a normal install restores the prefix's own version" '[ "$(run_install win10 "")" = win10 ]'
check "the session reported winme" 'grep -qx winme "$T/reg.hist"'
check "a normal install leaves no saved version behind" '[ ! -e "$T/winsession-version" ]'
# A prefix with no version of its own: the version is removed again.
check "a prefix with no version of its own ends with none" '[ -z "$(run_install "" "")" ]'
# The killed install: the prefix is at winme and the saved original (win10) is still there.
check "a leftover winme is not recorded as the original" '[ "$(run_install winme win10)" = win10 ]'

# The Install tile's settings page chose a version: the session reports it instead of winme, and the prefix's own comes back.
echo win98 > "$T/apps/install.winver"
check "a chosen version is restored after the session" '[ "$(run_install win10 "")" = win10 ]'
check "the session reported the chosen version" 'grep -qx win98 "$T/reg.hist" && ! grep -qx winme "$T/reg.hist"'
echo "win98; rm -rf /" > "$T/apps/install.winver"
check "a name outside the list is winme again" '[ "$(run_install win10 "")" = win10 ] && grep -qx winme "$T/reg.hist"'
rm -f "$T/apps/install.winver"

echo "winsession_install_test: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
