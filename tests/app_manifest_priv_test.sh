#!/usr/bin/env bash
# app_manifest_priv_test.sh — no native_apps manifest may carry `privileged=yes`.
# The launcher runs as the unprivileged user and starts a privileged app through the setuid
# helper; the helper has no generic launch verb (only the Wine one), so such a tile would do
# nothing when tapped. Native apps run as the user and reach root through narrow helper verbs.
set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
MANIFESTS="${ARCA_MANIFESTS_SRC:-$REPO_DIR/native_apps/app-manifests.sh}"
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo "  pass  $1"; }
bad() { FAIL=$((FAIL + 1)); echo "  FAIL  $1"; }

# shellcheck source=/dev/null
. "$MANIFESTS"
priv_stems() {   # records: basename|name|exec|icon|args|requires|keep|privileged
    printf '%s\n' "$1" | awk -F'|' 'NF >= 8 && $8 == "yes" { print $1 }'
}
found="$(priv_stems "$ARCA_APP_MANIFESTS")"
if [ -z "$found" ]; then ok "no manifest record is privileged"; else bad "privileged records: $(echo "$found" | tr '\n' ' ')"; fi
# Negative control: the same check must see a decoy record.
decoy="$(priv_stems "x|X|/opt/games/x|/i.ppm|fb|||yes")"
if [ "$decoy" = "x" ]; then ok "control: a privileged decoy record is seen"; else bad "control: decoy not seen"; fi
echo "app_manifest_priv_test: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
