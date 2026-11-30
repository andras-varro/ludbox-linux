#!/bin/bash
# build-rw20.sh — the RW20 release build, run INSIDE the container (build-env/run.sh starts it).
#   build-rw20.sh <stage>...      stages: rootfs bundle kernel uboot image all (rootfs FIRST: native_apps links OpenSSL from its staging dir)
# Everything lands under /build/out (the only directory run.sh copies back):
#   bundle/   release.sh --stage-only output (the offline bundle tarball)
#   rootfs/   rootfs.tar and legal-info/ (Buildroot, rootfs/build-rootfs.sh)
#   kernel/   kernel/build-image.sh output; vmlinux is never copied
#   uboot/    MLO and u-boot.img (uboot/build.sh)
#   image/    the card image (needs --privileged)
# ScummVM and retro are not built here (slow; they need upstream clones).
set -euo pipefail
cd /build/src
OUT=/build/out
log() { printf '== %s  %s\n' "$(date -u +%H:%M:%S)" "$*"; }
t0=$SECONDS

stage_bundle() {
    log "bundle: release.sh --stage-only"
    # wifi/ copies three binaries out of $BR_TARGET and runs check-arm-safe.sh on them, which cannot
    # judge a stripped binary. The Buildroot target is stripped (defconfig), so hand wifi/ the
    # unstripped originals (Buildroot's build and staging trees) in a scratch target tree.
    local u=/build/br-unstripped br=/build/br-rw
    rm -rf "$u"; mkdir -p "$u/usr/sbin" "$u/usr/lib"
    cp -L "$br"/build/wpa_supplicant-*/wpa_supplicant/wpa_supplicant "$u/usr/sbin/"
    cp -L "$br/staging/usr/lib/libnl-3.so.200" "$br/staging/usr/lib/libnl-genl-3.so.200" "$u/usr/lib/"
    BR_TARGET="$u" bash release.sh --stage-only --skip-tests --out "$OUT/bundle" \
        --component native_apps --component vnc_client --component bluetooth \
        --component wifi --component usb_host
}
stage_rootfs() {
    log "rootfs: build-rootfs.sh"
    bash rootfs/build-rootfs.sh
    mkdir -p "$OUT/rootfs"
    cp /build/br-rw-out/rootfs.tar "$OUT/rootfs/"
    cp -r /build/br-rw/legal-info "$OUT/rootfs/legal-info"
}
stage_kernel() {
    log "kernel: build-image.sh"
    bash kernel/build-image.sh --out "$OUT/kernel"
    rm -f "$OUT/kernel/vmlinux"
}
stage_uboot() {
    log "uboot: build.sh"
    bash uboot/build.sh
}
stage_image() {
    log "image: make-card-image.sh (privileged)"
    echo "image stage: see progress notes; not wired yet" >&2
    return 2
}

[ $# -gt 0 ] || { sed -n '2,3p' "$0"; exit 2; }
for s in "$@"; do
    case "$s" in
        all) set -- rootfs bundle kernel uboot image; break ;;
    esac
done
for s in "$@"; do
    case "$s" in
        bundle|rootfs|kernel|uboot|image) "stage_$s"; log "$s done after $((SECONDS - t0)) s" ;;
        *) echo "unknown stage: $s" >&2; exit 2 ;;
    esac
done
