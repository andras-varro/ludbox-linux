#!/bin/sh
# arca-os-release.sh [REPO_ROOT] — print the device's /etc/os-release on stdout.
#
# The one place the image version is computed. The rootfs build (rootfs/board/arca/post-build.sh)
# installs the output as the image's usr/lib/os-release, and release.sh puts the same output into
# the update asset, so an over-the-air update moves the version the Control Panel shows
# (native_apps/common/product.c, VERSION_ID) instead of leaving the first image's value there.
#
# Output: the repo's name file (rootfs/board/arca/os-release, kept version-free) plus two keys, both
# against release tags only (v<N>..., never a marker tag such as last-vendor-rootfs):
#   VERSION_ID="<nearest release tag>"  e.g. v3.2.4, also on a dev build past it or a dirty tree. It
#     is the changelog lookup key: a unit shows the sections newer than its VERSION_ID.
#   BUILD_ID="<git describe --dirty>"   e.g. v3.2.4-3-gabc1234-dirty: the exact build.
# Without a reachable release tag VERSION_ID is "unknown" (a bare hash claims no changelog position);
# without git or a repo both are "unknown", never empty. REPO_ROOT defaults to the
# repo this script sits in; exits 1 when the name file is unreadable.
root=${1:-$(cd "$(dirname "$0")/.." && pwd)}
base="$(cd "$(dirname "$0")/.." && pwd)/rootfs/board/arca/os-release"
[ -r "$base" ] || { echo "arca-os-release: cannot read $base" >&2; exit 1; }
clean() { tr -cd 'A-Za-z0-9._+~-'; }
ver=$(git -C "$root" describe --tags --match 'v[0-9]*' --abbrev=0 2>/dev/null | clean) || ver=""
bld=$(git -C "$root" describe --tags --match 'v[0-9]*' --always --dirty 2>/dev/null | clean) || bld=""
[ -n "$ver" ] || { ver=unknown; echo "arca-os-release: no release tag reachable, VERSION_ID=unknown" >&2; }
[ -n "$bld" ] || { bld=unknown; echo "arca-os-release: git describe failed, BUILD_ID=unknown" >&2; }
cat "$base"
printf 'VERSION_ID="%s"\n' "$ver"
printf 'BUILD_ID="%s"\n' "$bld"
