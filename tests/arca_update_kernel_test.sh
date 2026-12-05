#!/bin/bash
# Host test for the kernel part of device-files/arca-update (Pi 3 driver: U-Boot slots on p1; Pi 4 driver: firmware tryboot) and the
# refusal of a reverted release. p1 is a directory (ARCA_UPDATE_BOOTDIR), /proc/cmdline and `uname -r` are
# fakes. ARCA_UPDATE_SH selects another copy of the script (a pre-change copy must fail these cases).
# The p1 invariant asserted after every step: at most two kernels (zImage, zImage-a, zImage-b) at any time.
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
UPD="${ARCA_UPDATE_SH:-$ROOT/device-files/arca-update}"
T=$(mktemp -d /tmp/arca-update-kernel-test.XXXXXX); trap 'rm -rf "${T:?}"' EXIT
fail=0; pass=0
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
printf '#!/bin/sh\necho x >> "%s/trybooted"\n' "$T" > "$T/bin/tryboot"
printf '#!/bin/sh\necho "$@" >> "%s/spawned"\n' "$T" > "$T/bin/spawn"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/sync"
printf '#!/bin/sh\ncat "%s/uname"\n' "$T" > "$T/bin/uname"
chmod +x "$T/bin/"*
printf 'UPDATE_REPO=o/r\nUPDATE_ASSET_STEM=ludbox-update\nUPDATE_BOARD=rpi4\n' > "$T/conf"
mksig() { echo "SIGOK $1" > "$T/srv/ludbox-update-rpi4.tar.gz.sig"; echo "SIGOK $1" > "$T/srv/ludbox-update-rpi4.tar.gz.sig2"; }

# mkasset KERNEL-RELEASE|- [SELFTEST-EXIT]: apps (/opt/x/file) plus, unless "-", a kernel part with modules
mkasset() {
    A="$T/a"; rm -rf "${A:?}"; mkdir -p "$A/root/opt/x" "$A/update"
    echo new > "$A/root/opt/x/file"; echo rpi4 > "$A/update/BOARD"
    printf 'exit %s\n' "${2:-0}" > "$A/update/selftest.sh"
    printf 'install\t0644\t/opt/x/file\t-\n' > "$A/update/plan"; echo 'exit 0' > "$A/update/executor.sh"
    if [ "$1" != - ]; then
        echo "$1" > "$A/update/KERNEL"; mkdir -p "$A/update/kernel/dtb" "$A/root/lib/modules/$1"
        echo "zimage-$1" > "$A/update/kernel/zImage"
        echo dtb3b > "$A/update/kernel/dtb/bcm2837-rpi-3-b.dtb"; echo dtb3bp > "$A/update/kernel/dtb/bcm2837-rpi-3-b-plus.dtb"
        if [ "${KA:-}" = 4 ]; then rm -f "$A"/update/kernel/dtb/*; echo dtb4 > "$A/update/kernel/dtb/bcm2711-rpi-400.dtb"; mkdir -p "$A/update/kernel/overlays"; echo ov > "$A/update/kernel/overlays/x.dtbo"; echo quiet > "$A/update/kernel/args"; fi
        echo "mod-$1" > "$A/root/lib/modules/$1/modules.dep"
    fi
    ( cd "$A" && { find root update/kernel -type f 2>/dev/null; echo update/plan; echo update/executor.sh; echo update/BOARD; echo update/selftest.sh; [ -f update/KERNEL ] && echo update/KERNEL; } \
        | xargs md5sum > update/MANIFEST.md5 && tar -czf "$T/srv/ludbox-update-rpi4.tar.gz" update root )
}
run() { PATH="$T/bin:$PATH" ARCA_UPDATE_CONF="$T/conf" ARCA_UPDATE_STATE_DIR="$T/st" ARCA_UPDATE_WORK="$T/w" ARCA_UPDATE_ROOT="$T/inst" \
  ARCA_UPDATE_FETCH="$T/bin/fetch" ARCA_UPDATE_SIGTOOL="$T/bin/sig" ARCA_UPDATE_PUBKEY=/dev/null ARCA_UPDATE_BACKUP="$T/bin/backup" \
  ARCA_UPDATE_REBOOT="$T/bin/reboot" ARCA_UPDATE_TRYBOOT="$T/bin/tryboot" ARCA_UPDATE_APPLIED="$T/applied" ARCA_UPDATE_TRIAL="$T/trial" ARCA_UPDATE_DEV="$T/dev" \
  ARCA_UPDATE_SPAWN="$T/bin/spawn" ARCA_UPDATE_BOOTDIR="$T/p1" ARCA_UPDATE_CMDLINE="$T/cmdline" ARCA_UPDATE_UNAME="$T/bin/uname" \
  ARCA_UPDATE_KDRIVER="${KDRV:-pi3}" sh "$UPD" "$@"; }
# fresh [slot|noslot]: unit on kernel 6.12.61 with old apps; p1 with the U-Boot chain and either plain zImage (noslot) or slot a
fresh() {
    rm -rf "${T:?}/trial" "${T:?}/inst" "${T:?}/st" "${T:?}/w" "${T:?}/p1" "$T/rebooted" "$T/trybooted" "$T/spawned" "$T/applied"
    mkdir -p "$T/inst/opt/x" "$T/dev" "$T/inst/lib/modules/6.12.61" "$T/p1"; echo oldsig > "$T/applied"
    echo old > "$T/inst/opt/x/file"; echo 6.12.61 > "$T/uname"; echo "console=tty1" > "$T/cmdline"; echo mod-old > "$T/inst/lib/modules/6.12.61/modules.dep"
    echo u-boot > "$T/p1/u-boot.bin"; echo scr > "$T/p1/boot.scr"; printf 'kernel=u-boot.bin\n' > "$T/p1/config.txt"
    echo dtb3b > "$T/p1/bcm2837-rpi-3-b.dtb"
    if [ "${1:-noslot}" = slot ]; then
        echo zimage-old > "$T/p1/zImage-a"; mkdir -p "$T/p1/dtb-a"; echo dtb3b > "$T/p1/dtb-a/bcm2837-rpi-3-b.dtb"; echo slot=a > "$T/p1/slot"
    else echo zimage-old > "$T/p1/zImage"; fi
}
tstate() { cat "$T/trial/state" 2>/dev/null; }
reboots() { wc -l < "$T/rebooted" 2>/dev/null || echo 0; }
nk() { n=0; for f in "$T/p1/zImage" "$T/p1/zImage-a" "$T/p1/zImage-b"; do [ -f "$f" ] && n=$((n+1)); done; echo $n; }
slotf() { cat "$T/p1/slot" 2>/dev/null; }
bootcand() { echo "console=tty1 u4slot=b u4wdt=ok" > "$T/cmdline"; echo 7.0.0-arca2 > "$T/uname"; }

# (a) first kernel update on a unit with plain zImage: migration + candidate
mkasset 7.0.0-arca2; mksig s1; fresh noslot
run run >"$T/out" 2>&1; ok $? "a: apply with a kernel part succeeds"
[ "$(slotf)" = slot=a ] && [ ! -e "$T/p1/zImage" ] && [ "$(cat "$T/p1/zImage-a")" = zimage-old ] && [ -f "$T/p1/dtb-a/bcm2837-rpi-3-b.dtb" ]; ok $? "a: migration made slot a from the running zImage and its DTB, plain zImage gone"
[ "$(cat "$T/p1/zImage-b")" = zimage-7.0.0-arca2 ] && [ -f "$T/p1/dtb-b/bcm2837-rpi-3-b-plus.dtb" ] && [ "$(cat "$T/p1/try")" = slot=b ] && [ ! -e "$T/p1/tried" ]; ok $? "a: candidate files in slot b and try=slot=b"
[ "$(nk)" -le 2 ]; ok $? "a: p1 holds at most two kernels after staging"
[ "$(tstate)" = pending ] && [ "$(reboots)" -eq 1 ] && [ -f "$T/inst/lib/modules/7.0.0-arca2/modules.dep" ]; ok $? "a: pending, one reboot, new modules installed"
# (b) trial boot on the candidate, self-test, keep
bootcand; run boot >/dev/null 2>&1
grep -q trialtest "$T/spawned"; ok $? "b: a boot on the candidate slot is the trial boot (self-test spawned)"
run trialtest >/dev/null 2>&1; run keep >/dev/null 2>&1; ok $? "b: keep succeeds"
[ "$(slotf)" = slot=b ] && [ ! -e "$T/p1/try" ] && [ ! -e "$T/p1/tried" ]; ok $? "b: keep committed slot b and removed try/tried"
[ ! -e "$T/p1/zImage-a" ] && [ ! -e "$T/p1/dtb-a" ] && [ -f "$T/p1/zImage-b" ] && [ "$(nk)" -le 2 ]; ok $? "b: keep deleted the old slot's kernel and DTBs"
[ ! -e "$T/inst/lib/modules/6.12.61" ] && [ -d "$T/inst/lib/modules/7.0.0-arca2" ]; ok $? "b: keep deleted the old modules tree, kept the new"
# (c) next update goes the other way round, then revert on request
mkasset 7.0.0-arca3; mksig s2; run run >"$T/out" 2>&1
[ "$(cat "$T/p1/try")" = slot=a ] && [ "$(cat "$T/p1/zImage-a")" = zimage-7.0.0-arca3 ] && [ "$(nk)" -le 2 ]; ok $? "c: the second update stages the other slot (a) and holds two kernels"
run revert >/dev/null 2>&1
[ ! -e "$T/p1/try" ] && [ "$(slotf)" = slot=b ] && [ ! -e "$T/p1/zImage-a" ] && [ ! -e "$T/p1/dtb-a" ] && [ ! -d "$T/inst/lib/modules/7.0.0-arca3" ] && [ "$(nk)" -le 2 ]; ok $? "c: revert deletes try, the candidate's files and modules, slot unchanged"
# (d) same release as the running one: p1 untouched
mkasset 7.0.0-arca2; mksig s3; fresh slot; echo 7.0.0-arca2 > "$T/uname"; ( cd "$T/p1" && find . -type f | sort | xargs md5sum ) > "$T/p1.before"
run run >/dev/null 2>&1; ( cd "$T/p1" && find . -type f | sort | xargs md5sum ) > "$T/p1.after"
cmp -s "$T/p1.before" "$T/p1.after" && [ "$(tstate)" = pending ] && [ "$(cat "$T/inst/opt/x/file")" = new ]; ok $? "d: a kernel release equal to the running one leaves p1 untouched, apps still update"
# (e) fallback: the bootloader booted the committed slot although try existed
mkasset 7.0.0-arca2; mksig s4; fresh slot; run run >/dev/null 2>&1; echo "console=tty1 u4slot=a" > "$T/cmdline"
run boot >/dev/null 2>&1
[ "$(tstate)" = reverted ] && grep -q 'new kernel did not start' "$T/trial/revert-notice" && [ "$(cat "$T/inst/opt/x/file")" = old ] && [ ! -e "$T/p1/try" ] && [ ! -e "$T/p1/zImage-b" ] && [ "$(slotf)" = slot=a ] && [ "$(reboots)" -eq 2 ]; ok $? "e: a fallback boot reverts the app part too, cleans the candidate and writes the notice"
# (f) trial boot on the candidate but the self-test fails: kernel and apps revert
mkasset 7.0.0-arca2 1; mksig s5; fresh slot; run run >/dev/null 2>&1; bootcand; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1
[ "$(tstate)" = reverted ] && [ ! -e "$T/p1/try" ] && [ ! -e "$T/p1/zImage-b" ] && [ "$(slotf)" = slot=a ] && [ "$(cat "$T/inst/opt/x/file")" = old ]; ok $? "f: a failing self-test on the candidate reverts apps and kernel"
# (g) plain reboot during the trial (boots=1 on the committed kernel)
mkasset 7.0.0-arca2; mksig s6; fresh slot; run run >/dev/null 2>&1; bootcand; run boot >/dev/null 2>&1
echo "console=tty1 u4slot=a" > "$T/cmdline"; echo 6.12.61 > "$T/uname"; run boot >/dev/null 2>&1
[ "$(tstate)" = reverted ] && [ ! -e "$T/p1/zImage-b" ] && [ "$(slotf)" = slot=a ] && [ "$(nk)" -le 2 ]; ok $? "g: a plain reboot before keep reverts kernel and apps"
# (h) crash inside keep: slot switched, state not yet kept -> next boot revert points the slot back at the old kernel
mkasset 7.0.0-arca2; mksig s7; fresh slot; run run >/dev/null 2>&1; bootcand; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1
printf 'slot=b\n' > "$T/p1/slot"; rm -f "$T/p1/try"; run boot >/dev/null 2>&1
[ "$(tstate)" = reverted ] && [ "$(slotf)" = slot=a ] && [ -f "$T/p1/zImage-a" ] && [ ! -e "$T/p1/zImage-b" ]; ok $? "h: a crash after the slot switch but before state=kept is undone, old kernel kept"
# (i) a crash before try is written: nothing can boot the candidate
mkasset 7.0.0-arca2; mksig s8; fresh slot; run run >/dev/null 2>&1; rm -f "$T/p1/try"; echo "console=tty1 u4slot=a" > "$T/cmdline"; run boot >/dev/null 2>&1
[ "$(tstate)" = reverted ] && [ "$(slotf)" = slot=a ] && [ ! -e "$T/p1/zImage-b" ]; ok $? "i: staged files without try are cleaned by the next boot's revert"
# (j) drivers that refuse: apps-only update continues, p1 untouched, no kernel records
d=rw20
mkasset 7.0.0-arca2; mksig s9; fresh slot; ( cd "$T/p1" && find . -type f | sort | xargs md5sum ) > "$T/p1.before"
KDRV=$d run run >"$T/out" 2>&1; rc=$?
( cd "$T/p1" && find . -type f | sort | xargs md5sum ) > "$T/p1.after"
[ "$rc" -eq 0 ] && cmp -s "$T/p1.before" "$T/p1.after" && [ "$(cat "$T/inst/opt/x/file")" = new ] && [ ! -e "$T/trial/kernel.slot" ] && [ ! -d "$T/inst/lib/modules/7.0.0-arca2" ] && grep -q 'kernel part skipped' "$T/out"; ok $? "j: driver $d refuses the kernel part, the apps-only update continues"
# (k) no U-Boot on p1: refuse the kernel part (never delete the plain zImage under a firmware boot)
mkasset 7.0.0-arca2; mksig s10; fresh noslot; rm -f "$T/p1/u-boot.bin"; run run >"$T/out" 2>&1
[ -f "$T/p1/zImage" ] && [ ! -e "$T/p1/slot" ] && [ "$(cat "$T/inst/opt/x/file")" = new ] && [ ! -e "$T/trial/kernel.slot" ]; ok $? "k: without a U-Boot chain on p1 the kernel part is skipped and zImage stays"
# (l) a reverted release is refused unless forced
mkasset - ; mksig r1; fresh slot; run run >/dev/null 2>&1; run revert >/dev/null 2>&1
run run >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 11 ] && [ "$(cat "$T/inst/opt/x/file")" = old ]; ok $? "l: the same asset after a revert is refused (exit 11), nothing installed"
run check 2>/dev/null | grep -qx 'available=no'; ok $? "l: check says available=no for a reverted release"
run run --force >/dev/null 2>&1; [ "$(cat "$T/inst/opt/x/file")" = new ]; ok $? "l: --force installs it anyway"
mkasset - ; mksig r2; run revert >/dev/null 2>&1; run run >/dev/null 2>&1; [ "$(cat "$T/inst/opt/x/file")" = new ]; ok $? "l: control: a different asset signature is not refused"
# (m) an apps-only update does not touch p1 or create kernel records
mkasset -; mksig r3; fresh slot; ( cd "$T/p1" && find . -type f | sort | xargs md5sum ) > "$T/p1.before"; run run >/dev/null 2>&1; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1; run keep >/dev/null 2>&1
( cd "$T/p1" && find . -type f | sort | xargs md5sum ) > "$T/p1.after"; cmp -s "$T/p1.before" "$T/p1.after" && [ "$(tstate)" = kept ]; ok $? "m: an asset with no kernel part leaves p1 untouched"
# ---- Pi 4 driver: firmware tryboot (os_prefix slot directories, tryboot.txt read instead of config.txt) ----
# fresh4 [root|slot]: Pi 4 p1 with the firmware chain, kernel files at the root (root) or committed slot a (slot)
fresh4() {
    fresh slot; rm -rf "${T:?}/p1"; mkdir -p "$T/p1"; echo fw > "$T/p1/start4.elf"
    printf 'arm_64bit=0\nkernel=zImage\n[all]\ndtparam=audio=on\n' > "$T/p1/config.txt0"
    echo "console=tty1" > "$T/p1/cmdline.txt"; echo zimage-old > "$T/p1/zImage"; echo dtb4 > "$T/p1/bcm2711-rpi-400.dtb"
    if [ "${1:-root}" = slot ]; then
        mkdir -p "$T/p1/slot-a"; echo zimage-old > "$T/p1/slot-a/zImage"; echo "console=tty1 u4slot=a" > "$T/p1/slot-a/cmdline.txt"
        { echo os_prefix=slot-a/; cat "$T/p1/config.txt0"; } > "$T/p1/config.txt"
    else cp "$T/p1/config.txt0" "$T/p1/config.txt"; fi
}
cfgnop() { grep -v '^os_prefix=' "$T/p1/config.txt"; }
boot4() { echo "console=tty1 u4slot=$1" > "$T/cmdline"; echo 7.0.0-arca2 > "$T/uname"; }
KDRV=rpi4
# (n) first kernel update from the root layout: slot a staged, tryboot.txt last, config.txt and the root kernel untouched
KA=4 mkasset 7.0.0-arca2; mksig n1; fresh4 root; md5sum "$T/p1/config.txt" "$T/p1/zImage" > "$T/n.before"
run run >"$T/out" 2>&1; ok $? "n: apply with a kernel part succeeds on the rpi4 driver"
md5sum "$T/p1/config.txt" "$T/p1/zImage" | cmp -s - "$T/n.before"; ok $? "n: config.txt and the root zImage are untouched by staging"
[ "$(cat "$T/p1/slot-a/zImage")" = zimage-7.0.0-arca2 ] && [ -f "$T/p1/slot-a/bcm2711-rpi-400.dtb" ] && [ -f "$T/p1/slot-a/overlays/x.dtbo" ] && [ "$(cat "$T/p1/slot-a/cmdline.txt")" = "console=tty1 quiet u4slot=a" ]; ok $? "n: slot-a holds zImage, DTB, overlays and a cmdline.txt with the asset's args and u4slot=a"
[ "$(head -n 1 "$T/p1/tryboot.txt")" = os_prefix=slot-a/ ] && [ "$(sed -n '2,$p' "$T/p1/tryboot.txt")" = "$(cat "$T/p1/config.txt")" ]; ok $? "n: tryboot.txt is config.txt plus os_prefix=slot-a/ as its first line"
[ "$(tstate)" = pending ] && [ "$(wc -l < "$T/trybooted")" -eq 1 ] && [ ! -e "$T/rebooted" ] && [ -f "$T/inst/lib/modules/7.0.0-arca2/modules.dep" ]; ok $? "n: pending, the trial reboot went through arca_tryboot (not the plain reboot)"
# (n2) the trial boot passes, keep commits: os_prefix first line of config.txt, tryboot.txt gone
boot4 a; run boot >/dev/null 2>&1; grep -q trialtest "$T/spawned"; ok $? "n2: a boot on slot a is the trial boot"
run trialtest >/dev/null 2>&1; run keep >/dev/null 2>&1
[ "$(head -n 1 "$T/p1/config.txt")" = os_prefix=slot-a/ ] && [ "$(sed -n '2,$p' "$T/p1/config.txt")" = "$(cat "$T/p1/config.txt0")" ] && [ ! -e "$T/p1/tryboot.txt" ] && [ -f "$T/p1/zImage" ] && [ "$(tstate)" = kept ]; ok $? "n2: keep put os_prefix=slot-a/ first in config.txt (rest unchanged), removed tryboot.txt, kept the root kernel"
# (n3) the next update goes to slot b, its cmdline derived from slot a's, then revert on request
KA=4 mkasset 7.0.0-arca3; mksig n2; echo 7.0.0-arca2 > "$T/uname"; run run >"$T/out" 2>&1
[ "$(head -n 1 "$T/p1/tryboot.txt")" = os_prefix=slot-b/ ] && [ "$(cat "$T/p1/slot-b/cmdline.txt")" = "console=tty1 quiet u4slot=b" ] && [ "$(head -n 1 "$T/p1/config.txt")" = os_prefix=slot-a/ ]; ok $? "n3: the second update stages slot b (one u4slot) and arms tryboot.txt, config.txt still names a"
run revert >/dev/null 2>&1
[ ! -e "$T/p1/tryboot.txt" ] && [ ! -e "$T/p1/slot-b" ] && [ -d "$T/p1/slot-a" ] && [ "$(head -n 1 "$T/p1/config.txt")" = os_prefix=slot-a/ ] && [ ! -d "$T/inst/lib/modules/7.0.0-arca3" ]; ok $? "n3: revert removes tryboot.txt, slot b and its modules; the committed slot is unchanged"
# (n4) the firmware booted the committed kernel although tryboot.txt existed: revert, config.txt untouched
KA=4 mkasset 7.0.0-arca2; mksig n3; fresh4 root; run run >/dev/null 2>&1; echo "console=tty1" > "$T/cmdline"; echo 6.12.61 > "$T/uname"; run boot >/dev/null 2>&1
[ "$(tstate)" = reverted ] && [ ! -e "$T/p1/tryboot.txt" ] && [ ! -e "$T/p1/slot-a" ] && cmp -s "$T/p1/config.txt" "$T/p1/config.txt0" && [ "$(cat "$T/inst/opt/x/file")" = old ]; ok $? "n4: a fallback boot reverts apps and kernel part, config.txt is as it was"
# (n5) crash inside keep: config.txt switched, state not kept -> the next boot points it back at the root kernel
KA=4 mkasset 7.0.0-arca2; mksig n4; fresh4 root; run run >/dev/null 2>&1; boot4 a; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1
{ echo os_prefix=slot-a/; cat "$T/p1/config.txt0"; } > "$T/p1/config.txt"; rm -f "$T/p1/tryboot.txt"; echo 6.12.61 > "$T/uname"; echo "console=tty1" > "$T/cmdline"; run boot >/dev/null 2>&1
[ "$(tstate)" = reverted ] && cmp -s "$T/p1/config.txt" "$T/p1/config.txt0" && [ ! -e "$T/p1/slot-a" ] && [ -f "$T/p1/zImage" ]; ok $? "n5: a crash between the commit and state=kept is undone, the root kernel is the committed one again"
# (n6) a failing self-test on the candidate reverts everything
KA=4 mkasset 7.0.0-arca2 1; mksig n5; fresh4 slot; run run >/dev/null 2>&1; boot4 b; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1
[ "$(tstate)" = reverted ] && [ ! -e "$T/p1/tryboot.txt" ] && [ ! -e "$T/p1/slot-b" ] && [ "$(head -n 1 "$T/p1/config.txt")" = os_prefix=slot-a/ ]; ok $? "n6: a failing self-test reverts apps, tryboot.txt and the candidate slot"
# (n7) refusals: a Pi 3 kernel part (no bcm2711 DTB) and a p1 without the firmware chain leave p1 alone and the apps update
for case in pi3part nofw; do
    if [ $case = pi3part ]; then mkasset 7.0.0-arca2; else KA=4 mkasset 7.0.0-arca2; fi
    mksig n6$case; fresh4 root; [ $case = nofw ] && rm -f "$T/p1/start4.elf"
    ( cd "$T/p1" && find . -type f | sort | xargs md5sum ) > "$T/p1.before"; run run >"$T/out" 2>&1; rc=$?
    ( cd "$T/p1" && find . -type f | sort | xargs md5sum ) > "$T/p1.after"
    [ "$rc" -eq 0 ] && cmp -s "$T/p1.before" "$T/p1.after" && [ "$(cat "$T/inst/opt/x/file")" = new ] && [ ! -e "$T/trial/kernel.slot" ] && grep -q 'kernel part skipped' "$T/out" && [ ! -e "$T/trybooted" ]; ok $? "n7: $case: the kernel part is refused, the apps-only update continues, p1 untouched, plain reboot"
done
KDRV=pi3
echo "  $pass passed, $fail failed"
if [ $fail -eq 0 ]; then echo "arca_update_kernel_test: PASS"; else echo "arca_update_kernel_test: $fail FAILED"; exit 1; fi
