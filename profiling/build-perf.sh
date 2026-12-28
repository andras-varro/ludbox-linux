#!/bin/bash
# build-perf.sh - build a static 32-bit ARM (armhf) perf from tools/perf of the kernel tree pinned for the Pi 4,
# so one binary runs on the unit's Buildroot root filesystem and inside the Wine Cellar chroot.
# Run it in WSL; Docker must already be running (it is not started here).
#
# Usage: profiling/build-perf.sh [--tree <dir>] [--work <dir>] [--out <dir>] [--dl <dir>] [--jobs <n>]
#
#   --tree <dir>  An extracted raspberrypi/linux tree of the pinned commit. It is mounted read-only and never
#                 written. Default: the first of $ARCA_LINUX_TREE, ~/rpi4-kbuild/linux-<commit>,
#                 ~/rpi4-kms/linux-<commit>; if none exists the archive of the commit is fetched (sha256 from
#                 kernel/rpi4/linux.hash, checked before tar) and the files perf needs are extracted into <work>.
#   --work <dir>  Build tree (default ~/arca-prof-build). Refused under /mnt: DrvFs is far too slow.
#   --out <dir>   Where perf lands (default <work>/out).
#   --dl <dir>    Download directory for the archive (default ~/arca-rpi4-dl/linux, shared with the kernel build).
#   --jobs <n>    Parallel jobs (default: all cores).
#
# The commit is read from kernel/rpi4/build-image.sh (KERNEL_COMMIT), so perf always matches the kernel on the unit.
# The build runs in a Debian 12 container with the armhf cross compiler and the armhf -dev packages; the image
# arca-perf-build:bookworm is kept as the layer cache (remove it with `docker rmi arca-perf-build:bookworm`).
# Result: <out>/perf (stripped, static). `file` of it is printed at the end.

# shellcheck source-path=SCRIPTDIR
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$HERE/.." && pwd)"
IMAGE=arca-perf-build:bookworm

# Everything perf is configured with. libdw gives DWARF call-graph unwinding, libtraceevent formats tracepoint events.
# The rest is off so the static link has no optional dependency.
PERF_MAKE_ARGS=(
    'ARCH=arm' 'CROSS_COMPILE=arm-linux-gnueabihf-'
    'LDFLAGS=-static' 'WERROR=0' 'DEBUG='
    'NO_LIBPERL=1' 'NO_LIBPYTHON=1' 'NO_LIBBPF=1' 'NO_LIBCRYPTO=1' 'NO_LIBUNWIND=1' 'NO_SLANG=1' 'NO_GTK2=1'
    'NO_LIBNUMA=1' 'NO_LIBAUDIT=1' 'NO_JVMTI=1' 'NO_SDT=1' 'NO_LIBPFM4=1' 'NO_LIBCAPSTONE=1'
    'NO_LIBBABELTRACE=1' 'NO_LIBOPENCSD=1' 'NO_LIBLLVM=1' 'NO_BACKTRACE=1' 'NO_DEMANGLE=1'
    'NO_LIBDEBUGINFOD=1' 'NO_AUXTRACE=1'
)

inside_container() {
    local jobs=$1
    export PKG_CONFIG_LIBDIR=/usr/lib/arm-linux-gnueabihf/pkgconfig:/usr/share/pkgconfig
    export PKG_CONFIG_PATH=
    export PKG_CONFIG=pkg-config
    mkdir -p /build /out
    make -C /linux/tools/perf -j"$jobs" O=/build "${PERF_MAKE_ARGS[@]}" 2>&1 | tail -n 400
    [ -x /build/perf ] || { echo "build-perf.sh: the build left no /build/perf" >&2; exit 1; }
    arm-linux-gnueabihf-strip -o /out/perf /build/perf
    file /out/perf
}

if [ "${1:-}" = "--inside" ]; then
    shift
    inside_container "$@"
    exit
fi

TREE=""
WORK="$HOME/arca-prof-build"
OUT=""
DL="$HOME/arca-rpi4-dl/linux"
JOBS=$(nproc)
while [ "$#" -gt 0 ]; do
    case "$1" in
        --tree) TREE="${2:?--tree needs a directory}"; shift 2 ;;
        --work) WORK="${2:?--work needs a directory}"; shift 2 ;;
        --out)  OUT="${2:?--out needs a directory}"; shift 2 ;;
        --dl)   DL="${2:?--dl needs a directory}"; shift 2 ;;
        --jobs) JOBS="${2:?--jobs needs a number}"; shift 2 ;;
        -h|--help) sed -n '2,/^set -euo/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "build-perf.sh: unknown argument $1" >&2; exit 2 ;;
    esac
done
OUT="${OUT:-$WORK/out}"
for d in "$WORK" "$OUT" "$DL"; do
    case "$(realpath -m "$d")" in
        /mnt/*) echo "build-perf.sh: $d is on DrvFs; use a path under \$HOME" >&2; exit 1 ;;
    esac
done
command -v docker > /dev/null || { echo "build-perf.sh: docker is missing" >&2; exit 1; }
if ! timeout 30 docker info > /dev/null 2>&1; then
    echo "build-perf.sh: Docker is not running; start it and run this again" >&2
    exit 1
fi

COMMIT=$(sed -n 's/^KERNEL_COMMIT="\([0-9a-f]\{40\}\)"$/\1/p' "$REPO/kernel/rpi4/build-image.sh")
[ -n "$COMMIT" ] || { echo "build-perf.sh: no KERNEL_COMMIT in kernel/rpi4/build-image.sh" >&2; exit 1; }
echo "build-perf.sh: kernel commit $COMMIT"

if [ -z "$TREE" ]; then
    for cand in "${ARCA_LINUX_TREE:-}" "$HOME/rpi4-kbuild/linux-$COMMIT" "$HOME/rpi4-kms/linux-$COMMIT"; do
        if [ -n "$cand" ] && [ -f "$cand/Makefile" ] && [ -d "$cand/tools/perf" ]; then
            TREE="$cand"
            break
        fi
    done
fi
mkdir -p "$WORK" "$OUT"
if [ -z "$TREE" ]; then
    # shellcheck source=../lib/arca-kernel-src.sh
    . "$REPO/lib/arca-kernel-src.sh"
    tarball="$DL/linux-$COMMIT.tar.gz"
    mkdir -p "$DL"
    if [ ! -f "$tarball" ]; then
        echo "build-perf.sh: downloading the archive of $COMMIT"
        curl -fL --retry 3 -o "$tarball.part" "https://github.com/raspberrypi/linux/archive/$COMMIT.tar.gz"
        mv "$tarball.part" "$tarball"
    fi
    arca_check_kernel_tarball "$tarball" "$REPO/kernel/rpi4/linux.hash" || exit 1
    TREE="$WORK/linux-$COMMIT"
    if [ ! -f "$TREE/tools/perf/Makefile.perf" ]; then
        rm -rf "${TREE:?}"
        echo "build-perf.sh: extracting the sources perf needs into $TREE"
        tar xzf "$tarball" -C "$WORK" --wildcards \
            "linux-$COMMIT/Makefile" "linux-$COMMIT/tools" "linux-$COMMIT/include" "linux-$COMMIT/scripts" \
            "linux-$COMMIT/arch/arm" "linux-$COMMIT/arch/arm64" "linux-$COMMIT/arch/x86"
    fi
fi
echo "build-perf.sh: source tree $TREE"

# The image is the only state outside <work>: the toolchain layer is reused by the next run.
docker build -t "$IMAGE" - <<'DOCKERFILE'
FROM debian:bookworm
RUN dpkg --add-architecture armhf && apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        build-essential crossbuild-essential-armhf flex bison pkg-config file ca-certificates \
        libelf-dev:armhf libdw-dev:armhf zlib1g-dev:armhf libzstd-dev:armhf liblzma-dev:armhf libbz2-dev:armhf \
        libtraceevent-dev:armhf \
    && rm -rf /var/lib/apt/lists/*
DOCKERFILE

rm -rf "${WORK:?}/build"
mkdir -p "$WORK/build"
docker run --rm --platform linux/amd64 \
    -v "$TREE:/linux:ro" -v "$WORK/build:/build" -v "$OUT:/out" -v "$HERE/build-perf.sh:/src/build-perf.sh:ro" \
    "$IMAGE" bash /src/build-perf.sh --inside "$JOBS"
echo "build-perf.sh: wrote $OUT/perf"
file "$OUT/perf"
