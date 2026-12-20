#!/bin/bash
#
# arca_payload_test.sh - lib/arca-payload.sh's arca_update_target_ok, and the proof that its rule is the one
# device-files/arca-update's trial_prepare applies. They are one rule in two languages (the device script cannot
# source the library), so a pattern changed in one and not the other makes the release builder produce an asset
# the device refuses, or accept one it should not. Host-only, no root, no device.
#
#   ./tests/arca_payload_test.sh            (from the repo root; in WSL on a Windows host)
#
# PAYLOAD_LIB=<path> and ARCA_UPDATE_SCRIPT=<path> grade other copies (the sabotage runs use them).

REPO_DIR="$(cd "$(dirname "$0")/.." && pwd)"
LIB="${PAYLOAD_LIB:-$REPO_DIR/lib/arca-payload.sh}"
UPD="${ARCA_UPDATE_SCRIPT:-$REPO_DIR/device-files/arca-update}"
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo "  pass  $1"; }
bad() { FAIL=$((FAIL + 1)); echo "  FAIL  $1"; }
# shellcheck source=/dev/null
. "$LIB" || { echo "cannot source $LIB"; exit 2; }

echo "A. arca_update_target_ok on sample paths"
for p in /usr/lib/x /opt/arca/retro/cores/x /opt/arca/retro/systems/x.sys /etc/os-release /opt/games/g; do
    if arca_update_target_ok "$p"; then ok "A1 accepts $p"; else bad "A1 refused $p"; fi
done
for p in usr/lib/x /a/../b /a/.. /../a /home/root/data /home/root/data/roms/x /home/root/data/retro/roms/x /home/root/data/retro/cores/x /home/root/data/retro/systems/x.sys /opt/arca/retro/system/x /opt/arca/retro/games/x/g.rom /home/root/log /home/root/log/x; do
    if ! arca_update_target_ok "$p"; then ok "A2 refuses $p"; else bad "A2 accepted $p"; fi
done

echo ""
echo "B. the case patterns of trial_prepare and arca_update_target_ok are the same list"
pat_lib=$(awk '/^arca_update_target_ok\(\) \{/ {f=1} f && /^}/ {exit} f' "$LIB" | sed -n 's/^ *\([^ ()]*\))\( .*\)\{0,1\}$/\1/p')
pat_upd=$(awk '/trial_targets \| LC_ALL=C sort -u/ {f=1} f && /done < "\$TRIAL\/targets.list"/ {exit} f' "$UPD" | sed -n 's/^ *\([^ ()]*\))\( .*\)\{0,1\}$/\1/p')
echo "   lib: $(printf '%s\n' "$pat_lib" | tr '\n' ' ')"
if [ "$(printf '%s\n' "$pat_lib" | grep -c .)" -eq 4 ]; then ok "B0 (floor) four patterns read out of the library"; else bad "B0 library patterns: $(printf '%s\n' "$pat_lib" | grep -c .) (extraction broken?)"; fi
if [ "$(printf '%s\n' "$pat_upd" | grep -c .)" -eq 4 ]; then ok "B0b (floor) four patterns read out of arca-update"; else bad "B0b arca-update patterns: $(printf '%s\n' "$pat_upd" | grep -c .) (extraction broken?)"; fi
if [ "$pat_lib" = "$pat_upd" ]; then ok "B1 the two lists are equal, in order"; else bad "B1 the lists differ: lib=[$pat_lib] update=[$pat_upd]"; fi

echo ""
echo "  $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
