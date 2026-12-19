#!/bin/sh
# launch.sh - the one root-owned entry that `arca_priv wine-launch <stem>` runs for a tile of the Wine Cellar.
# The stem comes from a manifest that a user-writable folder holds, so it is checked again here and then
# only ever used as a word: nothing from the apps folder is executed or sourced. setup.sh installs it as
# <lab>/launch.sh. WINLAB names the lab directory (default /home/root/winlab).
# Usage: launch.sh w-<id> | install | uninstall | files | folder <framebuffer> <touch device>
LAB="${WINLAB:-/home/root/winlab}"
stem=${1:-}
case $stem in
w-*)
    id=${stem#w-}
    case $id in
    "" | *[!a-z0-9-]*)
        echo "launch.sh: bad tile '$stem'" >&2
        exit 2
        ;;
    esac
    exec "$LAB/win.sh" play "$stem"
    ;;
install | uninstall | files)
    exec "$LAB/win.sh" "$stem"
    ;;
folder)
    exec "$LAB/folder.sh" "${2:-}" "${3:-}"
    ;;
*)
    echo "launch.sh: not a Wine Cellar tile '$stem'" >&2
    exit 2
    ;;
esac
