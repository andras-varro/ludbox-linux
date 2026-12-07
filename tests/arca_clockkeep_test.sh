#!/bin/bash
#
# arca_clockkeep_test.sh — regression for rootfs/board/arca/overlay/etc/init.d/clockkeep, the saved
# clock that stands in for a missing RTC (a Raspberry Pi starts at 1970 every boot otherwise).
#
#   A  start restores the saved time when it is later than the clock; a saved time that is equal,
#      earlier, missing or not a number leaves the clock alone
#   B  a board with an RTC (a rtc class device in sysfs): start, stop and save do nothing at all
#   C  save writes the clock to the file; stop saves too; save never writes an earlier time over
#      a later one; no temp file is left behind
#
# Every group has a negative control: the same assertion run against a sabotaged copy of the
# script must FAIL, so a green run cannot be a vacuous one.
#
# Host-only, no device, no root: `date` is a stub that records `-s` and answers from a file.
# Run it:
#   ./tests/arca_clockkeep_test.sh            (from the repo root; in WSL on a Windows host)
# What it cannot see: BusyBox's `date -u -s @<seconds>` and a real RTC-less Pi; only a Pi does.

# shellcheck disable=SC2016  # the sed expressions for the decoys carry a literal $ on purpose
set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
CK="$REPO_DIR/rootfs/board/arca/overlay/etc/init.d/clockkeep"

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
PASS=0
FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
control() { local d="$1"; shift; if "$@"; then bad "$d (the assertion passed against a decoy)"; else ok "$d"; fi; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM

NOW=1000000000   # the fixture clock
LATER=1700000000
EARLIER=900000000

# mkfix <dir> <saved|-> [rtc]: a fake root with a stub date, an rtc dir and optionally a saved file
mkfix() {
    local d="$1" saved="$2" rtc="${3:-}"
    rm -rf "$d"; mkdir -p "$d/rtc" "$d/data"
    [ -n "$rtc" ] && mkdir -p "$d/rtc/rtc0"
    [ "$saved" = - ] || printf '%s\n' "$saved" > "$d/data/clock"
    echo "$NOW" > "$d/now"
    cat > "$d/date" << 'STUB'
#!/bin/sh
# the stub clock: `date +%s` prints it, `date -u -s @N` sets it and records the call
D=$(dirname "$0")
case "$*" in
    "+%s") cat "$D/now" ;;
    "-u -s @"*) echo "$*" >> "$D/date.calls"; echo "${3#@}" > "$D/now" ;;
    *) echo "date stub: unexpected $*" >&2; exit 2 ;;
esac
STUB
    chmod +x "$d/date"
}
# run <dir> <verb> [script]: stdout to $d/out, status to $d/rc
run() {
    local d="$1" verb="$2" s="${3:-$CK}"
    PATH="$d:$PATH" ARCA_CLOCKKEEP_FILE="$d/data/clock" ARCA_RTC_DIR="$d/rtc" \
        dash "$s" "$verb" > "$d/out" 2> "$d/err"
    echo $? > "$d/rc"
}
clock() { cat "$1/now"; }
filev() { cat "$1/data/clock" 2> /dev/null; }

# decoys: one sabotage per rule; a sabotage that changes nothing is a broken harness
sab() {
    sed "$1" "$CK" > "$TMP/$2"
    if cmp -s "$CK" "$TMP/$2"; then echo "sabotage $2 changed nothing" >&2; exit 1; fi
}
sab 's|\[ "\$old" -gt "\$now" \] \|\| return 0|:|' d_always_restore.sh
sab 's|has_rtc \&\& exit 0|:|' d_ignore_rtc.sh
sab 's|\[ "\$now" -gt "\$old" \] \|\| return 0|:|' d_regress.sh
sab 's|now=\$(date +%s)$|now=0|' d_save_zero.sh

echo "A  restore"
mkfix "$TMP/a1" $LATER; run "$TMP/a1" start
a1() { [ "$(cat "$TMP/a1/rc")" = 0 ] && [ "$(clock "$TMP/a1")" = $LATER ] && [ "$(wc -l < "$TMP/a1/date.calls")" -eq 1 ]; }
check "A1 saved later than now: the clock is set to the saved time, one date -s call, exit 0" a1
mkfix "$TMP/a2" $EARLIER; run "$TMP/a2" start
a2() { [ "$(cat "$TMP/a2/rc")" = 0 ] && [ "$(clock "$TMP/a2")" = $NOW ] && [ ! -e "$TMP/a2/date.calls" ]; }
check "A2 saved earlier than now: the clock is not touched" a2
mkfix "$TMP/a3" $NOW; run "$TMP/a3" start
check "A3 saved equal to now: the clock is not touched" [ ! -e "$TMP/a3/date.calls" ]
mkfix "$TMP/a4" -; run "$TMP/a4" start
a4() { [ "$(cat "$TMP/a4/rc")" = 0 ] && [ ! -e "$TMP/a4/date.calls" ]; }
check "A4 no saved file: nothing happens, exit 0" a4
mkfix "$TMP/a5" "junk1700000000"; run "$TMP/a5" start
check "A5 a saved file that is not a plain number is ignored" [ ! -e "$TMP/a5/date.calls" ]
mkfix "$TMP/a6" $EARLIER; run "$TMP/a6" start "$TMP/d_always_restore.sh"
a6() { [ ! -e "$TMP/a6/date.calls" ] && [ "$(clock "$TMP/a6")" = $NOW ]; }
control "A6 control: a script that restores whatever is saved fails A2" a6

echo "B  a board with an RTC"
mkfix "$TMP/b1" $LATER rtc; run "$TMP/b1" start
b1() { [ "$(cat "$TMP/b1/rc")" = 0 ] && [ ! -e "$TMP/b1/date.calls" ] && [ ! -s "$TMP/b1/out" ]; }
check "B1 start with rtc0 present: clock untouched, no output, exit 0" b1
mkfix "$TMP/b2" $EARLIER rtc; run "$TMP/b2" stop; run "$TMP/b2" save
check "B2 stop and save with rtc0 present: the file is not written" [ "$(filev "$TMP/b2")" = "$EARLIER" ]
mkfix "$TMP/b3" $LATER rtc; run "$TMP/b3" start "$TMP/d_ignore_rtc.sh"
b3() { [ ! -e "$TMP/b3/date.calls" ]; }
control "B3 control: a script that ignores the RTC fails B1" b3

echo "C  save"
mkfix "$TMP/c1" -; run "$TMP/c1" save
c1() { [ "$(filev "$TMP/c1")" = $NOW ] && [ ! -e "$TMP/c1/data/clock.tmp" ]; }
check "C1 save writes the current time; no temp file is left" c1
mkfix "$TMP/c2" $EARLIER; run "$TMP/c2" stop
check "C2 stop saves, over an earlier file" [ "$(filev "$TMP/c2")" = "$NOW" ]
mkfix "$TMP/c3" $LATER; run "$TMP/c3" save
check "C3 save does not write an earlier time over a later one" [ "$(filev "$TMP/c3")" = "$LATER" ]
mkfix "$TMP/c4" $LATER; run "$TMP/c4" save "$TMP/d_regress.sh"
c4() { [ "$(filev "$TMP/c4")" = "$LATER" ]; }
control "C4 control: a script that always writes fails C3" c4
mkfix "$TMP/c5" -; run "$TMP/c5" save "$TMP/d_save_zero.sh"
c5() { [ "$(filev "$TMP/c5")" = "$NOW" ]; }
control "C5 control: a script that saves a wrong time fails C1" c5
mkfix "$TMP/c6" -; run "$TMP/c6" bogus
c6() { [ "$(cat "$TMP/c6/rc")" = 1 ] && [ -s "$TMP/c6/err" ]; }
check "C6 an unknown verb: usage on stderr, exit 1" c6

echo
echo "arca_clockkeep_test: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
