#!/bin/bash
# make-stage1.sh - first stage of the lab chroot: debootstrap --foreign of Debian 12 armhf, packed as a
# tarball for setup.sh. Run as root on a Debian or Ubuntu host with debootstrap (WSL works); the unit has
# no debootstrap, so the second stage runs there.
# Usage: make-stage1.sh <out.tgz>
set -euo pipefail

if [ $# -ne 1 ]; then
    echo "usage: make-stage1.sh <out.tgz>" >&2
    exit 2
fi
OUT=$(realpath -m "$1")
if ! command -v debootstrap >/dev/null; then
    echo "make-stage1.sh: debootstrap is missing (apt-get install debootstrap)" >&2
    exit 1
fi
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
debootstrap --arch=armhf --foreign --variant=minbase --include=ca-certificates,wget,xz-utils,procps \
    bookworm "$WORK/root" http://deb.debian.org/debian
# debootstrap copies the build host's resolver config; setup.sh writes the unit's.
rm -f "$WORK/root/etc/resolv.conf"
tar --numeric-owner -czf "$OUT" -C "$WORK/root" .
echo "make-stage1.sh: wrote $OUT"
