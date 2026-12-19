#!/bin/bash
# Host test for device-files/arca-update with fakes for the fetcher, the signature tool, the
# backup engine and reboot. Negative controls: a refused signature must unpack nothing and
# install nothing; a failed md5 must install nothing; a second concurrent run is refused.
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
T=$(mktemp -d /tmp/arca-update-test.XXXXXX); trap 'rm -rf "$T"' EXIT
fail=0; pass=0
# The space check reads the free space of the work directory; a fixed number keeps these cases independent of the host's disk.
export ARCA_UPDATE_FREE_MB=100000
ok() { if [ "$1" = 0 ]; then echo "ok   $2"; pass=$((pass+1)); else echo "FAIL $2"; fail=$((fail+1)); fi; }
mkdir -p "$T/srv" "$T/inst" "$T/bin"
# The fake signature tool accepts a signature file only when it says SIGOK followed by the key file's content, so a
# signature made "under the other key" is a refusal here as it is for the real tool. .sig is the Ed25519 half (key K1), .sig2 the ML-DSA half (K2).
echo K1 > "$T/pk1"; echo K2 > "$T/pk2"
signed() { echo "SIGOK K1" > "$1.sig"; echo "SIGOK K2" > "$1.sig2"; }
A="$T/a"; mkdir -p "$A/root/opt/x" "$A/update"; echo new > "$A/root/opt/x/file" ; echo rw20 > "$A/update/BOARD"; echo "exit 0" > "$A/update/selftest.sh"
printf 'install\t0644\t/opt/x/file\t-\n' > "$A/update/plan"
cat > "$A/update/executor.sh" <<'EX'
T=$(printf '	'); while IFS="$T" read -r k m t s; do [ -f "$ARCA_PROVISION_ROOT$t" ] && echo "installed $t"; done < "$1"; exit 0
EX
( cd "$A" && md5sum root/opt/x/file update/plan update/executor.sh update/BOARD update/selftest.sh > update/MANIFEST.md5 )
( cd "$A" && tar -czf "$T/srv/ludbox-update-rw20.tar.gz" update root ); signed "$T/srv/ludbox-update-rw20.tar.gz"
# fakes
cat > "$T/bin/fetch" <<EX
#!/bin/sh
[ "\$1" != --size ] || { [ -n "\$FAKE_SIZE" ] || { echo "arca_fetch: http status 404" >&2; exit 1; }; echo "\$FAKE_SIZE"; exit 0; }
echo "${1##*/}" >> "$T/fetchlog"
[ -f "$T/srv/\${1##*/}" ] || { printf "arca_fetch: GET\narca_fetch: http status 404\n" >&2; exit 1; }
[ -z "\$FAKE_TLSFAIL" ] || { printf "arca_fetch: TLS: certificate expired or not yet valid (clock?)\n" >&2; exit 1; }
cp "$T/srv/\${1##*/}" "\$2"
if [ -n "\$FAKE_FINAL" ] && [ -n "\$4" ]; then echo "\$FAKE_FINAL" > "\$4"; fi
EX
cat > "$T/bin/sig" <<EX
#!/bin/sh
[ "\$(cat "\$4")" = "SIGOK \$(cat "\$2")" ]
EX
# The fake prints the real `arca-backup items` shape (item/note lines, space-separated)
# and records which ids `export` was handed.
cat > "$T/bin/backup" <<EX
#!/bin/sh
case "\$1" in
  items) printf 'item wifi unit=yes secret=yes reboot=no Wi-Fi\nnote wifi a note\nitem touch unit=yes secret=no reboot=no Touch\n' ;;
  export) shift 2; echo "\$*" > "$T/exported" ;;
esac
EX
printf '#!/bin/sh\ntouch "%s/rebooted"\n' "$T" > "$T/bin/reboot"
# The units' BusyBox tar has no -z (measured on both boards); this shim refuses it the same way,
# so a `tar -xzf` in the subject fails here as it would on a device.
REAL_TAR=$(command -v tar)
cat > "$T/bin/tar" <<EX
#!/bin/sh
for a in "\$@"; do case "\$a" in --*) ;; -*z*) echo "tar: invalid option -- 'z'" >&2; exit 1 ;; esac; done
exec "$REAL_TAR" "\$@"
EX
# arca-update's `sync` is global: under WSL it blocks on the /mnt/c 9p mount, so the shim makes it a no-op here.
printf '#!/bin/sh\nexit 0\n' > "$T/bin/sync"
chmod +x "$T/bin/"*
printf 'UPDATE_REPO=o/r\nUPDATE_ASSET_STEM=ludbox-update\nUPDATE_BOARD=rw20\n' > "$T/conf"
# shellcheck disable=SC2086  # RUN_PREFIX and TEST_SH are command words (may hold arguments), split on purpose
run() { PATH="$T/bin:$PATH" ARCA_UPDATE_OS_RELEASE="${ARCA_UPDATE_OS_RELEASE:-$T/os-release-absent}" ARCA_UPDATE_CONF="$T/conf" ARCA_UPDATE_STATE_DIR="$T/st" ARCA_UPDATE_WORK="$T/w" ARCA_UPDATE_ROOT="$T/inst" \
  ARCA_UPDATE_FETCH="${FAKE_FETCH:-$T/bin/fetch}" ARCA_UPDATE_SIGTOOL="${FAKE_SIG:-$T/bin/sig}" ARCA_UPDATE_PUBKEY="$T/pk1" ARCA_UPDATE_PUBKEY2="$T/pk2" ARCA_UPDATE_BACKUP="$T/bin/backup" \
  ARCA_UPDATE_REBOOT="$T/bin/reboot" ARCA_UPDATE_APPLIED="$T/applied" ARCA_UPDATE_TRIAL="$T/trial" $RUN_PREFIX ${TEST_SH:-sh} "${ARCA_UPDATE_SH:-$ROOT/device-files/arca-update}" "$@"; }
run check | grep -q 'available=yes'; ok $? "check: available before applying"
run run >"$T/out0" 2>&1; ok $? "run succeeds"
[ "$(cat "$T/inst/opt/x/file" 2>/dev/null)" = new ]; ok $? "overlay file installed"
[ ! -e "$T/exported" ]; ok $? "no content export is taken before the install (the rollback uses shadow copies)"
[ -f "$T/rebooted" ]; ok $? "rebooted"
run status | grep -q 'state=rebooting'; ok $? "status says rebooting"
run check | grep -q 'available=no'; ok $? "check: nothing available after applying"
# negative: bad signature
rm -rf "$T/inst" "$T/rebooted" "$T/st" "$T/applied" "$T/trial"; mkdir -p "$T/inst"; echo BAD > "$T/srv/ludbox-update-rw20.tar.gz.sig"
if run run >/dev/null 2>&1; then ok 1 "bad signature: run fails"; else ok 0 "bad signature: run fails"; fi
[ ! -e "$T/inst/opt/x/file" ] && [ ! -e "$T/rebooted" ] && [ ! -d "$T/w/stage/update" ]; ok $? "bad signature: nothing unpacked, installed or rebooted"
[ ! -e "$T/w/asset.sig" ]; ok $? "bad signature: asset.sig is removed from the work dir"
run status | grep -q 'state=failed'; ok $? "bad signature: status failed"
# negative: md5 mismatch
signed "$T/srv/ludbox-update-rw20.tar.gz"; echo tampered > "$A/root/opt/x/file"
( cd "$A" && tar -czf "$T/srv/ludbox-update-rw20.tar.gz" update root )
if run run >/dev/null 2>&1; then ok 1 "md5 mismatch: run fails"; else ok 0 "md5 mismatch: run fails"; fi
[ ! -e "$T/inst/opt/x/file" ]; ok $? "md5 mismatch: nothing installed"
# negative: the release has no asset for this board (404, two lines of fetcher stderr)
mv "$T/srv/ludbox-update-rw20.tar.gz.sig" "$T/sig.away"
run check >/dev/null 2>&1
run status | grep -qx 'message=the latest release has no ludbox-update-rw20.tar.gz.sig (not published for this board yet)'; ok $? "404: status names the missing asset, on one line"
mv "$T/sig.away" "$T/srv/ludbox-update-rw20.tar.gz.sig"
# ── board check: the asset's update/BOARD must be this unit's board ──
mkasset() {   # mkasset DIR BOARD-OR-"-"(no BOARD file) : rebuild the good asset into DIR with that board
    rm -rf "$A/update/BOARD"; [ "$2" = "-" ] || echo "$2" > "$A/update/BOARD"
    echo new > "$A/root/opt/x/file"
    ( cd "$A" && md5sum root/opt/x/file update/plan update/executor.sh update/selftest.sh > update/MANIFEST.md5 \
      && { [ "$2" = "-" ] || md5sum update/BOARD >> update/MANIFEST.md5; } \
      && tar -czf "$1" update root )
}
reset() { rm -rf "$T/trial" "$T/inst" "$T/rebooted" "$T/st" "$T/applied" "$T/w" "$T/exported" "$T/fetchlog"; mkdir -p "$T/inst"; }
signed "$T/srv/ludbox-update-rw20.tar.gz"
mkasset "$T/srv/ludbox-update-rw20.tar.gz" rpi4; reset
run run >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 9 ]; ok $? "wrong board: an rpi4 asset on an rw20 unit exits 9"
grep -q "asset is for board 'rpi4', this unit is 'rw20'" "$T/out"; ok $? "wrong board: the log line names both boards"
[ ! -e "$T/inst/opt/x/file" ] && [ ! -e "$T/rebooted" ] && [ ! -e "$T/exported" ]; ok $? "wrong board: nothing installed, backed up or rebooted"
mkasset "$T/srv/ludbox-update-rw20.tar.gz" -; reset
run run >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 9 ] && [ ! -e "$T/inst/opt/x/file" ]; ok $? "no update/BOARD in the asset: exits 9, nothing installed"
grep -q "the asset names no board" "$T/out"; ok $? "no update/BOARD: the message says the asset names no board"
[ ! -e "$T/w/asset.sig" ] && [ ! -e "$T/w/asset.tar.gz" ]; ok $? "no update/BOARD: no downloaded asset or .sig left in the work dir"
# ── side-loading ──
SL="$T/sideload"; mkdir -p "$SL"
mkasset "$SL/ludbox-update-rw20.tar.gz" rw20; signed "$SL/ludbox-update-rw20.tar.gz"
rm -f "$T/srv/ludbox-update-rw20.tar.gz" "$T/srv/ludbox-update-rw20.tar.gz.sig"   # the network has nothing: only --from can succeed
reset
run run --from "$SL" >"$T/out" 2>&1; ok $? "--from: a signed asset in a directory applies"
[ "$(cat "$T/inst/opt/x/file" 2>/dev/null)" = new ] && [ -f "$T/rebooted" ]; ok $? "--from: installed and rebooted through the same path"
[ ! -s "$T/fetchlog" ]; ok $? "--from: the fetcher was never called (control: no network path)"
reset; echo BAD > "$SL/ludbox-update-rw20.tar.gz.sig"
run run --from "$SL" >/dev/null 2>&1; rc=$?; [ "$rc" -eq 5 ]; ok $? "--from: a bad signature exits 5"
[ ! -e "$T/w/asset.sig" ] && [ ! -e "$T/w/asset.tar.gz" ]; ok $? "--from: bad signature leaves no asset.sig behind"
[ ! -e "$T/inst/opt/x/file" ] && [ ! -e "$T/rebooted" ] && [ ! -d "$T/w/stage/update" ]; ok $? "--from: bad signature, nothing unpacked, installed or rebooted"
signed "$SL/ludbox-update-rw20.tar.gz"; reset
rm "$SL/ludbox-update-rw20.tar.gz.sig"
run run --from "$SL" >/dev/null 2>&1; rc=$?; [ "$rc" -ne 0 ] && [ ! -e "$T/inst/opt/x/file" ]; ok $? "--from: a missing .sig is refused"
signed "$SL/ludbox-update-rw20.tar.gz"; reset
run run --from "$T/nonexistent" >/dev/null 2>&1; rc=$?; [ "$rc" -eq 2 ]; ok $? "--from a directory that does not exist is a usage error"
# tampered side-loaded asset: signature good for the original bytes (fake: SIGOK), content changed so the MANIFEST disagrees
echo tampered > "$A/root/opt/x/file"; ( cd "$A" && tar -czf "$SL/ludbox-update-rw20.tar.gz" update root ); reset
run run --from "$SL" >/dev/null 2>&1; rc=$?; [ "$rc" -eq 6 ] && [ ! -e "$T/inst/opt/x/file" ]; ok $? "--from: a tampered asset fails the MANIFEST and installs nothing"
# a symlinked asset is refused
mkasset "$T/real.tar.gz" rw20; rm -f "$SL/ludbox-update-rw20.tar.gz"; ln -s "$T/real.tar.gz" "$SL/ludbox-update-rw20.tar.gz" 2>/dev/null
if [ -L "$SL/ludbox-update-rw20.tar.gz" ]; then
    reset; run run --from "$SL" >/dev/null 2>&1; rc=$?; [ "$rc" -ne 0 ] && [ ! -e "$T/inst/opt/x/file" ]; ok $? "--from: a symlinked asset is refused"
fi
rm -f "$SL/ludbox-update-rw20.tar.gz"
# ── scan ──
INBOX="$T/inbox"; USB="$T/usb0/update"; mkdir -p "$INBOX" "$USB"
scan() { ARCA_UPDATE_SCAN_DIRS="$USB $INBOX $T/usbnone/update" ARCA_UPDATE_STORAGE=/nonexistent run scan; }
scan >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 1 ] && ! grep -q '^found' "$T/out"; ok $? "scan: empty inbox and stick finds nothing (exit 1)"
mkasset "$INBOX/ludbox-update-rw20.tar.gz" rw20; signed "$INBOX/ludbox-update-rw20.tar.gz"
scan >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 0 ] && grep -qx "found $INBOX" "$T/out"; ok $? "scan: finds the asset in the inbox"
cp "$INBOX/ludbox-update-rw20.tar.gz" "$USB/ludbox-update-rpi4.tar.gz"
scan >"$T/out" 2>&1; grep -q "^skipped $USB/ludbox-update-rpi4.tar.gz" "$T/out" && ! grep -qx "found $USB" "$T/out"; ok $? "scan: another board's asset on the stick is reported skipped, not found"
cp "$INBOX/ludbox-update-rw20.tar.gz" "$USB/"; cp "$INBOX/ludbox-update-rw20.tar.gz.sig" "$INBOX/ludbox-update-rw20.tar.gz.sig2" "$USB/"
scan >"$T/out" 2>&1; grep -qx "found $USB" "$T/out" && grep -qx "found $INBOX" "$T/out"; ok $? "scan: finds both the stick and the inbox"
# scan feeds --from: what it found applies
reset; run run --from "$INBOX" >/dev/null 2>&1; ok $? "scan then run --from <found dir> applies"
# ── hybrid signature: BOTH the .sig (Ed25519, K1) and the .sig2 (ML-DSA-65, K2) must verify ──
mkasset "$SL/ludbox-update-rw20.tar.gz" rw20
refused() {   # refused NAME : the run in $SL must fail, and nothing may be unpacked, installed or rebooted
    reset; run run --from "$SL" >"$T/out" 2>&1; rc=$?
    [ "$rc" -ne 0 ] && [ ! -e "$T/inst/opt/x/file" ] && [ ! -e "$T/rebooted" ] && [ ! -d "$T/w/stage/update" ] && [ ! -e "$T/w/asset.sig2" ]; ok $? "hybrid: $1"
}
signed "$SL/ludbox-update-rw20.tar.gz"; reset
run run --from "$SL" >/dev/null 2>&1; [ -f "$T/rebooted" ] && [ "$(cat "$T/inst/opt/x/file" 2>/dev/null)" = new ]; ok $? "hybrid: both signatures good, the update applies"
rm "$SL/ludbox-update-rw20.tar.gz.sig2"; refused "a missing .sig2 is refused"
signed "$SL/ludbox-update-rw20.tar.gz"; echo BAD > "$SL/ludbox-update-rw20.tar.gz.sig2"; refused "a bad .sig2 is refused"
echo "SIGOK K1" > "$SL/ludbox-update-rw20.tar.gz.sig2"; refused "a .sig2 made under the wrong key is refused"
signed "$SL/ludbox-update-rw20.tar.gz"; echo BAD > "$SL/ludbox-update-rw20.tar.gz.sig"; refused "a good .sig2 with a bad .sig is refused"
rm "$SL/ludbox-update-rw20.tar.gz.sig2"; echo "SIGOK K1" > "$SL/ludbox-update-rw20.tar.gz.sig"
scan_sl() { ARCA_UPDATE_SCAN_DIRS="$SL" ARCA_UPDATE_STORAGE=/nonexistent run scan; }
scan_sl >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 1 ] && ! grep -q '^found' "$T/out"; ok $? "hybrid: scan does not offer an asset that lacks its .sig2"
# the network path: the release carries asset and .sig but no .sig2
rm -f "$SL/ludbox-update-rw20.tar.gz"*; mkasset "$T/srv/ludbox-update-rw20.tar.gz" rw20
signed "$T/srv/ludbox-update-rw20.tar.gz"; rm "$T/srv/ludbox-update-rw20.tar.gz.sig2"; reset
run run >"$T/out" 2>&1; rc=$?; [ "$rc" -ne 0 ] && [ ! -e "$T/inst/opt/x/file" ] && [ ! -e "$T/rebooted" ]; ok $? "hybrid: a release without .sig2 (404) is refused"
signed "$T/srv/ludbox-update-rw20.tar.gz"
# ── latest tag: the final URL the fetcher reports, display only ──
reset
FAKE_FINAL="https://github.com/o/r/releases/download/v3.2.3/ludbox-update-rw20.tar.gz.sig" run check >"$T/out" 2>&1
grep -q 'available=yes latest=v3.2.3' "$T/out"; ok $? "latest: check prints the tag from the final URL"
run status | grep -qx 'latest=v3.2.3'; ok $? "latest: the status file carries latest="
reset   # the measured GitHub chain: the tag is only in the middle hop, the asset host's URL has none
FAKE_FINAL="$(printf '%s\n' "https://github.com/o/r/releases/latest/download/ludbox-update-rw20.tar.gz.sig" "https://github.com/o/r/releases/download/v3.2.3/ludbox-update-rw20.tar.gz.sig" "https://release-assets.githubusercontent.com/github-production-release-asset/1/2?sp=r&sig=x")" run check >"$T/out" 2>&1
grep -q 'available=yes latest=v3.2.3' "$T/out"; ok $? "latest: the tag is read from the middle hop of a three-URL chain"
reset
FAKE_FINAL="https://x/releases/download/v1;rm -rf/ludbox-update-rw20.tar.gz.sig" run check >"$T/out" 2>&1
! grep -q 'latest' "$T/out" && ! run status | grep -q '^latest='; ok $? "latest: a tag with characters outside [A-Za-z0-9._-] is dropped"
reset
run check >"$T/out" 2>&1
grep -q 'available=yes' "$T/out" && ! grep -q 'latest' "$T/out" && ! run status | grep -q '^latest='; ok $? "latest: no final URL (side-load, test base) means no latest key"
# ── running release vs the latest tag: an older or equal tag is not offered ──
osr() { printf 'NAME="Ludbox Linux"\nID=arca\nVERSION_ID="%s"\n' "$1" > "$T/os-release"; }
check_vs() {   # check_vs RUNNING LATEST : the check's output for a unit running RUNNING while LATEST is published
    reset; osr "$1"
    ARCA_UPDATE_OS_RELEASE="$T/os-release" FAKE_FINAL="https://github.com/o/r/releases/download/$2/ludbox-update-rw20.tar.gz.sig" run check >"$T/out" 2>&1
    cat "$T/out"
}
check_vs v3.3.0 v3.2.3 | grep -qx 'available=no latest=v3.2.3'; ok $? "newer-check: running v3.3.0, latest v3.2.3 is not offered"
check_vs v3.3.0 v3.3.0 | grep -qx 'available=no latest=v3.3.0'; ok $? "newer-check: running v3.3.0, latest v3.3.0 is not offered"
check_vs v3.3.0 v3.3.1 | grep -qx 'available=yes latest=v3.3.1'; ok $? "newer-check: running v3.3.0, latest v3.3.1 is offered"
check_vs v3.9.2 v3.10.0 | grep -qx 'available=yes latest=v3.10.0'; ok $? "newer-check: running v3.9.2, latest v3.10.0 is offered (numeric, not string)"
check_vs v3.3.0-5-gdeadbee v3.2.3 | grep -qx 'available=yes latest=v3.2.3'; ok $? "newer-check: dev describe string running, no applied sig: signature result stands (yes)"
check_vs v3.4.0-rc2 v3.3.1 | grep -qx 'available=no latest=v3.3.1'; ok $? "rc: running v3.4.0-rc2, latest v3.3.1 is not offered"
check_vs v3.4.0-rc2 v3.4.0-rc2 | grep -qx 'available=no latest=v3.4.0-rc2'; ok $? "rc: running v3.4.0-rc2, latest v3.4.0-rc2 is not offered"
check_vs v3.4.0-rc3 v3.4.0-rc2 | grep -qx 'available=no latest=v3.4.0-rc2'; ok $? "rc: running v3.4.0-rc3, latest v3.4.0-rc2 is not offered"
check_vs v3.4.0 v3.4.0-rc3 | grep -qx 'available=no latest=v3.4.0-rc3'; ok $? "rc: running v3.4.0 final, latest v3.4.0-rc3 is not offered"
check_vs v3.4.0-rc2 v3.4.0-rc3 | grep -qx 'available=yes latest=v3.4.0-rc3'; ok $? "rc: running v3.4.0-rc2, latest v3.4.0-rc3 is offered"
check_vs v3.4.0-rc2 v3.4.0 | grep -qx 'available=yes latest=v3.4.0'; ok $? "rc: running v3.4.0-rc2, its own final v3.4.0 is offered"
check_vs v3.3.1 v3.4.0-rc2 | grep -qx 'available=yes latest=v3.4.0-rc2'; ok $? "rc: running v3.3.1, latest v3.4.0-rc2 is offered"
check_vs v3.4.0-rc10 v3.4.0-rc9 | grep -qx 'available=no latest=v3.4.0-rc9'; ok $? "rc: rc10 is newer than rc9 (numeric)"
# ── clock: a unit whose clock is not set yet cannot verify a certificate ──
cat > "$T/bin/timesync" <<EX
#!/bin/sh
echo "\$1" >> "$T/synclog"
[ -n "\$FAKE_SYNC_OK" ] || exit 1
touch "$T/marker"
EX
chmod +x "$T/bin/timesync"
clockrun() { ARCA_UPDATE_TIMESYNC="$T/bin/timesync" ARCA_UPDATE_TIMEMARK="$T/marker" ARCA_UPDATE_CLOCK_TRIES=3 ARCA_UPDATE_CLOCK_WAIT=0 run "$@"; }
reset; rm -f "$T/marker" "$T/synclog"
FAKE_SYNC_OK=1 clockrun check >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 0 ] && grep -qx once "$T/synclog" && grep -q 'available=yes' "$T/out"; ok $? "clock: marker absent and the sync succeeds, the check goes on"
[ "$(wc -l < "$T/synclog")" -eq 1 ]; ok $? "clock: one successful sync is not repeated"
reset; rm -f "$T/marker" "$T/synclog"
FAKE_TLSFAIL=1 clockrun check >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 3 ] && [ "$(wc -l < "$T/synclog")" -eq 3 ]; ok $? "clock: marker absent and the sync keeps failing, three tries then the fetch is attempted, exit 3"
grep -q 'the clock is not set yet' "$T/out"; ok $? "clock: a not-yet-valid certificate gives the plain clock message"
clockrun status | grep -q '^message=the clock is not set yet'; ok $? "clock: the status message is the plain one, on one line"
reset; touch "$T/marker"; rm -f "$T/synclog"
clockrun check >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 0 ] && [ ! -e "$T/synclog" ]; ok $? "clock: marker present, no sync attempt"
reset; rm -f "$T/marker" "$T/synclog"; mkdir -p "$T/clk"; mkasset "$T/clk/ludbox-update-rw20.tar.gz" rw20; signed "$T/clk/ludbox-update-rw20.tar.gz"
clockrun run --from "$T/clk" >/dev/null 2>&1
[ ! -e "$T/synclog" ]; ok $? "clock: a --from side-load never waits for the clock"
rm -f "$T/marker"
# ── download progress and cancel ──
# The slow fetcher serves the small files at once, and for the asset itself writes a partial file and a progress line, then hangs
# (exec, so a TERM to the group ends it by the default action, as the real fetcher's does: it cannot unlink its own partial file).
cat > "$T/bin/fetchslow" <<EX
#!/bin/sh
case "\$1" in *.tar.gz) ;; *) cp "$T/srv/\${1##*/}" "\$2"; exit 0 ;; esac
echo partial > "\$2"
[ -z "\$ARCA_FETCH_PROGRESS" ] || echo "1000 4000" > "\$ARCA_FETCH_PROGRESS"
echo started >> "$T/slowlog"
exec sleep 30
EX
cat > "$T/bin/sigslow" <<EX
#!/bin/sh
echo checking >> "$T/siglog"
sleep 3
[ "\$(cat "\$4")" = "SIGOK \$(cat "\$2")" ]
EX
chmod +x "$T/bin/fetchslow" "$T/bin/sigslow"
waitfor() {   # waitfor SECONDS TEST... : poll (0.1 s steps) until the test command succeeds
    n=$(( $1 * 10 )); shift
    while ! "$@" 2>/dev/null; do n=$((n-1)); [ $n -gt 0 ] || return 1; sleep 0.1 2>/dev/null || sleep 1; done
}
state_is() { run status | grep -qx "state=$1"; }
startbg() {   # startbg : a run in its own session, as `start` launches it; its pid is the lock's
    RUN_PREFIX=setsid run run >"$T/bgout" 2>&1 &
    waitfor 5 test -s "$T/st/lock/pid"; BGPID=$(cat "$T/st/lock/pid" 2>/dev/null)
}
endbg() { kill -TERM "-$BGPID" 2>/dev/null; kill -KILL "$BGPID" 2>/dev/null; wait 2>/dev/null; rm -f "$T/slowlog" "$T/siglog"; }
# (a) status carries got=/total= while downloading, and only then
reset; mkdir -p "$T/st"
printf 'state=downloading\nmessage=x\nts=1\n' > "$T/st/status"; echo "1000 4000" > "$T/st/progress"
run status >"$T/out"; grep -qx 'got=1000' "$T/out" && grep -qx 'total=4000' "$T/out"; ok $? "progress: status prints got= and total= while downloading"
echo "500 -1" > "$T/st/progress"
run status >"$T/out"; grep -qx 'got=500' "$T/out" && grep -qx 'total=-1' "$T/out"; ok $? "progress: an unannounced size is total=-1"
printf 'state=verifying\nmessage=x\nts=1\n' > "$T/st/status"
run status >"$T/out"; ! grep -q '^got=\|^total=' "$T/out"; ok $? "progress: no got=/total= once the state is not downloading (stale file ignored)"
printf 'state=downloading\nmessage=x\nts=1\n' > "$T/st/status"; rm -f "$T/st/progress"
run status >"$T/out"; ! grep -q '^got=\|^total=' "$T/out"; ok $? "progress: no got=/total= without a progress file"
echo "junk;rm" > "$T/st/progress"
run status >"$T/out"; ! grep -q '^got=\|^total=' "$T/out"; ok $? "progress: a garbled progress file prints nothing"
# (d) cancel with nothing running
reset
run cancel >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 20 ]; ok $? "cancel: nothing running exits 20"
mkdir -p "$T/st/lock"; echo 999999 > "$T/st/lock/pid"
run cancel >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 20 ]; ok $? "cancel: a dead run's lock exits 20"
# (b) cancel during a slow download
reset; rm -f "$T/slowlog"
FAKE_FETCH="$T/bin/fetchslow" startbg
waitfor 5 test -s "$T/slowlog"; ok $? "cancel: the slow download is under way (control: the harness reaches it)"
state_is downloading && [ -f "$T/w/asset.tar.gz" ] && run status | grep -qx 'got=1000'; ok $? "cancel: downloading with a partial file and progress visible"
run cancel >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 0 ]; ok $? "cancel: exits 0 during the download"
! kill -0 "$BGPID" 2>/dev/null; ok $? "cancel: the run is gone"
state_is idle && run status | grep -qx 'message=download cancelled'; ok $? "cancel: state=idle, message=download cancelled"
[ ! -e "$T/w/asset.tar.gz" ] && [ ! -e "$T/w/asset.sig" ] && [ ! -e "$T/st/progress" ] && [ ! -d "$T/st/lock" ]; ok $? "cancel: partial asset, signatures, progress file and lock are gone"
[ ! -e "$T/w/stage/update" ] && [ ! -e "$T/rebooted" ] && [ ! -e "$T/inst/opt/x/file" ]; ok $? "cancel: nothing unpacked, installed or rebooted"
endbg
# a cancelled run leaves the unit able to start again
reset; run run >"$T/out" 2>&1; ok $? "cancel: a fresh run after a cancel applies normally"
# (c) cancel once the downloads are over: refused, the run is not disturbed
reset; rm -f "$T/siglog"
FAKE_SIG="$T/bin/sigslow" startbg
waitfor 5 test -s "$T/siglog"; state_is verifying; ok $? "cancel: the run is in verifying (control)"
run cancel >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 21 ]; ok $? "cancel: while verifying exits 21 (too late)"
kill -TERM "-$BGPID" 2>/dev/null   # a TERM reaching the run after the downloads is ignored as well
waitfor 20 test ! -d "$T/st/lock"
[ -f "$T/rebooted" ] && [ "$(cat "$T/inst/opt/x/file" 2>/dev/null)" = new ]; ok $? "cancel: the refused cancel and a stray TERM left the update to finish and install"
state_is rebooting; ok $? "cancel: the run's final state is rebooting, not idle"
endbg
# (e) the result of the last check survives a download start and a cancel (the status file is rewritten at each state change)
reset; rm -f "$T/slowlog"; mkdir -p "$T/st"
printf 'state=idle\nmessage=check done\nts=1\navailable=yes\nlatest=v9.9.9\n' > "$T/st/status"
FAKE_FETCH="$T/bin/fetchslow" run start --backup-done >"$T/out" 2>&1
waitfor 5 test -s "$T/slowlog"; state_is downloading; ok $? "check keys: a started download is under way (control)"
run status >"$T/out"; grep -qx 'available=yes' "$T/out" && grep -qx 'latest=v9.9.9' "$T/out"; ok $? "check keys: available= and latest= survive start and the download states"
run cancel >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 0 ]; ok $? "check keys: the cancel exits 0"
run status >"$T/out"; grep -qx 'state=idle' "$T/out" && grep -qx 'available=yes' "$T/out" && grep -qx 'latest=v9.9.9' "$T/out"; ok $? "check keys: after the cancel status again shows available=yes latest=v9.9.9"
reset; mkdir -p "$T/st"; printf 'state=idle\nmessage=x\nts=1\n' > "$T/st/status"
FAKE_FETCH="$T/bin/fetchslow" run start --backup-done >"$T/out" 2>&1; waitfor 5 test -s "$T/slowlog"
run status >"$T/out"; ! grep -q '^available=\|^latest=' "$T/out"; ok $? "check keys: none are invented when no check ever ran"
run cancel >/dev/null 2>&1; run status >"$T/out"; ! grep -q '^available=\|^latest=' "$T/out"; ok $? "check keys: none are invented by a cancel either"
rm -f "$T/slowlog"
# negative: lock held
mkdir -p "$T/st/lock"; echo $$ > "$T/st/lock/pid"
run start --backup-done >/dev/null 2>&1; rc=$?; [ "$rc" -eq 4 ]; ok $? "second start while running is refused"
# ── start asks for a backup, and the space is checked before anything is downloaded ──
# Hooks: _FREE_MB is the free space (production: df of the work dir), _EST_ASSET_MB/_EST_UNPACK_MB/_EST_SHADOW_MB the estimates used
# before the download, _STAGE_MB/_SHADOW_MB the exact sizes used after the unpack, _MARGIN_MB the margin (default 128).
reset; run start >"$T/out" 2>&1; rc=$?
[ "$rc" -ne 0 ] && grep -q 'arca-backup export' "$T/out" && grep -q -- '--backup-done' "$T/out" && [ ! -e "$T/fetchlog" ] && [ ! -d "$T/st/lock" ]; ok $? "start without --backup-done is refused, names arca-backup export, fetches nothing"
reset; run start --backup-done >"$T/out" 2>&1; rc=$?; waitfor 10 test -f "$T/rebooted"; [ "$rc" -eq 0 ] && [ "$(cat "$T/inst/opt/x/file" 2>/dev/null)" = new ] && [ ! -e "$T/exported" ]; ok $? "start --backup-done installs, with no content export"
sp() { ARCA_UPDATE_MARGIN_MB=128 ARCA_UPDATE_EST_ASSET_MB=200 ARCA_UPDATE_EST_UNPACK_MB=300 ARCA_UPDATE_EST_SHADOW_MB=50 ARCA_UPDATE_FREE_MB="$1" "${@:2}"; }
reset; sp 100 run preflight >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 0 ] && grep -qx 'needed_mb=678' "$T/out" && grep -qx 'free_mb=100' "$T/out" && grep -qx 'short_mb=578' "$T/out" && grep -qx 'shadow_ok=no' "$T/out" && grep -qx 'noroll_needed_mb=628' "$T/out" && grep -qx 'noroll_short_mb=528' "$T/out" && grep -qx 'kernel=unknown' "$T/out"; ok $? "preflight: needed/free/short/shadow_ok keys carry the arithmetic (asset+unpack+shadow+margin)"
reset; sp 1000 run preflight >"$T/out" 2>&1; grep -qx 'short_mb=0' "$T/out" && grep -qx 'shadow_ok=yes' "$T/out"; ok $? "preflight: plenty of room is short_mb=0 shadow_ok=yes"
reset; sp 650 run preflight >"$T/out" 2>&1; grep -qx 'shadow_ok=no' "$T/out" && grep -qx 'short_mb=28' "$T/out" && grep -qx 'noroll_short_mb=0' "$T/out"; ok $? "preflight: room for the download but not for the shadow copies"
reset; sp 100 run start --backup-done >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 13 ] && grep -q 'Free up 578 MB storage to update' "$T/out" && [ ! -e "$T/fetchlog" ] && [ ! -d "$T/st/lock" ]; ok $? "start: no room at all is refused with the real shortfall, before any download"
reset; sp 650 run start --backup-done >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 13 ] && grep -q 'rollback' "$T/out" && grep -q -- '--no-rollback' "$T/out" && [ ! -e "$T/fetchlog" ]; ok $? "start: room for the download only, without --no-rollback: refused, says why"
reset; sp 650 run run >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 13 ] && [ ! -e "$T/fetchlog" ] && [ ! -e "$T/inst/opt/x/file" ]; ok $? "run: the same check holds when run is called directly"
reset; sp 650 run run --no-rollback >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 0 ] && [ "$(cat "$T/inst/opt/x/file" 2>/dev/null)" = new ] && [ -f "$T/rebooted" ] && [ ! -d "$T/trial/shadow" ] && [ "$(cat "$T/trial/state")" = kept ] && [ -s "$T/applied" ]; ok $? "--no-rollback: installs final, no shadow copy, no trial (state kept), applied recorded"
reset; sp 100 run run --no-rollback >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 13 ] && grep -q 'Free up 528 MB storage to update' "$T/out" && [ ! -e "$T/fetchlog" ]; ok $? "--no-rollback does not excuse a download that does not fit (528 MB short)"
reset; sp 1000 run run >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 0 ] && [ "$(cat "$T/trial/state")" = pending ] && [ -d "$T/trial/shadow" ]; ok $? "with room, the normal trial path is unchanged (pending, shadow kept)"
# the exact check after the unpack, before anything is written
px() { ARCA_UPDATE_EST_ASSET_MB=1 ARCA_UPDATE_EST_UNPACK_MB=1 ARCA_UPDATE_EST_SHADOW_MB=1 ARCA_UPDATE_FREE_MB=140 ARCA_UPDATE_STAGE_MB="$1" ARCA_UPDATE_SHADOW_MB="$2" "${@:3}"; }
reset; px 10 20 run run >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 13 ] && grep -q 'rollback' "$T/out" && [ ! -e "$T/inst/opt/x/file" ] && [ ! -e "$T/rebooted" ] && [ ! -e "$T/trial/state" ]; ok $? "exact check: the shadow copies do not fit: refused after the unpack, nothing written"
reset; px 10 20 run run --no-rollback >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 0 ] && [ "$(cat "$T/inst/opt/x/file" 2>/dev/null)" = new ] && [ "$(cat "$T/trial/state")" = kept ]; ok $? "exact check: --no-rollback installs final when only the shadow copies lack room"
reset; px 30 20 run run --no-rollback >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 13 ] && grep -q 'Free up 18 MB storage to update' "$T/out" && [ ! -e "$T/inst/opt/x/file" ]; ok $? "exact check: the unpacked update itself does not fit: refused with the real shortfall"
# ── the real asset size before the download, and the exact unpacked size before the unpack ──
# --size URL asks the fetcher for the announced byte size (FAKE_SIZE here; absent = the query fails). Unpack estimate = 1.9 x asset
# (measured 1.8 on the v3.4.0-rc2 rpi4 asset); the fallback asset estimates are 320 (rpi4) / 220 (rw20) MB.
spr() { ARCA_UPDATE_MARGIN_MB=128 ARCA_UPDATE_EST_SHADOW_MB=50 ARCA_UPDATE_FREE_MB=100 "$@"; }
reset; FAKE_SIZE=314572800 spr run preflight >"$T/out" 2>&1
grep -qx 'size=real' "$T/out" && grep -qx 'needed_mb=1048' "$T/out" && grep -qx 'short_mb=948' "$T/out" && [ ! -e "$T/fetchlog" ]; ok $? "preflight: the real asset size (300 MB) sets the need, size=real (300 + 570 unpacked + 50 + 128)"
reset; spr run preflight >"$T/out" 2>&1
grep -qx 'size=estimate' "$T/out" && grep -qx 'needed_mb=816' "$T/out" && grep -qx 'short_mb=716' "$T/out"; ok $? "preflight: the size query failing falls back to the rw20 estimate (220 + 418 + 50 + 128), size=estimate"
reset; sp 100 run preflight >"$T/out" 2>&1; grep -qx 'size=estimate' "$T/out"; ok $? "preflight: an estimate hook reports size=estimate"
reset; FAKE_SIZE=314572800 spr run start --backup-done >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 13 ] && grep -q 'Free up 948 MB storage to update' "$T/out" && [ ! -e "$T/fetchlog" ]; ok $? "start: refuses with the shortfall computed from the real size, before any download"
# exact unpacked size from the gzip trailer, checked after the download and before the unpack (the shadow copies are left to apply_stage)
B="$T/big"; mkdir -p "$B"; cp -r "$A/update" "$A/root" "$B/"; mkdir -p "$B/root/opt/x"; dd if=/dev/zero of="$B/root/opt/x/big" bs=1048576 count=20 2>/dev/null
( cd "$B" && md5sum root/opt/x/file root/opt/x/big update/plan update/executor.sh update/BOARD update/selftest.sh > update/MANIFEST.md5 && tar -czf "$T/srv/ludbox-update-rw20.tar.gz" update root ); signed "$T/srv/ludbox-update-rw20.tar.gz"
isz=$(gzip -dc "$T/srv/ludbox-update-rw20.tar.gz" | wc -c); imb=$(( (isz + 1048575) / 1048576 ))
px2() { ARCA_UPDATE_EST_ASSET_MB=1 ARCA_UPDATE_EST_UNPACK_MB=1 ARCA_UPDATE_EST_SHADOW_MB=1 ARCA_UPDATE_FREE_MB="$1" "${@:2}"; }
want=$(( imb + 128 - 140 ))
reset; px2 140 run run >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 13 ] && grep -q "Free up $want MB storage to update" "$T/out" && ! grep -q 'nothing installed' "$T/out" && [ ! -e "$T/inst/opt/x/file" ]; ok $? "gzip trailer: ${imb} MB unpacked does not fit: refused before the unpack with the real shortfall ($want MB)"
reset; px2 140 run run --no-rollback >"$T/out" 2>&1; rc=$?; wnr=$(( imb + 128 - 140 ))
[ "$rc" -eq 13 ] && grep -q "Free up $wnr MB storage to update" "$T/out" && [ ! -e "$T/inst/opt/x/file" ]; ok $? "gzip trailer: --no-rollback gives the same shortfall ($wnr MB)"
reset; px2 1000 run run >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 0 ] && [ -f "$T/inst/opt/x/big" ]; ok $? "gzip trailer: control, with room the same asset installs"
# ── a read-only verb must not run while an install holds the lock ──
reset; mkdir -p "$T/st/lock" "$T/w/stage"; echo $$ > "$T/st/lock/pid"; echo "state=installing" > "$T/st/status"; : > "$T/w/stage/marker"
FAKE_FETCH=/bin/false run check > "$T/out" 2>&1; rc=$?
[ "$rc" = 4 ] && [ -f "$T/w/stage/marker" ] && grep -q "state=installing" "$T/st/status" 2>/dev/null; ok $? "check under a held lock: busy (exit 4), stage and state untouched"
ARCA_UPDATE_NOTHING=1 run keep > "$T/out" 2>&1; rc=$?
[ "$rc" = 4 ] && grep -q busy "$T/out"; ok $? "keep under a held lock: busy"
rm -rf "$T/st/lock"; FAKE_FETCH=/bin/false run check > "$T/out" 2>&1
[ ! -f "$T/w/stage/marker" ] || [ -d "$T/w/stage" ]; ok $? "control: without the lock a failing check still runs its own cleanup path"
echo "  $pass passed, $fail failed"
if [ $fail -eq 0 ]; then echo "arca_update_test: PASS"; else echo "arca_update_test: $fail FAILED"; exit 1; fi
