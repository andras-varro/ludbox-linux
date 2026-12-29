#!/bin/bash
# build-component.sh - build the Windows-programs lab as a ready-made component tarball, on the build host
# in Docker, so the unit never compiles anything and carries no build tools. Run from WSL or Git Bash with
# Docker running. The container stages, all driven by this one file:
#   1. two amd64 containers build the Windows (PE) files: one the patched Wine DLLs and wincd-define.exe, the
#      other otvdm (a 16-bit Windows emulator, MinGW) and our winevdm.exe stand-in; a PE file
#      does not depend on the machine that compiled it, so native speed is free here;
#   1c. an amd64 container cross-builds Mesa's d3dadapter9 (Gallium Nine, with the V3D driver) for armhf, and
#   1d. an i386 container (through linux32) builds the Nine bridge, the d3d9.dll that hands Direct3D 9 to it,
#      as a 32-bit winelib, and fetches d3d8to9, the d3d8.dll that hands Direct3D 8 to the bridge, and
#   1e. a second i386 container builds the patched Unix part of Wine's win32u the same way: box86 runs both as
#      x86 code, so none of the three needs qemu;
#   2. an armhf container (qemu on an x86 host) builds box86, VirtualGL and the preloads into a staging
#      directory with DESTDIR, so everything their install steps write is captured, then debootstraps a
#      clean minbase tree, installs only RUNTIME_PACKAGES, copies the staged outputs and Wine in, checks
#      with ldd that nothing is missing and that no build tool came along, and packs the tree. With
#      --sources the same container then fetches the Debian source of every installed package, and the
#      pinned box86, VirtualGL, Wine, Mesa and Nine sources are saved beside it: the licence source offer has
#      to correspond to the binaries, so it comes from the same run (otvdm: its source at the pinned commit).
# The pins and package lists are in pins.sh. No Wine prefix is made: that happens on the unit.
# Output in --out: winlab-rpi4.tar (the root filesystem tree, numeric owners; it holds winlab/component.id too),
# winlab.id (a hash of every
# pin, patch, source and script that went in, and of the package list), winlab.commit (the git commit this was built from,
# plus -dirty when windows_apps/ had uncommitted changes; build-env/winlab-fresh.sh refuses a release whose windows_apps/ differs from it),
# packages.list (name, version,
# source package, source version of each installed package).
# --lav-src DIR is for a network that cannot reach the upstream host of the FFmpeg and libbluray sources: where DIR
# holds <name>.bundle (a git bundle) for LAVFilters, FFmpeg-LAV or libbluray-LAV, that source is cloned from the
# bundle (mounted read-only) instead of its URL. The pinned commit must be in the bundle, and the archive is made from it.
# Usage: build-component.sh --out DIR [--sources DIR] [--lav-src DIR]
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
    dpkg-divert --quiet --rename --divert /usr/bin/i686-w64-mingw32-as.real --add /usr/bin/i686-w64-mingw32-as
    install -m 755 "$SRC/mingw-as-load.sh" /usr/bin/i686-w64-mingw32-as
    # Only the patched PE DLLs (PE_DLLS) are built; the tools they need come from the same configure.
    local dll paths=() built left
    for dll in "${PE_DLLS[@]}"; do
        paths+=("dlls/$dll/i386-windows/$dll.dll")
    done
    (cd /build/wine/build \
        && ../configure -q --enable-archs=i386 --without-x --without-freetype --disable-tests \
        && make -j"$(nproc)" "${paths[@]}")
    # libgcc is linked in prebuilt; its helpers are never exported, so their store-form moves are left.
    i686-w64-mingw32-nm -g --defined-only "$(i686-w64-mingw32-gcc -print-libgcc-file-name)" 2>/dev/null \
        | awk '$2 == "T" { print $3 }' > /build/libgcc.syms
    for dll in "${PE_DLLS[@]}"; do
        built=/build/wine/build/dlls/$dll/i386-windows/$dll.dll
        i686-w64-mingw32-strip -o "/x86/$dll.dll" "$built"
        # Code that reached no assembler through mingw-as-load.sh shows up as store-form register moves.
        left=$(i686-w64-mingw32-objdump -d -j .text "$built" | awk '
            NR == FNR { lib["<" $1 ">:"] = 1; next }
            /^[0-9a-f]+ <.*>:$/ { inlib = ($2 in lib); next }
            !inlib && /^ *[0-9a-f]+:\t(66 )?8[89] [c-f][0-9a-f] +\tmov / { n++ }
            END { print n + 0 }' /build/libgcc.syms -)
        if [ "$left" != 0 ]; then
            echo "build-component.sh: $dll.dll has $left register-to-register moves in store form outside libgcc" >&2
            exit 1
        fi
    done
}

# ---------------------------------------------------------------------------------------------------------
# stage 1b, inside a second amd64 container: otvdm (MinGW, i686) and the winevdm shim. /src is this folder,
# /x86 receives /x86/otvdm (the release layout: otvdm.exe, otvdmw.exe, libwine.dll, otvdm.ini and LICENSE at
# the top, the 16-bit modules in dll/, dummy files in WINDOWS/), /x86/winevdm.exe and the source archive.
inside_otvdm() {
    export SRC=/src DEBIAN_FRONTEND=noninteractive
    # shellcheck disable=SC1090,SC1091  # SRC differs between the unit and the container
    . "$SRC/pins.sh"
    dpkg --add-architecture i386
    apt-get update -q
    # wine runs convspec, a Windows program that generates files during the build; gcc-multilib builds the
    # native widl (the cross-built widl.exe hangs under Wine on ole2/ifs.idl).
    apt-get install -y -q --no-install-recommends ca-certificates git cmake gcc gcc-multilib libc6-dev \
        libc6-dev-i386 make flex bison gcc-mingw-w64-i686-win32 g++-mingw-w64-i686-win32 \
        binutils-mingw-w64-i686 wine wine32 xauth
    # cmake calls a plain "as --32", which must be the MinGW assembler; vm86 links -lPsapi; the sources
    # include <Windows.h>
    ln -sf /usr/bin/i686-w64-mingw32-as /usr/local/bin/as
    ln -sf /usr/i686-w64-mingw32/lib/libpsapi.a /usr/i686-w64-mingw32/lib/libPsapi.a
    mkdir /inc && ln -s /usr/share/mingw-w64/include/windows.h /inc/Windows.h
    i686-w64-mingw32-gcc -Os -Wall -Wextra -mwindows -static -s -o /x86/winevdm.exe "$SRC/winevdm-shim.c"

    mkdir -p /build
    git config --global --add safe.directory '*'
    git clone -q "$OTVDM_URL" /build/otvdm
    git -C /build/otvdm checkout -q "$OTVDM_COMMIT"
    git -C /build/otvdm archive --format=tar --prefix="otvdm-$OTVDM_COMMIT/" "$OTVDM_COMMIT" \
        | gzip -9 > "/x86/otvdm-$OTVDM_COMMIT.tar.gz"
    git -C /build/otvdm apply --whitespace=nowarn "${OTVDM_PATCHES[@]}"
    # The native widl needs Wine's headers and three libwine files from the same tree; -m32 matches the
    # target. PATH is reset so that gcc finds the native `as`, not the MinGW one linked into /usr/local/bin.
    (
        export PATH=/usr/bin:/bin
        mkdir -p /nw/inc && cd /nw && cp -a /build/otvdm/widl /build/otvdm/wpp /build/otvdm/wine .
        printf '#define __WINE_CONFIG_H 1\n#define PACKAGE_VERSION "1.7.35"\n#define HAVE_UNISTD_H 1\n#define HAVE_GETOPT_H 1\n#define HAVE_GETOPT_LONG 1\n#define HAVE_GETOPT_LONG_ONLY 1\n#define HAVE_FSTATVFS 1\n#define HAVE_MODE_T 1\n#define HAVE_OFF_T 1\n#define HAVE_SSIZE_T 1\n#define HAVE_PID_T 1\n#define HAVE_STRERROR 1\n#define HAVE_STRNLEN 1\n#define HAVE_STRNCASECMP 1\n#define HAVE_STRCASECMP 1\n#define HAVE_VSNPRINTF 1\n#define HAVE_SNPRINTF 1\n' > inc/config.h
        (cd widl && bison -d -p parser_ -o parser.tab.c parser.y && flex -o parser.l.c parser.l)
        (cd wpp && bison -d -p ppy_ -o ppy.tab.c ppy.y && flex -o ppl.c ppl.l)
        gcc -m32 -O1 -w -D_GNU_SOURCE -D__WINESRC__ -I/nw/inc -Iwine -Iwine/windows -Iwidl -Iwpp -o /nw/widl.native \
            widl/client.c widl/expr.c widl/hash.c widl/header.c widl/parser.l.c widl/parser.tab.c widl/proxy.c \
            widl/register.c widl/relay16.c widl/server.c widl/typegen.c widl/typelib.c widl/typetree.c widl/utils.c \
            widl/widl.c widl/write_msft.c wpp/wpp.c wpp/preproc.c wpp/ppy.tab.c wpp/ppl.c wine/string.c \
            wine/wctype.c wine/casemap.c
    )
    cat > /build/toolchain.cmake <<'TC'
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR i686)
set(CMAKE_C_COMPILER i686-w64-mingw32-gcc-win32)
set(CMAKE_CXX_COMPILER i686-w64-mingw32-g++-win32)
set(CMAKE_RC_COMPILER i686-w64-mingw32-windres)
set(CMAKE_CROSSCOMPILING_EMULATOR /build/runwine.sh)
TC
    printf '#!/bin/sh\nexport WINEPREFIX=/build/wp WINEDEBUG=-all WINEARCH=win32 DISPLAY=\nexec wine "$@"\n' > /build/runwine.sh
    chmod +x /build/runwine.sh
    export WINEPREFIX=/build/wp WINEDEBUG=-all
    wineboot -i >/dev/null 2>&1 || true
    cd /build/otvdm
    # import libraries and headers named in the case of the Windows SDK
    local L=/usr/i686-w64-mingw32/lib h b l
    ln -sf $L/libmpr.a $L/libMpr.a
    ln -sf $L/libuxtheme.a $L/libUxTheme.a
    mkdir -p /inc2
    while read -r h; do
        b=$(basename "$h")
        l=$(echo "$b" | tr '[:upper:]' '[:lower:]')
        [ "$b" = "$l" ] && continue
        if [ -e "/usr/share/mingw-w64/include/$l" ]; then ln -sf "/usr/share/mingw-w64/include/$l" "/inc2/$b"; fi
    done < <(grep -rhoE '#[[:space:]]*include[[:space:]]*[<"][A-Za-z0-9_./]+\.[hH][<">]?' --include=*.c --include=*.cpp \
                   --include=*.h . | sed -E 's/.*[<"]//; s/[">]$//' | sort -u)
    mkdir /build/b && cd /build/b
    local STATIC="-static-libgcc -static-libstdc++"
    # MinGW -O3 miscompiles otvdm (a resource lookup in krnl386 never ends). -O2 is used for vm86.dll only (the i386
    # interpreter, most of a 16-bit program's CPU time; a map click about 15% faster, measured on a Pi 400). user.exe16
    # built at -O2 hangs a 16-bit program at startup (measured 2026-12-28), so every other module stays at -O1.
    local OPT_FLAGS="-DNDEBUG -fno-strict-aliasing -fwrapv -fno-delete-null-pointer-checks"
    local OPT="-O1 $OPT_FLAGS"
    local LIBS="-lwinspool -lgdi32 -lole32 -loleaut32 -luuid -lversion"
    cmake ../otvdm -DCMAKE_TOOLCHAIN_FILE=/build/toolchain.cmake -DCMAKE_BUILD_TYPE=None \
        -DCMAKE_C_STANDARD_LIBRARIES="$LIBS" -DCMAKE_CXX_STANDARD_LIBRARIES="$LIBS" \
        -DCMAKE_EXE_LINKER_FLAGS="$STATIC" -DCMAKE_SHARED_LINKER_FLAGS="$STATIC" -DCMAKE_MODULE_LINKER_FLAGS="$STATIC" \
        -DCMAKE_C_FLAGS="$OPT -DNONAMELESSUNION -I/inc -I/inc2" -DCMAKE_CXX_FLAGS="$OPT -DNONAMELESSUNION -I/inc -I/inc2" >/dev/null
    # widl_build() runs widl.exe directly: build the cross widl, then replace it with a wrapper for the native
    # one. Done again before each make pass, because configuring again links widl.exe again.
    wrap_widl() {
        make widl >/dev/null 2>&1
        [ -f widl-cross.exe ] && rm -f widl.exe
        [ -f widl.exe ] && mv widl.exe widl-cross.exe
        printf '#!/bin/sh\nexec /nw/widl.native "$@"\n' > widl.exe
        chmod +x widl.exe
        touch widl.exe
    }
    wrap_widl
    make -k -j"$(nproc)" > /x86/otvdm-make.log 2>&1 || true
    # wow32.dll must exist before user, gdi and the others link against it: a second pass
    cp wow32.dll /build/wow32-imp.dll
    cmake . -DCMAKE_C_STANDARD_LIBRARIES="$LIBS /build/wow32-imp.dll" >/dev/null
    wrap_widl
    make -k -j"$(nproc)" > /x86/otvdm-make2.log 2>&1 || true
    # vm86.dll again, from a second build directory at -O2
    local OPT2="-O2 $OPT_FLAGS"
    mkdir /build/b2 && cd /build/b2
    cmake ../otvdm -DCMAKE_TOOLCHAIN_FILE=/build/toolchain.cmake -DCMAKE_BUILD_TYPE=None \
        -DCMAKE_C_STANDARD_LIBRARIES="$LIBS" -DCMAKE_CXX_STANDARD_LIBRARIES="$LIBS" \
        -DCMAKE_EXE_LINKER_FLAGS="$STATIC" -DCMAKE_SHARED_LINKER_FLAGS="$STATIC" -DCMAKE_MODULE_LINKER_FLAGS="$STATIC" \
        -DCMAKE_C_FLAGS="$OPT2 -DNONAMELESSUNION -I/inc -I/inc2" -DCMAKE_CXX_FLAGS="$OPT2 -DNONAMELESSUNION -I/inc -I/inc2" >/dev/null
    wrap_widl
    make -j"$(nproc)" vm86 > /x86/otvdm-make-vm86.log 2>&1 \
        || { echo "build-component.sh: the -O2 vm86.dll did not build" >&2; exit 1; }
    cp -f /build/b2/vm86.dll /build/b/vm86.dll
    cd /build/b

    # The release layout. The hypervisor modules (gvm, haxmvm, whpxvm) are Windows-only and are left out.
    local OT=/x86/otvdm f n
    mkdir -p "$OT/dll"
    while read -r f; do
        case $(basename "$f") in
            otvdm.exe|otvdmw.exe|libwine.dll) cp "$f" "$OT/" ;;
            *) cp "$f" "$OT/dll/" ;;
        esac
    done < <(find . -maxdepth 1 -type f \( -name '*.exe' -o -name '*.dll' -o -name '*16' \) ! -name 'widl*' \
                 ! -name convspec.exe ! -name gvm.dll ! -name haxmvm.dll ! -name whpxvm.dll)
    for f in otvdm.exe otvdmw.exe libwine.dll; do
        [ -f "$OT/$f" ] || { echo "build-component.sh: otvdm did not build $f" >&2; exit 1; }
    done
    [ "$(find "$OT/dll" -type f | wc -l)" -ge 40 ] || { echo "build-component.sh: otvdm built too few modules" >&2; exit 1; }
    cp /build/otvdm/otvdm.ini /build/otvdm/LICENSE "$OT/"
    mkdir -p "$OT/WINDOWS/SYSTEM" "$OT/WINDOWS/SYSTEM32"
    for n in AVIFILE.DLL COMM.DRV COMMDLG.DLL COMPOBJ.DLL CTL3D.DLL CTL3DV2.DLL DDEML.DLL DISPLAY.DRV GDI.EXE \
             KEYBOARD.DRV KRNL286.EXE KRNL386.EXE LZEXPAND.DLL MMSYSTEM.DLL MOUSE.DRV MSACM.DLL MSVIDEO.DLL \
             NDDEAPI.DLL OLE2.DLL OLE2CONV.DLL OLE2DISP.DLL OLE2NLS.DLL OLE2PROX.DLL OLE2THK.DLL OLECLI.DLL \
             OLESVR.DLL SHELL.DLL SOUND.DRV STORAGE.DLL SYSTEM.DRV TOOLHELP.DLL USER.EXE VER.DLL WIFEMAN.DLL \
             WIN87EM.DLL WING.DLL WINNLS.DLL WINOLDAP.MOD WINSOCK.DLL WINSPOOL.DRV; do
        cp /build/otvdm/dummydll/dummydll.dll "$OT/WINDOWS/SYSTEM/$n"
    done
    cp /build/otvdm/dummydll/vgaoem.fon "$OT/WINDOWS/SYSTEM/VGAOEM.FON"
    cp /build/otvdm/dummydll/dummydll.dll "$OT/WINDOWS/SYSTEM32/WOWEXEC.EXE"
    # The MinGW runtime is linked in: a module that imports it as a DLL would not start on a unit.
    if i686-w64-mingw32-objdump -p "$OT"/*.exe "$OT"/*.dll "$OT"/dll/* 2>/dev/null \
            | grep -Ei 'DLL Name: (libgcc|libstdc|libwinpthread)'; then
        echo "build-component.sh: otvdm imports a MinGW runtime DLL" >&2
        exit 1
    fi
}

# ---------------------------------------------------------------------------------------------------------
# stage 1c, inside a third amd64 container: Mesa's d3dadapter9 with the V3D driver, cross-built for armhf. /src
# is this folder, /x86 receives the Mesa source archive and /x86/d3dadapter9.so.1.0.0.
inside_mesa() {
    export SRC=/src DEBIAN_FRONTEND=noninteractive
    # shellcheck disable=SC1090,SC1091  # SRC differs between the unit and the container
    . "$SRC/pins.sh"
    dpkg --add-architecture armhf
    apt-get update -q
    apt-get install -y -q --no-install-recommends ca-certificates curl git crossbuild-essential-armhf \
        pkg-config ninja-build python3 python3-pip python3-mako python3-yaml python3-packaging bison flex xz-utils \
        libdrm-dev:armhf zlib1g-dev:armhf libexpat1-dev:armhf libzstd-dev:armhf
    # Mesa 24.3 needs a newer Meson than bookworm's
    pip3 install --break-system-packages -q meson==1.5.2
    curl -fsSL -o "/x86/mesa-$MESA_VER.tar.xz" "$MESA_URL"
    echo "$MESA_SHA  /x86/mesa-$MESA_VER.tar.xz" | sha256sum -c --quiet
    mkdir -p /build/mesa
    tar -xJf "/x86/mesa-$MESA_VER.tar.xz" -C /build/mesa --strip-components=1
    git -C /build/mesa apply "${MESA_PATCHES[@]}"
    cat > /build/cross.txt <<'CROSS'
[binaries]
c = 'arm-linux-gnueabihf-gcc'
cpp = 'arm-linux-gnueabihf-g++'
ar = 'arm-linux-gnueabihf-ar'
strip = 'arm-linux-gnueabihf-strip'
pkg-config = 'pkg-config'
[properties]
pkg_config_libdir = ['/usr/lib/arm-linux-gnueabihf/pkgconfig', '/usr/share/pkgconfig']
[host_machine]
system = 'linux'
cpu_family = 'arm'
cpu = 'armv7hl'
endian = 'little'
CROSS
    (cd /build/mesa \
        && meson setup build --cross-file /build/cross.txt --prefix=/usr --libdir=lib/arm-linux-gnueabihf \
            -Dbuildtype=release -Db_ndebug=true \
            -Dgallium-drivers=v3d,softpipe -Dvulkan-drivers= -Dgallium-nine=true \
            -Dplatforms= -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dopengl=false -Dgles1=disabled \
            -Dgles2=disabled -Dllvm=disabled -Dvalgrind=disabled -Dlibunwind=disabled -Dlmsensors=disabled \
            -Dgallium-va=disabled -Dgallium-vdpau=disabled -Dgallium-xa=disabled -Dvideo-codecs= \
            -Dzstd=enabled -Dexpat=enabled \
        && ninja -C build && DESTDIR=/build/inst ninja -C build install)
    cp /build/inst/usr/lib/arm-linux-gnueabihf/d3d/d3dadapter9.so.1.0.0 /x86/d3dadapter9.so.1.0.0
}

# ---------------------------------------------------------------------------------------------------------
# stage 1d, inside an i386 container (started through linux32): wine-nine-standalone as a 32-bit winelib
# against Debian's Wine tools and headers, with Mesa's d3dadapter9 headers from stage 1c; then the pinned d3d8to9
# release DLL and its licence text. /src is this folder, /x86 receives the Nine source archive,
# /x86/d3d9-nine.dll.so, /x86/d3d8to9.dll and /x86/d3d8to9-LICENSE.md.
inside_nine() {
    export SRC=/src DEBIAN_FRONTEND=noninteractive
    # shellcheck disable=SC1090,SC1091  # SRC differs between the unit and the container
    . "$SRC/pins.sh"
    # Debian keeps winegcc and the other Wine tools in /usr/lib/wine
    apt-get update -q
    apt-get install -y -q --no-install-recommends ca-certificates curl git unzip wine32-tools libwine-dev gcc g++ \
        libc6-dev make xz-utils meson ninja-build pkg-config binutils libx11-dev libx11-xcb-dev libxcb1-dev \
        libxcb-dri3-dev libxcb-present-dev libxcb-xfixes0-dev libxcb-shm0-dev libdrm-dev
    echo "$MESA_SHA  /x86/mesa-$MESA_VER.tar.xz" | sha256sum -c --quiet
    install -d /usr/include/d3dadapter
    tar -xJf "/x86/mesa-$MESA_VER.tar.xz" -C /usr/include/d3dadapter --strip-components=3 \
        "mesa-$MESA_VER/include/d3dadapter"
    # moduledir is where box86 finds the native armhf d3dadapter9.so.1; the Nine source compiles it in
    cat > /usr/share/pkgconfig/d3d.pc <<PC
moduledir=/usr/lib/arm-linux-gnueabihf/d3d

Name: d3d
Description: Native D3D driver modules
Version: $MESA_VER
PC
    curl -fsSL -o "/x86/wine-nine-standalone-$NINE_VER.tar.gz" "$NINE_URL"
    echo "$NINE_SHA  /x86/wine-nine-standalone-$NINE_VER.tar.gz" | sha256sum -c --quiet
    mkdir -p /build/nine
    tar -xzf "/x86/wine-nine-standalone-$NINE_VER.tar.gz" -C /build/nine --strip-components=1
    git -C /build/nine apply "${NINE_PATCHES[@]}"
    local wine_libdir=/usr/lib/i386-linux-gnu/wine/i386-unix
    test -e "$wine_libdir/libuser32.a"
    cat > /build/cross-wine32.txt <<CROSS
[binaries]
c = 'winegcc'
ar = 'ar'
strip = 'strip'
pkgconfig = 'pkg-config'

[properties]
c_args = ['-m32']
c_link_args = ['-m32', '-mwindows', '-L$wine_libdir']
needs_exe_wrapper = true

[host_machine]
system = 'linux'
cpu_family = 'x86'
cpu = 'i686'
endian = 'little'
CROSS
    (PATH=/usr/lib/wine:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
        && cd /build/nine \
        && meson setup build --cross-file /build/cross-wine32.txt --buildtype release --prefix /build/inst \
            --bindir bin32 --libdir lib32 -Ddri2=false \
        && ninja -C build && ninja -C build install)
    cp /build/inst/lib32/d3d9-nine.dll.so /x86/d3d9-nine.dll.so
    if ! readelf -h /x86/d3d9-nine.dll.so | grep -q 'Machine:.*Intel 80386' \
            || ! grep -aq /usr/lib/arm-linux-gnueabihf/d3d /x86/d3d9-nine.dll.so; then
        echo "build-component.sh: d3d9-nine.dll.so is not an i386 module with the adapter path" >&2
        exit 1
    fi
    curl -fsSL -o /x86/d3d8to9.dll "$D3D8TO9_URL"
    curl -fsSL -o /x86/d3d8to9-LICENSE.md "$D3D8TO9_LICENSE_URL"
    printf '%s  %s\n' "$D3D8TO9_SHA" /x86/d3d8to9.dll "$D3D8TO9_LICENSE_SHA" /x86/d3d8to9-LICENSE.md \
        | sha256sum -c --quiet
    # LAV Filters: the author's release zip (checked against its sha256) and, for the source offer, the source
    # of its tag and of the FFmpeg and libbluray commits the tag names.
    curl -fsSL -o /x86/lav.zip "$LAV_URL"
    echo "$LAV_SHA  /x86/lav.zip" | sha256sum -c --quiet
    mkdir -p /x86/lav
    unzip -q -o /x86/lav.zip -d /x86/lav
    rm -rf /x86/lav/include /x86/lav/IntelQuickSyncDecoder.dll
    for f in LAVSplitter.ax LAVVideo.ax LAVAudio.ax COPYING avcodec-lav-63.dll libbluray.dll; do
        [ -f "/x86/lav/$f" ] || { echo "build-component.sh: LAV Filters zip lacks $f" >&2; exit 1; }
    done
    mkdir -p /build
    git config --global --add safe.directory '*'
    for s in "LAVFilters $LAV_SRC_URL $LAV_SRC_COMMIT" "FFmpeg-LAV $LAV_FFMPEG_URL $LAV_FFMPEG_COMMIT" \
             "libbluray-LAV $LAV_BLURAY_URL $LAV_BLURAY_COMMIT"; do
        # shellcheck disable=SC2086  # three words
        set -- $s
        lav_fetch "$1" "$2" "$3"
    done
}

# One LAV source at its pinned commit: cloned from /lavsrc/<name>.bundle when --lav-src gave one, else from the URL.
# The commit is the integrity check, so a bundle that lacks it is refused by name.
lav_fetch() {
    local name=$1 from=$2 commit=$3
    if [ -f "/lavsrc/$name.bundle" ]; then from=/lavsrc/$name.bundle; fi
    echo "build-component.sh: LAV source $name from $from"
    git clone -q "$from" "/build/lav-$name"
    git -C "/build/lav-$name" cat-file -e "$commit^{commit}" || {
        echo "build-component.sh: $from lacks the pinned commit $commit of $name" >&2
        exit 1
    }
    git -C "/build/lav-$name" archive --format=tar --prefix="$name-$commit/" "$commit" | gzip -9 > "/x86/lav-$name-$commit.tar.gz"
}

# ---------------------------------------------------------------------------------------------------------
# stage 1e, inside an i386 container (started through linux32): win32u.so, the Unix part of Wine's win32u, from
# the pinned source with WIN32U_PATCHES. It is configured like WineHQ's build, so it finds FreeType, fontconfig
# and OSMesa and can replace WineHQ's file. /src is this folder, /x86 holds the Wine source archive of stage 1
# and receives /x86/win32u.so.
inside_win32u() {
    export SRC=/src DEBIAN_FRONTEND=noninteractive
    # shellcheck disable=SC1090,SC1091  # SRC differs between the unit and the container
    . "$SRC/pins.sh"
    apt-get update -q
    apt-get install -y -q --no-install-recommends gcc libc6-dev make flex bison perl git xz-utils binutils \
        libfreetype-dev libfontconfig-dev libosmesa6-dev libx11-dev libxext-dev libgl-dev mesa-common-dev \
        gcc-mingw-w64-i686-win32
    echo "$WINE_SRC_SHA  /x86/wine-$WINE_VER.tar.xz" | sha256sum -c --quiet
    mkdir -p /build/wine/build
    tar -xJf "/x86/wine-$WINE_VER.tar.xz" -C /build/wine --strip-components=1
    git -C /build/wine apply "${WIN32U_PATCHES[@]}"
    cd /build/wine/build
    ../configure -q --disable-tests
    # Without FreeType or fontconfig, win32u.so would draw no fonts; configure only warns about it.
    grep -E "SONAME_LIBFREETYPE|SONAME_LIBFONTCONFIG|SONAME_LIBOSMESA|HAVE_FT2BUILD_H|HAVE_FT_TRUETYPEENGINETYPE" \
        include/config.h
    local soname
    for soname in SONAME_LIBFREETYPE SONAME_LIBFONTCONFIG; do
        if ! grep -q "^#define $soname " include/config.h; then
            echo "build-component.sh: configure did not find $soname" >&2
            exit 1
        fi
    done
    make -j"$(nproc)" dlls/win32u/win32u.so
    strip -o /x86/win32u.so dlls/win32u/win32u.so
}

# ---------------------------------------------------------------------------------------------------------
# stage 2, inside the armhf container: /src is this folder, /x86 holds stages 1 to 1e, /out the results,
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
        && cmake .. -DCMAKE_BUILD_TYPE=None -DCMAKE_INSTALL_PREFIX=/opt/VirtualGL -DVGL_FAKEOPENCL=0 \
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
    local dll pe stock_sum unix_so
    for dll in "${PE_DLLS[@]}"; do
        pe=$RT/root/wine/lib/wine/i386-windows/$dll.dll
        stock_sum=$(sha256sum "$pe" | cut -d' ' -f1)
        cp "/x86/$dll.dll" "$pe"
        if [ "$stock_sum" = "$(sha256sum "$pe" | cut -d' ' -f1)" ]; then
            echo "build-component.sh: the rebuilt $dll.dll equals the WineHQ one" >&2
            exit 1
        fi
    done
    unix_so=$RT/root/wine/lib/wine/i386-unix/win32u.so
    stock_sum=$(sha256sum "$unix_so" | cut -d' ' -f1)
    cp /x86/win32u.so "$unix_so"
    if [ "$stock_sum" = "$(sha256sum "$unix_so" | cut -d' ' -f1)" ]; then
        echo "build-component.sh: the rebuilt win32u.so equals the WineHQ one" >&2
        exit 1
    fi
    install -m 755 /x86/wincd-define.exe "$RT/usr/local/lib/wincd-define.exe"
    # otvdm and its winevdm.exe stand-in: run.sh copies them into each bottle (C:\otvdm, system32).
    mkdir -p "$RT/usr/local/share/winlab/otvdm-tree"
    cp -a /x86/otvdm/. "$RT/usr/local/share/winlab/otvdm-tree/"
    install -m 644 /x86/winevdm.exe "$RT/usr/local/share/winlab/winevdm.exe"
    install -m 755 "$SRC/wine.sh" "$RT/usr/local/bin/wine"
    install -m 755 "$SRC/wineserver.sh" "$RT/usr/local/bin/wineserver"
    install -m 755 "$SRC/get-wine.sh" "$RT/usr/local/bin/get-wine"
    install -m 755 "$SRC/xstart.sh" "$RT/usr/local/bin/xstart"
    install -m 755 "$SRC/winsession.sh" "$RT/usr/local/bin/winsession"
    install -m 755 "$SRC/winentries.sh" "$RT/usr/local/bin/winentries"
    install -m 755 "$SRC/wincd.sh" "$RT/usr/local/bin/wincd"
    # The Wine Cellar tile icon is made here, as root: the wine account cannot write /ludbox (arca-winlab copies it to the launcher).
    mkdir -p "$RT/ludbox"
    chroot "$RT" env HOME=/root winentries folder-icon /ludbox/windows_games.ppm
    chmod 644 "$RT/ludbox/windows_games.ppm"
    install -m 755 "$SRC/winnine.sh" "$RT/usr/local/bin/winnine"
    install -m 755 "$SRC/wingl.sh" "$RT/usr/local/bin/wingl"
    install -m 644 "$SRC/xorg-lab.conf" "$RT/etc/X11/xorg-lab.conf"
    # Gallium Nine: box86 loads the native adapter from exactly this path; winnine links the bridge and d3d8to9
    # into a program's folder.
    install -d "$RT/usr/lib/arm-linux-gnueabihf/d3d" "$RT/usr/local/lib/wine-nine"
    install -m 644 /x86/d3dadapter9.so.1.0.0 "$RT/usr/lib/arm-linux-gnueabihf/d3d/d3dadapter9.so.1.0.0"
    ln -sf d3dadapter9.so.1.0.0 "$RT/usr/lib/arm-linux-gnueabihf/d3d/d3dadapter9.so.1"
    install -m 644 /x86/d3d9-nine.dll.so "$RT/usr/local/lib/wine-nine/d3d9-nine.dll.so"
    install -m 644 /x86/d3d8to9.dll "$RT/usr/local/lib/wine-nine/d3d8to9.dll"
    # The documentation trim below keeps a file named copyright: d3d8to9's licence asks for its text beside the binary.
    install -d "$RT/usr/share/doc/d3d8to9"
    install -m 644 /x86/d3d8to9-LICENSE.md "$RT/usr/share/doc/d3d8to9/copyright"
    # LAV Filters: one shared, read-only copy that run.sh registers in each bottle (as Z:\usr\local\share\winlab\lav),
    # so no bottle holds a copy. COPYING (GPL-2.0) goes beside it and as the documentation trim's kept copyright file.
    install -d "$RT/usr/local/share/winlab/lav" "$RT/usr/share/doc/lav-filters"
    for f in LAVSplitter.ax LAVVideo.ax LAVAudio.ax avcodec-lav-63.dll avfilter-lav-12.dll avformat-lav-63.dll \
             avutil-lav-61.dll swresample-lav-7.dll swscale-lav-10.dll libbluray.dll; do
        install -m 644 "/x86/lav/$f" "$RT/usr/local/share/winlab/lav/$f"
    done
    install -m 644 /x86/lav/COPYING "$RT/usr/local/share/winlab/lav/COPYING"
    install -m 644 /x86/lav/COPYING "$RT/usr/share/doc/lav-filters/copyright"
    echo "LAVFilters-$LAV_VER-x86 $LAV_SHA" > "$RT/usr/local/share/winlab/lav.id"
    # Mesa reads driver options from /etc/drirc
    install -m 644 "$SRC/drirc" "$RT/etc/drirc"
    # The prefix is made on the unit; this is the registry file it imports.
    mkdir -p "$RT/usr/local/share/winlab"
    install -m 644 "$SRC/prefix.reg" "$RT/usr/local/share/winlab/prefix.reg"
    install -m 644 "$SRC/backup.d/winecellar-bottles.item" "$RT/usr/local/share/winlab/winecellar-bottles.item"
    # The unit-side scripts travel in the tree, so arca-winlab (rootfs/board/rpi4/overlay/usr/sbin) installs from the tar alone.
    mkdir -p "$RT/usr/local/share/winlab/unit"
    for f in run.sh play.sh win.sh folder.sh wine-add.sh winadd.sh launch.sh; do
        install -m 755 "$SRC/$f" "$RT/usr/local/share/winlab/unit/$f"
    done

    # The ids chroot-setup.sh compares, so a later run of it on the unit skips these builds.
    echo "$BOX86_COMMIT $(sha256sum "${BOX86_PATCHES[@]}" | cut -d' ' -f1 | tr '\n' ' ')" \
        > "$RT/usr/local/lib/box86.id"
    echo "$VGL_COMMIT $(sha256sum "${VGL_PATCHES[@]}" | cut -d' ' -f1 | tr '\n' ' ')" \
        > "$RT/opt/VirtualGL/.id"
    echo "$WINE_SRC_SHA ${PE_DLLS[*]} $(sha256sum "${WINE_PATCHES[@]}" "$SRC/mingw-as-load.sh" | cut -d' ' -f1 | tr '\n' ' ')" \
        > "$RT/root/wine/pe-dlls.id"
    echo "$OTVDM_COMMIT $(sha256sum "${OTVDM_PATCHES[@]}" "$SRC/winevdm-shim.c" | cut -d' ' -f1 | tr '\n' ' ')" \
        > "$RT/usr/local/share/winlab/otvdm.id"

    # Checks: every library resolves, and nothing used only for building is in the tree.
    local bad=0 f out forbidden
    for f in "$RT/usr/local/bin/box86" "$RT"/opt/VirtualGL/bin/* "$RT"/opt/VirtualGL/lib*/*.so* \
             "$RT"/usr/local/lib/*.so "$RT"/usr/lib/arm-linux-gnueabihf/d3d/d3dadapter9.so.1.0.0; do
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
            get-wine.sh xstart.sh winsession.sh winentries.sh wincd.sh winnine.sh wingl.sh xorg-lab.conf drirc prefix.reg \
            winevdm-shim.c mingw-as-load.sh run.sh play.sh win.sh folder.sh wine-add.sh winadd.sh launch.sh backup.d/winecellar-bottles.item
        for f in "${BOX86_PATCHES[@]}" "${VGL_PATCHES[@]}" "${WINE_PATCHES[@]}" "${OTVDM_PATCHES[@]}" \
                 "${MESA_PATCHES[@]}" "${NINE_PATCHES[@]}" "${WIN32U_PATCHES[@]}"; do
            sha256sum "$(basename "$f")"
        done
        sha256sum /out/packages.list | cut -d' ' -f1
    ) | sha256sum | cut -d' ' -f1 > /out/winlab.id
    # The tree carries its own id, so the unit can say which component it holds without the build output.
    install -m 644 /out/winlab.id "$RT/usr/local/share/winlab/component.id"

    # The wine account runs box86 /root/wine/bin/wine, so it must reach /root (Wine binaries only, no secrets).
    chmod 755 "$RT/root"
    tar --numeric-owner -C "$RT" -cf /out/winlab-rpi4.tar .

    if [ -d /sources ]; then
        # deb-src for the same mirror, then one download per source package at the installed version.
        sed -i 's/^Types: deb$/Types: deb deb-src/' /etc/apt/sources.list.d/debian.sources
        apt-get update -q
        (cd /sources && cut -f3,4 /out/packages.list | sort -u | tr '\t' '=' | while read -r s; do
            apt-get source --download-only -q -o APT::Sandbox::User=root "$s"
        done)
        cp /build/offer/*.tar.gz "/x86/wine-$WINE_VER.tar.xz" /x86/otvdm-*.tar.gz "/x86/mesa-$MESA_VER.tar.xz" \
            "/x86/wine-nine-standalone-$NINE_VER.tar.gz" /x86/lav-*.tar.gz /sources/
        cp "${BOX86_PATCHES[@]}" "${VGL_PATCHES[@]}" "${WINE_PATCHES[@]}" "${OTVDM_PATCHES[@]}" \
            "${MESA_PATCHES[@]}" "${NINE_PATCHES[@]}" "${WIN32U_PATCHES[@]}" /sources/
    fi
}

# ---------------------------------------------------------------------------------------------------------
case "${1:-}" in
    --inside-x86) inside_x86; exit ;;
    --inside-otvdm) inside_otvdm; exit ;;
    --inside-mesa) inside_mesa; exit ;;
    --inside-nine) inside_nine; exit ;;
    --inside-win32u) inside_win32u; exit ;;
    --inside-armhf) inside_armhf; exit ;;
esac

OUT=
SOURCES=
LAV_BUNDLES=
while [ $# -gt 0 ]; do
    case $1 in
        --out) OUT=${2:?--out needs a directory}; shift 2 ;;
        --sources) SOURCES=${2:?--sources needs a directory}; shift 2 ;;
        --lav-src) LAV_BUNDLES=${2:?--lav-src needs a directory}; shift 2 ;;
        -h|--help)
            sed -n '2,/^set -euo/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'
            exit 0 ;;
        *) echo "build-component.sh: unknown argument $1" >&2; exit 2 ;;
    esac
done
if [ -z "$OUT" ]; then
    echo "usage: build-component.sh --out DIR [--sources DIR] [--lav-src DIR]" >&2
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
MOUNT_LAV=()
if [ -n "$LAV_BUNDLES" ]; then
    [ -d "$LAV_BUNDLES" ] || { echo "build-component.sh: --lav-src $LAV_BUNDLES is not a directory" >&2; exit 2; }
    MOUNT_LAV=(-v "$(hostpath "$LAV_BUNDLES"):/lavsrc:ro")
fi
if [ -n "$SOURCES" ]; then
    mkdir -p "$SOURCES"
    MOUNT_SRC=(-v "$(hostpath "$SOURCES"):/sources")
fi

echo "build-component.sh: stage 1 (amd64: patched Wine DLLs, wincd-define.exe)"
docker run --rm --platform linux/amd64 -v "$(hostpath "$HERE"):/src:ro" -v "$(hostpath "$X86"):/x86" \
    debian:bookworm bash /src/build-component.sh --inside-x86
echo "build-component.sh: stage 1b (amd64: otvdm, winevdm shim)"
docker run --rm --platform linux/amd64 -v "$(hostpath "$HERE"):/src:ro" -v "$(hostpath "$X86"):/x86" \
    debian:bookworm bash /src/build-component.sh --inside-otvdm
echo "build-component.sh: stage 1c (amd64: Mesa d3dadapter9 for armhf)"
docker run --rm --platform linux/amd64 -v "$(hostpath "$HERE"):/src:ro" -v "$(hostpath "$X86"):/x86" \
    debian:bookworm bash /src/build-component.sh --inside-mesa
echo "build-component.sh: stage 1d (i386: Nine bridge)"
docker run --rm --platform linux/386 -v "$(hostpath "$HERE"):/src:ro" -v "$(hostpath "$X86"):/x86" "${MOUNT_LAV[@]}" \
    debian:bookworm linux32 bash /src/build-component.sh --inside-nine
echo "build-component.sh: stage 1e (i386: win32u)"
docker run --rm --platform linux/386 -v "$(hostpath "$HERE"):/src:ro" -v "$(hostpath "$X86"):/x86" \
    debian:bookworm linux32 bash /src/build-component.sh --inside-win32u
echo "build-component.sh: stage 2 (armhf: box86, VirtualGL, runtime tree)"
docker run --rm --privileged --platform linux/arm/v7 -v "$(hostpath "$HERE"):/src:ro" \
    -v "$(hostpath "$X86"):/x86:ro" -v "$(hostpath "$OUT"):/out" "${MOUNT_SRC[@]}" \
    debian:bookworm bash /src/build-component.sh --inside-armhf
rm -rf "${X86:?}"
# The source commit, for the release check (build-env/winlab-fresh.sh); no repository (a copied folder) leaves none, and the release refuses that.
rm -f "$OUT/winlab.commit"
# cd, not git -C: MSYS_NO_PATHCONV (exported above for docker -v) leaves a /c/... argument unconverted for
# Git Bash's git.exe, which then fails silently ("cannot change to") and no commit file was ever written there.
if sha=$(cd "$HERE" && git rev-parse --verify -q HEAD 2>/dev/null); then
    if [ -n "$(cd "$HERE" && git status --porcelain -- . 2>/dev/null)" ]; then sha="$sha-dirty"; fi
    echo "$sha" > "$OUT/winlab.commit"
fi
echo "build-component.sh: wrote $OUT/winlab-rpi4.tar, winlab.id, winlab.commit, packages.list"
