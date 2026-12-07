#!/bin/bash
#
# arca_sshkeys_test.sh — regression for rootfs/board/arca/overlay/etc/init.d/sshkeys, the boot
# import of SSH keys left on the FAT boot partition (p1) by a PC, for a card with no screen.
#
#   A  import: the keys of p1's authorized_keys land in root's ~/.ssh/authorized_keys, a key
#      already there or repeated in the file is not added twice, an existing file without a final
#      newline keeps its last key intact, modes are 700 (dir) and 600 (file), p1's file is renamed
#      authorized_keys.imported, one console line, and a second run does nothing
#   B  no-op: no file on p1, no p1 device and a failing mount each print nothing, exit 0 and
#      create no ~/.ssh
#   C  malformed input: an empty file, text that is no key, a key type with no key, and an
#      option-prefixed line (which could carry a forced command) add nothing, break nothing and
#      still exit 0; CRLF line endings are stripped
#
# Every group has a negative control: the same assertion run against a decoy script that breaks the
# rule must FAIL, so a green run cannot be a vacuous one.
#
# Host-only, no device, no root. Run it:
#   ./tests/arca_sshkeys_test.sh            (from the repo root; in WSL on a Windows host)
# What it cannot see: a real vfat mount (p1 is a plain directory here, mount is a stub) and sshd
# accepting the key, which only a Pi with no screen does.

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
KEYS="$REPO_DIR/rootfs/board/arca/overlay/etc/init.d/sshkeys"

RED='\033[0;31m'; GREEN='\033[0;32m'; NC='\033[0m'
PASS=0
FAIL=0
ok()  { PASS=$((PASS + 1)); echo -e "  ${GREEN}pass${NC}  $1"; }
bad() { FAIL=$((FAIL + 1)); echo -e "  ${RED}FAIL${NC}  $1"; }
check() { local d="$1"; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
control() { local d="$1"; shift; if "$@"; then bad "$d (the assertion passed against a decoy)"; else ok "$d"; fi; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM

K1="ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA1 alice@pc"
K2="ssh-rsa AAAAB3NzaC1yc2EAAAADAQABAAABAQC2222222222222222222222222222 bob@laptop"
K3="ecdsa-sha2-nistp256 AAAAE2VjZHNhLXNoYTItbmlzdHAyNTYAAAAIbmlzdHAyNTYAAABBB3333 carol"

# mkfix <dir>: fake p1 (the mount point itself: the stub mount changes nothing), an empty home,
# a stub mount and umount that record their arguments, and a device placeholder
mkfix() {
    local d="$1"
    rm -rf "$d"; mkdir -p "$d/p1" "$d/home"
    : > "$d/mmcblk0p1"
    printf '#!/bin/sh\necho "$@" >> "%s/mount.calls"\n[ -e "%s/mount.fail" ] && exit 1\nexit 0\n' "$d" "$d" > "$d/mount"
    printf '#!/bin/sh\necho "$@" >> "%s/umount.calls"\n' "$d" > "$d/umount"
    chmod +x "$d/mount" "$d/umount"
}
# run <dir> [script]: start; stdout to out, stderr to err, status to rc
run() {
    local d="$1" s="${2:-$KEYS}"
    ARCA_P1DEV="$d/mmcblk0p1" ARCA_MNT="$d/p1" ARCA_HOME="$d/home" \
        ARCA_MOUNT="$d/mount" ARCA_UMOUNT="$d/umount" dash "$s" start > "$d/out" 2> "$d/err"
    echo $? > "$d/rc"
}
nlines() { wc -l < "$1" | tr -d ' '; }
mode() { stat -c %a "$1"; }
AK() { echo "$1/home/.ssh/authorized_keys"; }

echo "A  import"
mkfix "$TMP/a"
printf '%s\n# a comment\n\n%s\n%s\n%s\n' "$K1" "$K2" "$K1" "$K3" > "$TMP/a/p1/authorized_keys"
printf '%s' "$K2" > "$TMP/a/pre"; mkdir -p "$TMP/a/home/.ssh"; cp "$TMP/a/pre" "$(AK "$TMP/a")"   # no final newline
run "$TMP/a"
a1() { [ "$(cat "$TMP/a/rc")" = 0 ] && [ "$(nlines "$(AK "$TMP/a")")" = 3 ] \
    && [ "$(sed -n 1p "$(AK "$TMP/a")")" = "$K2" ] && [ "$(sed -n 2p "$(AK "$TMP/a")")" = "$K1" ] \
    && [ "$(sed -n 3p "$(AK "$TMP/a")")" = "$K3" ]; }
check "A1 three distinct keys, the pre-existing one first and intact, the repeated and present ones not doubled" a1
check "A2 modes: ~/.ssh 700, authorized_keys 600" \
    bash -c "[ '$(mode "$TMP/a/home/.ssh")' = 700 ] && [ '$(mode "$(AK "$TMP/a")")' = 600 ]"
check "A3 p1's file is renamed: authorized_keys gone, authorized_keys.imported holds the keys" \
    bash -c "[ ! -e '$TMP/a/p1/authorized_keys' ] && grep -qF 'alice@pc' '$TMP/a/p1/authorized_keys.imported'"
check "A4 one console line naming the count (2 new keys), no stderr, p1 unmounted again" \
    bash -c "[ \"\$(cat '$TMP/a/out')\" = 'ssh keys: 2 imported from the boot partition' ] && [ ! -s '$TMP/a/err' ] && [ -s '$TMP/a/umount.calls' ]"
cp "$(AK "$TMP/a")" "$TMP/a/before"
run "$TMP/a"
check "A5 a second run prints nothing and changes nothing" \
    bash -c "[ ! -s '$TMP/a/out' ] && cmp -s '$TMP/a/before' '$(AK "$TMP/a")'"
noimp="$TMP/noimp.sh"; printf '#!/bin/sh\nexit 0\n' > "$noimp"
mkfix "$TMP/ac"; printf '%s\n' "$K1" > "$TMP/ac/p1/authorized_keys"; run "$TMP/ac" "$noimp"
ac() { [ -e "$(AK "$TMP/ac")" ] && grep -qF alice "$(AK "$TMP/ac")" && [ -e "$TMP/ac/p1/authorized_keys.imported" ]; }
control "A6 control: a script that imports nothing fails the import and rename assertions" ac

echo "B  no-op"
mkfix "$TMP/b1"; run "$TMP/b1"
b1() { [ "$(cat "$TMP/b1/rc")" = 0 ] && [ ! -s "$TMP/b1/out" ] && [ ! -s "$TMP/b1/err" ] && [ ! -e "$TMP/b1/home/.ssh" ]; }
check "B1 no file on p1: silent, exit 0, no ~/.ssh created" b1
mkfix "$TMP/b2"; rm "$TMP/b2/mmcblk0p1"; printf '%s\n' "$K1" > "$TMP/b2/p1/authorized_keys"; run "$TMP/b2"
b2() { [ "$(cat "$TMP/b2/rc")" = 0 ] && [ ! -s "$TMP/b2/out" ] && [ ! -e "$TMP/b2/mount.calls" ] && [ ! -e "$TMP/b2/home/.ssh" ]; }
check "B2 no p1 device: mount never tried, silent, exit 0" b2
mkfix "$TMP/b3"; : > "$TMP/b3/mount.fail"; printf '%s\n' "$K1" > "$TMP/b3/p1/authorized_keys"; run "$TMP/b3"
b3() { [ "$(cat "$TMP/b3/rc")" = 0 ] && [ ! -s "$TMP/b3/out" ] && [ ! -e "$TMP/b3/home/.ssh" ] && [ -e "$TMP/b3/p1/authorized_keys" ]; }
check "B3 a failing mount: silent, exit 0, nothing imported" b3
bad_always="$TMP/always.sh"
# shellcheck disable=SC2016  # the script text expands later, in the decoy
printf '#!/bin/sh\nmkdir -p "$ARCA_HOME/.ssh"\nexit 0\n' > "$bad_always"
mkfix "$TMP/bc"; run "$TMP/bc" "$bad_always"
control "B4 control: a script that creates ~/.ssh with no file fails assertion B1" \
    bash -c "[ ! -e '$TMP/bc/home/.ssh' ]"

echo "C  malformed input"
mkfix "$TMP/c1"; : > "$TMP/c1/p1/authorized_keys"; run "$TMP/c1"
c1() { [ "$(cat "$TMP/c1/rc")" = 0 ] && [ ! -s "$(AK "$TMP/c1")" ] && [ ! -e "$TMP/c1/p1/authorized_keys" ] && [ ! -s "$TMP/c1/err" ]; }
check "C1 an empty file: nothing added, file renamed, exit 0" c1
mkfix "$TMP/c2"
printf 'hello world\nssh-ed25519\nssh-rsa\ncommand="touch /x" %s\n\n   \n*\n' "$K1" > "$TMP/c2/p1/authorized_keys"; run "$TMP/c2"
c2() { [ "$(cat "$TMP/c2/rc")" = 0 ] && [ ! -s "$(AK "$TMP/c2")" ] && [ "$(mode "$(AK "$TMP/c2")")" = 600 ]; }
check "C2 text, a type with no key, an option-prefixed line, blanks and a bare * add nothing; mode still 600" c2
mkfix "$TMP/c3"; printf '%s\r\n%s' "$K1" "$K3" > "$TMP/c3/p1/authorized_keys"; run "$TMP/c3"
c3() { [ "$(cat "$TMP/c3/rc")" = 0 ] && [ "$(nlines "$(AK "$TMP/c3")")" = 2 ] && [ "$(sed -n 1p "$(AK "$TMP/c3")")" = "$K1" ] \
    && [ "$(sed -n 2p "$(AK "$TMP/c3")")" = "$K3" ]; }
check "C3 CRLF lines and a last line with no newline: both keys imported clean (no CR)" c3
mkfix "$TMP/cc"; printf 'command="touch /x" %s\n' "$K1" > "$TMP/cc/p1/authorized_keys"
rawcopy="$TMP/rawcopy.sh"
# shellcheck disable=SC2016  # as above
printf '#!/bin/sh\nmkdir -p "$ARCA_HOME/.ssh"\ncat "$ARCA_MNT/authorized_keys" >> "$ARCA_HOME/.ssh/authorized_keys"\nexit 0\n' > "$rawcopy"
run "$TMP/cc" "$rawcopy"
control "C4 control: a script that copies the file verbatim fails the option-line assertion" \
    bash -c "[ ! -s '$(AK "$TMP/cc")' ]"

echo
echo "$PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
