#!/bin/sh
# kms-trial.sh - on a Pi 4 family unit, as root: boot a kernel from `build-image.sh --test-tag <t> --kms` ONCE with the
# vc4 KMS display (dtoverlay=vc4-kms-v3d instead of v3d-only), through the firmware's one-shot tryboot flag. config.txt
# is never written: the next plain reboot, a panic (panic=10 on the trial command line) or a watchdog reset starts the
# committed kernel again. BusyBox sh.
#   kms-trial.sh stage <dir>  <dir>: the build's zImage, dtbs/, overlays/, kernel.release and
#                             modules/lib/modules/<release>/ with depmod already run on the host. Writes p1 slot-kms/
#                             and /lib/modules/<release>/.
#   kms-trial.sh boot         writes tryboot.txt (config.txt with os_prefix=slot-kms/ and the KMS overlay) and restarts
#                             with the tryboot flag. Refuses a tryboot.txt it did not write (arca-update arms the same
#                             file for a kernel update).
#   kms-trial.sh off          removes its own tryboot.txt; slot-kms/ and the module tree stay.
set -eu
P1=/tmp/kms-trial-p1
SLOT=slot-kms
TRYBOOT=/opt/games/arca_tryboot

die() {
    echo "kms-trial: $*" >&2
    exit 1
}

mount_p1() {
    mkdir -p "$P1"
    # /proc/mounts names the resolved path (/tmp is a link on the unit).
    if ! grep -q " $(readlink -f "$P1") " /proc/mounts; then
        mount /dev/mmcblk0p1 "$P1" || die "cannot mount p1"
    fi
}

# committed_dir: where the committed kernel's files are (config.txt's first line os_prefix=slot-<s>/, else the p1 root).
committed_dir() {
    s=$(sed -n '1s/^os_prefix=\(slot-[a-z]*\)\/$/\1/p' "$P1/config.txt")
    if [ -n "$s" ]; then
        echo "$P1/$s"
    else
        echo "$P1"
    fi
}

# ours FILE: FILE exists and is this trial's tryboot file (first line os_prefix=slot-kms/).
ours() {
    [ "$(sed -n 1p "$1" 2>/dev/null)" = "os_prefix=$SLOT/" ]
}

case ${1:-} in
stage)
    d=${2:?stage needs the build output directory}
    tr '\0' '\n' < /proc/device-tree/compatible | grep -qx 'brcm,bcm2711' || die "not a Pi 4 family board"
    rel=$(cat "$d/kernel.release")
    case $rel in
    6.12.61-*-v7l) ;;
    *) die "release $rel is not a tagged Pi 4 test kernel" ;;
    esac
    [ -f "$d/modules/lib/modules/$rel/modules.dep" ] || die "no modules.dep in the build (run depmod on the host)"
    [ -f "$d/overlays/vc4-kms-v3d.dtbo" ] || die "the build has no vc4-kms-v3d overlay"
    mount_p1
    src=$(committed_dir)
    rm -rf "${P1:?}/$SLOT"
    mkdir -p "$P1/$SLOT/overlays"
    cp "$d/zImage" "$P1/$SLOT/kernel7l.img"
    cp "$d"/dtbs/bcm2711-*.dtb "$P1/$SLOT/"
    cp "$d"/overlays/* "$P1/$SLOT/overlays/"
    # The committed command line without the update slot mark, plus a reboot 10 s after a panic and HDMI forced on (a TV
    # that is off or on another input still gets a mode).
    sed 's/ *u4slot=[a-z]*//g; s/$/ panic=10 video=HDMI-A-1:e/' "$src/cmdline.txt" > "$P1/$SLOT/cmdline.txt"
    rm -rf "/lib/modules/${rel:?}"
    cp -a "$d/modules/lib/modules/$rel" /lib/modules/
    sync
    echo "staged $rel in $SLOT from $src"
    ;;
boot)
    mount_p1
    [ -f "$P1/$SLOT/kernel7l.img" ] || die "nothing staged"
    grep -q '^dtoverlay=v3d-only$' "$P1/config.txt" || die "config.txt has no dtoverlay=v3d-only line"
    if [ -f "$P1/tryboot.txt" ] && ! ours "$P1/tryboot.txt"; then
        die "p1 holds another tool's tryboot.txt (a pending update?)"
    fi
    { echo "os_prefix=$SLOT/"; sed '/^os_prefix=/d; s/^dtoverlay=v3d-only$/dtoverlay=vc4-kms-v3d/' "$P1/config.txt"; } \
        > "$P1/tryboot.txt.tmp"
    mv "$P1/tryboot.txt.tmp" "$P1/tryboot.txt"
    sync
    umount "$P1"
    exec "$TRYBOOT"
    ;;
off)
    mount_p1
    for f in "$P1/tryboot.txt.tmp" "$P1/tryboot.txt"; do
        if ours "$f"; then
            rm -f "$f"
        fi
    done
    sync
    if [ -f "$P1/tryboot.txt" ]; then
        msg="tryboot.txt is another tool's and stays"
    else
        msg="no trial tryboot.txt left"
    fi
    umount "$P1"
    echo "$msg"
    ;;
*)
    sed -n '2,12p' "$0" >&2
    exit 2
    ;;
esac
