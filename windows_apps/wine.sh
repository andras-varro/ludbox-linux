#!/bin/bash
# wine.sh - installed as /usr/local/bin/wine in the lab chroot: run the x86 Wine loader under box86.
# The native preloads pre-grow the main stack before Wine reserves the address space around it
# (growstack.c) and ignore CPU affinity requests (noaffinity.c); the wineserver that wine starts inherits
# both. The malloc settings keep the large buffers that native GL code allocates and frees every frame in
# the heap, so their pages are not mapped and zeroed again each time. WINE_DIR selects another unpacked
# build (get-wine.sh).
export WINEPREFIX="${WINEPREFIX:-/root/.wine}" WINEARCH=win32 BOX86_NOBANNER="${BOX86_NOBANNER:-1}"
export GROWSTACK_MB="${GROWSTACK_MB:-48}"
export LD_PRELOAD="/usr/local/lib/growstack.so:/usr/local/lib/noaffinity.so${LD_PRELOAD:+:$LD_PRELOAD}"
export GLIBC_TUNABLES="${GLIBC_TUNABLES:-glibc.malloc.arena_max=1:glibc.malloc.mmap_threshold=4194304:glibc.malloc.trim_threshold=67108864}"
ulimit -s 65536 2>/dev/null
exec box86 "${WINE_DIR:-/root/wine}/bin/wine" "$@"
