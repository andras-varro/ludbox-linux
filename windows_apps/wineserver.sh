#!/bin/sh
# wineserver.sh - installed as /usr/local/bin/wineserver in the lab chroot: the x86 wineserver under box86.
export WINEPREFIX="${WINEPREFIX:-/root/.wine}" WINEARCH=win32 BOX86_NOBANNER="${BOX86_NOBANNER:-1}"
exec box86 "${WINE_DIR:-/root/wine}/bin/wineserver" "$@"
