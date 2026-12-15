#!/bin/bash
# build-component.sh - build the Windows-programs lab as a ready-made component tarball, on the build host
# in Docker, so the unit never compiles anything and carries no build tools. Run from WSL or Git Bash with
# Docker running. Two container stages, both driven by this one file:
#   1. an amd64 container builds the Windows (PE) files, the patched Wine DLLs and wincd-define.exe; a PE file
#      does not depend on the machine that compiled it, so native speed is free here;
#   2. an armhf container (qemu on an x86 host) builds box86, VirtualGL and the preloads into a staging
#      directory with DESTDIR, so everything their install steps write is captured, then debootstraps a
#      clean minbase tree, installs only RUNTIME_PACKAGES, copies the staged outputs and Wine in, checks
#      with ldd that nothing is missing and that no build tool came along, and packs the tree. With
#      --sources the same container then fetches the Debian source of every installed package, and the
#      pinned box86, VirtualGL and Wine sources are saved beside it: the licence source offer has to
#      correspond to the binaries, so it comes from the same run.
# The pins and package lists are in pins.sh. No Wine prefix is made: that happens on the unit.
# Output in --out: winlab-rpi4.tar (the root filesystem tree, numeric owners; it holds winlab/component.id too),
# winlab.id (a hash of every
# pin, patch, source and script that went in, and of the package list), packages.list (name, version,
# source package, source version of each installed package).
# Usage: build-component.sh --out DIR [--sources DIR]
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)

# ---------------------------------------------------------------------------------------------------------
# stage 1, inside the amd64 container: /src is this folder, /x86 receives the results.
inside_x86() {
    export SRC=/src DEBIAN_FRONTEND=noninteractive
    # shellcheck disable=SC1090,SC1091  # SRC differs between the unit and the container
    . "$SRC/pins.sh"
    apt-get update -q
    apt-get install -y -q --no-install-recommends build-essential git curl ca-certificates xz-utils \
        gcc-mingw-w64-i686-win32 flex bison
    i686-w64-mingw32-gcc -O2 -Wall -Wextra -s -o /x86/wincd-define.exe "$SRC/wincd-define.c"
    curl -fsSL -o "/x86/wine-$WINE_VER.tar.xz" "$WINE_SRC_URL"
    echo "$WINE_SRC_SHA  /x86/wine-$WINE_VER.tar.xz" | sha256sum -c --quiet
    mkdir -p /build/wine/build
    tar -xJf "/x86/wine-$WINE_VER.tar.xz" -C /build/wine --strip-components=1
    git -C /build/wine apply "${WINE_PATCHES[@]}"
    # Only the patched PE DLLs (PE_DLLS) are built; the tools they need come from the same configure.
    local dll paths=()
    for dll in "${PE_DLLS[@]}"; do
        paths+=("dlls/$dll/i386-windows/$dll.dll")
    done
    (cd /build/wine/build \
        && ../configure -q --enable-archs=i386 --without-x --without-freetype --disable-tests \
        && make -j"$(nproc)" "${paths[@]}")
    for dll in "${PE_DLLS[@]}"; do
        i686-w64-mingw32-strip -o "/x86/$dll.dll" "/build/wine/build/dlls/$dll/i386-windows/$dll.dll"
    done
}

# ---------------------------------------------------------------------------------------------------------
# stage 2, inside the armhf container: /src is this folder, /x86 holds stage 1, /out the results,
# /sources (only with --sources) the source offer.
inside_armhf() {
    export SRC=/src DEBIAN_FRONTEND=noninteractive
    # shellcheck disable=SC1090,SC1091  # SRC differs between the unit and the container
    . "$SRC/pins.sh"
    local STAGE=/build/stage RT=/build/rt
    local MIRROR=http://deb.debian.org/debian

    apt-get update -q
    apt-get install -y -q --no-install-recommends "${BUILD_PACKAGES[@]}" debootstrap ca-certificates curl \
        xz-utils

    # box86: the pinned commit, archived untouched for the source offer before the patches go on.
    mkdir -p /build/src /build/offer "$STAGE"
    git clone -q "$BOX86_URL" /build/src/box86
    git -C /build/src/box86 checkout -q "$BOX86_COMMIT"
    git -C /build/src/box86 archive --format=tar --prefix="box86-$BOX86_COMMIT/" "$BOX86_COMMIT" \
        | gzip -9 > "/build/offer/box86-$BOX86_COMMIT.tar.gz"
    git -C /build/src/box86 apply "${BOX86_PATCHES[@]}"
    mkdir /build/src/box86/build
    (cd /build/src/box86/build \
        && cmake .. -DRPI4=1 -DCMAKE_BUILD_TYPE=RelWithDebInfo && make -j"$(nproc)" \
        && make install DESTDIR="$STAGE")

    git clone -q --depth 1 -b "$VGL_TAG" "$VGL_URL" /build/src/virtualgl
    if [ "$(git -C /build/src/virtualgl rev-parse HEAD)" != "$VGL_COMMIT" ]; then
        echo "build-component.sh: VirtualGL $VGL_TAG is not commit $VGL_COMMIT" >&2
        exit 1
    fi
    git -C /build/src/virtualgl archive --format=tar --prefix="virtualgl-$VGL_TAG/" HEAD \
        | gzip -9 > "/build/offer/virtualgl-$VGL_TAG.tar.gz"
    git -C /build/src/virtualgl apply "${VGL_PATCHES[@]}"
    mkdir /build/src/virtualgl/build
    (cd /build/src/virtualgl/build \
        && cmake .. -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/opt/VirtualGL -DVGL_FAKEOPENCL=0 \
            -DVGL_USEXV=0 -DVGL_FAKEXCB=0 -DTJPEG_LIBRARY=-lturbojpeg -DTJPEG_INCLUDE_DIR=/usr/include \
        && make -j"$(nproc)" && make install DESTDIR="$STAGE")

    mkdir -p "$STAGE/usr/local/lib" "$STAGE/usr/local/bin"
    gcc -O2 -Wall -shared -fPIC -o "$STAGE/usr/local/lib/growstack.so" "$SRC/growstack.c"
    gcc -O2 -Wall -shared -fPIC -o "$STAGE/usr/local/lib/noaffinity.so" "$SRC/noaffinity.c"
    gcc -O2 -Wall -Wextra -o "$STAGE/usr/local/bin/wincue" "$SRC/wincue.c"

    # The runtime tree: a clean minbase system with only RUNTIME_PACKAGES on top.
    debootstrap --arch=armhf --variant=minbase bookworm "$RT" "$MIRROR"
    mount -t proc proc "$RT/proc"
    mount --bind /dev "$RT/dev"
    trap 'umount "$RT/dev" "$RT/proc" 2>/dev/null || true' EXIT
    # A service must not start while the tree is being built.
    printf '#!/bin/sh\nexit 101\n' > "$RT/usr/sbin/policy-rc.d"
    chmod 755 "$RT/usr/sbin/policy-rc.d"
    # debootstrap writes only the release suite; the security and updates suites carry the fixes the image
    # of the same day would get, and are the suites the source download below also sees.
    cat > "$RT/etc/apt/sources.list" <<LIST
deb $MIRROR bookworm main
deb $MIRROR bookworm-updates main
deb http://deb.debian.org/debian-security bookworm-security main
LIST
    cat /etc/resolv.conf > "$RT/etc/resolv.conf"
    chroot "$RT" apt-get update -q
    chroot "$RT" apt-get dist-upgrade -y -q
    chroot "$RT" apt-get install -y -q --no-install-recommends "${RUNTIME_PACKAGES[@]}"

    # Staged build outputs, then Wine with the rebuilt PE DLLs, the wrappers and the X config. get-wine
    # fetches into /root/dl of this container, which is not part of the tree.
    cp -a "$STAGE"/. "$RT"/
    sh "$SRC/get-wine.sh" "$WINE_VER" /build/wine "${WINE_SHA[@]}"
    rm -rf "${RT:?}/root/wine"
    mv /build/wine "$RT/root/wine"
    local dll pe stock_sum
    for dll in "${PE_DLLS[@]}"; do
        pe=$RT/root/wine/lib/wine/i386-windows/$dll.dll
        stock_sum=$(sha256sum "$pe" | cut -d' ' -f1)
        cp "/x86/$dll.dll" "$pe"
        if [ "$stock_sum" = "$(sha256sum "$pe" | cut -d' ' -f1)" ]; then
            echo "build-component.sh: the rebuilt $dll.dll equals the WineHQ one" >&2
            exit 1
        fi
    done
    install -m 755 /x86/wincd-define.exe "$RT/usr/local/lib/wincd-define.exe"
    install -m 755 "$SRC/wine.sh" "$RT/usr/local/bin/wine"
    install -m 755 "$SRC/wineserver.sh" "$RT/usr/local/bin/wineserver"
    install -m 755 "$SRC/get-wine.sh" "$RT/usr/local/bin/get-wine"
    install -m 755 "$SRC/xstart.sh" "$RT/usr/local/bin/xstart"
    install -m 755 "$SRC/winsession.sh" "$RT/usr/local/bin/winsession"
    install -m 755 "$SRC/winentries.sh" "$RT/usr/local/bin/winentries"
    install -m 755 "$SRC/wincd.sh" "$RT/usr/local/bin/wincd"
    install -m 644 "$SRC/xorg-fbdev.conf" "$RT/etc/X11/xorg-fbdev.conf"
    # The prefix is made on the unit; this is the registry file it imports.
    mkdir -p "$RT/usr/local/share/winlab"
    install -m 644 "$SRC/prefix.reg" "$RT/usr/local/share/winlab/prefix.reg"
    install -m 644 "$SRC/backup.d/winecellar-bottles.item" "$RT/usr/local/share/winlab/winecellar-bottles.item"
    # The unit-side scripts travel in the tree, so arca-winlab (rootfs/board/rpi4/overlay/usr/sbin) installs from the tar alone.
    mkdir -p "$RT/usr/local/share/winlab/unit"
    for f in run.sh play.sh win.sh folder.sh; do
        install -m 755 "$SRC/$f" "$RT/usr/local/share/winlab/unit/$f"
    done

    # The ids chroot-setup.sh compares, so a later run of it on the unit skips these builds.
    echo "$BOX86_COMMIT $(sha256sum "${BOX86_PATCHES[@]}" | cut -d' ' -f1 | tr '\n' ' ')" \
        > "$RT/usr/local/lib/box86.id"
    echo "$VGL_COMMIT $(sha256sum "${VGL_PATCHES[@]}" | cut -d' ' -f1 | tr '\n' ' ')" \
        > "$RT/opt/VirtualGL/.id"
    echo "$WINE_SRC_SHA $(sha256sum "${WINE_PATCHES[@]}" | cut -d' ' -f1 | tr '\n' ' ')" \
        > "$RT/root/wine/pe-dlls.id"

    # Checks: every library resolves, and nothing used only for building is in the tree.
    local bad=0 f out forbidden
    for f in "$RT/usr/local/bin/box86" "$RT"/opt/VirtualGL/bin/* "$RT"/opt/VirtualGL/lib*/*.so* \
             "$RT"/usr/local/lib/*.so; do
        if [ ! -f "$f" ] || [ -L "$f" ]; then continue; fi
        out=$(chroot "$RT" ldd "${f#"$RT"}" 2>&1 || true)
        case $out in *"not a dynamic executable"*) continue ;; esac
        if printf '%s\n' "$out" | grep -q 'not found'; then
            echo "build-component.sh: unresolved libraries in ${f#"$RT"}:" >&2
            printf '%s\n' "$out" | grep 'not found' >&2
            bad=1
        fi
    done
    chroot "$RT" box86 -v
    # shellcheck disable=SC2016  # dpkg-query format, not a shell expansion
    # cpp stays: x11-xserver-utils (xset, xrdb) depends on it, and it is a preprocessor, not a compiler.
    forbidden=$(chroot "$RT" dpkg-query -W -f='${Package}\n' \
        | grep -E '^(gcc|g\+\+|make|cmake|git|python3|build-essential|flex|bison|binutils|gcc-mingw.*|.*-dev)(-[0-9.]+)?$' \
        || true)
    if [ -n "$forbidden" ]; then
        echo "build-component.sh: build packages in the runtime tree: $forbidden" >&2
        bad=1
    fi
    if [ "$bad" != 0 ]; then
        exit 1
    fi

    # Cleaning removes no package, so the list is taken now.
    # shellcheck disable=SC2016  # dpkg-query format, not a shell expansion
    chroot "$RT" dpkg-query -W -f='${binary:Package}\t${Version}\t${source:Package}\t${source:Version}\n' \
        | sort > /out/packages.list
    chroot "$RT" apt-get clean
    rm -f "${RT:?}/usr/sbin/policy-rc.d" "${RT:?}/etc/resolv.conf"
    rm -rf "${RT:?}"/var/lib/apt/lists/* "${RT:?}"/var/cache/apt/*.bin "${RT:?}"/var/cache/apt/archives/*.deb \
        "${RT:?}"/var/log/apt/* "${RT:?}"/var/log/dpkg.log "${RT:?}"/var/log/alternatives.log \
        "${RT:?}"/tmp/* "${RT:?}"/root/.wine

    # Trim what a running Wine session never reads. Documentation beyond each package's copyright file
    # (the licence duty) and the translated message catalogues are not used at run time, and they are
    # where most third-party example paths and vendor names sat that the release leak gate counts. The
    # VirtualGL manual goes the same way; its licence texts stay. The three Boost runtime packages that
    # innoextract pulls in ship one 2 MB copyright file each, identical; the second and third become
    # links to the first, the way Debian links documentation directories of one source package.
    # A package whose doc directory is a link to another package's keeps that link: it is how it names its copyright.
    find "$RT/usr/share/doc" \( -type f -o \( -type l ! -xtype d \) \) ! -name copyright -delete
    find "$RT/usr/share/doc" -mindepth 1 -type d -empty -delete
    rm -rf "${RT:?}"/usr/share/locale/*
    find "$RT/opt/VirtualGL/doc" -type f ! -name 'LICENSE*' ! -name 'LGPL*' -delete
    local first="" c
    for c in "$RT"/usr/share/doc/libboost-*/copyright; do
        if [ ! -f "$c" ] || [ -L "$c" ]; then continue; fi
        if [ -z "$first" ]; then
            first=$c
        elif cmp -s "$first" "$c"; then
            ln -sf "../$(basename "$(dirname "$first")")/copyright" "$c"
        fi
    done
    umount "$RT/dev" "$RT/proc"
    trap - EXIT

    # winlab.id: every input that decides what is in the tar.
    (
        cd "$SRC"
        sha256sum pins.sh build-component.sh growstack.c noaffinity.c wincue.c wincd-define.c wine.sh wineserver.sh \
            get-wine.sh xstart.sh winsession.sh winentries.sh wincd.sh xorg-fbdev.conf prefix.reg \
            run.sh play.sh win.sh folder.sh backup.d/winecellar-bottles.item
        for f in "${BOX86_PATCHES[@]}" "${VGL_PATCHES[@]}" "${WINE_PATCHES[@]}"; do
            sha256sum "$(basename "$f")"
        done
        sha256sum /out/packages.list | cut -d' ' -f1
    ) | sha256sum | cut -d' ' -f1 > /out/winlab.id
    # The tree carries its own id, so the unit can say which component it holds without the build output.
    install -m 644 /out/winlab.id "$RT/usr/local/share/winlab/component.id"

    tar --numeric-owner -C "$RT" -cf /out/winlab-rpi4.tar .

    if [ -d /sources ]; then
        # deb-src for the same mirror, then one download per source package at the installed version.
        sed -i 's/^Types: deb$/Types: deb deb-src/' /etc/apt/sources.list.d/debian.sources
        apt-get update -q
        (cd /sources && cut -f3,4 /out/packages.list | sort -u | tr '\t' '=' | while read -r s; do
            apt-get source --download-only -q -o APT::Sandbox::User=root "$s"
        done)
        cp /build/offer/*.tar.gz "/x86/wine-$WINE_VER.tar.xz" /sources/
        cp "${BOX86_PATCHES[@]}" "${VGL_PATCHES[@]}" "${WINE_PATCHES[@]}" /sources/
    fi
}

# ---------------------------------------------------------------------------------------------------------
case "${1:-}" in
    --inside-x86) inside_x86; exit ;;
    --inside-armhf) inside_armhf; exit ;;
esac

OUT=
SOURCES=
while [ $# -gt 0 ]; do
    case $1 in
        --out) OUT=${2:?--out needs a directory}; shift 2 ;;
        --sources) SOURCES=${2:?--sources needs a directory}; shift 2 ;;
        -h|--help)
            sed -n '2,/^set -euo/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'
            exit 0 ;;
        *) echo "build-component.sh: unknown argument $1" >&2; exit 2 ;;
    esac
done
if [ -z "$OUT" ]; then
    echo "usage: build-component.sh --out DIR [--sources DIR]" >&2
    exit 2
fi
command -v docker >/dev/null || { echo "build-component.sh: docker is missing" >&2; exit 1; }

# A bind mount needs a path Docker understands: Windows form under Git Bash, as it is under WSL.
hostpath() {
    if command -v cygpath >/dev/null; then cygpath -m "$1"; else realpath "$1"; fi
}
# Git Bash would otherwise rewrite the container paths in the arguments below.
export MSYS_NO_PATHCONV=1
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
X86=$OUT/.x86
rm -rf "${X86:?}"
mkdir -p "$X86"
MOUNT_SRC=()
if [ -n "$SOURCES" ]; then
    mkdir -p "$SOURCES"
    MOUNT_SRC=(-v "$(hostpath "$SOURCES"):/sources")
fi

echo "build-component.sh: stage 1 (amd64: patched Wine DLLs, wincd-define.exe)"
docker run --rm --platform linux/amd64 -v "$(hostpath "$HERE"):/src:ro" -v "$(hostpath "$X86"):/x86" \
    debian:bookworm bash /src/build-component.sh --inside-x86
echo "build-component.sh: stage 2 (armhf: box86, VirtualGL, runtime tree)"
docker run --rm --privileged --platform linux/arm/v7 -v "$(hostpath "$HERE"):/src:ro" \
    -v "$(hostpath "$X86"):/x86:ro" -v "$(hostpath "$OUT"):/out" "${MOUNT_SRC[@]}" \
    debian:bookworm bash /src/build-component.sh --inside-armhf
rm -rf "${X86:?}"
echo "build-component.sh: wrote $OUT/winlab-rpi4.tar, winlab.id, packages.list"
