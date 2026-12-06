#!/bin/sh
# arca-os-release.sh [REPO_ROOT] — print the device's /etc/os-release on stdout.
#
# The one place the image version is computed. The rootfs build (rootfs/board/arca/post-build.sh)
# installs the output as the image's usr/lib/os-release, and release.sh puts the same output into
# the update asset, so an over-the-air update moves the version the Control Panel shows
# (native_apps/common/product.c, VERSION_ID) instead of leaving the first image's value there.
#
# Output: the repo's name file (rootfs/board/arca/os-release, kept version-free) plus
# VERSION_ID="<git describe>" against release tags (v<N>..., never a marker tag such as
# last-vendor-rootfs), so a dirty tree says so. Without git or a repo the value is the word
# "unknown", never empty, so an image without provenance still says so. REPO_ROOT defaults to the
# repo this script sits in; exits 1 when the name file is unreadable.
root=${1:-$(cd "$(dirname "$0")/.." && pwd)}
base="$(cd "$(dirname "$0")/.." && pwd)/rootfs/board/arca/os-release"
[ -r "$base" ] || { echo "arca-os-release: cannot read $base" >&2; exit 1; }
ver=$(git -C "$root" describe --tags --match 'v[0-9]*' --always --dirty 2>/dev/null | tr -cd 'A-Za-z0-9._+~-') || ver=""
[ -n "$ver" ] || { ver=unknown; echo "arca-os-release: git describe failed, VERSION_ID=unknown" >&2; }
cat "$base"
printf 'VERSION_ID="%s"\n' "$ver"
