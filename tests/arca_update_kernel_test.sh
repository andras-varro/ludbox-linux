#!/bin/bash
# Host test for the kernel part of device-files/arca-update: one driver (firmware tryboot) for the Pi 3 and the Pi 4, one part per
# model (update/kernel-rpi3/, update/kernel-rpi4/), the refusals, and the refusal of a reverted release. p1 is a directory
# (ARCA_UPDATE_BOOTDIR), /proc/cmdline and `uname -r` are fakes, the model and driver are forced by the test hooks.
# ARCA_UPDATE_SH selects another copy of the script (a pre-change copy must fail these cases).
# Asserted after each lifecycle: no U-Boot slot file (slot, try, tried, zImage-*, u-boot.bin, boot.scr) is ever written to p1.
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
UPD="${ARCA_UPDATE_SH:-$ROOT/device-files/arca-update}"
T=$(mktemp -d /tmp/arca-update-kernel-test.XXXXXX); trap 'rm -rf "${T:?}"' EXIT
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
printf '#!/bin/sh\necho x >> "%s/trybooted"\n' "$T" > "$T/bin/tryboot"
printf '#!/bin/sh\necho "$@" >> "%s/spawned"\n' "$T" > "$T/bin/spawn"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/sync"
printf '#!/bin/sh\ncat "%s/uname"\n' "$T" > "$T/bin/uname"
chmod +x "$T/bin/"*
printf 'UPDATE_REPO=o/r\nUPDATE_ASSET_STEM=ludbox-update\nUPDATE_BOARD=rpi4\n' > "$T/conf"
mksig() { echo "SIGOK $1" > "$T/srv/ludbox-update-rpi4.tar.gz.sig"; echo "SIGOK $1" > "$T/srv/ludbox-update-rpi4.tar.gz.sig2"; }

KM=rpi4; KDRV=rpi
rel() { if [ "${2:-$KM}" = rpi3 ]; then echo "7.0.0-$1-v7"; else echo "7.0.0-$1-v7l"; fi; }   # rel VERSION [MODEL]
kname() { if [ "$KM" = rpi3 ]; then echo kernel7.img; else echo kernel7l.img; fi; }
cname() { if [ "$KM" = rpi3 ]; then echo cmdline-pi3.txt; else echo cmdline.txt; fi; }
mkpart() {   # mkpart MODEL RELEASE: update/kernel-<model>/ and the modules tree of the release
    d="$A/update/kernel-$1"; mkdir -p "$d/dtb" "$A/root/lib/modules/$2"; echo "$2" > "$d/KERNEL"; echo "zimage-$2" > "$d/zImage"
    mkdir -p "$d/overlays"; echo map > "$d/overlays/overlay_map.dtb"   # the real part has it in overlays/, never in dtb/
    if [ "$1" = rpi3 ]; then echo d3b > "$d/dtb/bcm2710-rpi-3-b.dtb"; echo d3ap > "$d/dtb/bcm2837-rpi-3-a-plus.dtb"
    else echo d400 > "$d/dtb/bcm2711-rpi-400.dtb"; mkdir -p "$d/overlays"; echo ov > "$d/overlays/x.dtbo"; echo quiet > "$d/args"; fi
    echo "mod-$2" > "$A/root/lib/modules/$2/modules.dep"
    if [ -n "${BODY:-}" ]; then printf 'arm_64bit=0\nos_prefix=slot-b/\n[pi3]\nkernel=kernel7.img\n[pi4]\nkernel=kernel7l.img\ndtoverlay=vc4-kms-v3d\n[all]\ndtparam=audio=on\n' > "$d/config.txt"; fi
}
# mkasset VERSION|- [SELFTEST-EXIT]: apps plus, unless "-", a kernel part per model (ONLY=rpi3|rpi4 keeps one; BODY=1 adds the image config.txt; WRONGDTB=1 puts the
# Pi 3 DTBs into the rpi4 part)
mkasset() {
    A="$T/a"; rm -rf "${A:?}"; mkdir -p "$A/root/opt/x" "$A/update"
    echo new > "$A/root/opt/x/file"; echo rpi4 > "$A/update/BOARD"
    printf 'exit %s\n' "${2:-0}" > "$A/update/selftest.sh"
    printf 'install\t0644\t/opt/x/file\t-\n' > "$A/update/plan"; echo 'exit 0' > "$A/update/executor.sh"
    if [ -n "${STAGED:-}" ]; then mkdir -p "$A/root/usr/sbin"; cp "$STAGED" "$A/root/usr/sbin/arca-update"; fi
    if [ "$1" != - ]; then
        for m in rpi3 rpi4; do if [ -z "${ONLY:-}" ] || [ "$ONLY" = "$m" ]; then mkpart "$m" "$(rel "$1" "$m")"; fi; done
        if [ -n "${WRONGDTB:-}" ]; then rm -f "$A"/update/kernel-rpi4/dtb/*; echo d3b > "$A/update/kernel-rpi4/dtb/bcm2710-rpi-3-b.dtb"; fi
    fi
    ( cd "$A" && { find root update/kernel-* -type f 2>/dev/null; echo update/plan; echo update/executor.sh; echo update/BOARD; echo update/selftest.sh; } \
        | xargs md5sum > update/MANIFEST.md5 && tar -czf "$T/srv/ludbox-update-rpi4.tar.gz" update root )
}
run() { PATH="$T/bin:$PATH" ARCA_UPDATE_CONF="$T/conf" ARCA_UPDATE_STATE_DIR="$T/st" ARCA_UPDATE_WORK="$T/w" ARCA_UPDATE_ROOT="$T/inst" \
  ARCA_UPDATE_FETCH="$T/bin/fetch" ARCA_UPDATE_SIGTOOL="$T/bin/sig" ARCA_UPDATE_PUBKEY=/dev/null ARCA_UPDATE_BACKUP="$T/bin/backup" \
  ARCA_UPDATE_REBOOT="$T/bin/reboot" ARCA_UPDATE_TRYBOOT="$T/bin/tryboot" ARCA_UPDATE_APPLIED="$T/applied" ARCA_UPDATE_TRIAL="$T/trial" ARCA_UPDATE_DEV="$T/dev" \
  ARCA_UPDATE_SPAWN="$T/bin/spawn" ARCA_UPDATE_BOOTDIR="${BDIR-$T/p1}" ARCA_UPDATE_CMDLINE="$T/cmdline" ARCA_UPDATE_UNAME="$T/bin/uname" \
  ARCA_UPDATE_KDRIVER="$KDRV" ARCA_UPDATE_KMODEL="$KM" sh "$UPD" "$@"; }
# fresh [root|slot]: a unit of model $KM on kernel 6.12.61 with old apps; p1 with that model's firmware chain, the kernel at the root or in slot a
fresh() {
    rm -rf "${T:?}/trial" "${T:?}/inst" "${T:?}/st" "${T:?}/w" "${T:?}/p1" "$T/rebooted" "$T/trybooted" "$T/spawned" "$T/applied"
    mkdir -p "$T/inst/opt/x" "$T/dev" "$T/inst/lib/modules/6.12.61" "$T/p1"; echo oldsig > "$T/applied"
    echo old > "$T/inst/opt/x/file"; echo 6.12.61 > "$T/uname"; echo mod-old > "$T/inst/lib/modules/6.12.61/modules.dep"
    if [ $KM = rpi3 ]; then echo fw > "$T/p1/start.elf"; echo fw > "$T/p1/bootcode.bin"; echo d3b > "$T/p1/bcm2710-rpi-3-b.dtb"
    else echo fw > "$T/p1/start4.elf"; echo d400 > "$T/p1/bcm2711-rpi-400.dtb"; fi
    printf 'arm_64bit=0\n[pi3]\nkernel=kernel7.img\n[pi4]\nkernel=kernel7l.img\n[all]\ndtparam=audio=on\n' > "$T/p1/config.txt0"
    echo "console=tty1" > "$T/p1/cmdline.txt"; echo "console=tty1 quiet loglevel=3" > "$T/p1/cmdline-pi3.txt"; echo zimage-old > "$T/p1/$(kname)"; echo "console=tty1" > "$T/cmdline"
    if [ "${1:-root}" = slot ]; then
        mkdir -p "$T/p1/slot-a"; echo zimage-old > "$T/p1/slot-a/$(kname)"; echo "console=tty1 u4slot=a" > "$T/p1/slot-a/$(cname)"
        { echo os_prefix=slot-a/; cat "$T/p1/config.txt0"; } > "$T/p1/config.txt"; echo "console=tty1 u4slot=a" > "$T/cmdline"
    else cp "$T/p1/config.txt0" "$T/p1/config.txt"; fi
}
tstate() { cat "$T/trial/state" 2>/dev/null; }
boot() { echo "console=tty1 u4slot=$1" > "$T/cmdline"; rel arca2 > "$T/uname"; }   # this boot runs slot $1 on the new kernel
p1sum() { ( cd "$T/p1" && find . -type f | sort | xargs md5sum ) > "$T/$1"; }
nouboot() { for f in slot try tried zImage zImage-a zImage-b dtb-a dtb-b u-boot.bin boot.scr; do [ -e "$T/p1/$f" ] && return 1; done; return 0; }
# untouched LABEL: the run left p1 as it was, the apps updated, no kernel part, a plain reboot
untouched() { p1sum p1.after; [ "$rc" -eq 0 ] && cmp -s "$T/p1.before" "$T/p1.after" && [ "$(cat "$T/inst/opt/x/file")" = new ] && [ ! -e "$T/trial/kernel.slot" ] && [ ! -e "$T/trybooted" ]; ok $? "$1"; }

# mksame: make the committed slot a (fresh slot) hold exactly the files the staged part $A/update/kernel-$KM would write
mksame() {
    pd="$A/update/kernel-$KM"; d="$T/p1/slot-a"; rm -rf "$d"; mkdir -p "$d"
    cp "$pd/zImage" "$d/$(kname)"; cp "$pd"/dtb/*.dtb "$d/"; if [ -d "$pd/overlays" ]; then cp -r "$pd/overlays" "$d/overlays"; fi
    if [ -s "$pd/config.txt" ]; then cp "$pd/config.txt" "$d/config.body"; fi
    if [ -f "$pd/args" ]; then echo "console=tty1 quiet u4slot=a" > "$d/$(cname)"; else echo "console=tty1 u4slot=a" > "$d/$(cname)"; fi
}
# applied: the run staged a candidate slot, armed tryboot.txt and wrote the kernel records
applied() { [ -f "$T/trial/kernel.slot" ] && [ -e "$T/p1/tryboot.txt" ] && [ -d "$T/p1/slot-$(cat "$T/trial/kernel.slot")" ] && [ -e "$T/trybooted" ]; }

for KM in rpi3 rpi4; do
  K=$(rel arca2); K3=$(rel arca3); L="$KM"; if [ $KM = rpi3 ]; then OM=rpi4; else OM=rpi3; fi
  # (n) first kernel update from the root layout: slot a staged, tryboot.txt last, config.txt and the root kernel untouched
  mkasset arca2; mksig n1$KM; fresh root; md5sum "$T/p1/config.txt" "$T/p1/$(kname)" > "$T/n.before"
  run run >"$T/out" 2>&1; ok $? "$L n: apply with a kernel part succeeds on the rpi driver"
  md5sum "$T/p1/config.txt" "$T/p1/$(kname)" | cmp -s - "$T/n.before"; ok $? "$L n: config.txt and the root kernel are untouched by staging"
  # shellcheck disable=SC2016  # single quotes on purpose: eval expands them below
  if [ $KM = rpi3 ]; then extra='[ -f "$T/p1/slot-a/overlays/overlay_map.dtb" ] && [ ! -e "$T/p1/slot-a/overlays/x.dtbo" ] && [ "$(cat "$T/p1/slot-a/cmdline-pi3.txt")" = "console=tty1 quiet loglevel=3 u4slot=a" ] && [ ! -e "$T/p1/slot-a/cmdline.txt" ] && [ -f "$T/p1/slot-a/bcm2837-rpi-3-a-plus.dtb" ]'
  else extra='[ -f "$T/p1/slot-a/overlays/x.dtbo" ] && [ "$(cat "$T/p1/slot-a/cmdline.txt")" = "console=tty1 quiet u4slot=a" ] && [ ! -e "$T/p1/slot-a/cmdline-pi3.txt" ] && [ -f "$T/p1/slot-a/bcm2711-rpi-400.dtb" ]'; fi
  [ "$(cat "$T/p1/slot-a/$(kname)")" = "zimage-$K" ] && [ ! -e "$T/p1/slot-a/zImage" ] && eval "$extra"; ok $? "$L n: slot-a holds the model's kernel as $(kname), its DTBs and a cmdline.txt with u4slot=a"
  [ "$(head -n 1 "$T/p1/tryboot.txt")" = os_prefix=slot-a/ ] && [ "$(sed -n '2,$p' "$T/p1/tryboot.txt")" = "$(cat "$T/p1/config.txt")" ]; ok $? "$L n: tryboot.txt is config.txt plus os_prefix=slot-a/ as its first line"
  [ "$(tstate)" = pending ] && [ "$(wc -l < "$T/trybooted")" -eq 1 ] && [ ! -e "$T/rebooted" ]; ok $? "$L n: pending, the trial reboot went through arca_tryboot"
  [ "$(cat "$T/trial/kernel.model")" = "$KM" ] && [ "$(cat "$T/trial/kernel.driver")" = rpi ]; ok $? "$L n: the records name the model and the rpi driver"
  [ -f "$T/inst/lib/modules/$K/modules.dep" ] && [ ! -e "$T/inst/lib/modules/$(rel arca2 $OM)" ]; ok $? "$L n: the model's modules are installed, the other model's are not"
  # (n2) the trial boot passes, keep commits
  boot a; run boot >/dev/null 2>&1; grep -q trialtest "$T/spawned"; ok $? "$L n2: a boot on slot a is the trial boot"
  run trialtest >/dev/null 2>&1; run keep >/dev/null 2>&1
  [ "$(head -n 1 "$T/p1/config.txt")" = os_prefix=slot-a/ ] && [ "$(sed -n '2,$p' "$T/p1/config.txt")" = "$(cat "$T/p1/config.txt0")" ] && [ ! -e "$T/p1/tryboot.txt" ] && [ -f "$T/p1/$(kname)" ] && [ "$(tstate)" = kept ]; ok $? "$L n2: keep put os_prefix=slot-a/ first in config.txt, removed tryboot.txt, kept the root kernel"
  [ ! -e "$T/inst/lib/modules/6.12.61" ] && [ -d "$T/inst/lib/modules/$K" ]; ok $? "$L n2: keep deleted the old modules tree, kept the new"
  # (n3) the next update goes to slot b, then revert on request
  mkasset arca3; mksig n2$KM; echo "$K" > "$T/uname"; run run >"$T/out" 2>&1
  [ "$(head -n 1 "$T/p1/tryboot.txt")" = os_prefix=slot-b/ ] && [ "$(grep -o "u4slot=" "$T/p1/slot-b/$(cname)" | wc -l)" -eq 1 ] && [ -f "$T/p1/slot-b/$(kname)" ] && [ "$(head -n 1 "$T/p1/config.txt")" = os_prefix=slot-a/ ]; ok $? "$L n3: the second update stages slot b (one u4slot) and arms tryboot.txt, config.txt still names a"
  run revert >/dev/null 2>&1
  [ ! -e "$T/p1/tryboot.txt" ] && [ ! -e "$T/p1/slot-b" ] && [ -d "$T/p1/slot-a" ] && [ "$(head -n 1 "$T/p1/config.txt")" = os_prefix=slot-a/ ] && [ ! -d "$T/inst/lib/modules/$K3" ]; ok $? "$L n3: revert removes tryboot.txt, slot b and its modules; the committed slot is unchanged"
  nouboot; ok $? "$L n3: no U-Boot slot file on p1 after a full lifecycle"
  # (n4) the firmware booted the committed kernel although tryboot.txt existed
  mkasset arca2; mksig n3$KM; fresh root; run run >/dev/null 2>&1; echo "console=tty1" > "$T/cmdline"; echo 6.12.61 > "$T/uname"; run boot >/dev/null 2>&1
  [ "$(tstate)" = reverted ] && [ ! -e "$T/p1/tryboot.txt" ] && [ ! -e "$T/p1/slot-a" ] && cmp -s "$T/p1/config.txt" "$T/p1/config.txt0" && [ "$(cat "$T/inst/opt/x/file")" = old ]; ok $? "$L n4: a fallback boot reverts apps and kernel part, config.txt is as it was"
  # (n5) crash inside keep
  mkasset arca2; mksig n4$KM; fresh root; run run >/dev/null 2>&1; boot a; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1
  { echo os_prefix=slot-a/; cat "$T/p1/config.txt0"; } > "$T/p1/config.txt"; rm -f "$T/p1/tryboot.txt"; echo 6.12.61 > "$T/uname"; echo "console=tty1" > "$T/cmdline"; run boot >/dev/null 2>&1
  [ "$(tstate)" = reverted ] && cmp -s "$T/p1/config.txt" "$T/p1/config.txt0" && [ ! -e "$T/p1/slot-a" ] && [ -f "$T/p1/$(kname)" ]; ok $? "$L n5: a crash between the commit and state=kept is undone"
  # (n6) a failing self-test on the candidate reverts everything
  mkasset arca2 1; mksig n5$KM; fresh slot; run run >/dev/null 2>&1; boot b; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1
  [ "$(tstate)" = reverted ] && [ ! -e "$T/p1/tryboot.txt" ] && [ ! -e "$T/p1/slot-b" ] && [ "$(head -n 1 "$T/p1/config.txt")" = os_prefix=slot-a/ ]; ok $? "$L n6: a failing self-test reverts apps, tryboot.txt and the candidate slot"
  nouboot; ok $? "$L n6: no U-Boot slot file on p1"
  # (b) a part carrying the image's config.txt: its body (os_prefix lines dropped) reaches tryboot.txt on arm and config.txt on commit
  BODYX=$(printf 'arm_64bit=0\n[pi3]\nkernel=kernel7.img\n[pi4]\nkernel=kernel7l.img\ndtoverlay=vc4-kms-v3d\n[all]\ndtparam=audio=on')
  BODY=1 mkasset arca2; mksig b1$KM; fresh root; cp "$T/p1/config.txt" "$T/cfg.before"; run run >/dev/null 2>&1
  [ "$(cat "$T/p1/tryboot.txt")" = "$(printf 'os_prefix=slot-a/\n%s' "$BODYX")" ]; ok $? "$L b: arm builds tryboot.txt from the part's config.txt, os_prefix=slot-a/ first, its stray os_prefix dropped"
  cmp -s "$T/p1/config.txt" "$T/cfg.before"; ok $? "$L b: config.txt is byte-identical after arm (a failed trial boots the old config)"
  boot a; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1; rm -rf "$T/trial.snap"; cp -r "$T/trial" "$T/trial.snap"; run keep >/dev/null 2>&1
  [ "$(cat "$T/p1/config.txt")" = "$(printf 'os_prefix=slot-a/\n%s' "$BODYX")" ] && [ ! -e "$T/p1/tryboot.txt" ] && [ "$(tstate)" = kept ]; ok $? "$L b: keep writes config.txt from the new body with os_prefix=slot-a/ first"
  # (b2) a crash between that commit and state=kept (the records put back): revert restores the old body with no prefix (old=root)
  rm -rf "$T/trial"; cp -r "$T/trial.snap" "$T/trial"; echo 6.12.61 > "$T/uname"; echo "console=tty1" > "$T/cmdline"; run boot >/dev/null 2>&1
  [ "$(tstate)" = reverted ] && cmp -s "$T/p1/config.txt" "$T/cfg.before" && [ ! -e "$T/p1/slot-a" ]; ok $? "$L b2: revert after a committed new body restores the old config.txt byte for byte (old=root)"
  # (b3) the same from a slot layout: revert restores the old body with os_prefix=slot-a/
  BODY=1 mkasset arca2; mksig b3$KM; fresh slot; cp "$T/p1/config.txt" "$T/cfg.before"; run run >/dev/null 2>&1
  boot b; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1; rm -rf "$T/trial.snap" "$T/slota.snap"; cp -r "$T/trial" "$T/trial.snap"; cp -r "$T/p1/slot-a" "$T/slota.snap"; run keep >/dev/null 2>&1
  [ "$(cat "$T/p1/config.txt")" = "$(printf 'os_prefix=slot-b/\n%s' "$BODYX")" ]; ok $? "$L b3: keep from slot a writes the new body with os_prefix=slot-b/"
  rm -rf "$T/trial"; cp -r "$T/trial.snap" "$T/trial"; cp -r "$T/slota.snap" "$T/p1/slot-a"; echo 6.12.61 > "$T/uname"; echo "console=tty1 u4slot=a" > "$T/cmdline"; run boot >/dev/null 2>&1
  [ "$(tstate)" = reverted ] && cmp -s "$T/p1/config.txt" "$T/cfg.before" && [ ! -e "$T/p1/slot-b" ]; ok $? "$L b3: revert after a committed new body restores the old body and os_prefix=slot-a/ byte for byte"
  # (b4) a part without config.txt (an older release): no body file is staged or saved, config.txt is the unit's body as before
  mkasset arca2; mksig b4$KM; fresh root; run run >/dev/null 2>&1; boot a; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1; run keep >/dev/null 2>&1
  [ ! -e "$T/p1/slot-a/config.body" ] && [ ! -e "$T/p1/slot-a/config.old" ] && [ "$(cat "$T/p1/config.txt")" = "$(printf 'os_prefix=slot-a/\n%s' "$(cat "$T/p1/config.txt0")")" ]; ok $? "$L b4: a part without config.txt keeps today's bytes and writes no body file"
  # (b5) keep ran twice (a crash after its commit, then the retry): the second commit must not overwrite config.old, so revert restores the original body
  BODY=1 mkasset arca2; mksig b5$KM; fresh root; cp "$T/p1/config.txt" "$T/cfg.before"; run run >/dev/null 2>&1
  boot a; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1; rm -rf "$T/trial.snap"; cp -r "$T/trial" "$T/trial.snap"; run keep >/dev/null 2>&1
  rm -rf "$T/trial"; cp -r "$T/trial.snap" "$T/trial"; run keep >/dev/null 2>&1
  rm -rf "$T/trial"; cp -r "$T/trial.snap" "$T/trial"; echo 6.12.61 > "$T/uname"; echo "console=tty1" > "$T/cmdline"; run boot >/dev/null 2>&1
  [ "$(tstate)" = reverted ] && cmp -s "$T/p1/config.txt" "$T/cfg.before" && [ ! -e "$T/p1/slot-a" ]; ok $? "$L b5: keep twice (crash, retry) then revert restores the original config.txt byte for byte (old=root)"
  # (d) same release as the running one AND identical boot files: p1 untouched, apps still update
  BODY=1 mkasset arca2; mksig s3$KM; fresh slot; echo "$K" > "$T/uname"; mksame; p1sum p1.before
  run run >/dev/null 2>&1; p1sum p1.after
  cmp -s "$T/p1.before" "$T/p1.after" && [ "$(tstate)" = pending ] && [ "$(cat "$T/inst/opt/x/file")" = new ] && [ ! -e "$T/trial/kernel.slot" ] && [ ! -e "$T/trybooted" ]; ok $? "$L d: same release and identical boot files leave p1 untouched, apps still update"
  # (s1) same release, committed slot present, the part's config.txt differs: the kernel part is applied
  BODY=1 mkasset arca2; mksig s4$KM; fresh slot; echo "$K" > "$T/uname"; mksame; echo 'dtoverlay=old' >> "$T/p1/slot-a/config.body"; p1sum p1.before
  run run >/dev/null 2>&1; applied
  ok $? "$L s1: same release, config.txt differs: the kernel part is applied (slot b staged, tryboot.txt armed, records written)"
  # (s2) same release, config identical, one dtb or one overlay differs: applied
  BODY=1 mkasset arca2; mksig s5$KM; fresh slot; echo "$K" > "$T/uname"; mksame; echo changed > "$T/p1/slot-a/bcm2711-rpi-400.dtb"; [ $KM = rpi3 ] && echo changed > "$T/p1/slot-a/bcm2710-rpi-3-b.dtb"
  run run >/dev/null 2>&1; applied; ok $? "$L s2: same release, a dtb differs: applied"
  if [ $KM = rpi4 ]; then BODY=1 mkasset arca2; mksig s6$KM; fresh slot; echo "$K" > "$T/uname"; mksame; echo changed > "$T/p1/slot-a/overlays/x.dtbo"
    run run >/dev/null 2>&1; applied; ok $? "$L s2: same release, an overlay differs: applied"
    BODY=1 mkasset arca2; mksig s7$KM; fresh slot; echo "$K" > "$T/uname"; mksame; echo extra > "$T/p1/slot-a/overlays/extra.dtbo"
    run run >/dev/null 2>&1; applied; ok $? "$L s2: same release, an extra overlay on p1: applied"; fi
  # (s3) same release, flat p1 layout (no os_prefix): applied, the migration path
  BODY=1 mkasset arca2; mksig s8$KM; fresh root; echo "$K" > "$T/uname"
  run run >/dev/null 2>&1; applied; ok $? "$L s3: same release, flat p1 layout: applied (migration to slot a)"
  # (s4) full trial of s1: the trial boot has the SAME uname -r; keep commits the new body, the running modules stay
  BODY=1 mkasset arca2; mksig s9$KM; fresh slot; echo "$K" > "$T/uname"; mksame; echo 'dtoverlay=old' >> "$T/p1/slot-a/config.body"
  mkdir -p "$T/inst/lib/modules/$K"; echo mod-run > "$T/inst/lib/modules/$K/modules.dep"
  run run >/dev/null 2>&1; echo "console=tty1 u4slot=b" > "$T/cmdline"; run boot >/dev/null 2>&1; grep -q trialtest "$T/spawned"; ok $? "$L s4: the trial boot of the same release is recognised by the slot"
  run trialtest >/dev/null 2>&1; run keep >/dev/null 2>&1
  [ "$(cat "$T/p1/config.txt")" = "$(printf 'os_prefix=slot-b/\n%s' "$BODYX")" ] && [ ! -e "$T/p1/tryboot.txt" ] && [ "$(tstate)" = kept ] && [ -f "$T/inst/lib/modules/$K/modules.dep" ] && [ ! -e "$T/p1/slot-a" ]; ok $? "$L s4: keep commits the new config.txt and slot b, the modules of the shared release are not deleted"
  # (s5) revert of a same-release trial must not delete the running release's modules
  BODY=1 mkasset arca2; mksig s10$KM; fresh slot; echo "$K" > "$T/uname"; mksame; echo 'dtoverlay=old' >> "$T/p1/slot-a/config.body"
  mkdir -p "$T/inst/lib/modules/$K"; echo mod-run > "$T/inst/lib/modules/$K/modules.dep"
  run run >/dev/null 2>&1; run revert >/dev/null 2>&1
  [ ! -e "$T/p1/slot-b" ] && [ ! -e "$T/p1/tryboot.txt" ] && [ -f "$T/inst/lib/modules/$K/modules.dep" ]; ok $? "$L s5: revert of a same-release trial keeps the running modules"
  # (o) the other model's part only: apps-only, nothing of it installed
  ONLY=$OM mkasset arca2; mksig o1$KM; fresh root; p1sum p1.before; run run >"$T/out" 2>&1; rc=$?
  [ ! -d "$T/inst/lib/modules/$(rel arca2 $OM)" ]; ok $? "$L o: an asset with only the $OM part installs none of its modules"
  untouched "$L o: an asset with only the $OM part is apps-only here, p1 untouched"
  # (o2) a rpi4 part carrying only Pi 3 DTBs is refused
  if [ $KM = rpi4 ]; then WRONGDTB=1 mkasset arca2; mksig o2$KM; fresh root; p1sum p1.before; run run >"$T/out" 2>&1; rc=$?
    untouched "$L o2: a rpi4 part with no bcm2711 DTB is refused, apps-only"; fi
  # (n7) a p1 without this model's firmware is refused
  mkasset arca2; mksig n6$KM; fresh root; if [ $KM = rpi3 ]; then rm -f "$T/p1/bootcode.bin"; else rm -f "$T/p1/start4.elf"; fi
  p1sum p1.before; run run >"$T/out" 2>&1; rc=$?
  grep -q 'kernel part skipped' "$T/out" && [ ! -d "$T/inst/lib/modules/$K" ]; ok $? "$L n7: no firmware for the model on p1: kernel part refused, its modules not installed"
  untouched "$L n7: ... apps-only continues, p1 untouched, plain reboot"
  # (j) drivers that refuse: apps-only update continues, p1 untouched, no kernel records
  for kdn in rw20 none; do
    mkasset arca2; mksig j$kdn$KM; fresh root; p1sum p1.before; KDRV=$kdn run run >"$T/out" 2>&1; rc=$?
    grep -q 'kernel part skipped' "$T/out" && [ ! -d "$T/inst/lib/modules/$K" ]; ok $? "$L j: driver $kdn skips the kernel part and its modules"
    untouched "$L j: driver $kdn: the apps-only update continues, p1 untouched"
  done
done
KM=rpi4
# (l) a reverted release is refused unless forced
mkasset - ; mksig r1; fresh slot; run run >/dev/null 2>&1; run revert >/dev/null 2>&1
run run >"$T/out" 2>&1; rc=$?; [ "$rc" -eq 11 ] && [ "$(cat "$T/inst/opt/x/file")" = old ]; ok $? "l: the same asset after a revert is refused (exit 11), nothing installed"
run check 2>/dev/null | grep -qx 'available=no'; ok $? "l: check says available=no for a reverted release"
run run --force >/dev/null 2>&1; [ "$(cat "$T/inst/opt/x/file")" = new ]; ok $? "l: --force installs it anyway"
mkasset - ; mksig r2; run revert >/dev/null 2>&1; run run >/dev/null 2>&1; [ "$(cat "$T/inst/opt/x/file")" = new ]; ok $? "l: control: a different asset signature is not refused"
# (m) an apps-only update does not touch p1 or create kernel records
mkasset -; mksig r3; fresh slot; p1sum p1.before; run run >/dev/null 2>&1; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1; run keep >/dev/null 2>&1
p1sum p1.after; cmp -s "$T/p1.before" "$T/p1.after" && [ "$(tstate)" = kept ] && [ ! -e "$T/trial/kernel.slot" ]; ok $? "m: an asset with no kernel part leaves p1 untouched"
# ---- handoff to the asset's own updater : the handover, field delivery at keep, the old flat Pi 3 p1
KM=rpi4; K=$(rel arca2)
mkstaged() {   # the script under test plus a line that records which copy ran `apply`
    printf '%s\n' "[ \"\${1:-}\" != apply ] || echo staged >> \"$T/marker\"" > "$T/marker.line"
    sed '1r '"$T/marker.line" "$UPD" > "$T/staged"
    sed '/^# arca-update-handoff: 1$/d' "$T/staged" > "$T/staged.nocap"
}
mkstaged
# (h1) a staged, capable updater in the asset applies the update
STAGED="$T/staged" mkasset arca2; mksig h1; fresh root; rm -f "$T/marker"; run run >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 0 ] && [ "$(cat "$T/marker" 2>/dev/null)" = staged ] && applied; ok $? "h1: the asset's own updater (capable) applies the update after verification"
[ ! -d "$T/st/lock" ] && grep -q '^state=rebooting' "$T/st/status"; ok $? "h1: the lock is gone and the status ends in rebooting after the handover"
# (h2) loop guard
STAGED="$T/staged" mkasset arca2; mksig h2; fresh root; rm -f "$T/marker"; ARCA_UPDATE_HANDOFF=1 run run >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 0 ] && [ ! -e "$T/marker" ] && applied; ok $? "h2: with ARCA_UPDATE_HANDOFF set the running script applies itself"
# (h3) a signature failure never execs the staged script
STAGED="$T/staged" mkasset arca2; echo BAD > "$T/srv/ludbox-update-rpi4.tar.gz.sig"; echo BAD > "$T/srv/ludbox-update-rpi4.tar.gz.sig2"; fresh root; rm -f "$T/marker"; run run >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 5 ] && [ ! -e "$T/marker" ]; ok $? "h3: a signature failure exits 5 and never runs the staged script"
# (h4) a staged script without the capability marker is not exec'd
STAGED="$T/staged.nocap" mkasset arca2; mksig h4; fresh root; rm -f "$T/marker"; run run >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 0 ] && [ ! -e "$T/marker" ] && applied; ok $? "h4: a staged script without the handoff capability is not exec'd, the running one applies"

# fieldunit MODE: a unit after an old-rule apply: the rootfs carries the part (root/usr/lib/arca/kernel-$KM), p1 is flat (MODE root) or already holds the part (MODE same), the trial is trial-passed
fieldunit() {
    mkasset arca2; mksig f; fresh "$1"; echo "$K" > "$T/uname"
    mkdir -p "$T/inst/usr/lib/arca" "$T/inst/lib/modules/$K"; cp -a "$A/update/kernel-$KM" "$T/inst/usr/lib/arca/kernel-$KM"; echo mod > "$T/inst/lib/modules/$K/modules.dep"
    [ "$1" != same ] || { fresh slot; echo "$K" > "$T/uname"; mksame; }
    trialpass
}
trialpass() { mkdir -p "$T/trial"; echo trial-passed > "$T/trial/state"; echo 1 > "$T/trial/boots"; echo 'exit 0' > "$T/trial/selftest.sh"; echo "update applied" > "$T/trial/message"; : > "$T/trial/shadowed.list"; : > "$T/trial/added.list"; }
# (k1) keep delivers the kernel part from the rootfs copy
fieldunit root; run keep >"$T/out" 2>&1; rc=$?
{ [ "$rc" -eq 0 ] && grep -q kept "$T/out" && applied && [ "$(tstate)" = pending ] && [ "$(cat "$T/trial/kernel.slot")" = a ] && [ -e "$T/p1/tryboot.txt" ]; }; ok $? "k1: keep arms a kernel-only trial from the rootfs copy (slot a, tryboot.txt, trybooted)"
boot a; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1; run keep >"$T/out" 2>&1
[ "$(tstate)" = kept ] && [ "$(head -n 1 "$T/p1/config.txt")" = os_prefix=slot-a/ ] && [ ! -e "$T/p1/tryboot.txt" ] && [ "$(wc -l < "$T/trybooted")" -eq 1 ]; ok $? "k2: the trial boot passes, keep commits and does not re-arm"
# (k3) a revert records bad-kernel; a later keep with the same part does not re-arm
fieldunit root; run keep >/dev/null 2>&1; run revert >/dev/null 2>&1
[ "$(tstate)" = reverted ] && [ -s "$T/trial/bad-kernel" ] && [ ! -e "$T/p1/tryboot.txt" ] && [ ! -e "$T/p1/slot-a" ]; ok $? "k3: reverting the kernel-only trial records bad-kernel"
rm -f "$T/trybooted"; mkdir -p "$T/inst/lib/modules/$K"; echo mod > "$T/inst/lib/modules/$K/modules.dep"; echo "$K" > "$T/uname"; trialpass; run keep >/dev/null 2>&1
[ ! -e "$T/trybooted" ] && [ ! -e "$T/p1/tryboot.txt" ] && [ "$(tstate)" = kept ] && [ ! -e "$T/p1/slot-a" ]; ok $? "k4: a later keep with the same part does not re-arm after a revert"
# (k5) control: p1 already holds the part
fieldunit same; p1sum p1.before; run keep >/dev/null 2>&1; p1sum p1.after
[ "$(tstate)" = kept ] && cmp -s "$T/p1.before" "$T/p1.after" && [ ! -e "$T/trybooted" ]; ok $? "k5: control: p1 already holds the part, keep arms nothing"
# (k6) a slot the script itself staged and committed is "same": the part's overlays/ holds overlay_map.dtb, the slot's overlays/ too (and so
# did only the slot's own find, one level too deep); every file byte-identical, yet the check said "differs" and keep armed a trial forever.
# loop MODE: fieldunit root; keep arms (slot a), the trial boot passes, the second keep commits; then NOARGS=1 drops args from the installed part
aloop() {
    fieldunit root; [ -z "${NOARGS:-}" ] || rm -f "$T/inst/usr/lib/arca/kernel-$KM/args"
    run keep >/dev/null 2>&1; boot a; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1; run keep >"$T/out" 2>&1
}
for KM in rpi4 rpi3; do
    K=$(rel arca2)
    aloop
    [ "$(tstate)" = kept ] && [ "$(wc -l < "$T/p1/slot-a/$(cname)")" -eq 1 ] && [ ! -e "$T/p1/tryboot.txt" ] && [ ! -d "$T/p1/slot-b" ] && [ "$(wc -l < "$T/trybooted")" -eq 1 ]; ok $? "k6 $KM: full A2 loop: the second keep commits slot a and arms no new trial (no tryboot.txt, no slot-b)"
    trialpass; run keep >/dev/null 2>&1
    [ ! -e "$T/p1/tryboot.txt" ] && [ ! -d "$T/p1/slot-b" ] && [ "$(wc -l < "$T/trybooted")" -eq 1 ]; ok $? "k6 $KM: a third keep still arms nothing"
    # a re-run of the same asset over the committed slot is apps-only
    echo old > "$T/inst/opt/x/file"; rm -rf "$T/trial" "$T/trybooted"; mksig k6$KM; p1sum p1.before; run run >/dev/null 2>&1; p1sum p1.after
    cmp -s "$T/p1.before" "$T/p1.after" && [ ! -e "$T/trial/kernel.slot" ] && [ ! -e "$T/trybooted" ] && [ "$(cat "$T/inst/opt/x/file")" = new ]; ok $? "k6 $KM: re-running the update over the script's own committed slot is apps-only"
    NOARGS=1 aloop
    [ "$(tstate)" = kept ] && [ ! -e "$T/p1/tryboot.txt" ] && [ ! -d "$T/p1/slot-b" ] && [ "$(wc -l < "$T/trybooted")" -eq 1 ]; ok $? "k6 $KM: the installed part without args: the second keep arms no new trial"
done
KM=rpi4; K=$(rel arca2)
# (b6) an old flat Pi 3 p1 (no cmdline-pi3.txt) migrates
KM=rpi3; K=$(rel arca2)
mkasset arca2; mksig b6; fresh root; rm -f "$T/p1/cmdline-pi3.txt"; run run >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 0 ] && applied && [ "$(cat "$T/p1/slot-a/cmdline-pi3.txt")" = "console=tty1 u4slot=a" ]; ok $? "b6: a flat Pi 3 p1 without cmdline-pi3.txt arms a kernel trial, slot-a/cmdline-pi3.txt built from cmdline.txt with u4slot=a"
mkasset arca2; mksig b7; fresh root; rm -f "$T/p1/cmdline-pi3.txt" "$T/p1/start.elf"; p1sum p1.before; run run >"$T/out" 2>&1; rc=$?
grep -q 'kernel part skipped' "$T/out"; ok $? "b7: a flat p1 without start.elf is still refused"
untouched "b7: ... apps-only continues, p1 untouched"
KM=rpi4
# (m1) keep through the production p1 mount (no ARCA_UPDATE_BOOTDIR: kopen mounts p1, here a stub mount on a directory): after a passed kernel trial the committed slot
# equals the rootfs part, so keep arms no second trial. kdrv_rpi_same sets kn before calling kopen; kopen's retry counter used to be kn too, so every keep compared "$d/0".
mkdir -p "$T/mbin"; printf '#!/bin/sh\nexit 0\n' > "$T/mbin/mount"; cp "$T/mbin/mount" "$T/mbin/umount"; chmod +x "$T/mbin/"*
for KM in rpi4 rpi3; do
    K=$(rel arca2); mkasset arca2; mksig m1$KM; fresh root; run run >"$T/out" 2>&1
    mkdir -p "$T/inst/usr/lib/arca"; cp -r "$A/update/kernel-$KM" "$T/inst/usr/lib/arca/kernel-$KM"   # the part as the update leaves it in the rootfs
    boot a; run boot >/dev/null 2>&1; run trialtest >/dev/null 2>&1
    mkdir -p "$T/st"; rm -rf "$T/st/p1"; ln -s "$T/p1" "$T/st/p1"
    BDIR='' PATH="$T/mbin:$PATH" run keep >"$T/out" 2>&1; rc=$?
    [ "$rc" -eq 0 ] && [ "$(tstate)" = kept ] && [ ! -e "$T/p1/tryboot.txt" ] && [ ! -d "$T/p1/slot-b" ] && [ ! -e "$T/trial/kernel.slot" ] && [ "$(wc -l < "$T/trybooted")" -eq 1 ]; ok $? "m1 $KM: keep through the real p1 mount arms no second kernel trial"
done
KM=rpi4
# (q) --no-rollback never installs a kernel part: refused after the unpack, nothing written (the kernel slot has no shadow copy to fall back on)
KM=rpi4; mkasset arca2; mksig q1; fresh root; run run --no-rollback >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 13 ] && grep -q 'kernel' "$T/out" && [ "$(cat "$T/inst/opt/x/file")" = old ] && [ ! -e "$T/p1/tryboot.txt" ] && [ ! -d "$T/p1/slot-b" ] && [ ! -e "$T/rebooted" ] && [ ! -e "$T/trybooted" ] && [ ! -e "$T/trial/state" ]; ok $? "q1: --no-rollback with a kernel part is refused (13) and writes nothing"
mkasset - ; mksig q2; fresh root; run run --no-rollback >"$T/out" 2>&1; rc=$?
[ "$rc" -eq 0 ] && [ "$(cat "$T/inst/opt/x/file")" = new ] && [ "$(cat "$T/trial/state")" = kept ] && [ ! -e "$T/p1/tryboot.txt" ]; ok $? "q2: --no-rollback with no kernel part installs final (control)"
echo "  $pass passed, $fail failed"
if [ $fail -eq 0 ]; then echo "arca_update_kernel_test: PASS"; else echo "arca_update_kernel_test: $fail FAILED"; exit 1; fi
