#!/bin/sh
# setup.sh - build the Windows-programs lab on a Pi 4 unit: unpack the stage-1 tarball (make-stage1.sh),
# run the debootstrap second stage, install the unit-side scripts, copy this folder into the chroot and
# run chroot-setup.sh there, then make the Wine Cellar folder and its tile on the home screen. Run on
# the unit as root with network access, from a copy of this folder. Everything lands under the lab
# directory except the tile's manifest /opt/arca/apps/windows_games.app and the installer folder
# /home/root/data/windows (drive D:). The folder needs an app_launcher with the folder mode.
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
for f in play.sh win.sh folder.sh winadd.sh; do
    cp "$HERE/$f" "$WINLAB/$f"
    chmod 755 "$WINLAB/$f"
done
mkdir -p /home/root/data/windows
cat /etc/resolv.conf > "$R/etc/resolv.conf"
cat /etc/hosts > "$R/etc/hosts"
mkdir -p "$R/root/winlab-src" "$R/ludbox"
echo "$WINLAB" > "$R/ludbox/host-lab"
for f in chroot-setup.sh pins.sh box86-epoll-pwait2.patch box86-signal-emu-state.patch box86-custommem-lock.patch box86-fault-read-write.patch box86-neon-memcpy.patch box86-d3dadapter9-window-info.patch box86-perfmap.patch virtualgl-async-readback.patch wine-ddraw-popup-windows.patch wine-d2d1-glyph-clip.patch wine-d2d1-geometry.patch wine-d2d1-mesh.patch get-wine.sh growstack.c noaffinity.c prefix.reg wine.sh wineserver.sh xorg-fbdev.conf xstart.sh winsession.sh winentries.sh wincd.sh wincd-define.c wincue.c; do
    cp "$HERE/$f" "$R/root/winlab-src/$f"
done
"$WINLAB/run.sh" "bash /root/winlab-src/chroot-setup.sh"
"$WINLAB/run.sh" winentries
cat > /opt/arca/apps/windows_games.app <<EOF
name=Wine Cellar
exec=$WINLAB/folder.sh
icon=$R/ludbox/windows_games.ppm
args=fb,touch
privileged=yes
EOF
echo "setup.sh: lab ready in $WINLAB"
