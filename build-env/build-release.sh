#!/bin/bash
# build-release.sh — the release build for every board, run INSIDE the container (build-env/run.sh starts it).
#   build-release.sh <stage>...   stages: rootfs gpu kernel-rpi3 kernel-rpi4 bundle kernel uboot image image-pi all
#   (rootfs FIRST: native_apps links OpenSSL from its staging dir; gpu needs rootfs and runs before bundle and image-pi, which both carry its tar;
#    image-pi needs rootfs, bundle, gpu, kernel-rpi3 and kernel-rpi4)
#   (kernel-rpi3 and kernel-rpi4 BEFORE bundle for a Pi update asset that carries the kernel parts: bundle passes
#   --update-kernel-rpi3/-rpi4 to release.sh when both $OUT/kernel-rpi3 and $OUT/kernel-rpi4 exist; the ML-DSA key is run.sh --key-mldsa)
# Everything lands under /build/out (the only directory run.sh copies back):
#   bundle/        release.sh --stage-only output (the offline bundle, includes ScummVM and retro)
#   release/       the three files release.sh writes outside --out, so run.sh can copy them:
#                  ludbox-apps-<tag>.tar.gz, ludbox-update-rw20.tar.gz and its .sig and .sig2 (those only
#                  with a signing key, which is then required to exist)
#   rootfs/        rootfs.tar, legal-info/ and build/packages-file-list.txt (Buildroot, rootfs/build-rootfs.sh; the source offer needs the list beside legal-info/)
#   kernel/        RW20 kernel/build-image.sh output; vmlinux is never copied
#   uboot/         MLO and u-boot.img (uboot/build.sh)
#   image/         the RW20 card image (needs --privileged)
#   gpu/           gpu-rpi4.tar, the Pi GPU payload (rootfs/board/rpi4/build-gpu.sh; lib/arca-payload.sh): the bundle stage passes it to release.sh
#                  as --payload gpu=, image-pi to make-card-image.sh as --gpu; the work and stage trees stay in the container
#   kernel-rpi3/, kernel-rpi4/   kernel/rpi4/build-image.sh --board <b> output
#   image-pi/      the one Pi card image for Pi 3 and Pi 4/400 (make-card-image.sh --board rpi4; needs --privileged)
# ARCA_RELEASE_TAG (run.sh --tag) names the bundle and is passed as --source-tag to every make-card-image.sh call; unset, the
# bundle is named by date and the card images warn that they have no source tag.
# `all` runs every stage in that order. The ScummVM clone is cached in the volume arca-sv. retro IS built here (release.sh stages
# it: retro/build-and-deploy.sh --bundle runs retro/build-cores.sh, which clones each core at its pin into HOME/retro-build and
# builds it); that directory is the volume arca-retro, so a re-run reuses the clones (checked out at the pin, git clean -fdx) and
# recompiles every core. IMAGE_EXCLUDE cores (vice, fuse, ep128emu) are neither built nor staged.
set -euo pipefail
cd /build/src
OUT=/build/out
TAG="${ARCA_RELEASE_TAG:-}"
SRCTAG=(); [ -z "$TAG" ] || SRCTAG=(--source-tag "$TAG")
log() { printf '== %s  %s\n' "$(date -u +%H:%M:%S)" "$*"; }
t0=$SECONDS

# The ScummVM tree is gitignored, so the cloned source has none: clone upstream once into the
# volume arca-sv, then give this run a local clone and let setup-build-env.sh pin it and restore
# our backend (the same code a developer host runs).
ensure_scummvm() {
    local cache=/build/sv-cache/scummvm pin
    pin="$(sed -n 's/^\([0-9a-f]\{40\}\)$/\1/p' scummvm-arca/upstream-commit | head -n 1)"
    [ -n "$pin" ] || { echo "no pin in scummvm-arca/upstream-commit" >&2; exit 1; }
    if [ ! -d "$cache/.git" ]; then
        log "scummvm: cloning upstream into the cache"
        rm -rf "$cache"; mkdir -p /build/sv-cache
        git clone -q https://github.com/scummvm/scummvm.git "$cache"
    elif ! git -C "$cache" cat-file -e "$pin^{commit}" 2>/dev/null; then
        git -C "$cache" fetch -q origin
    fi
    rm -rf /build/src/scummvm
    git clone -q "$cache" /build/src/scummvm
    bash setup-build-env.sh --scummvm >/dev/null || true
    [ "$(git -C /build/src/scummvm rev-parse HEAD)" = "$pin" ] || { echo "scummvm is not at the pin" >&2; exit 1; }
}
stage_bundle() {
    ensure_scummvm
    # Both Pi kernel parts already staged in $OUT (kernel-rpi3 and kernel-rpi4 ran earlier, in this or a past run) go into the
    # rpi4 update asset; one alone is ignored (release.sh wants both or neither).
    local UKARGS=()
    if [ -d "$OUT/kernel-rpi3" ] && [ -d "$OUT/kernel-rpi4" ]; then
        UKARGS=(--update-kernel-rpi3 "$OUT/kernel-rpi3" --update-kernel-rpi4 "$OUT/kernel-rpi4")
    fi
    # The Wine Cellar component is built OUTSIDE this container (windows_apps/build-component.sh drives Docker itself, ~43 min; there is no Docker in here).
    # Put its output (winlab-rpi4.tar, winlab.id) into the arca-out volume as winlab/ first (docker cp); absent = a release without the component.
    # A stale component is refused, never rebuilt here (build-env/winlab-fresh.sh: its winlab.commit against this checkout's windows_apps/).
    if [ -f "$OUT/winlab/winlab-rpi4.tar" ] && [ -s "$OUT/winlab/winlab.id" ]; then
        bash build-env/winlab-fresh.sh "$OUT/winlab" HEAD || exit 1
        UKARGS+=(--winlab "$OUT/winlab")
    fi
    log "bundle: release.sh --stage-only ${UKARGS[*]:-}"
    # release.sh writes the tarball, the update asset and its signature into /build/src/build, a volume that is
    # not copied out: clear stale ones (an old tag or date) first, then copy this run's into $OUT/release.
    rm -f build/ludbox-apps-*.tar.gz build/ludbox-update-*.tar.gz build/ludbox-update-*.tar.gz.sig* build/ludbox-update-*.id build/ludbox-update-*.id.sig*
    bash release.sh --stage-only --skip-tests --out "$OUT/bundle" --payload "gpu=$GPUTAR" ${UKARGS[@]+"${UKARGS[@]}"} \
        --component native_apps --component vnc_client --component scummvm-arca \
        --component bluetooth --component wifi --component screen_mirror --component usb_host --component retro
    rm -rf "$OUT/release"; mkdir -p "$OUT/release"
    local f n=0
    for f in build/ludbox-apps-*.tar.gz build/ludbox-update-*.tar.gz build/ludbox-update-*.tar.gz.sig* build/ludbox-update-*.id build/ludbox-update-*.id.sig*; do
        [ -f "$f" ] || continue
        cp "$f" "$OUT/release/"; n=$((n + 1))
    done
    ls build/ludbox-apps-*.tar.gz >/dev/null 2>&1 || { echo "release.sh produced no ludbox-apps tarball" >&2; exit 1; }
    ls build/ludbox-update-*.tar.gz >/dev/null 2>&1 || { echo "release.sh produced no update asset" >&2; exit 1; }
    if [ -n "${ARCA_UPDATE_SIGNING_KEY:-}" ]; then
        ls build/ludbox-update-*.tar.gz.sig >/dev/null 2>&1 || { echo "a signing key was given and the update asset has no .sig" >&2; exit 1; }
        if [ -n "${ARCA_UPDATE_SIGNING_KEY_MLDSA:-}" ]; then ls build/ludbox-update-*.tar.gz.sig2 >/dev/null 2>&1 || { echo "an ML-DSA key was given and the update asset has no .sig2" >&2; exit 1; }; fi
    fi
    log "bundle: copied $n release file(s) to $OUT/release"
}
stage_rootfs() {
    log "rootfs: build-rootfs.sh"
    bash rootfs/build-rootfs.sh
    mkdir -p "$OUT/rootfs"
    cp /build/br-rw-out/rootfs.tar "$OUT/rootfs/"
    cp -r /build/br-rw/legal-info "$OUT/rootfs/legal-info"
    # the source offer needs build/packages-file-list.txt as a sibling of legal-info/ (make-source-offer.sh refuses without it)
    mkdir -p "$OUT/rootfs/build"
    cp /build/br-rw/build/packages-file-list.txt "$OUT/rootfs/build/packages-file-list.txt"
}
# The Pi GPU payload (Mesa, libdrm, the N64 core), built against the rootfs stage's Buildroot tree and the source tree it
# extracted (for the patches). /build/br-src is not a volume, so this stage needs the rootfs stage in the same run.
# The work and stage trees stay in the container; only the tar is kept, in $OUT/gpu.
GPUTAR="$OUT/gpu/gpu-rpi4.tar"
stage_gpu() {
    local brsrc
    for brsrc in /build/br-src/buildroot-*; do [ -d "$brsrc" ] && break; done
    [ -d "$brsrc" ] || { echo "gpu: no Buildroot source under /build/br-src: run the rootfs stage first, in the same run" >&2; exit 1; }
    log "gpu: build-gpu.sh"
    bash rootfs/board/rpi4/build-gpu.sh --br /build/br-rw --br-src "$brsrc" --dl /build/br-dl/gpu --out /build/rpi4-gpu
    rm -rf "$OUT/gpu"; mkdir -p "$OUT/gpu"
    cp /build/rpi4-gpu/gpu-rpi4.tar "$GPUTAR"
}
stage_kernel() {
    log "kernel: build-image.sh"
    bash kernel/build-image.sh --out "$OUT/kernel"
    rm -f "$OUT/kernel/vmlinux"
    # build/ and source/ point into the work tree (dangling outside it; the image builder drops them),
    # and a Windows copy-out cannot create symlinks
    find "$OUT/kernel/modules" -type l -delete
}
stage_uboot() {
    log "uboot: build.sh"
    bash uboot/build.sh --out "$OUT/uboot"
}
stage_image() {
    log "image: make-card-image.sh (needs --privileged: loop devices)"
    mkdir -p "$OUT/image"
    sudo --preserve-env=SOURCE_DATE_EPOCH,HOME,TZ,LANG,LC_ALL bash rootfs/make-card-image.sh \
        --mlo "$OUT/uboot/MLO" --uboot "$OUT/uboot/u-boot.img" --kernel "$OUT/kernel/uImage-test" \
        --modules "$OUT/kernel/modules-extra" --modules-tree "$OUT/kernel/modules" \
        ${SRCTAG[@]+"${SRCTAG[@]}"} --bundle "$OUT/bundle" --legal-info "$OUT/rootfs/legal-info" \
        "$OUT/rootfs/rootfs.tar" "$OUT/image/ludbox-rw20.img"
    sudo chown -R arca:arca "$OUT/image"
}

# Pi kernels, firmware and card images. The work tree sits in the arca-kb volume, the tarball and
# firmware downloads in arca-dl; --board picks bcm2709 (rpi3, release *-v7) or bcm2711 (rpi4, *-v7l). One card carries both.
pi_kernel() {
    log "kernel-$1: kernel/rpi4/build-image.sh --board $1"
    rm -rf "$OUT/kernel-$1"
    bash kernel/rpi4/build-image.sh --board "$1" ${ARCA_KERNEL_TEST_TAG:+--test-tag "$ARCA_KERNEL_TEST_TAG"} --work "/build/rw-kbuild-73/$1" \
        --dl /build/br-dl/linux-rpi --out "$OUT/kernel-$1"
    # build/ and source/ are dangling outside the work tree, the image builder drops them, and a Windows copy-out cannot create symlinks
    find "$OUT/kernel-$1/modules" -type l -delete
}
stage_image-pi() {
    log "image-pi: make-card-image.sh --board rpi4 (one card for Pi 3 and Pi 4/400; needs --privileged: loop devices)"
    bash rootfs/board/rpi4/fetch-firmware.sh --dir /build/br-dl/firmware-pi
    mkdir -p "$OUT/image-pi"
    sudo --preserve-env=SOURCE_DATE_EPOCH,HOME,TZ,LANG,LC_ALL bash rootfs/make-card-image.sh \
        --board rpi4 --kernel-out "$OUT/kernel-rpi4" --kernel-out-rpi3 "$OUT/kernel-rpi3" --firmware /build/br-dl/firmware-pi --gpu "$GPUTAR" \
        ${SRCTAG[@]+"${SRCTAG[@]}"} --bundle "$OUT/bundle" --legal-info "$OUT/rootfs/legal-info" \
        "$OUT/rootfs/rootfs.tar" "$OUT/image-pi/ludbox-pi.img"
    sudo chown -R arca:arca "$OUT/image-pi"
}
stage_kernel-rpi3() { pi_kernel rpi3; }
stage_kernel-rpi4() { pi_kernel rpi4; }

[ $# -gt 0 ] || { sed -n '2,3p' "$0"; exit 2; }
for s in "$@"; do
    case "$s" in
        all) set -- rootfs gpu kernel-rpi3 kernel-rpi4 bundle kernel uboot image image-pi; break ;;
    esac
done
for s in "$@"; do
    case "$s" in
        bundle|rootfs|gpu|kernel|uboot|image|kernel-rpi3|kernel-rpi4|image-pi) "stage_$s"; log "$s done after $((SECONDS - t0)) s" ;;
        *) echo "unknown stage: $s" >&2; exit 2 ;;
    esac
done
