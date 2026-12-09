#!/bin/bash
# chroot-setup.sh - inside the lab chroot, run by setup.sh from /root/winlab-src: Debian packages, box86
# (with local patches) and VirtualGL (with a local patch) built from pinned commits, the native preloads,
# i386 Wine from WineHQ checked against pinned hashes with its ddraw.dll and d2d1.dll rebuilt from the
# same version's source and local patches, the wrappers, the X config, and a Wine prefix with the lab
# defaults. A second run skips the builds, the Wine download and the prefix creation when they are already
# in place.
set -euo pipefail

SRC=/root/winlab-src
BOX86_URL=https://github.com/ptitSeb/box86
# v0.3.8-32-gbb716a2a: the v0.3.8 tag stops on an FS-prefixed TEST with an immediate that Wine 11 executes.
BOX86_COMMIT=bb716a2a6576cc06da811bf55e31e2f6f03b7596
BOX86_PATCHES=(
    # Wraps the time64 epoll_pwait2 entry point, which the Wine 11 wineserver calls and box86 lacks.
    "$SRC/box86-epoll-pwait2.patch"
    # Keeps the emulated registers and flags of a dynarec block intact across a guest signal handler, so a
    # program whose sound library suspends its main thread many times a second does not get corrupt flags.
    "$SRC/box86-signal-emu-state.patch"
    # Makes the memory-tracking locks recognisable as the interrupted thread's own at signal entry, so a
    # signal that lands while one is being taken no longer leaves the handler waiting on its own thread.
    "$SRC/box86-custommem-lock.patch"
    # Reports a read of a page without access as a read, not a write, to the x86 side, so a program that
    # loads files into reserved memory from its access-violation handler sees the right access.
    "$SRC/box86-fault-read-write.patch"
)
# VirtualGL 3.1.5: GLX on the V3D render node through its EGL back end.
VGL_URL=https://github.com/VirtualGL/virtualgl
VGL_TAG=3.1.5
VGL_COMMIT=d045fcf1777e7b47913ea363d14f71b1fb26b2b9
VGL_PATCHES=(
    # VGL_READBACK=async: a reader thread reads each finished frame while the program renders the next.
    "$SRC/virtualgl-async-readback.patch"
)
WINE_VER=9.0
# sha256 of the WineHQ bookworm debs of WINE_VER: wine-stable-i386, wine-stable.
WINE_SHA=(e4fa2fa0869475988a1b847bac0f8a579a6369bd8db763e1f003cb6162df4669
          5ecf5899550b4e809ebf1698c9dc2c30629509b8f0f177d56f62796835b8f95d)
WINE_SRC_URL=https://dl.winehq.org/wine/source/9.0/wine-9.0.tar.xz
WINE_SRC_SHA=7cfd090a5395f5b76d95bb5defac8a312c8de4c070c1163b8b58da38330ca6ee
WINE_PATCHES=(
    # In exclusive mode, while one of the program's own windows is in front of its DirectDraw window, ddraw
    # draws the primary into each of the program's windows above that window instead of the screen DC, which
    # a virtual desktop clips by every top-level window, and skips the read-back from the screen.
    "$SRC/wine-ddraw-popup-windows.patch"
    # d2d1 rasterizes only the part of a glyph run on the render target, so a zoomed run stays within the
    # 4096-pixel texture limit of V3D's GL driver.
    "$SRC/wine-d2d1-glyph-clip.patch"
    # d2d1 Tessellate and Widen (without dashes) for every geometry, GetWidenedBounds, GetBounds and
    # Simplify of ellipses and rounded rectangles, Simplify of groups, and ellipse CombineWithGeometry for
    # union and xor.
    "$SRC/wine-d2d1-geometry.patch"
    # d2d1 ID2D1Mesh with its tessellation sink, and FillMesh.
    "$SRC/wine-d2d1-mesh.patch"
)

PACKAGES=(
    # building box86 and the preload
    git cmake build-essential python3
    # building the CD helper, a Windows program (wincd-define), and Wine's ddraw and d2d1
    gcc-mingw-w64-i686-win32 flex bison
    # bare Xorg on the framebuffer, Mesa (llvmpipe)
    xserver-xorg-core xserver-xorg-video-fbdev xserver-xorg-input-evdev xinit x11-xserver-utils xauth
    libgl1 libgl1-mesa-dri libegl1 libgles2 mesa-utils
    # building VirtualGL
    libturbojpeg0-dev libx11-dev libxext-dev libxtst-dev libgl-dev libglu1-mesa-dev libegl-dev
    libopengl-dev libopengl0 libglx-dev
    # the native libraries box86 wraps for Wine
    libx11-6 libxext6 libxrender1 libxrandr2 libxcursor1 libxi6 libxinerama1 libxcomposite1 libxfixes3
    libxxf86vm1 libfreetype6 libfontconfig1 fonts-dejavu-core libasound2 libasound2-plugins
    libsdl2-2.0-0 libgnutls30 libdbus-1-3 libudev1
    # fetching and unpacking programs, scripted input
    curl ca-certificates cabextract unzip xz-utils p7zip-full unshield xdotool
    # the Windows Games folder: tile icons from shortcut icons and programs
    imagemagick icoutils
    # winsession install: the programs an Inno Setup installer carries
    innoextract
)

export DEBIAN_FRONTEND=noninteractive
apt-get update -q
apt-get install -y -q --no-install-recommends "${PACKAGES[@]}"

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
    get-wine "$WINE_VER" /root/wine "${WINE_SHA[@]}"
fi

# Only the patched PE DLLs are built; the tools they need come from the same configure.
PE_DLLS=(ddraw d2d1)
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
