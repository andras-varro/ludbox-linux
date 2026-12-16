#!/bin/bash
# Host test for the boot-loader part of device-files/arca-update: a capability a boot driver declares (kdrv_<drv>_bl_pending / _bl_write), the
# part carried at <root>/usr/lib/arca/bootloader-<model>/{BOOTLOADER,<files>}, reported as `bootloader=pending` in `status` while the trial is
# trial-passed, written only by `keep --bootloader=yes` (never by plain keep), declined by `--bootloader=no` per part fingerprint.
# p1 is a directory (ARCA_UPDATE_BOOTDIR); the cmdline is a fake; driver and model are forced. ARCA_UPDATE_SH selects another copy of the script.
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
UPD="${ARCA_UPDATE_SH:-$ROOT/device-files/arca-update}"
T=$(mktemp -d /tmp/arca-update-bootloader-test.XXXXXX); trap 'rm -rf "${T:?}"' EXIT
fail=0; pass=0
# The space check reads the free space of the work directory; a fixed number keeps these cases independent of the host's disk.
export ARCA_UPDATE_FREE_MB=100000
ok() { if [ "$1" = 0 ]; then echo "ok   $2"; pass=$((pass+1)); else echo "FAIL $2"; fail=$((fail+1)); fi; }
mkdir -p "$T/bin"
printf '#!/bin/sh\necho x >> "%s/rebooted"\n' "$T" > "$T/bin/reboot"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/sync"
chmod +x "$T/bin/"*
printf 'UPDATE_REPO=o/r\nUPDATE_ASSET_STEM=ludbox-update\nUPDATE_BOARD=rw20\n' > "$T/conf"
KDRV=rw20; KM=rw20; PATHX="$T/bin:$PATH"
run() { PATH="$PATHX" ARCA_UPDATE_CONF="$T/conf" ARCA_UPDATE_STATE_DIR="$T/st" ARCA_UPDATE_ROOT="$T/inst" ARCA_UPDATE_REBOOT="$T/bin/reboot" ARCA_UPDATE_TRIAL="$T/trial" \
  ARCA_UPDATE_BOOTDIR="$T/p1" ARCA_UPDATE_CMDLINE="$T/cmdline" ARCA_UPDATE_KDRIVER="$KDRV" ARCA_UPDATE_KMODEL="$KM" sh "$UPD" "$@"; }
# fresh UBOOT [PARTID]: a unit with an old u-boot.img on p1, a kernel-less trial that has passed, and the part (id PARTID, default 2) in the rootfs
fresh() {
    rm -rf "${T:?}/trial" "${T:?}/inst" "${T:?}/st" "${T:?}/p1" "$T/rebooted"
    mkdir -p "$T/trial" "$T/inst/usr/lib/arca/bootloader-$KM" "$T/p1"
    echo trial-passed > "$T/trial/state"; echo "self-test passed" > "$T/trial/message"
    echo "OLD-UBOOT-IMAGE" > "$T/p1/u-boot.img"; echo MLO > "$T/p1/MLO"
    printf '%s\n' "${2:-2}" > "$T/inst/usr/lib/arca/bootloader-$KM/BOOTLOADER"
    { echo "NEW-UBOOT-IMAGE arca_uboot=${2:-2}"; echo padding; } > "$T/inst/usr/lib/arca/bootloader-$KM/u-boot.img"
    if [ "$1" = 0 ]; then echo "console=ttyS2 arca_boot=system" > "$T/cmdline"; else echo "console=ttyS2 arca_uboot=$1 arca_boot=system" > "$T/cmdline"; fi
}
pending() { run status 2>/dev/null | grep -q '^bootloader=pending$'; }
PART="$T/inst/usr/lib/arca/bootloader-rw20/u-boot.img"; P1IMG="$T/p1/u-boot.img"

# (1) pending only with the capability and an applicable part
KDRV=rpi; KM=rpi4; fresh 0; ! pending; ok $? "1: the rpi driver has no boot-loader capability: never pending"
KDRV=rw20; KM=rw20; fresh 2; ! pending; ok $? "1: rw20 booted by U-Boot arca_uboot=2, part id 2: not pending"
fresh 0; pending; ok $? "1: rw20 with no arca_uboot marker and a part: pending"
fresh 1; pending; ok $? "1: rw20 with arca_uboot=1 and part id 2: pending"
fresh 0; echo pending > "$T/trial/state"; ! pending; ok $? "1: not asked before the trial has passed"
fresh 0; rm "$T/inst/usr/lib/arca/bootloader-rw20/BOOTLOADER"; ! pending; ok $? "1: a part without BOOTLOADER is not pending"
fresh 0; rm "$P1IMG"; ! pending; ok $? "1: no u-boot.img on p1 (not our layout): not pending"
# (2) plain keep writes nothing
fresh 0; run keep >"$T/out" 2>&1; rc=$?
[ "$rc" = 0 ] && [ "$(cat "$P1IMG")" = OLD-UBOOT-IMAGE ] && [ ! -e "$P1IMG.new" ] && [ "$(cat "$T/trial/state")" = kept ]; ok $? "2: keep without the flag keeps and leaves u-boot.img alone"
# (3) yes writes, byte exact
fresh 0; run keep --bootloader=yes >"$T/out" 2>&1; rc=$?
cmp -s "$PART" "$P1IMG" && [ ! -e "$P1IMG.new" ] && [ "$rc" = 0 ] && grep -q '^bootloader=written$' "$T/out" && [ "$(cat "$T/p1/MLO")" = MLO ] && [ "$(cat "$T/trial/state")" = kept ]; ok $? "3: keep --bootloader=yes writes u-boot.img byte-exact, no .new, MLO untouched"
# (4) no records the decline for that part only
fresh 0; run keep --bootloader=no >"$T/out" 2>&1; rc=$?
[ "$rc" = 0 ] && [ "$(cat "$P1IMG")" = OLD-UBOOT-IMAGE ] && grep -q '^bootloader=declined$' "$T/out"; ok $? "4: keep --bootloader=no writes nothing and says declined"
echo trial-passed > "$T/trial/state"; ! pending; ok $? "4: the declined part is not pending again"
echo "NEWER arca_uboot=3" > "$PART"; echo 3 > "$T/inst/usr/lib/arca/bootloader-rw20/BOOTLOADER"; pending; ok $? "4: a different part (new fingerprint) is pending again"
# (5) interrupted write leaves the old image intact
fresh 0
cat > "$T/bin/cp" <<'EX'
#!/bin/sh
for a; do case "$a" in *.new) head -c 5 "$1" > "$a"; exit 1 ;; esac; done
exec /bin/cp "$@"
EX
chmod +x "$T/bin/cp"
run keep --bootloader=yes >"$T/out" 2>&1; rc=$?; rm -f "$T/bin/cp"
[ "$rc" = 12 ] && [ "$(cat "$P1IMG")" = OLD-UBOOT-IMAGE ] && [ ! -e "$P1IMG.new" ] && grep -q '^bootloader=failed$' "$T/out" && [ "$(cat "$T/trial/state")" = kept ]; ok $? "5: a failed copy: exit 12, old u-boot.img intact, no .new, the update stays kept"
# (6) misc
fresh 0; run keep --bootloader=maybe >"$T/out" 2>&1; rc=$?; [ "$rc" = 2 ] && [ "$(cat "$T/trial/state")" = trial-passed ]; ok $? "6: an unknown --bootloader value is refused (exit 2) before anything is kept"
KDRV=rpi; KM=rpi4; fresh 0
run keep --bootloader=yes >"$T/out" 2>&1; rc=$?; [ "$rc" = 0 ] && [ "$(cat "$P1IMG")" = OLD-UBOOT-IMAGE ] && grep -q '^bootloader=none$' "$T/out"; ok $? "6: --bootloader=yes on a driver without the capability writes nothing (bootloader=none)"
echo "$pass passed, $fail failed"; [ "$fail" = 0 ]
