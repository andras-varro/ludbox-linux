#!/bin/bash
#
# winadd_test.sh — regression for windows_apps/winadd.sh (Wine Cellar: add a program that has no installer)
#
# Host-only, no device, no root. Run it:
#
#   ./tests/winadd_test.sh   (from the repo root, in WSL)
#
# Each case runs the script under dash against a throwaway lab: <lab>/root/root/.wine is a symlink to a
# bottle elsewhere, as on a unit, and <lab>/run.sh is a fake that runs the command it is given with a
# `winentries` function that records its arguments, so the quoting into the chroot's shell is checked by
# executing it, not by reading it.
#
#   A  size: a program on a stick reports "copy yes" and its folder's size; one on C: reports "copy no"
#   B  add: the whole folder is copied under its own name, winentries gets the chroot path and the name,
#      progress lines and "added" are printed, and no hidden copy is left behind
#   C  add --file-only: only the program is copied, into a folder of its name
#   D  a target that exists already gets the next free name
#   E  a program on C: is not copied; winentries gets its path
#   F  refusals: not a .exe, no such file, not enough space, a failing copy — nonzero, no winentries call,
#      nothing left on C:
#   G  a name with spaces and an apostrophe reaches winentries intact

# The checks are single-quoted conditions that check() evaluates, OUT, RC and ERR are read only there, and
# ls lists fixture names this suite chose.
# shellcheck disable=SC2012,SC2016,SC2034
set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
WINADD="${WINADD:-$REPO_DIR/windows_apps/winadd.sh}"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
SH=$(command -v dash || echo sh)

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
pass=0; fail=0
ok()  { pass=$((pass+1)); echo -e "  ${GREEN}PASS${NC}  $*"; }
bad() { fail=$((fail+1)); echo -e "  ${RED}FAIL${NC}  $*"; }
check() { # what | condition (evaluated)
    if eval "$2"; then ok "$1"; else bad "$1"; fi
}

# fixture: a fresh lab, bottle and stick; sets L (lab), DC (the bottle's drive_c), S (stick), LOG
fixture() {
    local d; d="$(mktemp -d "$T/f.XXXXXX")"
    L=$d/lab; DC=$d/cellar/bottles/Default/drive_c; S=$d/media/usb4; LOG=$d/winentries.log
    WH=$d/winehome; PRIVLOG=$d/priv.log
    mkdir -p "$WH" "$DC/windows" "$S/Windows" "$S/Game/data" "$d/bin"
    ln -s "$d/cellar/bottles/Default" "$WH/.wine"
    mkdir -p "$L"
    cat > "$d/bin/arca_priv" <<EOP
#!/bin/sh
# fake helper: wine-exec <rootdir> <command> runs the command and records the argv shape
printf "%s\\n" "\$1 \$2" >> "$PRIVLOG"
[ "\$1" = wine-exec ] && AS_WINE=1 exec sh -c "\$3"
EOP
    chmod +x "$d/bin/arca_priv"
    printf 'MZ one' > "$S/Windows/one.exe"
    printf 'MZ two' > "$S/Windows/two.EXE"
    printf 'notes' > "$S/Windows/readme.txt"
    printf 'MZ game' > "$S/Game/game.exe"
    head -c 300000 /dev/zero > "$S/Game/data/level.dat"
    cat > "$L/run.sh" <<EOF
#!/bin/sh
winentries() { printf '%s\n' "\$@" > '$LOG'; }
eval "\$*"
EOF
    chmod +x "$L/run.sh"
    BIN=$d/bin
}

run() { # args... -> stdout in $OUT, stderr in $ERR, status in $RC
    OUT=$(WINLAB=$L WINE_HOME=$WH ARCA_PRIV=$BIN/arca_priv PATH="$BIN:$PATH" "$SH" "$WINADD" "$@" 2>"$T/err"); RC=$?
    ERR=$(cat "$T/err")
}

echo "A  size"
fixture
run size "$S/Game/game.exe"
want=$(du -sk "$S/Game" | cut -f1)
check "stick program: copy yes, need is the folder's size ($want KB)" \
    '[ "$RC" = 0 ] && printf "%s" "$OUT" | grep -qxE "need $want free [0-9]+ copy yes"'
run size --file-only "$S/Game/game.exe"
want=$(du -sk "$S/Game/game.exe" | cut -f1)
check "--file-only: need is the program's size ($want KB)" \
    'printf "%s" "$OUT" | grep -qxE "need $want free [0-9]+ copy yes"'
mkdir -p "$DC/Tools"; printf 'MZ' > "$DC/Tools/tool.exe"
run size "$WH/.wine/drive_c/Tools/tool.exe"
check "program on C: (through the lab's link): copy no" \
    'printf "%s" "$OUT" | grep -qxE "need 0 free [0-9]+ copy no"'

echo "B  add a folder"
fixture
run add "$S/Game/game.exe"
check "exit 0 and \"added game\" last" '[ "$RC" = 0 ] && [ "$(printf "%s\n" "$OUT" | tail -1)" = "added game" ]'
check "the folder is copied whole" 'cmp -s "$S/Game/data/level.dat" "$DC/Game/data/level.dat" && cmp -s "$S/Game/game.exe" "$DC/Game/game.exe"'
check "winentries add gets the chroot path and the default name" \
    '[ "$(cat "$LOG" 2>/dev/null)" = "$(printf "add\n$WH/.wine/drive_c/Game/game.exe\ngame")" ]'
check "the copy runs through the helper as the wine account (no chroot)" 'grep -qx "wine-exec /" "$PRIVLOG"'
check "a progress line ends at the total" 'printf "%s\n" "$OUT" | grep -qE "^progress ([0-9]+) \1$"'
check "no hidden copy left on C:" '[ -z "$(ls -A "$DC" | grep "^\.arca-add")" ]'

echo "C  add --file-only"
fixture
run add --file-only "$S/Windows/two.EXE"
check "only the program is copied, into a folder of its name" \
    '[ "$RC" = 0 ] && [ "$(ls -A "$DC/two")" = "two.EXE" ] && [ ! -e "$DC/Windows" ]'
check "winentries add gets <name>/<program>" \
    '[ "$(sed -n 2p "$LOG")" = "$WH/.wine/drive_c/two/two.EXE" ] && [ "$(sed -n 3p "$LOG")" = "two" ]'

echo "D  a target that exists"
fixture
mkdir -p "$DC/Game"; printf 'keep' > "$DC/Game/mine.txt"
run add "$S/Game/game.exe"
check "the copy goes to Game-2; the existing folder is untouched" \
    '[ "$RC" = 0 ] && [ -f "$DC/Game-2/game.exe" ] && [ "$(ls -A "$DC/Game")" = "mine.txt" ]'
check "winentries add gets Game-2" '[ "$(sed -n 2p "$LOG")" = "$WH/.wine/drive_c/Game-2/game.exe" ]'

echo "E  a program on C:"
fixture
mkdir -p "$DC/Tools"; printf 'MZ' > "$DC/Tools/tool.exe"
before=$(ls -A "$DC" | sort | tr '\n' ' ')
run add "$WH/.wine/drive_c/Tools/tool.exe" "My tool"
check "nothing copied" '[ "$RC" = 0 ] && [ "$(ls -A "$DC" | sort | tr "\n" " ")" = "$before" ]'
check "winentries add gets its path and the name" \
    '[ "$(cat "$LOG" 2>/dev/null)" = "$(printf "add\n$WH/.wine/drive_c/Tools/tool.exe\nMy tool")" ]'

echo "F  refusals"
fixture
run add "$S/Windows/readme.txt"
check "not a .exe: refused, no winentries call" '[ "$RC" != 0 ] && [ ! -e "$LOG" ]'
run add "$S/Windows/none.exe"
check "no such program: refused, no winentries call" '[ "$RC" != 0 ] && [ ! -e "$LOG" ]'
printf '#!/bin/sh\necho "Filesystem 1024-blocks Used Available Capacity Mounted"\necho "x 100000 99990 10 99%% /"\n' > "$BIN/df"
chmod +x "$BIN/df"
run add "$S/Game/game.exe"
check "not enough space: refused with a message, nothing copied" \
    '[ "$RC" != 0 ] && [ ! -e "$LOG" ] && printf "%s" "$ERR" | grep -q "not enough space" && [ "$(ls -A "$DC")" = "windows" ]'
rm -f "$BIN/df"
printf '#!/bin/sh\nexit 1\n' > "$BIN/cp"; chmod +x "$BIN/cp"
run add "$S/Game/game.exe"
check "a failing copy: refused, no winentries call, nothing left on C:" \
    '[ "$RC" != 0 ] && [ ! -e "$LOG" ] && [ "$(ls -A "$DC")" = "windows" ]'
rm -f "$BIN/cp"

echo "G  quoting"
fixture
run add "$S/Game/game.exe" "Bob's big game"
check "a name with spaces and an apostrophe arrives intact" '[ "$RC" = 0 ] && [ "$(sed -n 3p "$LOG")" = "Bob'"'"'s big game" ]'
mkdir -p "$S/It's here"; printf 'MZ' > "$S/It's here/x.exe"
run add "$S/It's here/x.exe"
check "a folder with an apostrophe arrives intact" "[ \"\$RC\" = 0 ] && [ \"\$(sed -n 2p \"\$LOG\")\" = \"$WH/.wine/drive_c/It's here/x.exe\" ]"

echo "I  root never looks at a path the wine account owns"
# winadd.sh runs as root. A decoy du and df on PATH record each call that did not come through the helper's
# wine-exec (the stub sets AS_WINE there): every size, free-space, existence and real-path lookup of a program
# or of C: must be made as the wine account, or the wine account could swap a link after the helper's check.
fixture
for t in du df; do
    printf '#!/bin/sh\n[ -n "${AS_WINE:-}" ] || echo "ROOT %s $*" >> "%s/rootlook.log"\nexec /usr/bin/%s "$@"\n' "$t" "$T" "$t" > "$BIN/$t"
    chmod +x "$BIN/$t"
done
rm -f "$T/rootlook.log"
run size "$S/Game/game.exe"
check "size: du and df ran as the wine account only" '[ "$RC" = 0 ] && [ ! -s "$T/rootlook.log" ]'
run add "$S/Game/game.exe"
check "add: du, df and the progress du ran as the wine account only" '[ "$RC" = 0 ] && [ ! -s "$T/rootlook.log" ]'
check "the lookups went through wine-exec" 'grep -q "wine-exec" "$PRIVLOG"'
# negative control: a root-side du on the same fixture is recorded by the decoy
rm -f "$T/rootlook.log"; du -sk "$S" >/dev/null 2>&1; PATH="$BIN:$PATH" du -sk "$S" >/dev/null
check "negative control: a root-side du is seen by the decoy" '[ -s "$T/rootlook.log" ]'

echo "H  settings= key: game tiles only"
WE=$REPO_DIR/windows_apps/winentries.sh
check "tile() (a game tile) writes the settings= line" \
    'awk "/^tile\(\)/,/^}/" "$WE" | grep -qF "settings=/opt/games/control_panel --game-settings"'
check "only the Install tile among the fixed ones carries settings= (Uninstall, Files, Add program none)" \
    '[ "$(grep -c "settings=" "$WE")" = 2 ] && awk "/^make_folder\(\)/,/^}/" "$WE" | grep -q "!= install .*settings="'

echo "J  the job lock is held through the rename and the tile, and any file is openable"
# The lock is taken by winadd.sh itself (root), read-only, and held to its end. Decoys record whether it is held at the
# mv (after the copy) and at winentries (the tile). Skipped where no flock binary exists.
export WINJOB_LOCK="$T/job.lock"
lock_probe='(exec 8< "$WINJOB_LOCK" && flock -s -n 8) && echo free || echo held'
fixture
rm -f "$WINJOB_LOCK" "$T/probe.log"
printf '#!/bin/sh\nprintf "mv %%s\\n" "$( %s )" >> "%s/probe.log"\nexec /bin/mv "$@"\n' "$lock_probe" "$T" > "$BIN/mv"; chmod +x "$BIN/mv"
cat > "$L/run.sh" <<EOF
#!/bin/sh
winentries() { printf 'entries %s\n' "\$( $lock_probe )" >> '$T/probe.log'; printf '%s\n' "\$@" > '$LOG'; }
eval "\$*"
EOF
run add "$S/Game/game.exe"
check "the lock is held at the final rename" 'grep -qx "mv held" "$T/probe.log"'
check "the lock is held while the tile is made" 'grep -qx "entries held" "$T/probe.log"'
check "and free again when winadd.sh has ended" '[ "$RC" = 0 ] && (exec 8< "$WINJOB_LOCK" && flock -s -n 8)'
# the file was made by the other account: not writable here
fixture
rm -f "$WINJOB_LOCK"; : > "$WINJOB_LOCK"; chmod 444 "$WINJOB_LOCK"
run add "$S/Game/game.exe"
check "a lock file this account cannot write still lets the copy run" '[ "$RC" = 0 ] && [ -f "$DC/Game/game.exe" ]'
chmod 644 "$WINJOB_LOCK"
fixture
: > "$WINJOB_LOCK"
( exec 9< "$WINJOB_LOCK"; flock -n 9 && exec sleep 15 ) & hp=$!
sleep 0.5
run add "$S/Game/game.exe"
kill $hp 2>/dev/null; wait $hp 2>/dev/null
check "a job already holding the lock refuses the copy, nothing is copied" '[ "$RC" != 0 ] && printf "%s" "$ERR" | grep -q "another Wine Cellar job" && [ ! -e "$DC/Game" ] && [ ! -e "$LOG" ]'
unset WINJOB_LOCK

# H: ls lists a folder of C: as the wine account, "d <name>" / "f <name>", dot-entries left out
fixture
mkdir -p "$DC/Games/Civ 2" "$DC/.hidden"; : > "$DC/Games/a.exe"; : > "$DC/Games/readme.txt"
run ls "$WH/.wine/drive_c/Games"
check "ls: folders and files, one per line" '[ "$RC" = 0 ] && printf "%s\n" "$OUT" | grep -qx "d Civ 2" && printf "%s\n" "$OUT" | grep -qx "f a.exe" && printf "%s\n" "$OUT" | grep -qx "f readme.txt"'
run ls "$WH/.wine/drive_c"
check "ls: no dot-entries" '[ "$RC" = 0 ] && ! printf "%s\n" "$OUT" | grep -q hidden && printf "%s\n" "$OUT" | grep -qx "d Games"'
check "ls: read through the helper as the wine account" 'grep -qx "wine-exec /" "$PRIVLOG"'
run ls "$WH/.wine/drive_c/nothere"
check "ls: a missing folder fails" '[ "$RC" != 0 ]'

echo
total=$((pass + fail))
if [ "$total" -lt 20 ]; then
    echo -e "${RED}FAIL${NC}: only $total checks ran (floor 20)"
    exit 1
fi
echo "winadd_test: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
