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
    "$WINLAB/run.sh" --root "/debootstrap/debootstrap --second-stage"
fi
cp "$HERE/run.sh" "$WINLAB/run.sh"
chmod 755 "$WINLAB/run.sh"
for f in play.sh win.sh winadd.sh launch.sh; do
    cp "$HERE/$f" "$WINLAB/$f"
    chmod 755 "$WINLAB/$f"
done
# The folder script runs as the default user (the tile starts it), so it lives outside the root-only lab.
cp "$HERE/folder.sh" /opt/arca/wine-folder.sh
chmod 755 /opt/arca/wine-folder.sh
cp "$HERE/wine-add.sh" /opt/arca/wine-add.sh
chmod 755 /opt/arca/wine-add.sh
mkdir -p /opt/arca/icons
# shellcheck source=/dev/null
. "${ARCA_USER_SH:-/usr/lib/arca/user.sh}"
WINE_HOME=${WINE_HOME:-$ARCA_WINE_HOME}
# The installer folder is the default user's, shared with the wine account through the media group; the
# wine home holds the bottles, the tiles folder (the Control Panel writes it too) and the prefix link.
mkdir -p "$ARCA_HOME/data/windows" "$WINE_HOME/bottles/Default/prefix" "$WINE_HOME/bottles/Default/added" \
    "$WINE_HOME/bottles/Default/desktop-held" "$WINE_HOME/apps"
# These homes belong to accounts that run programs, so one of them may have turned a path below into a link;
# root would then change the owner or mode of the link's target.  Refuse instead, and never follow a link
# operand (-h) or one met inside a tree (-R, -h).
for p in "$ARCA_HOME/data" "$ARCA_HOME/data/windows" "$WINE_HOME" "$WINE_HOME/apps" "$WINE_HOME/prefix-template"; do
    if [ -L "$p" ]; then echo "refusing: $p is a symbolic link" >&2; exit 1; fi
done
chown -h "$ARCA_USER:$ARCA_MEDIA_GROUP" "$ARCA_HOME/data" "$ARCA_HOME/data/windows"
# the mode is set by the owner: chmod follows a link, and a link swapped in after the check above is not the owner's to change
# shellcheck disable=SC2016  # the owner's shell expands $1
su -s /bin/sh "$ARCA_USER" -c 'chmod 2775 "$1"' chmod "$ARCA_HOME/data/windows"
chown -hR "$ARCA_WINE_USER:$ARCA_WINE_USER" "$WINE_HOME"
chown -h "$ARCA_WINE_USER:$ARCA_MEDIA_GROUP" "$WINE_HOME/apps"
# shellcheck disable=SC2016
su -s /bin/sh "$ARCA_WINE_USER" -c 'chmod 2775 "$1"' chmod "$WINE_HOME/apps"
ln -sfn "$WINE_HOME/bottles/Default/prefix" "$WINE_HOME/.wine"
ln -sfn "$WINE_HOME/bottles/Default/added" "$WINE_HOME/added"
ln -sfn "$WINE_HOME/bottles/Default/desktop-held" "$WINE_HOME/desktop-held"
cat /etc/resolv.conf > "$R/etc/resolv.conf"
cat /etc/hosts > "$R/etc/hosts"
mkdir -p "$R/root/winlab-src" "$R/ludbox/apps"
echo "$WINLAB" > "$R/ludbox/host-lab"
for f in chroot-setup.sh pins.sh box86-epoll-pwait2.patch box86-signal-emu-state.patch box86-custommem-lock.patch box86-fault-read-write.patch box86-neon-memcpy.patch box86-d3dadapter9-window-info.patch box86-perfmap.patch virtualgl-async-readback.patch wine-ddraw-popup-windows.patch wine-d2d1-glyph-clip.patch wine-d2d1-geometry.patch wine-d2d1-mesh.patch get-wine.sh growstack.c noaffinity.c prefix.reg wine.sh wineserver.sh xorg-fbdev.conf xstart.sh winsession.sh winentries.sh wincd.sh wincd-define.c wincue.c; do
    cp "$HERE/$f" "$R/root/winlab-src/$f"
done
"$WINLAB/run.sh" --root "bash /root/winlab-src/chroot-setup.sh"
# The prefix is made as the wine account, never as root.
"$WINLAB/run.sh" "WINEDLLOVERRIDES=mscoree,mshtml= wine wineboot -i"
"$WINLAB/run.sh" "wine reg import 'Z:\\root\\winlab-src\\prefix.reg'"
"$WINLAB/run.sh" "wineserver -w"
# The template new bottles are copied from (the wine account has no Wine outside the chroot).
cp -a "$WINE_HOME/bottles/Default/prefix" "$WINE_HOME/prefix-template"
chown -hR "$ARCA_WINE_USER:$ARCA_WINE_USER" "$WINE_HOME/prefix-template"
"$WINLAB/run.sh" winentries
cp "$R/ludbox/windows_games.ppm" /opt/arca/icons/windows_games.ppm
chmod 644 /opt/arca/icons/windows_games.ppm
cat > /opt/arca/apps/windows_games.app <<EOF
name=Wine Cellar
exec=/opt/arca/wine-folder.sh
icon=/opt/arca/icons/windows_games.ppm
args=fb,touch
EOF
echo "setup.sh: lab ready in $WINLAB"
