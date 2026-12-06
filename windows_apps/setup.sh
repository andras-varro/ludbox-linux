#!/bin/sh
# setup.sh - build the Windows-programs lab on a Pi 4 unit: unpack the stage-1 tarball (make-stage1.sh),
# run the debootstrap second stage, install run.sh, copy this folder into the chroot and run
# chroot-setup.sh there. Run on the unit as root with network access, from a copy of this folder.
# Everything lands under the lab directory; the unit's own system is not changed.
# Usage: setup.sh <stage1.tgz> [<lab dir>]      (lab dir default /home/root/winlab)
set -eu

if [ $# -lt 1 ]; then
    echo "usage: setup.sh <stage1.tgz> [<lab dir>]" >&2
    exit 2
fi
HERE=$(cd "$(dirname "$0")" && pwd)
TGZ=$1
WINLAB=${2:-/home/root/winlab}
export WINLAB
R=$WINLAB/root

if [ ! -e "$R/etc/debian_version" ] || [ -e "$R/debootstrap" ]; then
    if [ -e "$R" ]; then
        echo "setup.sh: $R exists but holds no finished chroot; remove it first" >&2
        exit 1
    fi
    mkdir -p "$R"
    gunzip -c "$TGZ" | tar -x -C "$R"
    cp "$HERE/run.sh" "$WINLAB/run.sh"
    chmod 755 "$WINLAB/run.sh"
    "$WINLAB/run.sh" "/debootstrap/debootstrap --second-stage"
fi
cp "$HERE/run.sh" "$WINLAB/run.sh"
chmod 755 "$WINLAB/run.sh"
cp "$HERE/play.sh" "$WINLAB/play.sh"
chmod 755 "$WINLAB/play.sh"
cat /etc/resolv.conf > "$R/etc/resolv.conf"
cat /etc/hosts > "$R/etc/hosts"
mkdir -p "$R/root/winlab-src"
for f in chroot-setup.sh box86-epoll-pwait2.patch box86-signal-emu-state.patch box86-custommem-lock.patch get-wine.sh growstack.c prefix.reg wine.sh wineserver.sh xorg-fbdev.conf xstart.sh; do
    cp "$HERE/$f" "$R/root/winlab-src/$f"
done
"$WINLAB/run.sh" "bash /root/winlab-src/chroot-setup.sh"
echo "setup.sh: lab ready in $WINLAB"
