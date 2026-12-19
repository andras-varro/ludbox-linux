#!/bin/sh
# folder.sh - the unit's Wine Cellar tile (windows_games.app): make the folder again from what is
# installed, then show it with the launcher's folder mode. It runs as the default user, never as root:
# the one root step, running winentries in the lab chroot as the Wine account, goes through the helper's
# wine-launch verb ("refresh"), and the folder itself is the launcher drawing the Wine account's apps
# directory. The launcher passes its framebuffer and touch devices. setup.sh installs it as
# /opt/arca/wine-folder.sh. ARCA_PRIV and APP_LAUNCHER name the helper and the launcher (tests).
# Usage: folder.sh <framebuffer> <touch device>
# shellcheck source=/dev/null
. "${ARCA_USER_SH:-/usr/lib/arca/user.sh}"
if [ $# -ne 2 ]; then
    echo "usage: folder.sh <framebuffer> <touch device>" >&2
    exit 2
fi
"${ARCA_PRIV:-/opt/games/arca_priv}" wine-launch refresh || echo "folder.sh: the folder could not be refreshed, showing it as it was" >&2
exec "${APP_LAUNCHER:-/opt/arca/app_launcher}" "$1" "$2" --folder "${WINE_HOME:-$ARCA_WINE_HOME}/apps" "Wine Cellar"
