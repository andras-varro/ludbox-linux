#!/bin/sh
# folder.sh - the unit's Wine Cellar tile (windows_games.app): make the folder again from what is
# installed (winentries in the lab chroot), then show it with the launcher's folder mode. The launcher
# passes its framebuffer and touch devices. setup.sh installs it as <lab>/folder.sh. WINLAB names the lab
# directory (default /home/root/winlab).
# Usage: folder.sh <framebuffer> <touch device>
LAB="${WINLAB:-/home/root/winlab}"
# shellcheck source=/dev/null
. "${ARCA_USER_SH:-/usr/lib/arca/user.sh}"
if [ $# -ne 2 ]; then
    echo "usage: folder.sh <framebuffer> <touch device>" >&2
    exit 2
fi
"$LAB/run.sh" winentries
exec /opt/arca/app_launcher "$1" "$2" --folder "${WINE_HOME:-$ARCA_WINE_HOME}/apps" "Wine Cellar"
