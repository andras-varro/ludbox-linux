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
  install) echo "arca-winlab: unpacking \$2"; [ -z "\$FAKE_SLOW" ] || sleep "\$FAKE_SLOW"; cat "\$2" > "$T/instid"; echo "arca-winlab: installed" ;;
  remove) rm -f "$T/instid"; echo "arca-winlab: removed" ;;
  reset) echo "arca-winlab: reset"; touch "$T/reset" ;;
esac
EX
printf '#!/bin/sh\nexit 0\n' > "$T/bin/sync"
chmod +x "$T/bin/"*
printf 'UPDATE_REPO=o/r\nUPDATE_ASSET_STEM=ludbox-update\n' > "$T/conf"
echo "Raspberry Pi 4 Model B Rev 1.5" > "$T/model"
run() { PATH="$T/bin:$PATH" ARCA_UPDATE_CONF="${CONF:-$T/conf}" ARCA_UPDATE_STATE_DIR="$T/st" ARCA_UPDATE_WORK="$T/w" ARCA_UPDATE_ROOT="$T/inst" \
  ARCA_UPDATE_FETCH="$T/bin/fetch" ARCA_UPDATE_SIGTOOL="$T/bin/sig" ARCA_UPDATE_PUBKEY="$T/pk1" ARCA_UPDATE_PUBKEY2="$T/pk2" \
  ARCA_UPDATE_WINLAB="$T/bin/winlab" ARCA_UPDATE_WINLAB_DIR="$T/lab" ARCA_UPDATE_MODEL="$T/model" ARCA_UPDATE_TRIAL="$T/trial" \
  ARCA_UPDATE_OS_RELEASE="$T/none" sh "${ARCA_UPDATE_SH:-$ROOT/device-files/arca-update}" "$@"; }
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

echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
