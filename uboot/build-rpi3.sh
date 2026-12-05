#!/bin/bash
# build-rpi3.sh - Build the Raspberry Pi 3 U-Boot (u-boot.bin) and its boot script (boot.scr) from a pristine
# U-Boot v2026.10 tree. Run in WSL (Ubuntu 20.04). The Pi 3's boot path: the firmware loads u-boot.bin
# (config.txt kernel=u-boot.bin), U-Boot runs boot.scr, which boots the kernel slot p1 names.
#
# Prerequisite: gcc-10-arm-linux-gnueabihf (as for uboot/build.sh) and mkimage (package u-boot-tools).
# Same source pin as build.sh: an exported tag, never a working tree. Writes u-boot.bin, boot.scr and
# uboot.config to the output dir and nothing inside the repo. Never touches a device.

# shellcheck source-path=SCRIPTDIR
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

UBOOT_TAG="v2026.10"
# The commit the tag must point at: a tag can be moved, and the source offer ships this one.
UBOOT_COMMIT="5508406582f6f7120dce0c4b3059819a41788db2"
UBOOT_URL="https://source.denx.de/u-boot/u-boot.git"
DEFCONFIG="rpi_3_32b_defconfig"
FRAGMENT="${SCRIPT_DIR}/rpi3.config"
BOOTCMD="${SCRIPT_DIR}/rpi3-boot.cmd"
CROSS_COMPILE="arm-linux-gnueabihf-"

OUT_DIR="${HOME}/rpi3-uboot-out"
WORK_DIR="${HOME}/rpi3-uboot-build"
SRC_REPO=""

usage() {
    cat <<'USAGE'
Usage: uboot/build-rpi3.sh [--out <dir>] [--work <dir>] [--src <git-dir>]

Build rpi_3_32b_defconfig + uboot/rpi3.config from U-Boot v2026.10, compile uboot/rpi3-boot.cmd to boot.scr
(mkimage -A arm -T script -C none), and copy u-boot.bin, boot.scr and uboot.config (the final .config) to <dir>.
Every line of the fragment is asserted in the final .config before the build.

  --out <dir>    where the files are written (default: ~/rpi3-uboot-out). Pass the out directory of
                 kernel/rpi4/build-image.sh --board rpi3: rootfs/make-card-image.sh --board rpi3
                 reads u-boot.bin and boot.scr from its --kernel-out.
  --work <dir>   scratch: the source copy, the toolchain links, the build tree and build.log
                 (default: ~/rpi3-uboot-build). Wiped and rebuilt on every run.
  --src <dir>    an existing U-Boot git checkout that has the tag v2026.10 (only read). Default:
                 clone UBOOT_URL once into <work>/u-boot-clone.
  -h, --help     this text
USAGE
}

die() {
    echo "build-rpi3.sh: $*" >&2
    exit 1
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --out)   [ "$#" -ge 2 ] || die "--out needs a directory"; OUT_DIR="$2"; shift 2 ;;
        --work)  [ "$#" -ge 2 ] || die "--work needs a directory"; WORK_DIR="$2"; shift 2 ;;
        --src)   [ "$#" -ge 2 ] || die "--src needs a directory"; SRC_REPO="$2"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "build-rpi3.sh: unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
done

[ -f "$FRAGMENT" ] || die "missing $FRAGMENT"
[ -f "$BOOTCMD" ] || die "missing $BOOTCMD"
command -v git >/dev/null 2>&1 || die "git not found"
command -v make >/dev/null 2>&1 || die "make not found (install build-essential)"
command -v mkimage >/dev/null 2>&1 || die "mkimage not found: sudo apt-get install u-boot-tools"
command -v "${CROSS_COMPILE}gcc-10" >/dev/null 2>&1 \
    || die "${CROSS_COMPILE}gcc-10 not found: sudo apt-get install gcc-10-arm-linux-gnueabihf"

mkdir -p "$WORK_DIR"
if [ -z "$SRC_REPO" ]; then
    SRC_REPO="${WORK_DIR}/u-boot-clone"
    if [ ! -d "${SRC_REPO}/.git" ]; then
        git clone --depth 1 --branch "$UBOOT_TAG" "$UBOOT_URL" "$SRC_REPO"
    fi
fi
git -C "$SRC_REPO" rev-parse -q --verify "refs/tags/${UBOOT_TAG}^{commit}" >/dev/null \
    || die "no tag ${UBOOT_TAG} in ${SRC_REPO}"
[ "$(git -C "$SRC_REPO" rev-parse "refs/tags/${UBOOT_TAG}^{commit}")" = "$UBOOT_COMMIT" ] \
    || die "tag ${UBOOT_TAG} in ${SRC_REPO} is not commit ${UBOOT_COMMIT}"

TREE="${WORK_DIR}/u-boot"
BUILD="${WORK_DIR}/build"
LOG="${WORK_DIR}/build.log"
rm -rf "$TREE" "$BUILD"
mkdir -p "$TREE" "$BUILD"
git -C "$SRC_REPO" archive "$UBOOT_TAG" | tar -x -C "$TREE"
echo "source: ${UBOOT_TAG} in ${TREE}"

# U-Boot's version check reads ${CROSS_COMPILE}gcc, so that name must be gcc-10.
TC="${WORK_DIR}/tc/bin"
mkdir -p "$TC"
for f in /usr/bin/arm-linux-gnueabihf-*; do
    ln -sfn "$f" "${TC}/$(basename "$f")"
done
ln -sfn /usr/bin/arm-linux-gnueabihf-gcc-10 "${TC}/arm-linux-gnueabihf-gcc"
ln -sfn /usr/bin/arm-linux-gnueabihf-cpp-10 "${TC}/arm-linux-gnueabihf-cpp"
export PATH="${TC}:${PATH}"

JOBS="$(nproc 2>/dev/null || echo 4)"
echo "building ${DEFCONFIG} + $(basename "$FRAGMENT"), log: ${LOG}"
if ! { make -C "$TREE" O="$BUILD" "$DEFCONFIG" \
        && KCONFIG_CONFIG="${BUILD}/.config" "${TREE}/scripts/kconfig/merge_config.sh" -m -O "$BUILD" "${BUILD}/.config" "$FRAGMENT" \
        && make -C "$TREE" O="$BUILD" olddefconfig; } > "$LOG" 2>&1; then
    tail -n 40 "$LOG" >&2
    die "configuration failed (full log: ${LOG})"
fi
# Every fragment line must be in the result: a symbol that olddefconfig dropped is a silent miss. A "not set"
# line holds when the symbol is absent as =y/=m/=value (olddefconfig drops a symbol whose parent is off).
while IFS= read -r line; do
    case "$line" in
        '# CONFIG_'*' is not set')
            sym=${line#\# }; sym=${sym% is not set}
            ! grep -q "^${sym}=" "${BUILD}/.config" || die "fragment line [$line]: ${sym} is set in the final .config" ;;
        CONFIG_*) grep -qxF "$line" "${BUILD}/.config" || die "fragment line [$line] is not in the final .config" ;;
    esac
done < "$FRAGMENT"

if ! make -C "$TREE" O="$BUILD" -j"$JOBS" CROSS_COMPILE="$CROSS_COMPILE" >> "$LOG" 2>&1; then
    tail -n 40 "$LOG" >&2
    die "make failed (full log: ${LOG})"
fi
[ -f "${BUILD}/u-boot.bin" ] || die "build produced no u-boot.bin"

mkdir -p "$OUT_DIR"
mkimage -A arm -T script -C none -n "Ludbox kernel slots" -d "$BOOTCMD" "${OUT_DIR}/boot.scr" >> "$LOG" 2>&1 \
    || die "mkimage failed (see ${LOG})"
cp "${BUILD}/u-boot.bin" "$OUT_DIR/"
cp "${BUILD}/.config" "${OUT_DIR}/uboot.config"
for f in u-boot.bin boot.scr; do
    printf '%s  %s bytes  md5 %s\n' "$f" "$(stat -c %s "${OUT_DIR}/${f}")" \
        "$(md5sum "${OUT_DIR}/${f}" | cut -d' ' -f1)"
done
echo "written to ${OUT_DIR}"
