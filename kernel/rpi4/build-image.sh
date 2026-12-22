#!/bin/bash
# build-image.sh - Build the Raspberry Pi 4 or 3 kernel (--board) for Arca: zImage, the BCM2711 and BCM2710 device trees,
# the firmware overlays and the module tree, from the Raspberry Pi fork (rpi-6.12.y) pinned in
# linux.hash. 32-bit (ARCH=arm), the same host cross-compiler as kernel/build-image.sh.
# Run it in WSL. Every host package comes from ../../setup-build-env.sh (the core and kmod groups).
#
# Produces, in <out>:
#   zImage, dtbs/*.dtb, overlays/*.dtbo (+ overlays/README), modules/lib/modules/<release>/,
#   kernel.release, config (the final .config), modules-extra/hid-xpadneo.ko (kernel/3rdparty/xpadneo, built last)
# rootfs/make-card-image.sh --board rpi4 takes BOTH builds (--board rpi4 as --kernel-out, --board rpi3 as --kernel-out-rpi3): the
# shared Pi card carries one zImage per model, the DTBs and overlays on p1 and both module trees on p3.

# shellcheck source-path=SCRIPTDIR
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"
# shellcheck source=../../lib/arca-kernel-src.sh
. "${REPO_DIR}/lib/arca-kernel-src.sh"

KERNEL_COMMIT="21b410140c47ffab5668399f6f143c7d7b935c8b"
KERNEL_URL="https://github.com/raspberrypi/linux/archive/${KERNEL_COMMIT}.tar.gz"
# The release string every module is stamped with: 6.12.61 plus the defconfig's LOCALVERSION (set per board below).
KERNEL_RELEASE=""
HASH_FILE="${SCRIPT_DIR}/linux.hash"
FRAGMENT="${SCRIPT_DIR}/arca.config"
DTBS=""
# Modules the device scripts load by name, and the drivers of the board's own chips.
WANT_MODULES="btusb.ko hci_uart.ko xpad.ko joydev.ko ff-memless.ko uinput.ko uhid.ko usb-storage.ko
snd-usb-audio.ko snd-bcm2835.ko brcmfmac.ko raspberrypi-ts.ko edt-ft5x06.ko rfcomm.ko bnep.ko hidp.ko"
CROSS_COMPILE="arm-linux-gnueabihf-"
ARCH="arm"

DL_DIR="${HOME}/arca-rpi4-dl/linux"
WORK_DIR=""
BOARD=rpi4
OUT_DIR=""
REUSE=0
KEEP_TREE=0
TEST_TAG="${ARCA_KERNEL_TEST_TAG:-}"
KMS=0

usage() {
    cat <<'USAGE'
Usage: kernel/rpi4/build-image.sh [--board rpi4|rpi3] [--work <dir>] [--out <dir>] [--dl <dir>] [--reuse] [--keep-tree]
                                  [--test-tag <t> [--kms]]

Fetch the raspberrypi/linux archive of the commit pinned in kernel/rpi4/linux.hash (sha256-checked
before tar xf), configure the board's defconfig + kernel/rpi4/arca.config + olddefconfig, assert every
fragment line in the result, build zImage, modules and dtbs, and copy the outputs to <out>.

  --board <b>    rpi4 (default): bcm2711_defconfig, release 6.12.61-v7l, the Pi 4 family DTBs.
                 rpi3: bcm2709_defconfig, release 6.12.61-v7, the three Pi 3 DTBs, default work
                 directory ~/rpi3-kbuild. Same source, patches and arca.config for both; the shared Pi card
                 (make-card-image.sh --board rpi4) takes the rpi4 build and the rpi3 build, one kernel per model.
  --work <dir>   Build tree parent, in the WSL filesystem (default: ~/rpi4-kbuild, rpi3: ~/rpi3-kbuild).
                 Refused under /mnt: a kernel build on DrvFs is many times slower.
  --out <dir>    Where the outputs go (default: <work>/out).
  --dl <dir>     Download directory for the tarball (default: ~/arca-rpi4-dl/linux).
  --reuse        Keep an existing extracted tree (an incremental rebuild).
  --keep-tree    Keep the build tree afterwards. By default it is deleted once the outputs are
                 copied, because it holds several GB of objects nothing else reads.
  --test-tag <t> Test kernel: release becomes 6.12.61-<t>-v7l (rpi3: -v7), so a card on the normal release takes it as an
                 update (env ARCA_KERNEL_TEST_TAG). <t> is [a-z0-9]+. Not for a release.
  --kms          With --test-tag only: build the vc4 KMS display driver (DRM_VC4=m) for a boot with
                 dtoverlay=vc4-kms-v3d instead of v3d-only (kernel/rpi4/kms-trial.sh). Not for a release.
  -h, --help     This text.

Nothing in the repo is written. Modules carry the release string 6.12.61-v7l (rpi3: 6.12.61-v7) and load only on a
zImage from this script.
USAGE
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --board)     shift; BOARD="${1:?--board needs rpi4 or rpi3}" ;;
        --work)      shift; WORK_DIR="${1:?--work needs a directory}" ;;
        --out)       shift; OUT_DIR="${1:?--out needs a directory}" ;;
        --dl)        shift; DL_DIR="${1:?--dl needs a directory}" ;;
        --reuse)     REUSE=1 ;;
        --keep-tree) KEEP_TREE=1 ;;
        --test-tag)  shift; TEST_TAG="${1:?--test-tag needs a tag}" ;;
        --kms)       KMS=1 ;;
        -h|--help)   usage; exit 0 ;;
        *)           echo "Unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
    shift
done
# One source tree, patches and fragment for both boards; the defconfig, release string and DTBs differ.
# rpi4: bcm2711_defconfig (v7l, LPAE). rpi3: bcm2709_defconfig (v7, no LPAE), what Raspberry Pi OS runs on a 3.
# OWN_OVERLAYS: overlays/<name>-overlay.dts of this directory; BOARD_MODULES: modules of that board's chips only.
case "$BOARD" in
    rpi4)
        DEFCONFIG="bcm2711_defconfig"
        KERNEL_RELEASE="6.12.61-v7l"
        DTBS="bcm2711-rpi-4-b bcm2711-rpi-400 bcm2711-rpi-cm4"
        OWN_OVERLAYS="v3d-only"
        BOARD_MODULES="v3d.ko"
        WORK_DIR="${WORK_DIR:-${HOME}/rpi4-kbuild}" ;;
    rpi3)
        DEFCONFIG="bcm2709_defconfig"
        KERNEL_RELEASE="6.12.61-v7"
        DTBS="bcm2710-rpi-3-b bcm2710-rpi-3-b-plus bcm2837-rpi-3-a-plus"
        OWN_OVERLAYS=""
        BOARD_MODULES=""
        WORK_DIR="${WORK_DIR:-${HOME}/rpi3-kbuild}" ;;
    *) echo "Unknown board: ${BOARD} (rpi4 or rpi3)" >&2; exit 2 ;;
esac
case "$TEST_TAG" in *[!a-z0-9]*) echo "Bad --test-tag: ${TEST_TAG} (use [a-z0-9]+)" >&2; exit 2 ;; esac
if [ "$KMS" -eq 1 ] && [ -z "$TEST_TAG" ]; then
    echo "--kms needs --test-tag" >&2
    exit 2
fi
# A test tag goes in front of the defconfig suffix: 6.12.61-v7l becomes 6.12.61-t1-v7l.
[ -z "$TEST_TAG" ] || KERNEL_RELEASE="${KERNEL_RELEASE%-v7*}-${TEST_TAG}-v7${KERNEL_RELEASE##*-v7}"
OUT_DIR="${OUT_DIR:-${WORK_DIR}/out}"
KERNEL_DIR="${WORK_DIR}/linux-${KERNEL_COMMIT}"
KERNEL_TARBALL="${DL_DIR}/linux-${KERNEL_COMMIT}.tar.gz"
KMAKE=(make -C "$KERNEL_DIR" "ARCH=$ARCH" "CROSS_COMPILE=$CROSS_COMPILE")

echo "[0/6] Checking prerequisites..."
missing=0
for tool in "${CROSS_COMPILE}gcc" bc bison flex curl perl; do
    if ! command -v "$tool" &>/dev/null; then
        echo "ERROR: ${tool} not found."
        missing=1
    fi
done
if [ ! -f /usr/include/openssl/opensslv.h ]; then
    echo "ERROR: OpenSSL headers not found (the kernel's host tools need them)."
    missing=1
fi
if [ "$missing" -ne 0 ]; then
    echo "  Install them with: ./setup-build-env.sh --install-deps"
    exit 1
fi
for d in "$WORK_DIR" "$OUT_DIR" "$DL_DIR"; do
    case "$(realpath -m "$d")" in
        /mnt/*) echo "ERROR: ${d} is on DrvFs. Use a path under \$HOME."; exit 1 ;;
    esac
done
[ -f "$FRAGMENT" ] || { echo "ERROR: ${FRAGMENT} not found."; exit 1; }
echo "  Cross compiler: $(${CROSS_COMPILE}gcc --version | head -1)"

echo; echo "[1/6] Kernel source (raspberrypi/linux ${KERNEL_COMMIT})..."
mkdir -p "$WORK_DIR" "$DL_DIR"
if [ "$REUSE" -eq 1 ] && [ -f "${KERNEL_DIR}/Makefile" ]; then
    echo "  --reuse: keeping ${KERNEL_DIR}"
else
    rm -rf "$KERNEL_DIR"
    if [ ! -f "$KERNEL_TARBALL" ]; then
        echo "  Downloading ${KERNEL_URL}"
        if curl -fL --retry 3 -o "${KERNEL_TARBALL}.part" "$KERNEL_URL"; then
            mv "${KERNEL_TARBALL}.part" "$KERNEL_TARBALL"
        else
            echo "ERROR: download failed: ${KERNEL_URL}"
            exit 1
        fi
    fi
    arca_check_kernel_tarball "$KERNEL_TARBALL" "$HASH_FILE" || exit 1
    tar xzf "$KERNEL_TARBALL" -C "$WORK_DIR"
    [ -f "${KERNEL_DIR}/Makefile" ] || { echo "ERROR: the tarball did not unpack to ${KERNEL_DIR}"; exit 1; }
    echo "  Extracted into ${KERNEL_DIR}"
fi
# The archive stores the commit time as every entry's mtime, so the tree's Makefile dates the source.
EPOCH=$(stat -c %Y "${KERNEL_DIR}/Makefile")
KBUILD_BUILD_TIMESTAMP="$(date -u -d "@${EPOCH}")"
export SOURCE_DATE_EPOCH="$EPOCH" KBUILD_BUILD_TIMESTAMP KBUILD_BUILD_VERSION=1
export KBUILD_BUILD_USER=arca KBUILD_BUILD_HOST=build
echo "  Build epoch: ${EPOCH} (${KBUILD_BUILD_TIMESTAMP})"

echo; echo "[2/6] Configuring ${DEFCONFIG} + $(basename "$FRAGMENT") + olddefconfig..."
"${KMAKE[@]}" "$DEFCONFIG"
(cd "$KERNEL_DIR" && ARCH="$ARCH" scripts/kconfig/merge_config.sh -m .config "$FRAGMENT")
"${KERNEL_DIR}/scripts/config" --file "${KERNEL_DIR}/.config" --disable LOCALVERSION_AUTO
if [ -n "$TEST_TAG" ]; then
    lv=$(sed -n 's/^CONFIG_LOCALVERSION="\(.*\)"$/\1/p' "${KERNEL_DIR}/.config")
    "${KERNEL_DIR}/scripts/config" --file "${KERNEL_DIR}/.config" --set-str LOCALVERSION "-${TEST_TAG}${lv}"
fi
if [ "$KMS" -eq 1 ]; then
    "${KERNEL_DIR}/scripts/config" --file "${KERNEL_DIR}/.config" --module DRM_VC4
fi
"${KMAKE[@]}" olddefconfig
# olddefconfig drops or changes a symbol whose dependencies are missing, silently. Every
# fragment line must survive as written.
bad=0
while IFS= read -r line; do
    case "$line" in
        CONFIG_*=*)
            if ! grep -qxF "$line" "${KERNEL_DIR}/.config"; then
                echo "ERROR: .config lacks '${line}' (has: $(grep -E "^(# )?${line%%=*}[= ]" "${KERNEL_DIR}/.config" || echo nothing))"
                bad=1
            fi ;;
        "# CONFIG_"*" is not set")
            sym="${line#\# }"; sym="${sym%% *}"
            if [ "$KMS" -eq 1 ] && [ "$sym" = CONFIG_DRM_VC4 ]; then
                continue
            fi
            if grep -qE "^${sym}=" "${KERNEL_DIR}/.config"; then
                echo "ERROR: .config sets ${sym}, the fragment unsets it"
                bad=1
            fi ;;
    esac
done < "$FRAGMENT"
[ "$bad" -eq 0 ] || exit 1
if [ "$KMS" -eq 0 ] && grep -qE '^CONFIG_DRM_VC4=[ym]' "${KERNEL_DIR}/.config"; then
    echo "ERROR: CONFIG_DRM_VC4 is set: KMS would take the display the firmware framebuffer needs"
    exit 1
fi
# kernelrelease reads include/config/auto.conf, which olddefconfig leaves as it was in a reused tree: sync it for a tagged build.
[ -z "$TEST_TAG" ] || "${KMAKE[@]}" -s syncconfig
release="$("${KMAKE[@]}" -s kernelrelease)"
if [ "$release" != "$KERNEL_RELEASE" ]; then
    echo "ERROR: kernel release is '${release}', expected '${KERNEL_RELEASE}'"
    exit 1
fi
echo "  Fragment holds; release ${release}"

echo; echo "[3/6] Building zImage, modules and dtbs with -j$(nproc)..."
start=$SECONDS
"${KMAKE[@]}" -j"$(nproc)" zImage modules dtbs
echo "  Built in $((SECONDS - start)) s."

echo; echo "[4/6] Copying zImage, device trees and overlays to ${OUT_DIR}..."
rm -rf "${OUT_DIR}/zImage" "${OUT_DIR}/dtbs" "${OUT_DIR}/overlays" "${OUT_DIR}/modules" \
       "${OUT_DIR}/kernel.release" "${OUT_DIR}/config"
mkdir -p "${OUT_DIR}/dtbs" "${OUT_DIR}/overlays"
cp "${KERNEL_DIR}/arch/arm/boot/zImage" "${OUT_DIR}/zImage"
for d in $DTBS; do
    src="${KERNEL_DIR}/arch/arm/boot/dts/broadcom/${d}.dtb"
    [ -s "$src" ] || { echo "ERROR: ${d}.dtb was not built"; exit 1; }
    cp "$src" "${OUT_DIR}/dtbs/"
done
# overlay_map.dtb tells the firmware which overlays apply to which board.
cp "${KERNEL_DIR}"/arch/arm/boot/dts/overlays/*.dtbo "${KERNEL_DIR}/arch/arm/boot/dts/overlays/overlay_map.dtb" \
   "${KERNEL_DIR}/arch/arm/boot/dts/overlays/README" "${OUT_DIR}/overlays/"
for o in $OWN_OVERLAYS; do
    "${KERNEL_DIR}/scripts/dtc/dtc" -@ -q -I dts -O dtb -o "${OUT_DIR}/overlays/${o}.dtbo" "${SCRIPT_DIR}/overlays/${o}-overlay.dts" \
        || { echo "ERROR: overlay ${o} did not compile"; exit 1; }
done
n_ovl=$(find "${OUT_DIR}/overlays" -name '*.dtbo' | wc -l)
[ "$n_ovl" -gt 0 ] || { echo "ERROR: no overlays were built"; exit 1; }
cp "${KERNEL_DIR}/.config" "${OUT_DIR}/config"
echo "$release" > "${OUT_DIR}/kernel.release"
echo "  zImage $(stat -c %s "${OUT_DIR}/zImage") bytes, $(echo "$DTBS" | wc -w) DTBs, ${n_ovl} overlays"

echo; echo "[5/6] Installing modules..."
"${KMAKE[@]}" modules_install INSTALL_MOD_PATH="${OUT_DIR}/modules" INSTALL_MOD_STRIP=1 DEPMOD=true
MODTREE="${OUT_DIR}/modules/lib/modules/${release}"
[ -d "${MODTREE}/kernel" ] || { echo "ERROR: ${MODTREE}/kernel not installed"; exit 1; }
for m in $WANT_MODULES $BOARD_MODULES; do
    [ -n "$(find "${MODTREE}/kernel" -name "$m" -print -quit)" ] || { echo "ERROR: ${m} was not built"; exit 1; }
done
if [ -n "$(find "${MODTREE}" -name '*.ko.*' -print -quit)" ]; then
    echo "ERROR: compressed modules in ${MODTREE}"
    exit 1
fi
echo "  Module tree: ${MODTREE} ($(find "${MODTREE}" -name '*.ko' | wc -l) modules, $(du -sh "${MODTREE}" | cut -f1))"
# Out-of-tree modules (hid-xpadneo, third party) are built against this very tree, which step 6 deletes, so
# now. rootfs/make-card-image.sh installs <out>/modules-extra/*.ko into <release>/extra/ before depmod.
rm -rf "${OUT_DIR}/modules-extra"
bash "${REPO_DIR}/kernel/build-xpadneo.sh" --kdir "$KERNEL_DIR" --out "${OUT_DIR}/modules-extra" \
    --cross "$CROSS_COMPILE" --arch "$ARCH"
[ -s "${OUT_DIR}/modules-extra/hid-xpadneo.ko" ] || { echo "ERROR: hid-xpadneo.ko was not built"; exit 1; }

echo; echo "[6/6] Cleaning up..."
if [ "$KEEP_TREE" -eq 1 ]; then
    echo "  --keep-tree: ${KERNEL_DIR} kept ($(du -sh "$KERNEL_DIR" | cut -f1))"
else
    echo "  Deleting the build tree ${KERNEL_DIR} ($(du -sh "$KERNEL_DIR" | cut -f1))"
    rm -rf "$KERNEL_DIR"
fi
echo "  Outputs: ${OUT_DIR} ($(du -sh "$OUT_DIR" | cut -f1))"
echo "  md5sums:"
md5sum "${OUT_DIR}/zImage" "${OUT_DIR}"/dtbs/*.dtb | sed 's/^/    /'
