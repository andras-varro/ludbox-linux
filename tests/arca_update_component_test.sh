#!/bin/bash
# Host test for `arca-update component ...` (optional components such as the Wine Cellar), with fakes for the fetcher, the signature
# tool and the component's installer. Covers: status keys and board rules, id compare -> update=yes/no, no tar download when the id
# matches, both signatures demanded (a bad .sig2 on the id or the tar installs nothing), --from, start detaches and a second start is
# refused, remove/reset, unknown component. Run against an updater that predates `component`, every check fails (the failing version).
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
T=$(mktemp -d /tmp/arca-update-comp-test.XXXXXX); trap 'rm -rf "$T"' EXIT
fail=0; pass=0
ok() { if [ "$1" = 0 ]; then echo "ok   $2"; pass=$((pass+1)); else echo "FAIL $2"; fail=$((fail+1)); fi; }
mkdir -p "$T/srv" "$T/bin" "$T/from"
echo K1 > "$T/pk1"; echo K2 > "$T/pk2"
signed() { echo "SIGOK K1" > "$1.sig"; echo "SIGOK K2" > "$1.sig2"; }
S="$T/srv/ludbox-update-winlab-rpi4"
publish() {   # publish ID: the tar's bytes are the id, so the fake installer can record what it was given
    echo "$1" > "$S.tar.gz"; signed "$S.tar.gz"; echo "$1" > "$S.id"; signed "$S.id"
}
cat > "$T/bin/fetch" <<EX
#!/bin/sh
echo "\${1##*/}" >> "$T/fetchlog"
[ -f "$T/srv/\${1##*/}" ] || { printf "arca_fetch: http status 404\n" >&2; exit 1; }
cp "$T/srv/\${1##*/}" "\$2"
EX
cat > "$T/bin/sig" <<EX
#!/bin/sh
[ "\$(cat "\$4")" = "SIGOK \$(cat "\$2")" ]
EX
cat > "$T/bin/winlab" <<EX
#!/bin/sh
echo "\$*" >> "$T/instlog"
case "\$1" in
  status) if [ -f "$T/instid" ]; then echo "installed=yes id=\$(cat "$T/instid")"; else echo "installed=no id=none"; fi ;;
  install) echo "arca-winlab: unpacking \$2"; [ -z "\$FAKE_IGN" ] || grep '^SigIgn' /proc/self/status > "\$FAKE_IGN"; [ -z "\$FAKE_SLOW" ] || sleep "\$FAKE_SLOW"; cat "\$2" > "$T/instid"; echo "arca-winlab: installed" ;;
  remove) rm -f "$T/instid"; echo "arca-winlab: removed" ;;
  reset) echo "arca-winlab: reset"; touch "$T/reset" ;;
esac
EX
printf '#!/bin/sh\nexit 0\n' > "$T/bin/sync"
chmod +x "$T/bin/"*
printf 'UPDATE_REPO=o/r\nUPDATE_ASSET_STEM=ludbox-update\n' > "$T/conf"
echo "Raspberry Pi 4 Model B Rev 1.5" > "$T/model"
# shellcheck disable=SC2086  # RUN_PREFIX and TEST_SH are command words (may hold arguments), split on purpose
run() { PATH="$T/bin:$PATH" ARCA_UPDATE_CONF="${CONF:-$T/conf}" ARCA_UPDATE_STATE_DIR="$T/st" ARCA_UPDATE_WORK="$T/w" ARCA_UPDATE_ROOT="$T/inst" \
  ARCA_UPDATE_FETCH="${FAKE_FETCH:-$T/bin/fetch}" ARCA_UPDATE_SIGTOOL="${FAKE_SIG:-$T/bin/sig}" ARCA_UPDATE_PUBKEY="$T/pk1" ARCA_UPDATE_PUBKEY2="$T/pk2" \
  ARCA_UPDATE_WINLAB="$T/bin/winlab" ARCA_UPDATE_WINLAB_DIR="$T/lab" ARCA_UPDATE_MODEL="$T/model" ARCA_UPDATE_TRIAL="$T/trial" \
  ARCA_UPDATE_OS_RELEASE="$T/none" $RUN_PREFIX ${TEST_SH:-sh} "${ARCA_UPDATE_SH:-$ROOT/device-files/arca-update}" "$@"; }
val() { sed -n "s/^$1=//p" | head -n 1; }
st() { run component status winlab 2>/dev/null; }
waitfor() {   # waitfor KEY VALUE: poll status up to ~20 s
    i=0; while [ $i -lt 66 ]; do [ "$(st | val "$1")" = "$2" ] && return 0; sleep 0.3; i=$((i+1)); done; return 1
}
tars() { grep -c 'winlab-rpi4.tar.gz$' "$T/fetchlog" 2>/dev/null; }

publish ID1
s=$(st)
echo "$s" | grep -q '^installed=no$' && echo "$s" | grep -q '^board=supported$' && echo "$s" | grep -q '^update=no$' && echo "$s" | grep -q '^state=idle$'
ok $? "status: not installed, supported board, idle (all keys present: $(echo "$s" | cut -d= -f1 | tr '\n' ' '))"
waitfor latest ID1; ok $? "status refreshes latest= from the signed id in the background"
st | grep -q '^update=no$'; ok $? "not installed: update=no even with a latest id"
run component start install winlab >"$T/o" 2>&1; ok $? "start install returns 0"
grep -q '^started$' "$T/o"; ok $? "start prints started"
waitfor state "done"; ok $? "install reaches state=done"
[ "$(cat "$T/instid" 2>/dev/null)" = ID1 ]; ok $? "installer got the verified tar"
grep -q -- "--lab $T/lab" "$T/instlog"; ok $? "installer called with --lab <dir>"
s=$(st); echo "$s" | grep -q '^installed=yes$' && echo "$s" | grep -q '^id=ID1$' && echo "$s" | grep -q '^update=no$'
ok $? "after install: installed=yes id=ID1 update=no"
n1=$(tars)
run component start install winlab >/dev/null 2>&1; waitfor message "already the latest version"; ok $? "same id: done, already the latest"
[ "$(tars)" = "$n1" ]; ok $? "same id: the tar is not downloaded again"
publish ID2; run component check winlab >"$T/o" 2>&1; grep -q '^latest=ID2$' "$T/o"; ok $? "check prints the new latest"
s=$(st); echo "$s" | grep -q '^update=yes$' && echo "$s" | grep -q '^id=ID1$' && echo "$s" | grep -q '^latest=ID2$'
ok $? "newer id published: update=yes (id=ID1 latest=ID2)"
run component start install winlab >/dev/null 2>&1; waitfor state "done"; [ "$(cat "$T/instid")" = ID2 ] && [ "$(tars)" = $((n1+1)) ]; ok $? "update installs the new tar (one more download)"
st | grep -q '^update=no$'; ok $? "after the update: update=no"

# bad signature on the tar: nothing is installed, the installer is never called
publish ID3; echo "SIGOK WRONG" > "$S.tar.gz.sig2"; run component check winlab >/dev/null 2>&1
: > "$T/instlog"; run component start install winlab >/dev/null 2>&1; waitfor state failed
ok $? "bad tar .sig2: state=failed"
st | val message | grep -qi signature; ok $? "bad tar .sig2: the message names the signature"
! grep -q "^install" "$T/instlog" && [ "$(cat "$T/instid")" = ID2 ]; ok $? "bad tar .sig2: installer not run, installed id unchanged"
[ ! -f "$T/w/comp-asset.tar.gz" ]; ok $? "bad tar .sig2: the unverified tar is deleted"
# bad signature on the id: latest stays as it was
publish ID4; echo "SIGOK WRONG" > "$S.id.sig"
run component check winlab >/dev/null 2>&1; rc=$?
[ $rc -ne 0 ] && [ "$(st | val latest)" != ID4 ]; ok $? "bad id .sig: check refused, latest not taken from it"

# --from: no network, no id file needed
publish ID5; cp "$S.tar.gz" "$S.tar.gz.sig" "$S.tar.gz.sig2" "$T/from/"; : > "$T/fetchlog"
run component start install winlab --from "$T/from" >/dev/null 2>&1; waitfor state "done"
[ "$(cat "$T/instid")" = ID5 ] && [ ! -s "$T/fetchlog" ]; ok $? "--from installs from the folder without fetching"
rm -f "$T/from/"*.sig2 "$T/from/"*.sig; echo ID6 > "$T/from/ludbox-update-winlab-rpi4.tar.gz"
run component start install winlab --from "$T/from" >/dev/null 2>&1; waitfor state failed; ok $? "--from without signatures: failed"
[ "$(cat "$T/instid")" = ID5 ]; ok $? "--from without signatures: nothing installed"
run component start install winlab --from "$T/nonexistent" >/dev/null 2>&1; [ $? -eq 2 ]; ok $? "--from needs an existing folder (exit 2)"

# board rules
for pair in "Raspberry Pi 400 Rev 1.0:supported" "Raspberry Pi 4 Model B Rev 1.4:supported" "Raspberry Pi Compute Module 4 Rev 1.0:supported" \
            "Raspberry Pi 3 Model B Plus Rev 1.3:untested" "Raspberry Pi 5 Model B:unsupported" "Raspberry Pi Zero 2 W:unsupported"; do
    printf '%s\0' "${pair%:*}" > "$T/model"
    [ "$(st | val board)" = "${pair##*:}" ]; ok $? "board: ${pair%:*} -> ${pair##*:}"
done
rm -f "$T/model"; [ "$(st | val board)" = unsupported ]; ok $? "board: no device-tree model, rw20 conf -> unsupported"
printf 'UPDATE_REPO=o/r\nUPDATE_ASSET_STEM=ludbox-update\nUPDATE_BOARD=rpi4\n' > "$T/conf2"
[ "$(CONF="$T/conf2" st | val board)" = untested ]; ok $? "board: no model but a Pi board -> untested"
: > "$T/instlog"; run component start install winlab >"$T/o" 2>&1; rc=$?
[ $rc -eq 7 ] && [ "$(st | val state)" = failed ] && ! grep -q "^install" "$T/instlog"; ok $? "start on an unsupported board: exit 7, state=failed, installer not run"
echo "Raspberry Pi 4 Model B" > "$T/model"

# start detaches; a second start while it runs is refused
FAKE_SLOW=3 run component start install winlab --from "$T/from" >/dev/null 2>&1 # unsigned dir: fails fast, so use a signed one below
waitfor state failed
publish ID7; cp "$S.tar.gz" "$S.tar.gz.sig" "$S.tar.gz.sig2" "$T/from/"
t0=$(date +%s); FAKE_SLOW=3 run component start install winlab --from "$T/from" >"$T/o" 2>&1; t1=$(date +%s)
[ $((t1 - t0)) -le 2 ] && grep -q '^started$' "$T/o"; ok $? "start returns at once while the installer runs 3 s"
waitfor state installing; ok $? "status shows state=installing during the job"
run component start install winlab >/dev/null 2>&1; [ $? -eq 4 ]; ok $? "a second start while running is refused (exit 4)"
waitfor state "done"; ok $? "the detached job finishes"

# remove, reset, unknown
run component start reset winlab >/dev/null 2>&1; waitfor message "reset done"; [ -f "$T/reset" ]; ok $? "reset runs the installer's reset"
run component start remove winlab >/dev/null 2>&1; waitfor message removed; [ ! -f "$T/instid" ] && st | grep -q '^installed=no$'; ok $? "remove: installed=no afterwards"
run component status nothing >/dev/null 2>&1; [ $? -eq 2 ]; ok $? "unknown component: exit 2"


# ── byte progress and cancel of a component download ──
# The slow fetcher serves the small files at once; for the tar it writes a partial file and a progress line, then hangs (exec, so a TERM to
# the group ends it by the default action, as the real fetcher's does: it cannot unlink its own partial file).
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
case "\$3" in *comp-asset.tar.gz) echo checking >> "$T/siglog"; sleep 3 ;; esac
[ "\$(cat "\$4")" = "SIGOK \$(cat "\$2")" ]
EX
chmod +x "$T/bin/fetchslow" "$T/bin/sigslow"
until_() {   # until_ SECONDS TEST... : poll (0.1 s steps) until the test command succeeds
    n=$(( $1 * 10 )); shift
    while ! "$@" 2>/dev/null; do n=$((n-1)); [ $n -gt 0 ] || return 1; sleep 0.1 2>/dev/null || sleep 1; done
}
cstate_is() { st | grep -qx "state=$1"; }
cleanup_job() { p=$(cat "$T/st/comp-winlab.lock/pid" 2>/dev/null); [ -z "$p" ] || { kill -TERM "-$p" 2>/dev/null; kill -KILL "$p" 2>/dev/null; }; rm -f "$T/slowlog" "$T/siglog"; }
rm -rf "$T/st" "$T/w"; publish ID8; run component check winlab >/dev/null 2>&1
# (a) status carries got=/total= while downloading, and only then
mkdir -p "$T/st/comp-winlab.lock"; echo $$ > "$T/st/comp-winlab.lock/pid"
printf 'state=downloading\nmessage=x\nts=1\n' > "$T/st/comp-winlab.status"; echo "1000 4000" > "$T/st/comp-winlab.progress"
s=$(st); echo "$s" | grep -qx 'got=1000' && echo "$s" | grep -qx 'total=4000'; ok $? "component progress: status prints got= and total= while downloading"
echo "500 -1" > "$T/st/comp-winlab.progress"
s=$(st); echo "$s" | grep -qx 'got=500' && echo "$s" | grep -qx 'total=-1'; ok $? "component progress: an unannounced size is total=-1"
printf 'state=verifying\nmessage=x\nts=1\n' > "$T/st/comp-winlab.status"
! st | grep -q '^got=\|^total='; ok $? "component progress: no got=/total= once the state is not downloading (stale file ignored)"
printf 'state=downloading\nmessage=x\nts=1\n' > "$T/st/comp-winlab.status"; rm -f "$T/st/comp-winlab.progress"
! st | grep -q '^got=\|^total='; ok $? "component progress: no got=/total= without a progress file"
echo "junk;rm" > "$T/st/comp-winlab.progress"
! st | grep -q '^got=\|^total='; ok $? "component progress: a garbled progress file prints nothing"
rm -rf "$T/st"
# (d) cancel with nothing running
run component cancel winlab >"$T/o" 2>&1; [ $? -eq 20 ]; ok $? "component cancel: nothing running exits 20"
mkdir -p "$T/st/comp-winlab.lock"; echo 999999 > "$T/st/comp-winlab.lock/pid"
run component cancel winlab >"$T/o" 2>&1; [ $? -eq 20 ]; ok $? "component cancel: a dead job's lock exits 20"
run component cancel nothing >"$T/o" 2>&1; [ $? -eq 2 ]; ok $? "component cancel: unknown component exits 2"
# (b) cancel during a slow download
rm -rf "$T/st" "$T/w"; rm -f "$T/slowlog"; : > "$T/instlog"; instid_before=$(cat "$T/instid" 2>/dev/null)
FAKE_FETCH="$T/bin/fetchslow" run component start install winlab >/dev/null 2>&1
until_ 8 test -s "$T/slowlog"; ok $? "component cancel: the slow download is under way (control: the harness reaches it)"
JP=$(cat "$T/st/comp-winlab.lock/pid" 2>/dev/null)
s=$(st); echo "$s" | grep -qx 'state=downloading' && echo "$s" | grep -qx 'got=1000' && echo "$s" | grep -qx 'total=4000' && [ -f "$T/w/comp-asset.tar.gz" ]
ok $? "component cancel: downloading, partial file and got=/total= visible"
pg=$(ps -o pgid= -p "$JP" 2>/dev/null | tr -d ' '); [ -n "$JP" ] && [ "$pg" = "$JP" ]; ok $? "component cancel: the job is its own process group leader (pgid $pg = lock pid $JP)"
run component cancel winlab >"$T/o" 2>&1; rc=$?; [ "$rc" -eq 0 ]; ok $? "component cancel: exits 0 during the download"
! kill -0 "$JP" 2>/dev/null; ok $? "component cancel: the job is gone"
s=$(st); echo "$s" | grep -qx 'state=idle' && echo "$s" | grep -qx 'message=download cancelled'; ok $? "component cancel: state=idle, message=download cancelled"
echo "$s" | grep -qx 'latest=ID8'; ok $? "component cancel: the cached latest= is still there"
! ls "$T/w"/comp-asset.* "$T/w"/comp-id* >/dev/null 2>&1 && [ ! -e "$T/st/comp-winlab.progress" ] && [ ! -d "$T/st/comp-winlab.lock" ]; ok $? "component cancel: partial tar, signatures, progress file and lock are gone"
! grep -q "^install" "$T/instlog" && [ "$(cat "$T/instid" 2>/dev/null)" = "$instid_before" ]; ok $? "component cancel: the installer never ran"
cleanup_job
run component start install winlab >/dev/null 2>&1; until_ 20 cstate_is "done"; ok $? "component cancel: a fresh install after a cancel completes"
# (c) cancel once the downloads are over: refused, the install is not disturbed
publish ID9; run component check winlab >/dev/null 2>&1; rm -f "$T/siglog"
FAKE_SIG="$T/bin/sigslow" run component start install winlab >/dev/null 2>&1
until_ 8 test -s "$T/siglog"; cstate_is verifying; ok $? "component cancel: the job is in verifying (control)"
JP=$(cat "$T/st/comp-winlab.lock/pid" 2>/dev/null)
run component cancel winlab >"$T/o" 2>&1; rc=$?; [ "$rc" -eq 21 ]; ok $? "component cancel: while verifying exits 21 (too late)"
kill -TERM "-$JP" 2>/dev/null   # a stray TERM after the downloads is ignored as well
until_ 20 cstate_is "done"; ok $? "component cancel: the refused cancel and a stray TERM left the install to finish"
[ "$(cat "$T/instid")" = ID9 ]; ok $? "component cancel: the verified tar was installed"
cleanup_job
# (e) the installer starts with default dispositions (an ignored TERM would be inherited by everything it starts), and a group TERM
# during the install neither stops the job nor the installer
publish ID10; run component check winlab >/dev/null 2>&1; rm -f "$T/ign"
FAKE_SLOW=3 FAKE_IGN="$T/ign" run component start install winlab >/dev/null 2>&1
until_ 8 cstate_is installing; ok $? "component install: the job is in installing (control)"
JP=$(cat "$T/st/comp-winlab.lock/pid" 2>/dev/null)
until_ 8 test -s "$T/ign"; ok $? "component install: the installer recorded its signal mask (control)"
kill -TERM "-$JP" 2>/dev/null
until_ 20 cstate_is "done"; ok $? "component install: a group TERM during the install leaves it to finish"
[ "$(cat "$T/instid")" = ID10 ]; ok $? "component install: the tar was installed despite the TERM"
m=$(sed -n 's/^SigIgn:[[:space:]]*//p' "$T/ign" | head -n 1); [ -n "$m" ] && [ $(( 0x$m & 0x4000 )) -eq 0 ]
ok $? "component install: the installer starts with TERM at its default action (SigIgn $m)"
cleanup_job
echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
