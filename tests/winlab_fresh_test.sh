#!/bin/bash
#
# winlab_fresh_test.sh — regression for build-env/winlab-fresh.sh, the release check that refuses a stale Wine Cellar component.
#
#   A  the recorded commit equals the release commit: passes
#   B  windows_apps/ differs between the recorded commit and the release commit: refused, the message names both commits
#   C  no winlab.commit (a component built before it was recorded), an empty one, a -dirty one and a commit the checkout
#      does not have: all refused
#   D  a change outside windows_apps/, or to windows_apps/README.md only: passes
#   E  wiring: build-release.sh runs the check before --winlab, build-component.sh writes winlab.commit
#
# Negative controls: ARCA_WINLAB_FRESH_SRC names a different checker (the pre-fix behaviour is one that accepts anything:
# B and C must then FAIL); E is run against decoy copies that lack the call.
# Host-only: a throw-away git repository, no Docker, no device. What it cannot see: that /build/src in the container holds
# the recorded commit (run.sh bundles the history of the commit it builds) or that a real build-component.sh run records it.

set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
CHK="${ARCA_WINLAB_FRESH_SRC:-$REPO_DIR/build-env/winlab-fresh.sh}"

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
control() { local d="$1"; shift; if "$@"; then bad "$d (the assertion passed against a decoy)"; else ok "$d"; fi; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM
G=(git -c "user.name=t" -c "user.email=t@example.invalid")
R="$TMP/repo"; mkdir -p "$R/windows_apps" "$R/other"
cd "$R" || exit 1
git init -q .
echo one > windows_apps/pins.sh; echo r1 > windows_apps/README.md; echo o1 > other/x.txt
git add -A; "${G[@]}" commit -q -m c1; C1=$(git rev-parse HEAD)
echo two > windows_apps/pins.sh
git add -A; "${G[@]}" commit -q -m c2; C2=$(git rev-parse HEAD)
echo o2 > other/x.txt
git add -A; "${G[@]}" commit -q -m c3-outside; C3=$(git rev-parse HEAD)
echo r2 > windows_apps/README.md
git add -A; "${G[@]}" commit -q -m c4-readme; C4=$(git rev-parse HEAD)

W="$TMP/winlab"; mkdir -p "$W"
rec() { if [ -n "$1" ]; then echo "$1" > "$W/winlab.commit"; else rm -f "$W/winlab.commit"; fi; }
run() { bash "$CHK" "$W" "$1" 2>"$TMP/err"; }
refuses() { ! bash "$CHK" "$W" "$1" 2>/dev/null; }

echo "A  matching commit"
rec "$C2"; check "recorded == release commit passes" run "$C2"

echo "B  windows_apps/ changed"
rec "$C1"
check "changed inputs refuse" refuses "$C2"
run "$C2"
check "message names the recorded commit" grep -q "$C1" "$TMP/err"
check "message names the release commit" grep -q "$C2" "$TMP/err"
check "message names the rebuild command" grep -q "build-component.sh" "$TMP/err"

echo "C  no usable record"
rec ""; check "missing winlab.commit refuses" refuses "$C2"
run "$C2"; check "missing-file message says to rebuild" grep -q "build-component.sh" "$TMP/err"
: > "$W/winlab.commit"; check "empty winlab.commit refuses" refuses "$C2"
rec "$C2-dirty"; check "a -dirty record refuses even at its own commit" refuses "$C2"
rec "0123456789abcdef0123456789abcdef01234567"; check "a commit the checkout lacks refuses" refuses "$C2"

echo "D  changes outside the inputs"
rec "$C2"; check "a later change outside windows_apps/ passes" run "$C3"
check "a later README.md-only change passes" run "$C4"

echo "E  wiring"
BR="$REPO_DIR/build-env/build-release.sh"; BC="$REPO_DIR/windows_apps/build-component.sh"
wired() { awk '/winlab-fresh[.]sh/ {a=NR} /--winlab "\$OUT\/winlab"/ {b=NR} END {exit !(a && b && a < b)}' "$1"; }
check "build-release.sh runs the check before adding --winlab" wired "$BR"
grep -v 'winlab-fresh[.]sh' "$BR" > "$TMP/decoy-br.sh"
control "decoy build-release.sh without the call is detected" wired "$TMP/decoy-br.sh"
check "build-component.sh writes winlab.commit" grep -q 'winlab[.]commit' "$BC"
grep -v 'winlab[.]commit' "$BC" > "$TMP/decoy-bc.sh"
control "decoy build-component.sh without winlab.commit is detected" grep -q 'winlab[.]commit' "$TMP/decoy-bc.sh"

echo; echo "$PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
