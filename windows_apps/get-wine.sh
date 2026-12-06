#!/bin/sh
# get-wine.sh - installed as /usr/local/bin/get-wine in the lab chroot: fetch one WineHQ stable i386 build
# for Debian 12 (the wine-stable-i386 and wine-stable debs), check both against the WineHQ Packages
# index and, if hashes are given, against those too, and unpack it to <dest>. The index is fetched over
# HTTPS and its signature is not checked; the pins in chroot-setup.sh are what makes a build reproducible.
# Usage: get-wine <version> <dest> [<sha256>...]     e.g. get-wine 8.0.2 /root/wine-8.0.2
set -eu
if [ $# -lt 2 ]; then
    echo "usage: get-wine <version> <dest> [<sha256>...]" >&2
    exit 2
fi
V=$1
OUT=$2
shift 2
BASE=https://dl.winehq.org/wine-builds/debian
DL=/root/dl/winehq
IDX=$DL/Packages
D=$DL/$V
mkdir -p "$D"
if [ ! -s "$IDX" ]; then
    curl -fsSL -o "$IDX.part" "$BASE/dists/bookworm/main/binary-i386/Packages"
    mv "$IDX.part" "$IDX"
fi
for p in wine-stable-i386 wine-stable; do
    f=$(grep "^Filename: pool/main/w/wine/${p}_${V}[~.]" "$IDX" | head -1 | cut -d' ' -f2)
    if [ -z "$f" ]; then
        echo "get-wine: no $p $V in the index" >&2
        exit 1
    fi
    want=$(grep -A8 "^Filename: $f\$" "$IDX" | grep '^SHA256:' | cut -d' ' -f2)
    deb=$D/$(basename "$f")
    if [ ! -f "$deb" ]; then
        curl -fsSL -o "$deb.part" "$BASE/$f"
        mv "$deb.part" "$deb"
    fi
    got=$(sha256sum "$deb" | cut -d' ' -f1)
    if [ "$got" != "$want" ]; then
        echo "get-wine: $deb does not match the index" >&2
        exit 1
    fi
    if [ $# -gt 0 ]; then
        pinned=no
        for s in "$@"; do
            if [ "$got" = "$s" ]; then
                pinned=yes
            fi
        done
        if [ "$pinned" != yes ]; then
            echo "get-wine: $deb matches none of the given hashes" >&2
            exit 1
        fi
    fi
done
rm -rf "$OUT.x"
mkdir -p "$OUT.x"
for deb in "$D"/*.deb; do
    dpkg-deb -x "$deb" "$OUT.x"
done
rm -rf "$OUT"
mv "$OUT.x/opt/wine-stable" "$OUT"
rm -rf "$OUT.x"
echo "get-wine: $V unpacked to $OUT"
