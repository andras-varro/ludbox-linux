#!/bin/bash
# Host test for the user-model generation gate: lib/arca-model.sh and the two checks in device-files/arca-update.
# A unit changes user model only by a flash. The asset says its generation in update/MODEL_GEN (absent = 1), the unit in
# /usr/lib/arca/model (absent = 1). Forward: an asset of a later generation than the unit's is refused before anything is
# written, whichever way it arrives (download, side-load, or handed over by an OLD installed updater). Reverse: an asset of
# an earlier generation than the unit's is refused. Negative controls: equal generations install.
# shellcheck disable=SC2181  # the checks test the status of the previous command line on purpose
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
T=$(mktemp -d /tmp/arca-model-gate.XXXXXX); trap 'rm -rf "$T"' EXIT
fail=0; pass=0
ok() { if [ "$1" = 0 ]; then echo "ok   $2"; pass=$((pass+1)); else echo "FAIL $2"; fail=$((fail+1)); fi; }
export ARCA_UPDATE_FREE_MB=100000
# shellcheck disable=SC1090,SC1091  # a path built from ROOT; the lib is the subject of this test
. "$ROOT/lib/arca-model.sh"

# ── lib/arca-model.sh ──
mkdir -p "$T/r/rootfs/board/arca"
[ "$(arca_model_gen "$T/r")" = 1 ]; ok $? "no model-gen file: generation 1"
echo 2 > "$T/r/rootfs/board/arca/model-gen"; [ "$(arca_model_gen "$T/r")" = 2 ]; ok $? "model-gen 2 reads as 2"
echo abc > "$T/r/rootfs/board/arca/model-gen"; arca_model_gen "$T/r" >/dev/null 2>&1; [ $? -ne 0 ]; ok $? "a garbled model-gen is an error, not generation 1"
[ "$(arca_model_gen "$ROOT")" = 1 ]; ok $? "the repo's own model-gen is 1 until the new-user-model image ships"
printf 'Back up, flash the new image, restore.\n' > "$T/n-ok"; printf 'Bug fixes.\n' > "$T/n-bad"; printf 'Back up and flash.\n' > "$T/n-two"
arca_notes_switch_ok "$T/n-ok" 2; ok $? "generation 2 notes naming backup, flash and restore pass"
arca_notes_switch_ok "$T/n-bad" 2; [ $? -ne 0 ]; ok $? "generation 2 notes without them are refused"
arca_notes_switch_ok "$T/n-two" 2; [ $? -ne 0 ]; ok $? "generation 2 notes with only two of the three are refused"
arca_notes_switch_ok "$T/n-bad" 1; ok $? "generation 1 takes any notes"
# the image build installs the marker
grep -q 'usr/lib/arca/model' "$ROOT/rootfs/board/arca/post-build.sh"; ok $? "post-build.sh installs /usr/lib/arca/model"

# ── arca-update ──
mkdir -p "$T/srv" "$T/bin"
echo K1 > "$T/pk1"; echo K2 > "$T/pk2"
# shellcheck disable=SC2016  # the fake is a script body: its $-expansions run when it is called
printf '#!/bin/sh\n[ "$(cat "$4")" = "SIGOK $(cat "$2")" ]\n' > "$T/bin/sig"
printf '#!/bin/sh\ntouch "%s/rebooted"\n' "$T" > "$T/bin/reboot"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/sync"
cat > "$T/bin/fetch" <<EX
#!/bin/sh
[ "\$1" != --size ] || { echo 1000; exit 0; }
[ -f "$T/srv/\${1##*/}" ] || exit 1
cp "$T/srv/\${1##*/}" "\$2"
EX
cat > "$T/bin/backup" <<'EX'
#!/bin/sh
exit 0
EX
chmod +x "$T/bin/"*
printf 'UPDATE_REPO=o/r\nUPDATE_ASSET_STEM=ludbox-update\nUPDATE_BOARD=rw20\n' > "$T/conf"
# The "old installed updater": the current script minus the two gate calls, i.e. what a unit has before this release.
sed '/^    gen_load$/d' "$ROOT/device-files/arca-update" > "$T/old-update"
[ "$(grep -c gen_load "$T/old-update")" = 2 ]; ok $? "(harness) the old-updater stand-in lost both call sites"
NEW="$ROOT/device-files/arca-update"

# mkasset GEN|-: an asset with the current script as its own updater (handoff), MODEL_GEN GEN (none for -)
mkasset() {
    local a="$T/a"; rm -rf "$a"; mkdir -p "$a/root/opt/x" "$a/root/usr/sbin" "$a/update"
    echo new > "$a/root/opt/x/file"; echo rw20 > "$a/update/BOARD"; echo "exit 0" > "$a/update/selftest.sh"
    cp "$NEW" "$a/root/usr/sbin/arca-update"
    [ "$1" = - ] || echo "$1" > "$a/update/MODEL_GEN"
    printf 'install\t0644\t/opt/x/file\t-\ninstall\t0755\t/usr/sbin/arca-update\t-\n' > "$a/update/plan"
    printf '#!/bin/sh\nexit 0\n' > "$a/update/executor.sh"
    ( cd "$a" && { find root -type f; echo update/plan; echo update/executor.sh; echo update/BOARD; echo update/selftest.sh; [ "$1" = - ] || echo update/MODEL_GEN; } | xargs md5sum > update/MANIFEST.md5 \
      && tar -czf "$T/srv/ludbox-update-rw20.tar.gz" update root )
    echo "SIGOK K1" > "$T/srv/ludbox-update-rw20.tar.gz.sig"; echo "SIGOK K2" > "$T/srv/ludbox-update-rw20.tar.gz.sig2"
}
# setunit GEN|-: the unit's marker
setunit() { rm -rf "$T/inst" "$T/rebooted" "$T/st" "$T/applied" "$T/trial" "$T/w"; mkdir -p "$T/inst/usr/lib/arca"; [ "$1" = - ] || echo "$1" > "$T/inst/usr/lib/arca/model"; }
# run SCRIPT args...
run() { local s="$1"; shift; PATH="$T/bin:$PATH" ARCA_UPDATE_CONF="$T/conf" ARCA_UPDATE_STATE_DIR="$T/st" ARCA_UPDATE_WORK="$T/w" ARCA_UPDATE_ROOT="$T/inst" \
  ARCA_UPDATE_OS_RELEASE="$T/none" ARCA_UPDATE_FETCH="$T/bin/fetch" ARCA_UPDATE_SIGTOOL="$T/bin/sig" ARCA_UPDATE_PUBKEY="$T/pk1" ARCA_UPDATE_PUBKEY2="$T/pk2" \
  ARCA_UPDATE_BACKUP="$T/bin/backup" ARCA_UPDATE_REBOOT="$T/bin/reboot" ARCA_UPDATE_APPLIED="$T/applied" ARCA_UPDATE_TRIAL="$T/trial" sh "$s" "$@"; }
untouched() { [ ! -e "$T/inst/opt/x/file" ] && [ ! -e "$T/rebooted" ] && [ ! -d "$T/trial" ]; }

# control: same generation installs (both unmarked: the units of today)
mkasset -; setunit -; run "$NEW" run >"$T/out" 2>&1; rc=$?
[ "$rc" = 0 ] && [ "$(cat "$T/inst/opt/x/file" 2>/dev/null)" = new ]; ok $? "control: an asset without MODEL_GEN installs on a unit without marker"
mkasset 1; setunit 1; run "$NEW" run >"$T/out" 2>&1; [ "$(cat "$T/inst/opt/x/file" 2>/dev/null)" = new ]; ok $? "control: generation 1 on generation 1 installs"
mkasset 2; setunit 2; run "$NEW" run >"$T/out" 2>&1; [ "$(cat "$T/inst/opt/x/file" 2>/dev/null)" = new ]; ok $? "control: generation 2 on a generation 2 unit installs"

# forward: a generation 2 asset on an unmarked unit
mkasset 2; setunit -; run "$NEW" run >"$T/out" 2>&1; rc=$?
[ "$rc" = 14 ] && untouched; ok $? "download: generation 2 asset on an unmarked unit exits 14, nothing written, no trial record"
grep -q 'Back up, flash the new image, restore' "$T/out"; ok $? "download: the message says back up, flash, restore"
run "$NEW" status | grep -q 'state=failed'; ok $? "download: status is failed"
[ ! -d "$T/w/stage" ] && [ ! -e "$T/w/asset.tar.gz" ]; ok $? "download: the stage and the asset are removed"
# through the handoff of an OLD installed updater (what a 3.4.0 unit runs)
mkasset 2; setunit -; run "$T/old-update" run >"$T/out" 2>&1; rc=$?
[ "$rc" = 14 ] && untouched; ok $? "handoff: an old installed updater hands over, the new one refuses (14), nothing written"
grep -q 'Back up, flash the new image, restore' "$T/out"; ok $? "handoff: the message reaches the user"
# the same old updater does install a generation 1 asset (no behaviour change for today's releases)
mkasset -; setunit -; run "$T/old-update" run >"$T/out" 2>&1; [ "$(cat "$T/inst/opt/x/file" 2>/dev/null)" = new ]; ok $? "handoff control: an old updater still installs an asset without MODEL_GEN"
# side-load
mkdir -p "$T/sl"; mkasset 2; cp "$T/srv/ludbox-update-rw20.tar.gz"* "$T/sl/"; rm -f "$T/srv/ludbox-update-rw20.tar.gz"*
setunit -; run "$NEW" run --from "$T/sl" >"$T/out" 2>&1; rc=$?
[ "$rc" = 14 ] && untouched; ok $? "side-load: generation 2 asset on an unmarked unit exits 14, nothing written"
setunit -; run "$T/old-update" run --from "$T/sl" >"$T/out" 2>&1; rc=$?
[ "$rc" = 14 ] && untouched; ok $? "side-load through an old updater: refused (14), nothing written"
rm -rf "$T/sl"
# a generation 2 asset on a generation 1 marked unit
mkasset 2; setunit 1; run "$NEW" run >"$T/out" 2>&1; rc=$?; [ "$rc" = 14 ] && untouched; ok $? "forward: marker 1, asset 2 refused"

# reverse: an older asset on a newer unit
mkasset -; setunit 2; run "$NEW" run >"$T/out" 2>&1; rc=$?
[ "$rc" = 15 ] && untouched; ok $? "reverse: an asset without MODEL_GEN on a generation 2 unit exits 15, nothing written"
grep -q 'downgrade needs a new flash' "$T/out"; ok $? "reverse: the message names the flash"
mkasset 1; setunit 2; run "$NEW" run >"$T/out" 2>&1; rc=$?; [ "$rc" = 15 ] && untouched; ok $? "reverse: asset 1 on unit 2 refused"

# unreadable marker or field: refused in both directions
mkasset 1; setunit abc; run "$NEW" run >"$T/out" 2>&1; rc=$?; [ "$rc" = 14 ] && untouched; ok $? "a garbled marker is refused (14), not read as generation 1"
mkasset abc; setunit 1; run "$NEW" run >"$T/out" 2>&1; rc=$?; [ "$rc" = 14 ] && untouched; ok $? "a garbled MODEL_GEN is refused (14)"

echo "$pass passed, $fail failed, $((pass+fail)) total"
[ "$fail" = 0 ]
