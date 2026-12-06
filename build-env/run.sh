#!/bin/bash
# run.sh — host-side driver for the neutral build container (build-env/Dockerfile).
#
#   build-env/run.sh --out <host-dir> [--commit <rev>] [--tag <tag>] [--deny <file>] [--key <pem>] [--key-mldsa <pem>] [--privileged]
#                    [--fresh] [--no-build-image] <stage>...
#
# Stages are those of build-env/build-release.sh: bundle (with ScummVM and retro), rootfs, gpu (the Pi GPU payload tar), kernel, uboot, image (RW20),
# kernel-rpi3, kernel-rpi4, image-pi (the one Pi 3 + Pi 4/400 card), and all (every one, in the order of build-release.sh:
# gpu and the Pi kernels run before bundle, which adds them to the rpi4 update asset when both exist).
# Run it from Git Bash (docker.exe) or any shell with `docker` on PATH.
#
# What it does:
#   1. builds the image `ludbox-build` (base pinned by digest, user arca, HOME=/build);
#   2. `git bundle`s the commit (default HEAD of this checkout: only COMMITTED files are built)
#      and clones it INSIDE the container into the volume arca-src at /build/src. No bind
#      mount of the checkout, so no host path reaches a __FILE__ or an RPATH. The bundle is
#      mounted read-only at /in, outside /build;
#   3. runs with --hostname build and these named volumes, kept between runs:
#        arca-dl /build/br-dl     Buildroot and kernel downloads
#        arca-br /build/br-rw     the Buildroot output tree (also /build/br-src)
#        arca-kb /build/rw-kbuild-73   kernel work trees (RW20; the Pi kernels in subdirectories)
#        arca-sv /build/sv-cache  the cached upstream ScummVM clone
#        arca-retro /build/retro-build  the libretro core clones (retro/build-cores.sh pins each) and build logs
#        arca-out /build/out      the artifacts
#      `--fresh` also drops arca-src, arca-br, arca-kb, arca-sv, arca-retro, arca-out (not the download cache);
#   4. copies /build/out to --out (a host directory, outside the repo).
# --deny <file> mounts a local leak-gate deny file read-only at the path release.sh expects;
# it is never copied into the image or the volumes.
# --key <pem> mounts the update signing key read-only and sets ARCA_UPDATE_SIGNING_KEY to it, the
# same way; --key-mldsa <pem> does the same for the ML-DSA-65 key (ARCA_UPDATE_SIGNING_KEY_MLDSA). release.sh refuses to stage
# without both keys (or --unsigned-update); the image carries the OpenSSL >= 3.5 signer (ARCA_OPENSSL_PREFIX).
# --tag <tag> names the build: the tag must exist in this checkout and point at the commit being built (else refused).
# It reaches the container as ARCA_RELEASE_TAG, so the bundle tarball carries it and every card image gets --source-tag.
# Without it the bundle is named by date and the images warn "no source tag". Nothing is published either way.
# --privileged is needed only for the image stages (`image`, `image-pi`: loop devices).
set -euo pipefail

DOCKER="${DOCKER:-docker}"
command -v "$DOCKER" >/dev/null 2>&1 || DOCKER="/c/Program Files/Docker/Docker/resources/bin/docker.exe"
export MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*'

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$SCRIPT_DIR/.." && pwd)"
IMAGE=ludbox-build
OUT="" COMMIT=HEAD TAG="" DENY="" KEY="" KEY2="" PRIV=() FRESH=0 BUILD_IMAGE=1
usage() { sed -n '2,/^set -euo/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'; exit "${1:-0}"; }
while [ $# -gt 0 ]; do
    case "$1" in
        --out) OUT="${2:?--out needs a directory}"; shift 2 ;;
        --commit) COMMIT="${2:?--commit needs a rev}"; shift 2 ;;
        --tag) TAG="${2:?--tag needs a tag}"; shift 2 ;;
        --deny) DENY="${2:?--deny needs a file}"; shift 2 ;;
        --key) KEY="${2:?--key needs a file}"; shift 2 ;;
        --key-mldsa) KEY2="${2:?--key-mldsa needs a file}"; shift 2 ;;
        --privileged) PRIV=(--privileged); shift ;;
        --fresh) FRESH=1; shift ;;
        --no-build-image) BUILD_IMAGE=0; shift ;;
        -h|--help) usage 0 ;;
        -*) echo "unknown option: $1" >&2; usage 2 ;;
        *) break ;;
    esac
done
if [ -z "$OUT" ] || [ $# -eq 0 ]; then usage 2; fi
case "$(cd "$(dirname "$OUT")" && pwd -P)/$(basename "$OUT")/" in
    "$REPO"/*) echo "--out is inside the repository: choose a directory outside it" >&2; exit 2 ;;
esac

win() { if command -v cygpath >/dev/null 2>&1; then cygpath -w "$1"; else echo "$1"; fi; }

[ "$BUILD_IMAGE" -eq 0 ] || "$DOCKER" build -f "$(win "$REPO/build-env/Dockerfile")" -t "$IMAGE" "$(win "$REPO")"

WORK="$(mktemp -d)"; CID="arca-build-$$"
trap 'rm -rf "$WORK"; "$DOCKER" rm -f "$CID" >/dev/null 2>&1 || true' EXIT
git -C "$(win "$REPO")" rev-parse --verify -q "$COMMIT^{commit}" >/dev/null || { echo "no such commit: $COMMIT" >&2; exit 2; }
SHA="$(git -C "$(win "$REPO")" rev-parse "$COMMIT")"
if [ -n "$TAG" ]; then
    case "$TAG" in *[!A-Za-z0-9._-]*) echo "--tag may contain only letters, digits, . _ -" >&2; exit 2 ;; esac
    TSHA="$(git -C "$(win "$REPO")" rev-parse --verify -q "refs/tags/$TAG^{commit}")" || { echo "no such tag: $TAG" >&2; exit 2; }
    [ "$TSHA" = "$SHA" ] || { echo "tag $TAG points at $TSHA, not at the commit being built ($SHA)" >&2; exit 2; }
fi
git -C "$(win "$REPO")" update-ref refs/arca-build/head "$SHA"
# The release tag rides in the bundle (the clone in the container would otherwise have no tag, and
# post-build.sh's `git describe` would print the bare hash as the image version).
BUNDLE_REFS=(refs/arca-build/head); [ -z "$TAG" ] || BUNDLE_REFS+=("refs/tags/$TAG")
git -C "$(win "$REPO")" bundle create "$(win "$WORK")/repo.bundle" "${BUNDLE_REFS[@]}" >/dev/null 2>&1
git -C "$(win "$REPO")" update-ref -d refs/arca-build/head

# Git LFS content is not in a bundle: overlay the real files of the checkout (only those LFS
# tracks and the build reads, not the photos) so a pointer file never reaches a package.
git -C "$(win "$REPO")" lfs ls-files -n 2>/dev/null | grep -v -e '^boards/rw20/photos/' -e '^boards/bbb/photos/' > "$WORK/lfs.lst" || true
if [ -s "$WORK/lfs.lst" ]; then
    while read -r f; do
        if head -c 60 "$REPO/$f" | grep -q 'git-lfs.github.com'; then echo "LFS file not fetched on this host: $f" >&2; exit 2; fi
    done < "$WORK/lfs.lst"
    (cd "$REPO" && tar -cf "$WORK/lfs.tar" -T "$WORK/lfs.lst")
fi

if [ "$FRESH" -eq 1 ]; then
    for v in arca-src arca-br arca-kb arca-sv arca-retro arca-out; do "$DOCKER" volume rm -f "$v" >/dev/null 2>&1 || true; done
fi
# The Dockerfile creates these directories owned by arca, so a new named volume inherits that.
ARGS=(--name "$CID" --hostname build ${PRIV[@]+"${PRIV[@]}"}
      -v arca-src:/build/src -v arca-dl:/build/br-dl -v arca-br:/build/br-rw
      -v arca-kb:/build/rw-kbuild-73 -v arca-sv:/build/sv-cache -v arca-retro:/build/retro-build -v arca-out:/build/out
      -v "$(win "$WORK"):/in:ro" -e "ARCA_COMMIT=$SHA" ${TAG:+-e "ARCA_RELEASE_TAG=$TAG"} -e "GIT_LFS_SKIP_SMUDGE=1" ${ARCA_KERNEL_TEST_TAG:+-e "ARCA_KERNEL_TEST_TAG=$ARCA_KERNEL_TEST_TAG"})
if [ -n "$DENY" ]; then ARGS+=(-v "$(win "$DENY"):/build/.config/arca/leak-deny.txt:ro"); fi
if [ -n "$KEY" ]; then
    ARGS+=(-v "$(win "$KEY"):/in-key/update-signing.pem:ro" -e "ARCA_UPDATE_SIGNING_KEY=/in-key/update-signing.pem")
fi
if [ -n "$KEY2" ]; then
    ARGS+=(-v "$(win "$KEY2"):/in-key/update-signing-mldsa.pem:ro" -e "ARCA_UPDATE_SIGNING_KEY_MLDSA=/in-key/update-signing-mldsa.pem")
fi
rc=0
"$DOCKER" run "${ARGS[@]}" "$IMAGE" /build/src/build-env/build-release.sh "$@" || rc=$?
mkdir -p "$OUT"
"$DOCKER" cp "$CID:/build/out/." "$(win "$OUT")" || { echo "copy-out failed" >&2; rc=1; }
exit "$rc"
