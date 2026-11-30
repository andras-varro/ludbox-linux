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
    # wifi/ and usb_host/ copy binaries out of $HOME/br-rw/target and run check-arm-safe.sh on them,
    # which cannot judge a stripped binary; the Buildroot target is stripped (defconfig). So release.sh
    # runs under a scratch HOME whose br-rw/target holds the UNSTRIPPED originals (Buildroot's build
    # and staging trees) and whose every other entry links to the real one.
    local h=/build/h br=/build/br-rw e
    rm -rf "$h"; mkdir -p "$h/br-rw/target/usr/sbin" "$h/br-rw/target/usr/lib" "$h/br-rw/target/sbin"
    for e in /build/* /build/.[!.]*; do
        case "$e" in /build/h|/build/br-rw|/build/src|/build/out) continue ;; esac
        [ -e "$e" ] && ln -s "$e" "$h/$(basename "$e")"
    done
    for e in "$br"/*; do [ "$(basename "$e")" = target ] || ln -s "$e" "$h/br-rw/$(basename "$e")"; done
    cp -L "$br"/build/wpa_supplicant-*/wpa_supplicant/wpa_supplicant "$h/br-rw/target/usr/sbin/"
    cp -L "$br/staging/usr/lib/libnl-3.so.200" "$br/staging/usr/lib/libnl-genl-3.so.200" "$h/br-rw/target/usr/lib/"
    cp -L "$br"/build/dosfstools-*/src/fsck.fat "$h/br-rw/target/sbin/"
    HOME="$h" bash release.sh --stage-only --skip-tests --out "$OUT/bundle" \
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
        --bundle "$OUT/bundle" --legal-info "$OUT/rootfs/legal-info" \
        "$OUT/rootfs/rootfs.tar" "$OUT/image/ludbox-rw20.img"
    sudo chown -R arca:arca "$OUT/image"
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
