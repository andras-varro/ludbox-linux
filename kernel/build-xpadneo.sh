#!/bin/bash
# build-xpadneo.sh - build hid-xpadneo.ko (kernel/3rdparty/xpadneo/) against a configured kernel tree
#
# Usage: build-xpadneo.sh --kdir <built kernel tree> --out <dir> [--cross <prefix>] [--arch <arch>]
#
# The tree must have been BUILT (Module.symvers present), not only prepared: MODVERSIONS is on in both of
# our kernels, so a module without the tree's symbol CRCs does not load. kernel/rpi4/build-image.sh calls
# this before it deletes its tree; kernel/build-modules.sh calls it for the RW20's 7.3.4 tree. The source is
# copied to a scratch directory first and is never built in the repo.
# Produces <out>/hid-xpadneo.ko, stripped of debug info (DWARF names the build tree).

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
SRC="${SCRIPT_DIR}/3rdparty/xpadneo/src"
KDIR=""; OUT=""; CROSS="arm-linux-gnueabihf-"; ARCH="arm"
# Upstream commit the vendored source is (kernel/3rdparty/xpadneo/README.md); the module's version string.
VERSION="git-75158dd"

while [ $# -gt 0 ]; do
    case "$1" in
        --kdir)  shift; KDIR="${1:?--kdir needs a directory}" ;;
        --out)   shift; OUT="${1:?--out needs a directory}" ;;
        --cross) shift; CROSS="${1?--cross needs a prefix}" ;;
        --arch)  shift; ARCH="${1:?--arch needs an architecture}" ;;
        -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
        *) echo "ERROR: unknown argument $1" >&2; exit 2 ;;
    esac
    shift
done
if [ -z "$KDIR" ] || [ -z "$OUT" ]; then echo "ERROR: --kdir and --out are required" >&2; exit 2; fi
for f in .config Module.symvers; do
    [ -f "${KDIR}/${f}" ] || { echo "ERROR: ${KDIR}/${f} missing: the tree must be built, not only prepared" >&2; exit 1; }
done

STAGE="$(mktemp -d "${TMPDIR:-/tmp}/xpadneo-build.XXXXXX")"
trap 'rm -rf "$STAGE"' EXIT
cp -r "${SRC}/." "$STAGE/"
make -C "$KDIR" ARCH="$ARCH" CROSS_COMPILE="$CROSS" LD="${CROSS}ld.bfd" M="$STAGE" VERSION="$VERSION" modules
mkdir -p "$OUT"
cp "$STAGE/hid-xpadneo.ko" "$OUT/hid-xpadneo.ko"
"${CROSS}strip" --strip-debug "$OUT/hid-xpadneo.ko"
echo "built: ${OUT}/hid-xpadneo.ko  md5 $(md5sum "$OUT/hid-xpadneo.ko" | cut -d' ' -f1)"
