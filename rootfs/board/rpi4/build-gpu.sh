#!/bin/bash
# build-gpu.sh - Build the Raspberry Pi 4 GPU payload: libdrm and Mesa (Gallium V3D; EGL, OpenGL ES 2/3,
# GBM; no window system), cross-built with the toolchain of the shared rootfs build against a private copy
# of its staging tree, then the GPU cores of retro/build-cores.sh against that stack, and their systems.
# rootfs/make-card-image.sh --board rpi4 --gpu <out>/gpu-rpi4.tar puts the payload on p3; no other card
# carries it. Run it in WSL, after rootfs/build-rootfs.sh.
#
# Produces, in <out>:
#   stage/          the install tree with headers and pkg-config files (what build-cores.sh links against)
#   gpu-rpi4.tar    the runtime files, stripped, owner 0: usr/lib (Mesa, libdrm, dri/v3d_dri.so),
#                   usr/share/drirc.d, usr/share/doc/arca-licenses/gpu (the licence texts of the stack and
#                   the cores), and opt/arca/retro/{cores,systems} (the GPU cores, their .sys)
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "${SCRIPT_DIR}/../../.." && pwd)"

LIBDRM_VER=2.4.124
LIBDRM_SHA=ac36293f61ca4aafaf4b16a2a7afff312aa4f5c37c9fbd797de9e3c0863ca379
MESA_VER=24.0.9
MESA_SHA=51aa686ca4060e38711a9e8f60c8f1efaa516baf411946ed7f2c265cd582ca4c
# The cores retro/build-cores.sh builds only by name (GPU_CORES there), and the systems that require them.
GPU_CORES="mupen64plus-next flycast ppsspp"
GPU_SYSTEMS="n64.sys dreamcast.sys psp.sys"

BR_VERSION=$(sed -n 's/^BR_VERSION="\(.*\)"$/\1/p' "${REPO_DIR}/rootfs/build-rootfs.sh")
BR_OUT="${HOME}/br-rw"
BR_SRC="${HOME}/br-src/buildroot-${BR_VERSION}"
DL_DIR="${HOME}/arca-rpi4-dl/gpu"
WORK_DIR="${HOME}/rpi4-gpu-build"
OUT_DIR="${HOME}/rpi4-gpu"
# build-cores.sh's own clone area, so a core's licence files are at <RETRO_WORK>/<core id>.
RETRO_WORK="${HOME}/retro-build"
JOBS=$(nproc)

usage() {
    cat <<'USAGE'
Usage: rootfs/board/rpi4/build-gpu.sh [--br <dir>] [--br-src <dir>] [--work <dir>] [--out <dir>] [--dl <dir>]

Fetch libdrm and Mesa (sha256-checked), apply Buildroot's mesa3d patches, cross-build both with the
rootfs toolchain, build the GPU cores (retro/build-cores.sh mupen64plus-next flycast) against the result, and
pack the Raspberry Pi 4 GPU payload for rootfs/make-card-image.sh --board rpi4 --gpu.

  --br <dir>      The Buildroot output tree of rootfs/build-rootfs.sh (default: ~/br-rw).
  --br-src <dir>  The Buildroot source tree, for package/mesa3d/*.patch (default: ~/br-src/buildroot-<version>).
  --work <dir>    Build area, deleted and recreated (default: ~/rpi4-gpu-build).
  --out <dir>     stage/ and gpu-rpi4.tar (default: ~/rpi4-gpu).
  --dl <dir>      Download directory for the two tarballs (default: ~/arca-rpi4-dl/gpu).
  -h, --help      This text.

Nothing in the repo is written. Every directory is refused under /mnt (DrvFs).
USAGE
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --br)      shift; BR_OUT="${1:?--br needs a directory}" ;;
        --br-src)  shift; BR_SRC="${1:?--br-src needs a directory}" ;;
        --work)    shift; WORK_DIR="${1:?--work needs a directory}" ;;
        --out)     shift; OUT_DIR="${1:?--out needs a directory}" ;;
        --dl)      shift; DL_DIR="${1:?--dl needs a directory}" ;;
        -h|--help) usage; exit 0 ;;
        *)         echo "Unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
    shift
done

die() { echo "ERROR: $*" >&2; exit 1; }

H="${BR_OUT}/host"
T=arm-buildroot-linux-gnueabi
SYSROOT="${WORK_DIR}/sysroot"
STAGE="${OUT_DIR}/stage"
# Windows PATH entries leak into WSL and shadow host tools; Buildroot's host python3 is the one with mako.
PATH="${H}/bin:$(printf '%s' "$PATH" | tr ':' '\n' | grep -v '^/mnt/' | paste -sd: -)"
export PATH

echo "[0/5] Checking prerequisites..."
[ -n "$BR_VERSION" ] || die "no BR_VERSION in rootfs/build-rootfs.sh"
for d in "$BR_OUT" "$WORK_DIR" "$OUT_DIR" "$DL_DIR" "$RETRO_WORK"; do
    case "$(realpath -m "$d")/" in
        /mnt/*) die "${d} is on DrvFs; use a path under \$HOME" ;;
        "${REPO_DIR}"/*) die "${d} is inside the repo" ;;
    esac
done
[ -x "${H}/bin/${T}-gcc" ] || die "no ${H}/bin/${T}-gcc: run rootfs/build-rootfs.sh first, or pass --br"
[ -d "${BR_OUT}/staging/usr/include" ] || die "no staging tree in ${BR_OUT}"
[ -f "${BR_SRC}/package/mesa3d/mesa3d.mk" ] || die "no Buildroot source at ${BR_SRC} (pass --br-src)"
# A rootfs build that never needed Mesa has no mako yet; Buildroot builds it on request. Buildroot refuses a
# PATH with spaces and WSL inherits the Windows entries, so make runs with a fixed one.
if ! "${H}/bin/python3" -c 'import mako, mesonbuild' 2>/dev/null; then
    echo "      host-python-mako is missing from ${H}: building it with Buildroot"
    PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin make -C "$BR_OUT" host-python-mako \
        || die "make host-python-mako failed in ${BR_OUT}"
fi
"${H}/bin/python3" -c 'import mako, mesonbuild' 2>/dev/null || die "${H}/bin/python3 lacks mako or meson (Buildroot's host-python-mako and host-meson)"
command -v ninja >/dev/null || die "ninja not found"
for s in $GPU_SYSTEMS; do
    [ -f "${REPO_DIR}/retro/systems/${s}" ] || die "no retro/systems/${s}"
    [ "$(sed -n 's/^requires=//p' "${REPO_DIR}/retro/systems/${s}")" = gles3 ] || die "retro/systems/${s} is not requires=gles3"
done

echo; echo "[1/5] Sources..."
fetch() {  # <file> <url> <sha256>
    mkdir -p "$DL_DIR"
    if [ ! -f "${DL_DIR}/$1" ]; then
        echo "  Downloading $2"
        curl -fL --retry 3 -o "${DL_DIR}/$1.part" "$2" || die "download failed: $2"
        mv "${DL_DIR}/$1.part" "${DL_DIR}/$1"
    fi
    echo "$3  ${DL_DIR}/$1" | sha256sum -c --quiet - || die "$1: sha256 mismatch"
}
fetch "libdrm-${LIBDRM_VER}.tar.xz" "https://dri.freedesktop.org/libdrm/libdrm-${LIBDRM_VER}.tar.xz" "$LIBDRM_SHA"
fetch "mesa-${MESA_VER}.tar.xz" "https://archive.mesa3d.org/mesa-${MESA_VER}.tar.xz" "$MESA_SHA"

rm -rf "$WORK_DIR" "$STAGE" "${OUT_DIR}/gpu-rpi4.tar"
mkdir -p "${WORK_DIR}/src" "$SYSROOT" "$STAGE"
cp -a "${BR_OUT}/staging/." "${SYSROOT}/"
[ "$("${H}/bin/${T}-gcc" --sysroot="$SYSROOT" -print-sysroot)" = "$SYSROOT" ] || die "the toolchain wrapper ignores --sysroot"
tar -xJf "${DL_DIR}/libdrm-${LIBDRM_VER}.tar.xz" -C "${WORK_DIR}/src"
tar -xJf "${DL_DIR}/mesa-${MESA_VER}.tar.xz" -C "${WORK_DIR}/src"
for p in "${BR_SRC}"/package/mesa3d/*.patch; do
    [ -f "$p" ] || continue
    patch -d "${WORK_DIR}/src/mesa-${MESA_VER}" -p1 -s < "$p" || die "$(basename "$p") does not apply"
done

CROSS="${WORK_DIR}/cross.ini"
# cpu is informational to meson; the toolchain wrapper carries the Cortex-A8 flags of the rootfs ABI.
cat > "$CROSS" <<EOF
[binaries]
c = ['${H}/bin/${T}-gcc', '--sysroot=${SYSROOT}']
cpp = ['${H}/bin/${T}-g++', '--sysroot=${SYSROOT}']
ar = '${H}/bin/${T}-ar'
strip = '${H}/bin/${T}-strip'
pkg-config = '${H}/bin/pkgconf'

[properties]
sys_root = '${SYSROOT}'
pkg_config_libdir = '${SYSROOT}/usr/lib/pkgconfig:${SYSROOT}/usr/share/pkgconfig'

[host_machine]
system = 'linux'
cpu_family = 'arm'
cpu = 'cortex-a8'
endian = 'little'
EOF
COMMON=(--cross-file "$CROSS" "--prefix=/usr" "--libdir=lib" "--buildtype=release" "-Db_ndebug=true" "--wrap-mode=nodownload")

echo; echo "[2/5] libdrm ${LIBDRM_VER} (core only, no vendor drivers)..."
meson setup "${WORK_DIR}/libdrm-build" "${WORK_DIR}/src/libdrm-${LIBDRM_VER}" "${COMMON[@]}" \
    -Dintel=disabled -Dradeon=disabled -Damdgpu=disabled -Dnouveau=disabled -Dvmwgfx=disabled \
    -Domap=disabled -Dexynos=disabled -Dfreedreno=disabled -Dtegra=disabled -Dvc4=disabled \
    -Detnaviv=disabled -Dcairo-tests=disabled -Dman-pages=disabled -Dvalgrind=disabled \
    -Dtests=false -Dinstall-test-programs=false -Dudev=false
ninja -C "${WORK_DIR}/libdrm-build" -j "$JOBS"
meson install -C "${WORK_DIR}/libdrm-build" --destdir "$SYSROOT" --quiet
meson install -C "${WORK_DIR}/libdrm-build" --destdir "$STAGE" --quiet

echo; echo "[3/5] Mesa ${MESA_VER} (Gallium V3D, EGL surfaceless, OpenGL ES)..."
meson setup "${WORK_DIR}/mesa-build" "${WORK_DIR}/src/mesa-${MESA_VER}" "${COMMON[@]}" \
    -Dgallium-drivers=v3d -Dvulkan-drivers= -Dplatforms= \
    -Degl=enabled -Dgbm=enabled -Dgles1=disabled -Dgles2=enabled -Dopengl=true -Dglx=disabled \
    -Dshared-glapi=enabled -Dllvm=disabled -Dcpp_rtti=false -Dvalgrind=disabled -Dlibunwind=disabled \
    -Dzstd=disabled -Dlmsensors=disabled -Dgallium-vdpau=disabled -Dgallium-va=disabled \
    -Dgallium-xa=disabled -Dgallium-nine=false -Dgallium-opencl=disabled -Dosmesa=false \
    -Dbuild-tests=false -Dexpat=enabled -Dvideo-codecs= -Dtools=
ninja -C "${WORK_DIR}/mesa-build" -j "$JOBS"
meson install -C "${WORK_DIR}/mesa-build" --destdir "$STAGE" --quiet
mapfile -t ELFS < <(find "${STAGE}/usr/lib" -type f -name '*.so*' | sort)
[ "${#ELFS[@]}" -gt 0 ] || die "no libraries in ${STAGE}/usr/lib"
if ! bash "${REPO_DIR}/native_apps/check-arm-safe.sh" "${ELFS[@]}" >"${WORK_DIR}/armsafe.log" 2>&1 \
    || ! grep -q 'unverified=0 bad=0' "${WORK_DIR}/armsafe.log"; then
    cat "${WORK_DIR}/armsafe.log" >&2
    die "the GPU stack fails native_apps/check-arm-safe.sh or could not be judged"
fi
grep '^ARM-SUMMARY' "${WORK_DIR}/armsafe.log"

echo; echo "[4/5] GPU cores (${GPU_CORES}) against ${STAGE}..."
# shellcheck disable=SC2086  # GPU_CORES is a word list
GPU_STAGE="$STAGE" BR_HOST="$H" bash "${REPO_DIR}/retro/build-cores.sh" --out "${WORK_DIR}/cores" --work "$RETRO_WORK" $GPU_CORES

echo; echo "[5/5] Packing ${OUT_DIR}/gpu-rpi4.tar..."
RT="${WORK_DIR}/runtime"
mkdir -p "$RT"
cp -a "${STAGE}/usr" "${RT}/"
rm -rf "${RT}/usr/include" "${RT}/usr/lib/pkgconfig" "${RT}/usr/share/pkgconfig"
find "${RT}/usr/lib" -maxdepth 1 -type l -name '*.so' -delete
# The megadriver is installed under every kmsro display name too; without KMS only the V3D name loads.
find "${RT}/usr/lib/dri" -name '*_dri.so' ! -name v3d_dri.so -delete
[ -f "${RT}/usr/lib/dri/v3d_dri.so" ] || die "no v3d_dri.so in the Mesa install"
[ -e "${RT}/usr/lib/libEGL.so.1" ] || die "no libEGL.so.1 in the Mesa install"
find "${RT}/usr/lib" -type f -name '*.so*' -exec "${H}/bin/${T}-strip" --strip-unneeded {} +
RD="${RT}/opt/arca/retro"
install -d -m 0755 "${RD}/cores" "${RD}/systems"
for s in $GPU_SYSTEMS; do
    sys="${REPO_DIR}/retro/systems/${s}"
    core=$(sed -n 's/^core=//p' "$sys" | tr -d '\r')
    [ -f "${WORK_DIR}/cores/${core}" ] || die "${s} names ${core}, which build-cores.sh did not build"
    install -m 0755 "${WORK_DIR}/cores/${core}" "${RD}/cores/${core}"
    install -m 0644 "$sys" "${RD}/systems/${s}"
done
# PPSSPP's data files: the core reads them from <system dir>/PPSSPP, which retro_main links to /opt/arca/retro/ppsspp
# (the shared system/ is user-writable, so arca-update refuses it). build-cores.sh writes them next to the core.
PA="${WORK_DIR}/cores/ppsspp-assets"
case " $GPU_CORES " in
*" ppsspp "*)
    [ -d "$PA" ] || die "ppsspp is in GPU_CORES but build-cores.sh left no ${PA}"
    for f in compat.ini langregion.ini; do
        [ -f "${PA}/${f}" ] || die "${PA} has no ${f}: the PPSSPP assets are incomplete"
    done
    ls "${PA}"/flash0/font/*.pgf >/dev/null 2>&1 || die "${PA} has no flash0/font/*.pgf: the PPSSPP assets are incomplete"
    install -d -m 0755 "${RD}/ppsspp"
    (cd "$PA" && find . -mindepth 1 -type d ! -path './licenses' ! -path './licenses/*' -exec install -d -m 0755 "${RD}/ppsspp/{}" \;)
    (cd "$PA" && find . -type f ! -path './licenses/*' -exec install -m 0644 {} "${RD}/ppsspp/{}" \;)
    ;;
esac
# The licence texts: Mesa's and libdrm's are the files Buildroot's mesa3d.mk and libdrm.mk name (of libdrm's
# data/meson.build only its comment header, the MIT text); the core's are those at the top of its tree.
LD="${RT}/usr/share/doc/arca-licenses/gpu"
install -d -m 0755 "$LD"
install -m 0644 "${WORK_DIR}/src/mesa-${MESA_VER}/docs/license.rst" "${LD}/mesa-license.rst"
sed '/^[^#]/,$d' "${WORK_DIR}/src/libdrm-${LIBDRM_VER}/data/meson.build" > "${LD}/libdrm-license.txt"
grep -q 'Permission is hereby granted' "${LD}/libdrm-license.txt" || die "libdrm data/meson.build carries no MIT header"
install -m 0644 "${RETRO_WORK}/mupen64plus-next/LICENSE" "${LD}/mupen64plus-next-LICENSE.txt"
install -m 0644 "${RETRO_WORK}/mupen64plus-next/GLideN64/LICENSE" "${LD}/GLideN64-LICENSE.txt"
install -m 0644 "${RETRO_WORK}/flycast/LICENSE" "${LD}/flycast-LICENSE.txt"
install -m 0644 "${RETRO_WORK}/ppsspp/LICENSE.TXT" "${LD}/ppsspp-LICENSE.txt"
# the PPSSPP asset licences (GPL, the fonts' OFL and attribution texts) sit flat beside the others, ppsspp- prefixed
if [ -d "${PA}/licenses" ]; then
    for f in "${PA}"/licenses/*; do
        [ -f "$f" ] || continue
        b=$(basename "$f"); case "$b" in ppsspp-*) ;; *) b="ppsspp-${b}" ;; esac
        install -m 0644 "$f" "${LD}/${b}"
    done
fi
chmod 0644 "${LD}/libdrm-license.txt"
# usr and opt as members, never ".": an entry for "./" would set the mode and time of p3's root.
tar --owner=0 --group=0 --numeric-owner --sort=name -cf "${OUT_DIR}/gpu-rpi4.tar" -C "$RT" usr opt
echo "  ${OUT_DIR}/gpu-rpi4.tar ($(stat -c %s "${OUT_DIR}/gpu-rpi4.tar") bytes):"
tar -tvf "${OUT_DIR}/gpu-rpi4.tar" | awk '$1 !~ /^d/ {print "    " $3 "  " $6 ($7 == "->" ? " -> " $8 : "")}'
