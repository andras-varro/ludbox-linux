#!/bin/bash
# wine.sh - installed as /usr/local/bin/wine in the lab chroot: run the x86 Wine loader under box86.
# The native preload pre-grows the main stack before Wine reserves the address space around it
# (growstack.c). WINE_DIR selects another unpacked build (get-wine.sh).
export WINEPREFIX="${WINEPREFIX:-/root/.wine}" WINEARCH=win32 BOX86_NOBANNER="${BOX86_NOBANNER:-1}"
export GROWSTACK_MB="${GROWSTACK_MB:-48}"
export LD_PRELOAD="/usr/local/lib/growstack.so${LD_PRELOAD:+:$LD_PRELOAD}"
ulimit -s 65536 2>/dev/null
exec box86 "${WINE_DIR:-/root/wine}/bin/wine" "$@"
