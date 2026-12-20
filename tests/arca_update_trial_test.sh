#!/bin/bash
# Host test for the update trial in device-files/arca-update (shadow, rollback, keep, boot hook)
# and for device-files/arca-selftest. Fakes: fetcher, signature tool, backup engine, reboot (records
# a call), sync (no-op: the real one blocks on WSL's /mnt/c). ARCA_UPDATE_SH / ARCA_SELFTEST_SH select
# another copy of the scripts (a pre-change copy must fail the cases it is meant to catch).
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
UPD="${ARCA_UPDATE_SH:-$ROOT/device-files/arca-update}"
SELF="${ARCA_SELFTEST_SH:-$ROOT/device-files/arca-selftest}"
T=$(mktemp -d /tmp/arca-update-trial-test.XXXXXX); trap 'rm -rf "${T:?}"' EXIT
fail=0; pass=0
# The space check reads the free space of the work directory; a fixed number keeps these cases independent of the host's disk.
export ARCA_UPDATE_FREE_MB=100000
ok() { if [ "$1" = 0 ]; then echo "ok   $2"; pass=$((pass+1)); else echo "FAIL $2"; fail=$((fail+1)); fi; }
mkdir -p "$T/srv" "$T/bin"
cat > "$T/bin/fetch" <<EX
#!/bin/sh
[ -f "$T/srv/\${1##*/}" ] || { echo "arca_fetch: http status 404" >&2; exit 1; }
cp "$T/srv/\${1##*/}" "\$2"
EX
# shellcheck disable=SC2016  # the $4 belongs to the generated script, not to this one
printf '#!/bin/sh\ngrep -q SIGOK "$4"\n' > "$T/bin/sig"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/backup"
printf '#!/bin/sh\necho x >> "%s/rebooted"\n' "$T" > "$T/bin/reboot"
printf '#!/bin/sh\necho "$@" >> "%s/spawned"\n' "$T" > "$T/bin/spawn"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/sync"
chmod +x "$T/bin/"*
printf 'UPDATE_REPO=o/r\nUPDATE_ASSET_STEM=ludbox-update\nUPDATE_BOARD=rw20\n' > "$T/conf"
echo SIGOK > "$T/srv/ludbox-update-rw20.tar.gz.sig"; echo SIGOK > "$T/srv/ludbox-update-rw20.tar.gz.sig2"

# mkasset SELFTEST-BODY [EXTRA-TARGET]: rebuild the asset. It overwrites /opt/x/file, adds /opt/x/added,
# and (with EXTRA-TARGET) also installs that absolute path.
mkasset() {
    A="$T/a"; rm -rf "${A:?}"; mkdir -p "$A/root/opt/x" "$A/update"
    echo new > "$A/root/opt/x/file"; echo added > "$A/root/opt/x/added"; echo rw20 > "$A/update/BOARD"
    printf '%s\n' "$1" > "$A/update/selftest.sh"
    printf 'install\t0644\t/opt/x/file\t-\ninstall\t0644\t/opt/x/added\t-\n' > "$A/update/plan"
    if [ -n "$2" ]; then mkdir -p "$A/root${2%/*}"; echo bad > "$A/root$2"; printf 'install\t0644\t%s\t-\n' "$2" >> "$A/update/plan"; fi
    echo 'exit 0' > "$A/update/executor.sh"
    ( cd "$A" && { find root -type f; echo update/plan; echo update/executor.sh; echo update/BOARD; echo update/selftest.sh; } | xargs md5sum > update/MANIFEST.md5 \
      && tar -czf "$T/srv/ludbox-update-rw20.tar.gz" update root )
}
run() { PATH="$T/bin:$PATH" ARCA_UPDATE_CONF="$T/conf" ARCA_UPDATE_STATE_DIR="$T/st" ARCA_UPDATE_WORK="$T/w" ARCA_UPDATE_ROOT="$T/inst" \
  ARCA_UPDATE_FETCH="$T/bin/fetch" ARCA_UPDATE_SIGTOOL="$T/bin/sig" ARCA_UPDATE_PUBKEY=/dev/null ARCA_UPDATE_BACKUP="$T/bin/backup" \
  ARCA_UPDATE_REBOOT="$T/bin/reboot" ARCA_UPDATE_APPLIED="$T/applied" ARCA_UPDATE_TRIAL="$T/trial" ARCA_UPDATE_DEV="$T/dev" \
  ARCA_UPDATE_SPAWN="${SPAWN:-$T/bin/spawn}" sh "$UPD" "$@"; }
fresh() {   # a unit with an old /opt/x/file, no trial
    rm -rf "${T:?}/trial" "${T:?}/inst" "${T:?}/st" "${T:?}/w" "$T/rebooted" "$T/spawned" "$T/applied"
    mkdir -p "$T/inst/opt/x" "$T/dev"; echo oldsig > "$T/applied"
    printf 'old\nold1\nold2\n' > "$T/inst/opt/x/file"
}
tstate() { cat "$T/trial/state" 2>/dev/null; }
reboots() { wc -l < "$T/rebooted" 2>/dev/null || echo 0; }

# (a) apply
mkasset 'echo fine; exit 0'; fresh; printf 'old\nold1\nold2\n' > "$T/orig.file"
run run >"$T/out" 2>&1; ok $? "a: apply succeeds"
[ "$(cat "$T/inst/opt/x/file")" = new ] && [ -f "$T/inst/opt/x/added" ]; ok $? "a: the new files are in place"
cmp -s "$T/trial/shadow/opt/x/file" "$T/orig.file"; ok $? "a: the overwritten file is shadowed byte-identical"
grep -qx /opt/x/added "$T/trial/added.list" && ! grep -qx /opt/x/file "$T/trial/added.list" && grep -qx /opt/x/file "$T/trial/shadowed.list"; ok $? "a: added.list names only the new file, shadowed.list the old one"
[ "$(tstate)" = pending ] && [ "$(reboots)" -eq 1 ]; ok $? "a: state pending and one reboot"
run status | grep -qx 'trial=pending'; ok $? "a: status shows trial=pending"
[ "$(cat "$T/trial/had-input" 2>/dev/null)" = no ]; ok $? "a: had-input records that the unit had no input device before the update"
# (g) a second apply during the trial
run run >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 10 ] && [ "$(cat "$T/inst/opt/x/file")" = new ] && [ "$(tstate)" = pending ]; ok $? "g: a second apply during a trial exits 10 and changes nothing"
# (b) revert
run revert >/dev/null 2>&1; ok $? "b: revert succeeds"
cmp -s "$T/inst/opt/x/file" "$T/orig.file"; ok $? "b: the file is restored byte-identical"
[ ! -e "$T/inst/opt/x/added" ]; ok $? "b: the added file is removed"
[ "$(cat "$T/trial/revert-notice")" = "The update was reverted on request." ]; ok $? "b: the revert notice says it was on request"
[ "$(tstate)" = reverted ] && [ "$(reboots)" -eq 2 ] && [ "$(cat "$T/applied")" = oldsig ]; ok $? "b: state reverted, rebooted, the applied signature is the old one"
! run revert >/dev/null 2>&1; ok $? "b: revert with no trial is refused"
# (c) trial boot, passing self-test, keep
fresh; run run >/dev/null 2>&1
run boot >/dev/null 2>&1; ok $? "c: the first boot succeeds"
[ "$(cat "$T/trial/boots")" = 1 ] && [ "$(tstate)" = pending ] && grep -q trialtest "$T/spawned"; ok $? "c: the first boot is the trial boot and started the self-test"
! run keep >/dev/null 2>&1 && [ "$(tstate)" = pending ]; ok $? "c: keep before the self-test passed is refused"
run trialtest >/dev/null 2>&1; [ "$(tstate)" = trial-passed ] && grep -q 'fine' "$T/trial/message"; ok $? "c: a passing self-test sets trial-passed, with its reason"
run keep >/dev/null 2>&1; ok $? "c: keep succeeds"
[ "$(tstate)" = kept ] && [ ! -e "$T/trial/shadow" ]; ok $? "c: kept, and the shadow is deleted"
n=$(reboots); run boot >/dev/null 2>&1; [ "$(reboots)" -eq "$n" ] && [ "$(cat "$T/inst/opt/x/file")" = new ] && [ "$(tstate)" = kept ]; ok $? "c: a later boot after keep does NOT revert"
run run >/dev/null 2>&1; ok $? "c: a new update can be applied once the last one is kept"
# (d) second boot while pending / trial-passed
for st in pending trial-passed; do
    fresh; run run >/dev/null 2>&1; run boot >/dev/null 2>&1
    [ "$st" = pending ] || run trialtest >/dev/null 2>&1
    [ "$(tstate)" = "$st" ] || echo "   (setup: state is $(tstate), wanted $st)"
    run boot >/dev/null 2>&1
    [ "$(cat "$T/trial/revert-notice")" = "The update was reverted because it was not kept." ] && [ "$(tstate)" = reverted ] \
        && cmp -s "$T/inst/opt/x/file" "$T/orig.file" && [ ! -e "$T/inst/opt/x/added" ] && [ "$(reboots)" -eq 2 ]; ok $? "d: a second boot while $st reverts, with the not-kept notice, and reboots"
done
# an interrupted install is rolled back at the next boot
fresh; run run >/dev/null 2>&1; echo installing > "$T/trial/state"; run boot >/dev/null 2>&1
[ "$(tstate)" = reverted ] && cmp -s "$T/inst/opt/x/file" "$T/orig.file"; ok $? "d: an interrupted install (state installing) is rolled back at boot"
# (e) failing self-test
mkasset 'echo the launcher died; exit 1'; fresh; run run >/dev/null 2>&1; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1
grep -q 'self-test failed: the launcher died' "$T/trial/revert-notice" && [ "$(tstate)" = reverted ] && cmp -s "$T/inst/opt/x/file" "$T/orig.file" && [ "$(reboots)" -eq 2 ]; ok $? "e: a failing self-test reverts, names the reason and reboots"
# (f) a target under user data is refused
for bad in /home/root/data/x/f /home/root/log/f /home/root/data/retro/roms/f /home/root/data/retro/system/f /home/root/data/retro/cores/f /home/root/data/retro/systems/f.sys /opt/arca/retro/cores/../f /opt/arca/retro/system/f /opt/arca/retro/games/f; do
    mkasset 'exit 0' "$bad"; fresh
    run run >"$T/out" 2>&1; rc=$?
    [ "$rc" -eq 6 ] && [ "$(head -n 1 "$T/inst/opt/x/file")" = old ] && [ ! -e "$T/inst/opt/x/added" ] && [ ! -e "$T/inst$bad" ] && [ -z "$(tstate)" ] && [ ! -e "$T/rebooted" ]; ok $? "f: a target under ${bad%/*} is refused (exit 6), nothing installed, no trial state"
done
[ ! -e "$T/w/asset.sig" ]; ok $? "f: the refusal removed asset.sig"
# (f2) the retro cores and system definitions are shipped software under /opt/arca/retro: installed, and reverted like any file
for good in /opt/arca/retro/cores/a_libretro.so /opt/arca/retro/systems/a.sys; do
    mkasset 'exit 0' "$good"; fresh
    run run >"$T/out" 2>&1; rc=$?
    [ "$rc" -eq 0 ] && [ -e "$T/inst$good" ] && [ "$(tstate)" = pending ]; ok $? "f2: a target under ${good%/*} is installed (exit 0, trial pending)"
    run revert >/dev/null 2>&1; [ ! -e "$T/inst$good" ]; ok $? "f2: revert removes the added ${good##*/}"
done

# (h) the self-test with fakes
D="$T/sd"; export ARCA_SELFTEST_DURATION=1 ARCA_SELFTEST_INTERVAL=1 ARCA_SELFTEST_WAIT=1
mkdir -p "$D/dev/input" "$D/dev/snd"; : > "$D/dev/fb0"; : > "$D/dev/input/event0"; : > "$D/dev/snd/pcmC0D0p"
printf 'MemAvailable:  100000 kB\n' > "$D/mem"; : > "$D/dmesg.txt"
printf '#!/bin/sh\ncat "%s/dmesg.txt"\n' "$D" > "$D/dmesg"
printf '#!/bin/sh\necho 123\n' > "$D/pidof"
# shellcheck disable=SC2016  # the $(...) and $n belong to the generated script
printf '#!/bin/sh\nn=$(cat "%s/cnt" 2>/dev/null || echo 0); n=$((n+1)); echo $n > "%s/cnt"; echo $((1000+n))\n' "$D" "$D" > "$D/pidof-moving"
printf '#!/bin/sh\necho cpu 1 0 1 100 0 0 0 0\n' > "$D/stat"
chmod +x "$D/dmesg" "$D/pidof" "$D/pidof-moving" "$D/stat"
selftest() {   # selftest [VAR=value...]: runs the shipped self-test against the fakes
    env ARCA_SELFTEST_DEV="$D/dev" ARCA_SELFTEST_PIDOF="${PIDOF:-$D/pidof}" ARCA_SELFTEST_DMESG="$D/dmesg" ARCA_SELFTEST_MEMINFO="$D/mem" \
        ARCA_SELFTEST_STATCMD="$D/stat" "$@" timeout 60 sh "$SELF" > "$T/st.out" 2>&1
}
selftest; rc=$?; [ "$rc" -eq 0 ] && tail -n 1 "$T/st.out" | grep -q 'launcher stable'; ok $? "h: all good passes with a reason line"
rm -f "$D/cnt"; PIDOF="$D/pidof-moving" selftest; rc=$?; [ "$rc" -eq 1 ] && grep -q 'pid changed' "$T/st.out"; ok $? "h: a launcher pid change fails"
mv "$D/dev/fb0" "$D/fb0.away"; selftest; rc=$?; [ "$rc" -eq 1 ] && grep -q 'fb0' "$T/st.out"; ok $? "h: a missing /dev/fb0 fails"; mv "$D/fb0.away" "$D/dev/fb0"
echo '[ 12.3] Oops: kernel NULL pointer dereference' > "$D/dmesg.txt"; selftest; rc=$?; [ "$rc" -eq 1 ] && grep -q 'Oops' "$T/st.out"; ok $? "h: an Oops line in dmesg fails"; : > "$D/dmesg.txt"
printf 'MemAvailable:  1000 kB\n' > "$D/mem"; selftest; rc=$?; [ "$rc" -eq 1 ] && grep -q 'available' "$T/st.out"; ok $? "h: low MemAvailable fails"; printf 'MemAvailable:  100000 kB\n' > "$D/mem"
selftest; rc=$?; [ "$rc" -eq 0 ]; ok $? "h: control: the same fakes pass again once restored"
rm -rf "${D:?}/dev/snd"; selftest ARCA_SELFTEST_HADSOUND=yes; rc=$?; [ "$rc" -eq 1 ]; ok $? "h: a sound device that was there before and is gone fails"
selftest; rc=$?; [ "$rc" -eq 0 ] && grep -q warning "$T/st.out"; ok $? "h: no sound device on a unit that never had one is a warning"
rm -f "$D/dev/input/event0"; selftest ARCA_SELFTEST_HADINPUT=yes; rc=$?; [ "$rc" -eq 1 ] && grep -q 'input' "$T/st.out"; ok $? "h: an input device that was there before and is gone fails"
selftest; rc=$?; [ "$rc" -eq 0 ] && tail -n 1 "$T/st.out" | grep -q 'warning: no input device'; ok $? "h: no input device on a unit that never had one is a warning"
# (i) the trial deadline: a self-test that never finishes is ended through the watchdog, and the next boot reverts with its own notice
printf '#!/bin/sh\necho stopped >> "%s/wdstop"\n' "$T" > "$T/bin/wdstop"; chmod +x "$T/bin/wdstop"
guard() { ( export ARCA_UPDATE_GUARD_SECS="$1" ARCA_UPDATE_GUARD_GRACE=0 ARCA_UPDATE_WDSTOP="$T/bin/wdstop"; run trialguard ); }
fresh; rm -f "$T/wdstop"; run run >/dev/null 2>&1; run boot >/dev/null 2>&1; grep -q trialguard "$T/spawned"; ok $? "i: the trial boot also starts the deadline guard"
n=$(reboots); guard 0 >/dev/null 2>&1
[ -s "$T/trial/guard-fired" ] && [ -s "$T/wdstop" ] && [ "$(reboots)" -gt "$n" ] && [ "$(tstate)" = pending ]; ok $? "i: past the deadline with the self-test unfinished, the feeder is stopped, then a forced reboot; nothing restored yet"
run boot >/dev/null 2>&1
[ "$(tstate)" = reverted ] && grep -q 'did not finish in time' "$T/trial/revert-notice" && cmp -s "$T/inst/opt/x/file" "$T/orig.file" && [ ! -e "$T/trial/guard-fired" ]; ok $? "i: the next boot reverts with the did-not-finish notice"
fresh; rm -f "$T/wdstop"; run run >/dev/null 2>&1; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1; n=$(reboots); guard 0 >/dev/null 2>&1
[ ! -e "$T/wdstop" ] && [ ! -e "$T/trial/guard-fired" ] && [ "$(reboots)" -eq "$n" ] && [ "$(tstate)" = trial-passed ]; ok $? "i: a self-test that already passed leaves the guard nothing to do"
echo "  $pass passed, $fail failed"
if [ $fail -eq 0 ]; then echo "arca_update_trial_test: PASS"; else echo "arca_update_trial_test: $fail FAILED"; exit 1; fi
