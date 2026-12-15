#!/bin/bash
# chroot-setup.sh - inside the lab chroot, run by setup.sh from /root/winlab-src: Debian packages, box86
# (with local patches) and VirtualGL (with a local patch) built from pinned commits, the native preloads,
# i386 Wine from WineHQ checked against pinned hashes with its ddraw.dll and d2d1.dll rebuilt from the
# same version's source and local patches, the wrappers, the X config, and a Wine prefix with the lab
# defaults. A second run skips the builds, the Wine download and the prefix creation when they are already
# in place.
set -euo pipefail

SRC=/root/winlab-src
# shellcheck disable=SC1090,SC1091  # SRC differs between the unit and the container
. "$SRC/pins.sh"

export DEBIAN_FRONTEND=noninteractive
apt-get update -q
apt-get install -y -q --no-install-recommends "${BUILD_PACKAGES[@]}" "${RUNTIME_PACKAGES[@]}"

BOX86_ID="$BOX86_COMMIT $(sha256sum "${BOX86_PATCHES[@]}" | cut -d' ' -f1 | tr '\n' ' ')"
if [ "$(cat /usr/local/lib/box86.id 2>/dev/null)" != "$BOX86_ID" ]; then
    rm -rf /root/src/box86
    mkdir -p /root/src
    git clone -q "$BOX86_URL" /root/src/box86
    git -C /root/src/box86 checkout -q "$BOX86_COMMIT"
    git -C /root/src/box86 apply "${BOX86_PATCHES[@]}"
    mkdir /root/src/box86/build
    (cd /root/src/box86/build && cmake .. -DRPI4=1 -DCMAKE_BUILD_TYPE=RelWithDebInfo && make -j"$(nproc)" && make install)
    echo "$BOX86_ID" > /usr/local/lib/box86.id
fi
box86 -v

VGL_ID="$VGL_COMMIT $(sha256sum "${VGL_PATCHES[@]}" | cut -d' ' -f1 | tr '\n' ' ')"
if [ "$(cat /opt/VirtualGL/.id 2>/dev/null)" != "$VGL_ID" ]; then
    rm -rf /root/src/virtualgl
    git clone -q --depth 1 -b "$VGL_TAG" "$VGL_URL" /root/src/virtualgl
    if [ "$(git -C /root/src/virtualgl rev-parse HEAD)" != "$VGL_COMMIT" ]; then
        echo "chroot-setup.sh: VirtualGL $VGL_TAG is not commit $VGL_COMMIT" >&2
        exit 1
    fi
    git -C /root/src/virtualgl apply "${VGL_PATCHES[@]}"
    mkdir /root/src/virtualgl/build
    (cd /root/src/virtualgl/build \
        && cmake .. -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/opt/VirtualGL -DVGL_FAKEOPENCL=0 \
            -DVGL_USEXV=0 -DVGL_FAKEXCB=0 -DTJPEG_LIBRARY=-lturbojpeg -DTJPEG_INCLUDE_DIR=/usr/include \
        && make -j"$(nproc)" && make install)
    echo "$VGL_ID" > /opt/VirtualGL/.id
fi

gcc -O2 -Wall -shared -fPIC -o /usr/local/lib/growstack.so "$SRC/growstack.c"
gcc -O2 -Wall -shared -fPIC -o /usr/local/lib/noaffinity.so "$SRC/noaffinity.c"
gcc -O2 -Wall -Wextra -o /usr/local/bin/wincue "$SRC/wincue.c"
i686-w64-mingw32-gcc -O2 -Wall -Wextra -s -o /usr/local/lib/wincd-define.exe "$SRC/wincd-define.c"
install -m 755 "$SRC/wine.sh" /usr/local/bin/wine
install -m 755 "$SRC/wineserver.sh" /usr/local/bin/wineserver
install -m 755 "$SRC/get-wine.sh" /usr/local/bin/get-wine
install -m 755 "$SRC/xstart.sh" /usr/local/bin/xstart
install -m 755 "$SRC/winsession.sh" /usr/local/bin/winsession
install -m 755 "$SRC/winentries.sh" /usr/local/bin/winentries
install -m 755 "$SRC/wincd.sh" /usr/local/bin/wincd
install -m 644 "$SRC/xorg-fbdev.conf" /etc/X11/xorg-fbdev.conf

if [ ! -x /root/wine/bin/wine ]; then
    # shellcheck disable=SC2153  # WINE_SHA is set in pins.sh
    get-wine "$WINE_VER" /root/wine "${WINE_SHA[@]}"
fi

# Only the patched PE DLLs are built; the tools they need come from the same configure.
PE_ID="$WINE_SRC_SHA $(sha256sum "${WINE_PATCHES[@]}" | cut -d' ' -f1 | tr '\n' ' ')"
if [ "$(cat /root/wine/pe-dlls.id 2>/dev/null)" != "$PE_ID" ]; then
    WINE_SRC=/root/dl/winehq/wine-$WINE_VER.tar.xz
    mkdir -p /root/dl/winehq
    if [ ! -f "$WINE_SRC" ]; then
        curl -fsSL -o "$WINE_SRC.part" "$WINE_SRC_URL"
        mv "$WINE_SRC.part" "$WINE_SRC"
    fi
    echo "$WINE_SRC_SHA  $WINE_SRC" | sha256sum -c --quiet
    rm -rf /root/src/wine
    mkdir -p /root/src/wine/build
    tar -xJf "$WINE_SRC" -C /root/src/wine --strip-components=1
    git -C /root/src/wine apply "${WINE_PATCHES[@]}"
    PE_PATHS=()
    for dll in "${PE_DLLS[@]}"; do
        PE_PATHS+=("dlls/$dll/i386-windows/$dll.dll")
    done
    (cd /root/src/wine/build \
        && ../configure -q --enable-archs=i386 --without-x --without-freetype --disable-tests \
        && make -j"$(nproc)" "${PE_PATHS[@]}")
    for dll in "${PE_DLLS[@]}"; do
        i686-w64-mingw32-strip -o "/root/wine/lib/wine/i386-windows/$dll.dll" \
            "/root/src/wine/build/dlls/$dll/i386-windows/$dll.dll"
    done
    echo "$PE_ID" > /root/wine/pe-dlls.id
    rm -rf /root/src/wine
fi
wine --version

if [ ! -f /root/.wine/system.reg ]; then
    # No Mono or Gecko prompt; the lab installs neither.
    WINEDLLOVERRIDES="mscoree,mshtml=" wine wineboot -i
fi
wine reg import 'Z:\root\winlab-src\prefix.reg'
wineserver -w
echo "chroot-setup.sh: done"
