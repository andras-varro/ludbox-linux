#!/bin/bash
#
# arca_pstore_save_test.sh — regression for rootfs/board/arca/overlay/etc/init.d/pstore-save, the boot
# copy of the previous boot's pstore (ramoops) crash record to the log partition.
#
#   A  records present: each is copied under pstore-<time>-<name> with its content, then removed from pstore
#   B  nothing to do: no pstore directory (the RW20), an empty one and a directory the mount fails on are
#      silent, exit 0, nothing written
#   C  a failing copy leaves that record in pstore (nothing is deleted before it is kept), exit 0
#
# Every group has a negative control: the same assertion against a decoy script that breaks the rule must FAIL.
#
# Host-only, no device, no root. Run it:
#   ./tests/arca_pstore_save_test.sh            (from the repo root; in WSL on a Windows host)
# What it cannot see: that the Pi kernel exposes anything in /sys/fs/pstore after a watchdog reset, which
# only a Pi can show.

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
SAVE="$REPO_DIR/rootfs/board/arca/overlay/etc/init.d/pstore-save"

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
PASS=0
FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
control() { local d="$1"; shift; if "$@"; then bad "$d (the assertion passed against a decoy)"; else ok "$d"; fi; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM

# mkfix <dir> [mountrc]: a pstore with two records, an empty log directory and a mount stub with that exit status
mkfix() {
    local d="$1"
    rm -rf "$d"; mkdir -p "$d/pstore" "$d/log"
    printf 'Oops: panic one\n' > "$d/pstore/dmesg-ramoops-0"
    printf 'console tail\n' > "$d/pstore/console-ramoops-0"
    printf '#!/bin/sh\necho "$@" >> "%s/mount.calls"\nexit %s\n' "$d" "${2:-0}" > "$d/mount"
    chmod +x "$d/mount"
}
# run <dir> [script]
run() {
    local d="$1" s="${2:-$SAVE}"
    ARCA_PSTORE="$d/pstore" ARCA_LOGDIR="$d/log" ARCA_MOUNT="$d/mount" \
        dash "$s" start > "$d/out" 2> "$d/err"
    echo $? > "$d/rc"
}
nfiles() { find "$1" -type f | wc -l | tr -d ' '; }

# decoys: the rule broken in one place each
# shellcheck disable=SC2016  # the dollar signs are the script text being edited
sed 's/^            rm -f "\$f"$/            :/' "$SAVE" > "$TMP/keep.sh"            # never deletes
# shellcheck disable=SC2016
sed 's/^        if cp -p "\$f" .*; then$/        if true; then/' "$SAVE" > "$TMP/nocopy.sh"   # deletes without a copy
# shellcheck disable=SC2016
sed 's/^    \[ -d "\$PSTORE" \] || return 0$/    mkdir -p "$LOGDIR\/x"/' "$SAVE" > "$TMP/nodir.sh"  # writes with no pstore
for f in keep nocopy nodir; do cmp -s "$SAVE" "$TMP/$f.sh" && { echo "decoy $f did not change the script"; exit 1; }; done

echo "A  records present"
mkfix "$TMP/a"; run "$TMP/a"
a1() { [ "$(cat "$TMP/a/rc")" = 0 ] && [ "$(nfiles "$TMP/a/log")" = 2 ]; }
check "A1 exit 0 and both records are in the log directory" a1
a2() {
    local f
    f=$(ls "$TMP/a/log"/pstore-????????-??????-dmesg-ramoops-0 2> /dev/null) || return 1
    [ "$(cat "$f")" = "Oops: panic one" ] && ls "$TMP/a/log"/pstore-????????-??????-console-ramoops-0 > /dev/null 2>&1
}
check "A2 names are pstore-<date>-<time>-<record> and the content is the record's" a2
check "A3 pstore is empty afterwards" [ "$(nfiles "$TMP/a/pstore")" = 0 ]
check "A4 pstore was mounted as its own type" grep -qx -- '-t pstore pstore .*/pstore' "$TMP/a/mount.calls"
# kept_and_cleared <dir>: both records are in the log directory and none is left in pstore
kept_and_cleared() { [ "$(nfiles "$1/log")" = 2 ] && [ "$(nfiles "$1/pstore")" = 0 ]; }
two_left() { [ "$(nfiles "$1/pstore")" = 2 ]; }
check "A5 kept_and_cleared holds for the real script" kept_and_cleared "$TMP/a"
mkfix "$TMP/ak"; run "$TMP/ak" "$TMP/keep.sh"
control "A6 control: a script that never deletes fails kept_and_cleared" kept_and_cleared "$TMP/ak"

echo "B  nothing to do"
silent_noop() { [ "$(cat "$1/rc")" = 0 ] && [ ! -s "$1/err" ] && [ ! -s "$1/out" ] && [ -z "$(ls -A "$1/log")" ]; }
mkfix "$TMP/b1"; rm -rf "$TMP/b1/pstore"; run "$TMP/b1"
check "B1 no pstore directory (the RW20): silent, exit 0, nothing written" silent_noop "$TMP/b1"
mkfix "$TMP/b2"; rm -f "$TMP/b2/pstore"/*; run "$TMP/b2"
check "B2 an empty pstore: silent, exit 0, nothing written" silent_noop "$TMP/b2"
mkfix "$TMP/b3" 1; run "$TMP/b3"
b3() { silent_noop "$TMP/b3" && [ "$(nfiles "$TMP/b3/pstore")" = 2 ]; }
check "B3 a failing mount: silent, exit 0, the records are untouched" b3
mkfix "$TMP/b4"; rm -rf "$TMP/b4/pstore"; run "$TMP/b4" "$TMP/nodir.sh"
control "B4 control: a script that writes without a pstore fails the no-op check" silent_noop "$TMP/b4"

echo "C  a failing copy"
mkfix "$TMP/c"; chmod 555 "$TMP/c/log"
if [ -w "$TMP/c/log" ]; then
    # root ignores the mode: make the destination a name that cannot be created instead
    rm -rf "$TMP/c/log"; : > "$TMP/c/log"
fi
run "$TMP/c"
c1() { [ "$(cat "$TMP/c/rc")" = 0 ] && [ "$(nfiles "$TMP/c/pstore")" = 2 ] && grep -q 'could not copy' "$TMP/c/err"; }
check "C1 exit 0, both records still in pstore, a line says why" c1
mkfix "$TMP/c2"; rm -rf "$TMP/c2/log"; : > "$TMP/c2/log"; run "$TMP/c2" "$TMP/nocopy.sh"
control "C2 control: a script that deletes without a copy fails the same assertion" two_left "$TMP/c2"
chmod -R u+w "$TMP/c" 2> /dev/null

echo
echo "pstore-save: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
