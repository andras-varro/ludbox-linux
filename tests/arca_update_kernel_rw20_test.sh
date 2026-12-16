#!/bin/bash
# Host test for the rw20 kernel driver of device-files/arca-update (kdrv_rw20_*): the trial is a FILE NAME on p1 (uImage-new -> uImage-trial,
# U-Boot renames it to uImage-tried), keep moves system -> fallback and tried -> system, revert is idempotent and records bad-kernel.
# p1 is a directory (ARCA_UPDATE_BOOTDIR); /proc/cmdline and `uname -r` are fakes; the driver and model are forced. The fake U-Boot is the
# function uboot() below (it does what uboot/ does in the real boot script). ARCA_UPDATE_SH selects another copy of the script
# (a pre-change copy must fail these cases).
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
UPD="${ARCA_UPDATE_SH:-$ROOT/device-files/arca-update}"
T=$(mktemp -d /tmp/arca-update-kernel-rw20-test.XXXXXX); trap 'rm -rf "${T:?}"' EXIT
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
# shellcheck disable=SC2016  # the $4 belongs to the generated script
printf '#!/bin/sh\ngrep -q SIGOK "$4"\n' > "$T/bin/sig"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/backup"
printf '#!/bin/sh\necho x >> "%s/rebooted"\n' "$T" > "$T/bin/reboot"
printf '#!/bin/sh\necho "$@" >> "%s/spawned"\n' "$T" > "$T/bin/spawn"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/sync"
printf '#!/bin/sh\ncat "%s/uname"\n' "$T" > "$T/bin/uname"
chmod +x "$T/bin/"*
printf 'UPDATE_REPO=o/r\nUPDATE_ASSET_STEM=ludbox-update\nUPDATE_BOARD=rw20\n' > "$T/conf"
mksig() { echo "SIGOK $1" > "$T/srv/ludbox-update-rw20.tar.gz.sig"; echo "SIGOK $1" > "$T/srv/ludbox-update-rw20.tar.gz.sig2"; }
KDRV=rw20; KM=rw20
# the uImage magic is 27 05 19 56; printf octal escapes
img() { { printf '\047\005\031\126'; echo "kernel-$1"; } > "$2"; }
mkasset() {   # mkasset VERSION [BADMAGIC]: apps plus update/kernel-rw20/{KERNEL,uImage}
    A="$T/a"; rm -rf "${A:?}"; mkdir -p "$A/root/opt/x" "$A/update/kernel-rw20" "$A/root/lib/modules/7.3.4-$1"
    echo new > "$A/root/opt/x/file"; echo rw20 > "$A/update/BOARD"; echo 'exit 0' > "$A/update/selftest.sh"
    printf 'install\t0644\t/opt/x/file\t-\n' > "$A/update/plan"; echo 'exit 0' > "$A/update/executor.sh"
    echo "7.3.4-$1" > "$A/update/kernel-rw20/KERNEL"; img "$1" "$A/update/kernel-rw20/uImage"; echo mod > "$A/root/lib/modules/7.3.4-$1/modules.dep"
    [ -z "${2:-}" ] || echo notauimage > "$A/update/kernel-rw20/uImage"
    ( cd "$A" && { find root update/kernel-* -type f; echo update/plan; echo update/executor.sh; echo update/BOARD; echo update/selftest.sh; } \
        | xargs md5sum > update/MANIFEST.md5 && tar -czf "$T/srv/ludbox-update-rw20.tar.gz" update root )
}
run() { PATH="$T/bin:$PATH" ARCA_UPDATE_CONF="$T/conf" ARCA_UPDATE_STATE_DIR="$T/st" ARCA_UPDATE_WORK="$T/w" ARCA_UPDATE_ROOT="$T/inst" \
  ARCA_UPDATE_FETCH="$T/bin/fetch" ARCA_UPDATE_SIGTOOL="$T/bin/sig" ARCA_UPDATE_PUBKEY=/dev/null ARCA_UPDATE_BACKUP="$T/bin/backup" \
  ARCA_UPDATE_REBOOT="$T/bin/reboot" ARCA_UPDATE_APPLIED="$T/applied" ARCA_UPDATE_TRIAL="$T/trial" ARCA_UPDATE_DEV="$T/dev" \
  ARCA_UPDATE_SPAWN="$T/bin/spawn" ARCA_UPDATE_BOOTDIR="${BOOTDIR-$T/p1}" ARCA_UPDATE_CMDLINE="$T/cmdline" ARCA_UPDATE_UNAME="$T/bin/uname" \
  ARCA_UPDATE_KDRIVER="$KDRV" ARCA_UPDATE_KMODEL="$KM" sh "$UPD" "$@"; }
# fresh [UBOOT]: a unit on kernel 7.3.4-old, p1 with system and fallback (both the old kernel), booted by a U-Boot of version UBOOT (default 2; 0 = none)
fresh() {
    rm -rf "${T:?}/trial" "${T:?}/inst" "${T:?}/st" "${T:?}/w" "${T:?}/p1" "$T/rebooted" "$T/spawned" "$T/applied"
    mkdir -p "$T/inst/opt/x" "$T/dev" "$T/inst/lib/modules/7.3.4-old" "$T/p1"; echo oldsig > "$T/applied"
    echo old > "$T/inst/opt/x/file"; echo 7.3.4-old > "$T/uname"; echo mod-old > "$T/inst/lib/modules/7.3.4-old/modules.dep"
    img old "$T/p1/uImage-system"; img old "$T/p1/uImage-fallback"; echo MLO > "$T/p1/MLO"
    ucmd "${1:-2}" system
}
ucmd() { if [ "$1" = 0 ]; then echo "console=ttyS2 root=/dev/mmcblk0p3 arca_boot=$2" > "$T/cmdline"; else echo "console=ttyS2 arca_uboot=$1 arca_boot=$2" > "$T/cmdline"; fi; }
# uboot: the boot script's part: a present uImage-trial is renamed to uImage-tried and booted (cmdline arca_boot=trial, running the new release)
uboot() { if [ -f "$T/p1/uImage-trial" ]; then mv "$T/p1/uImage-trial" "$T/p1/uImage-tried"; ucmd 2 trial; echo "7.3.4-$1" > "$T/uname"; else ucmd 2 system; fi; }
tstate() { cat "$T/trial/state" 2>/dev/null; }
p1sum() { ( cd "$T/p1" && find . -type f | sort | xargs md5sum ) > "$T/$1"; }
same() { cmp -s "$1" "$2"; }
S="$T/p1/uImage-system"; F="$T/p1/uImage-fallback"; img arca9 "$T/newimg"; img old "$T/oldimg"

# (1) apply: staged, armed by name, nothing else on p1 touched
mkasset arca9; mksig a1; fresh; run run >"$T/out" 2>&1; ok $? "1: apply with an rw20 kernel part succeeds"
same "$T/p1/uImage-trial" "$T/newimg" && [ ! -e "$T/p1/uImage-new" ] && same "$S" "$T/oldimg" && same "$F" "$T/oldimg" && [ -e "$T/p1/MLO" ]; ok $? "1: uImage-trial holds the new kernel, uImage-new is gone, system and fallback are untouched"
[ "$(tstate)" = pending ] && [ "$(cat "$T/trial/kernel.driver")" = rw20 ] && [ "$(cat "$T/trial/kernel.slot")" = trial ] && [ -s "$T/trial/kernel.md5" ] && [ -f "$T/rebooted" ] && [ -f "$T/inst/lib/modules/7.3.4-arca9/modules.dep" ]; ok $? "1: pending, records name driver rw20 and slot trial, plain reboot, modules installed"
# (2) trial boot passes, keep commits
uboot arca9; run boot >/dev/null 2>&1; grep -q trialtest "$T/spawned"; ok $? "2: a boot with arca_boot=trial is the trial boot"
run trialtest >/dev/null 2>&1; run keep >"$T/out" 2>&1
same "$S" "$T/newimg" && same "$F" "$T/oldimg" && [ ! -e "$T/p1/uImage-tried" ] && [ ! -e "$T/p1/uImage-trial" ] && [ "$(tstate)" = kept ]; ok $? "2: keep: system = new kernel, fallback = the previous kernel, no leftovers"
[ ! -e "$T/inst/lib/modules/7.3.4-old" ] && [ -d "$T/inst/lib/modules/7.3.4-arca9" ]; ok $? "2: keep deleted the old modules, kept the new"
# (3) U-Boot did not start the trial (plain system boot, file still armed): boot hook reverts
mkasset arca9; mksig a3; fresh; run run >/dev/null 2>&1; ucmd 2 system; echo 7.3.4-old > "$T/uname"; run boot >/dev/null 2>&1
[ "$(tstate)" = reverted ] && [ ! -e "$T/p1/uImage-trial" ] && same "$S" "$T/oldimg" && [ "$(cat "$T/inst/opt/x/file")" = old ]; ok $? "3: a system boot with the trial armed reverts apps and kernel part, uImage-trial removed"
# (4) trial booted, never kept, then a plain reset: revert restores, records bad-kernel; the second revert is a no-op
mkasset arca9; mksig a4; fresh; run run >/dev/null 2>&1; uboot arca9; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1
ucmd 2 system; echo 7.3.4-old > "$T/uname"; run boot >/dev/null 2>&1
[ "$(tstate)" = reverted ] && same "$S" "$T/oldimg" && same "$F" "$T/oldimg" && [ ! -e "$T/p1/uImage-tried" ] && [ ! -e "$T/p1/uImage-trial" ]; ok $? "4: trial never kept, plain reset: revert leaves system and fallback as before, tried removed"
p1sum p4a; echo 7.3.4-old > "$T/uname"; run revert >/dev/null 2>&1; p1sum p4b; cmp -s "$T/p4a" "$T/p4b"; ok $? "4: a second revert changes nothing on p1"
# (5) revert after a crash mid-keep: system already new, fallback = old, tried gone -> old back
mkasset arca9; mksig a5; fresh; run run >/dev/null 2>&1; uboot arca9; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1
mv "$S" "$F"; mv "$T/p1/uImage-tried" "$S"   # keep ran both renames, state=kept never written
ucmd 2 system; run boot >/dev/null 2>&1
[ "$(tstate)" = reverted ] && same "$S" "$T/oldimg" && [ ! -e "$F.x" ]; ok $? "5: revert after both keep renames (system already new): the previous kernel is back as system"
# (5b) crash between the keep renames: no system, tried present, fallback = old
mkasset arca9; mksig a5b; fresh; run run >/dev/null 2>&1; uboot arca9; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1
mv "$S" "$F"; run revert >/dev/null 2>&1
same "$S" "$T/oldimg" && [ ! -e "$T/p1/uImage-tried" ]; ok $? "5b: revert after only the first keep rename: system is the old kernel again, tried removed"
# (5c) keep retried after the crash between its renames still commits (idempotent)
mkasset arca9; mksig a5c; fresh; run run >/dev/null 2>&1; uboot arca9; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1
mv "$S" "$F"; run keep >/dev/null 2>&1
same "$S" "$T/newimg" && same "$F" "$T/oldimg" && [ "$(tstate)" = kept ]; ok $? "5c: keep after the crash between the renames finishes the commit"
# (6) refusals: nothing written to p1, apps-only update continues
for c in "nouboot:0" "oldmarker:1"; do
    mkasset arca9; mksig "a6${c%%:*}"; fresh "${c##*:}"; p1sum p6a; run run >"$T/out" 2>&1; rc=$?
    p1sum p6b; grep -q 'no trial support' "$T/out" && cmp -s "$T/p6a" "$T/p6b" && [ ! -e "$T/trial/kernel.slot" ] && [ "$rc" -eq 0 ] && [ "$(cat "$T/inst/opt/x/file")" = new ]; ok $? "6: ${c%%:*}: arca_uboot < 2: the part is refused with a message, p1 untouched, apps update"
done
for k in kernel fallback; do
    mkasset arca9; mksig "a7$k"; fresh; printf '# c\n%s=uImage-x\nbootdelay=3\n' "$k" > "$T/p1/uEnv.txt"; p1sum p7a; run run >"$T/out" 2>&1
    p1sum p7b; grep -q 'uEnv.txt' "$T/out" && cmp -s "$T/p7a" "$T/p7b" && [ ! -e "$T/trial/kernel.slot" ]; ok $? "7: uEnv.txt with $k= is refused with a message naming uEnv.txt, p1 untouched"
done
mkasset arca9; mksig a7c; fresh; printf '# kernel=commented\nbootdelay=3\n' > "$T/p1/uEnv.txt"; run run >/dev/null 2>&1; [ -f "$T/p1/uImage-trial" ]; ok $? "7: control: a commented kernel= and other keys do not refuse"
mkasset arca9 bad; mksig a8; fresh; p1sum p8a; run run >"$T/out" 2>&1; p1sum p8b; cmp -s "$T/p8a" "$T/p8b" && [ ! -e "$T/trial/kernel.slot" ]; ok $? "8: a part whose uImage lacks the magic is refused, p1 untouched"
# (9) same: system already holds the part's uImage -> no kernel trial at all
mkasset arca9; mksig a9; fresh; cp "$T/newimg" "$S"; echo 7.3.4-arca9 > "$T/uname"; p1sum p9a; run run >/dev/null 2>&1; p1sum p9b
cmp -s "$T/p9a" "$T/p9b" && [ ! -e "$T/trial/kernel.slot" ] && [ "$(cat "$T/inst/opt/x/file")" = new ]; ok $? "9: same release and uImage already system: p1 untouched, apps still update"
# (10) field path: the rootfs carries the part, keep arms a kernel-only trial; a revert records bad-kernel and it is not armed again
K=7.3.4-arca9
fieldunit() {
    mkasset arca9; mksig f; fresh; echo "$K" > "$T/uname"; mkdir -p "$T/inst/usr/lib/arca" "$T/inst/lib/modules/$K"
    cp -a "$A/update/kernel-rw20" "$T/inst/usr/lib/arca/kernel-rw20"; echo mod > "$T/inst/lib/modules/$K/modules.dep"
    mkdir -p "$T/trial"; echo trial-passed > "$T/trial/state"; echo 1 > "$T/trial/boots"; echo 'exit 0' > "$T/trial/selftest.sh"; echo applied > "$T/trial/message"; : > "$T/trial/shadowed.list"; : > "$T/trial/added.list"
}
fieldunit; run keep >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 0 ] && same "$T/p1/uImage-trial" "$T/newimg" && [ "$(tstate)" = pending ] && [ -f "$T/rebooted" ]; ok $? "10: keep arms a kernel-only trial from the rootfs copy (uImage-trial, pending, reboot)"
uboot arca9; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1; run keep >/dev/null 2>&1
same "$S" "$T/newimg" && same "$F" "$T/oldimg" && [ "$(tstate)" = kept ] && [ ! -e "$T/p1/uImage-trial" ]; ok $? "10: the field trial passes, keep commits (system new, fallback old) and arms nothing more"
fieldunit; run keep >/dev/null 2>&1; run revert >/dev/null 2>&1
[ "$(tstate)" = reverted ] && [ -s "$T/trial/bad-kernel" ] && same "$S" "$T/oldimg" && [ ! -e "$T/p1/uImage-trial" ]; ok $? "10: reverting the kernel-only trial records bad-kernel and restores p1"
rm -f "$T/rebooted"; mkdir -p "$T/inst/lib/modules/$K"; echo mod > "$T/inst/lib/modules/$K/modules.dep"; echo 7.3.4-old > "$T/uname"
mkdir -p "$T/trial"; echo trial-passed > "$T/trial/state"; echo 1 > "$T/trial/boots"; echo 'exit 0' > "$T/trial/selftest.keep"; : > "$T/trial/shadowed.list"; : > "$T/trial/added.list"; echo trial-passed > "$T/trial/state"
run keep >/dev/null 2>&1
[ ! -e "$T/p1/uImage-trial" ] && [ ! -e "$T/rebooted" ]; ok $? "10: the bad-kernel fingerprint stops re-arming the same part"
# (11) p1 by mount, not by directory: a mount that fails once still stages the kernel; one that always fails is apps-only.
# The fake mount copies $T/p1 into the mount point, the fake umount copies it back; $T/mfail holds how many mounts fail first.
mkdir -p "$T/mbin"
# shellcheck disable=SC2016  # the $n, $4 and $1 belong to the generated scripts
printf '#!/bin/sh\nn=$(cat "%s/mfail"); if [ "$n" -gt 0 ]; then echo $((n-1)) > "%s/mfail"; exit 32; fi\ncp -a "%s/p1/." "$4"\n' "$T" "$T" "$T" > "$T/mbin/mount"
# shellcheck disable=SC2016
printf '#!/bin/sh\nrm -rf "%s/p1"; cp -a "$1" "%s/p1"; rm -rf "$1"/*\n' "$T" "$T" > "$T/mbin/umount"
printf '#!/bin/sh\nexit 0\n' > "$T/mbin/sleep"; chmod +x "$T/mbin/"*
mrun() { PATH="$T/mbin:$PATH" BOOTDIR='' run "$@"; }
mkasset arca9; mksig a11; fresh; echo 1 > "$T/mfail"; mrun run >"$T/out" 2>&1
same "$T/p1/uImage-trial" "$T/newimg" && [ "$(cat "$T/trial/kernel.driver" 2>/dev/null)" = rw20 ]; ok $? "11: one failed p1 mount is retried and the kernel part is still staged"
mkasset arca9; mksig a12; fresh; echo 99 > "$T/mfail"; mrun run >"$T/out" 2>&1
[ ! -e "$T/p1/uImage-trial" ] && grep -q 'cannot mount' "$T/out"; ok $? "11: a p1 that never mounts leaves p1 alone and says so"
# On a unit ROOT is empty by design (ARCA_UPDATE_ROOT unset), so "${ROOT:?}" aborts the script there, while every case above
# sets ARCA_UPDATE_ROOT and never sees it. Measured on a unit: revert died before recording the abandoned trial. Text check, since
# running the script with an empty ROOT here would write into this host's own tree.
! grep -n 'ROOT:?' "$UPD" >/dev/null; ok $? "no \${ROOT:?} in arca-update: ROOT is empty on a unit"
echo "  $pass passed, $fail failed"
if [ $fail -eq 0 ]; then echo "arca_update_kernel_rw20_test: PASS"; else echo "arca_update_kernel_rw20_test: $fail FAILED"; exit 1; fi
