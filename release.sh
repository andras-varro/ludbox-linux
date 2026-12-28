#!/bin/bash
#
# release.sh — build every component, stage one bundle, publish it as a GitHub
#              release.
#
# Usage:
#   ./release.sh --stage-only [--out <dir>]        # build + stage + tar, no network
#   ./release.sh --stage-only --component native_apps
#   ./release.sh --tag <tag> --source-offer [--image <card image>]...   # the above, then gh release create
#                                    (--tag is refused without --source-offer)
#   ./release.sh ... --source-offer [--rootfs-build <dir>] [--uboot-src <dir>] [--cache <dir>]
#                                    (passed to rootfs/make-source-offer.sh; each is refused
#                                    without --source-offer, and given only when set)
#   ./release.sh ... --update-kernel-rpi3 <v7 out> --update-kernel-rpi4 <v7l out>
#   ./release.sh ... --update-uboot-rw20 <u-boot.img>
#   ./release.sh ... --update-kernel-rw20 <dir>
#                                    (the kernel part of the rw20 update asset: <dir> is the --out of kernel/build-image.sh; opt-in)
#                                    (the kernel parts of the shared Pi (rpi4) update asset: each is the --out of
#                                    kernel/rpi4/build-image.sh --board rpi3 / rpi4; opt-in, both or neither)
#   ./release.sh --help
#
# ── Why this exists ─────────────────────────────────────────────────────────
#
# The build is the slowest and most environment-bound step in the whole flow:
# WSL, an ARM cross-compiler, and a ScummVM link that takes ~1m35s–2m20s and
# deletes native_apps/common/*.o twice on the way.  All of that is pure overhead
# whenever the source has not changed, and it is a hard barrier for anyone who
# wants to put apps on a device without first reproducing the toolchain.  The
# artifacts suit distribution unusually well: vnc_client ships -static, and the
# dynamic binaries link only the device's own soft-float userspace (glibc 2.31, libstdc++,
# libasound.so.2), which its stock rootfs provides — so there is nothing to ship beside them.
#
# rootfs/make-card-image.sh --bundle is the first non-developer consumer — it hands the bundle to
# rootfs/commission-offline.sh, and an offline image build has no toolchain to fall back on,
# so a bundle IS its only source of binaries.
#
# ── What is NOT published, and why ──────────────────────────────────────────
#
#   * Device config.  Never.  /etc/hosts carries a mapping that exists to be
#     removed and vnc_client.conf carries a plaintext
#     VNC password.  A glob that swept up *.conf would publish exactly what those
#     two exist to have removed.  Each component's --bundle decides; this script
#     re-checks below.
#   * The vendor image or any part of it — a third party's copyright, and in
#     particular the vendor uImage-system and boot chain on p1.  The manifest
#     check below is the negative control for that rule, exactly parallel to the
#     config one.
#
# ── usb_host IS published ───────────────────────────────────────────────────
#
# Everything it installs is on p3: its build artifacts are bundled like any
# others, and its device scripts are device-files/provision-rules.conf's `usb`
# group.  No installer writes p1 today.
#
# ── The source offer, and the card image ────────────────────────────────────
#
# --source-offer runs rootfs/make-source-offer.sh under the release's own tag and attaches
# the file it writes (<stem>-source-<tag>.tar, and its .sha256) to the release, next to the
# bundle: the GPLv2 section 3(a) source for the card image, offered from the same place and
# under the same tag. --image <file> attaches a card image (repeatable) and records its md5
# in the offer; an image is refused without --source-offer, because it would be published
# without its source. NOTICE names the file only when --source-offer is given, so it never
# offers a file that is not in the release. The offer is assembled before the first
# component builds: it needs only caches and the git tree, and a missing cache then costs
# seconds instead of a four-component cross-build. With --stage-only nothing is published,
# so the offer is a development build (make-source-offer.sh --allow-dev).

#
# ── Not byte-reproducible ───────────────────────────────────────────────────
#
# base/version.o re-embeds the build date on every link, so two releases from an
# identical tree differ.  The md5 manifest is therefore GENERATED per release by
# lib/arca-bundle.sh, never asserted against a known-good set.
#
# ── gh ──────────────────────────────────────────────────────────────────────
#
# `gh` 2.86.0 is installed in WSL (from the release .deb — focal's apt has no `gh`
# and the snap links against a glibc newer than 2.31).  --stage-only stays the
# network-free path and produces a tarball rootfs/make-card-image.sh
# --bundle <file> takes directly.
#
# ⚠️ Every gh call below passes --repo, and it is NOT optional.  `origin` is an SSH
# host alias, and gh does not merely fail to guess the owner from it — it refuses
# the repository outright: "none of the git remotes configured for this repository
# point to a known GitHub host".  So the publish step derives owner/repo itself.
# Whoever publishes still needs `gh auth` for an account with write access.

set -e
_START_SECONDS=$(date +%s)

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR"

# shellcheck source=lib/arca-bundle.sh
. "$SCRIPT_DIR/lib/arca-bundle.sh"
# shellcheck source=lib/arca-release.sh
# Sourced for arca_release_repo alone — the one owner/repo derivation, shared with
# the fetch side so a fork publishes to and fetches from the same place.
. "$SCRIPT_DIR/lib/arca-release.sh"
# shellcheck source=lib/product.sh
. "$SCRIPT_DIR/lib/product.sh"
# shellcheck source=lib/arca-model.sh
# The user-model generation of this tree (rootfs/board/arca/model-gen): stamped into every update asset, and a later generation needs notes that name the flash.
. "$SCRIPT_DIR/lib/arca-model.sh"
# shellcheck source=lib/arca-provision.sh
# The plan compiler provision.sh uses: the update asset carries its plan, compiled here.
. "$SCRIPT_DIR/lib/arca-provision.sh"
# shellcheck source=lib/arca-payload.sh
# Board payloads (the Pi GPU stack and N64 core) and the licence documents: the update asset carries what the card image carries.
. "$SCRIPT_DIR/lib/arca-payload.sh"

RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'; BLUE='\033[0;34m'; NC='\033[0m'
ok()   { echo -e "${GREEN}  ✓ $*${NC}"; }
info() { echo -e "${YELLOW}  → $*${NC}"; }
warn() { echo -e "${BLUE}  ! $*${NC}"; }
err()  { echo -e "${RED}  ✗ $*${NC}" >&2; exit 1; }

# ── the components a release carries ────────────────────────────────────────
# Order matters only in that native_apps writes /opt/arca/default-app and
# the app_launcher every other component's tile is reached through.
#
# usb_host is here as of 2026-08-08. Its --bundle needs
# usb_host/modules/*.ko, a gitignored build artifact (usb_host/device_config, the
# base kernel config, is tracked); on a fresh clone it builds them from the tracked config.
# retro is here as of 2026-10-31: its --bundle stages every core except IMAGE_EXCLUDE
# (retro/build-and-deploy.sh), and builds them from the pinned clones in ~/retro-src.
RELEASE_COMPONENTS=(native_apps vnc_client scummvm-arca usb_host bluetooth wifi screen_mirror retro)

usage() {
    echo "Usage: $0 --stage-only [--out <dir>] [--component <name>]... [--source-offer]"
    echo "       $0 --tag <tag>  --source-offer [--out <dir>] [--component <name>]... [--image <file>]..."
    echo "                    [--rootfs-build <dir>] [--uboot-src <dir>] [--cache <dir>]"
    echo ""
    echo "  --stage-only      Build, stage and tar. No network, no gh."
    echo "  --payload N=TAR   Use TAR as board payload N (default: the default tar of the invoking user,"
    echo "                    see lib/arca-payload.sh). Every board's payloads go into its update asset;"
    echo "                    a missing one is refused."
    echo "  --no-payload N    Build without payload N (the asset then lacks it)."
    echo "  --skip-tests      Stage without running the host gate first. The"
    echo "                    gate (tests/run-all.sh, ~190 s) otherwise blocks"
    echo "                    the release if any suite fails."
    echo "  --unsigned-update Build the update asset WITHOUT a signature (no key). Devices"
    echo "                    refuse it; for local tests only, refused with --tag. Otherwise"
    echo "                    ARCA_UPDATE_SIGNING_KEY=<private key pem> signs ludbox-update-<board>.tar.gz."
    echo "                    ARCA_UPDATE_SIGNING_KEY_MLDSA=<ML-DSA-65 private key pem> adds the .sig2 devices also demand;"
    echo "                    signing needs OpenSSL >= 3.5: ARCA_OPENSSL_PREFIX=<dir with include/ lib/ bin/openssl>."
    echo "  ARCA_RELEASE_TAG=<tag>  Names a --stage-only build as that tag (tarball, NOTICE, bundle.info); publishes nothing."
    echo "  --tag <tag>       The above, then publish with 'gh release create <tag>'."
    echo "                    Required: --source-offer. There is no override."
    echo "  --out <dir>       Where to stage (default: build/release)."
    echo "  --component <n>   Only this component; repeatable. Default: all of"
    echo "                    ${RELEASE_COMPONENTS[*]}"
    echo "  --notes <file>    Release notes for gh (default: generated)."
    echo "  --source-offer    Also write the corresponding source of the card image"
    echo "                    (rootfs/make-source-offer.sh, under the same tag) and attach"
    echo "                    it to the release. Needs the caches that script reads."
    echo "  --winlab <d>      optional: a windows_apps/build-component.sh output directory (winlab-rpi4.tar, winlab.id). Publishes the Wine Cellar component"
    echo "                    as ludbox-update-winlab-rpi4.tar.gz and .id, each with .sig and .sig2 (arca-update component ... winlab). Without it the release has none."
    echo "  --winlab-sources <d> the build-component.sh --sources directory that matches --winlab: tarred as ludbox-update-winlab-rpi4-sources.tar and published beside"
    echo "                    the asset (with .sha256). Needs --winlab; --tag refuses --winlab without it (Wine, box86 and the Debian packages carry a source duty)."
    echo "  --update-uboot-rw20 <u-boot.img>"
    echo "                    Put the boot-loader part into the rw20 update asset: the u-boot.img uboot/build.sh wrote (it must carry arca_uboot=<id>; the id is the"
    echo "                    part's BOOTLOADER). The unit writes it only when its user says yes at keep (arca-update keep --bootloader=yes)."
    echo "  --update-kernel-rw20 <d>"
    echo "                    Put the kernel part into the rw20 update asset: <d> is the --out of kernel/build-image.sh (uImage-test and modules/lib/modules/<release>/,"
    echo "                    plus modules-extra/*.ko when present). The release string names the part (KERNEL); the unit installs it as a trial kernel at keep."
    echo "  --update-kernel-rpi3 <d> --update-kernel-rpi4 <d>"
    echo "                    Put both kernel parts into the Pi (rpi4) update asset: <d> is the --out of"
    echo "                    kernel/rpi4/build-image.sh --board rpi3 (release *-v7) and --board rpi4 (*-v7l)."
    echo "                    Both or neither (one alone would leave the other model on its old kernel with"
    echo "                    two module trees diverging). Each part also carries rootfs/board/rpi4/boot/config.txt,"
    echo "                    which the unit installs as its config.txt with the kernel. Off by default (apps-only asset)."
    echo "  --source-out <d>  Where the source file is written (default:"
    echo "                    ~/${PRODUCT_STEM}-source-out); must be outside this repository."
    echo "  --image <file>    Attach a card image to the release; repeatable. Its md5 is"
    echo "                    recorded in the source file. Needs --source-offer."
    echo "  --rootfs-build <d> Buildroot output tree for the source offer (passed to"
    echo "                    rootfs/make-source-offer.sh; default is its own). Needs --source-offer."
    echo "  --uboot-src <d>   U-Boot checkout for the source offer (default is its own)."
    echo "                    Needs --source-offer."
    echo "  --cache <d>       Download cache for the source offer (default is its own)."
    echo "                    Needs --source-offer."
    echo ""
    echo "Components: ${RELEASE_COMPONENTS[*]}"
    exit 1
}

TAG=""
OUT="build/release"
STAGE_ONLY=0
SKIP_TESTS=0
NOTES_FILE=""
COMPONENTS=()
SOURCE_OFFER=0
UNSIGNED_UPDATE=0
UPDATE_KERNEL_OUT3=""; UPDATE_KERNEL_OUT4=""
UPDATE_UBOOT_IMG=""; UPDATE_KERNEL_RW20=""
WINLAB_DIR=""; WINLAB_SRC=""
SOURCE_OUT="${HOME}/${PRODUCT_STEM}-source-out"
IMAGES=()
ROOTFS_BUILD=""
UBOOT_SRC=""
CACHE_DIR=""
declare -A PAYLOAD_GIVEN=() PAYLOAD_OFF=()

while [[ $# -gt 0 ]]; do
    case "$1" in
        --stage-only) STAGE_ONLY=1; shift ;;
        --skip-tests) SKIP_TESTS=1; shift ;;
        --unsigned-update) UNSIGNED_UPDATE=1; shift ;;
        --update-uboot-rw20) UPDATE_UBOOT_IMG="${2:-}"; [[ -s "$UPDATE_UBOOT_IMG" ]] || { echo "--update-uboot-rw20 needs the u-boot.img uboot/build.sh wrote: ${2:-}"; usage; }; UPDATE_UBOOT_IMG="$(cd "$(dirname "$UPDATE_UBOOT_IMG")" && pwd)/$(basename "$UPDATE_UBOOT_IMG")"; shift 2 ;;
        --winlab)     WINLAB_DIR="${2:-}"; [[ -f "$WINLAB_DIR/winlab-rpi4.tar" && -s "$WINLAB_DIR/winlab.id" ]] || { echo "--winlab needs a build-component.sh output directory (winlab-rpi4.tar and winlab.id): ${2:-}"; usage; }; WINLAB_DIR="$(cd "$WINLAB_DIR" && pwd)"; shift 2 ;;
        --winlab-sources) WINLAB_SRC="${2:-}"; [[ -d "$WINLAB_SRC" ]] || { echo "--winlab-sources needs the build-component.sh --sources directory: ${2:-}"; usage; }; WINLAB_SRC="$(cd "$WINLAB_SRC" && pwd)"; shift 2 ;;
        --payload)    [[ "${2:-}" == ?*=?* ]] || { echo "--payload needs NAME=TAR"; usage; }; PAYLOAD_GIVEN["${2%%=*}"]="${2#*=}"; shift 2 ;;
        --no-payload) [[ -n "${2:-}" ]] || { echo "--no-payload needs a payload name"; usage; }; PAYLOAD_OFF["$2"]=1; shift 2 ;;
        --source-offer) SOURCE_OFFER=1; shift ;;
        --update-kernel-rw20) UPDATE_KERNEL_RW20="${2:-}"; [[ -d "$UPDATE_KERNEL_RW20" ]] || { echo "--update-kernel-rw20 needs a kernel/build-image.sh output directory: ${2:-}"; usage; }; UPDATE_KERNEL_RW20="$(cd "$UPDATE_KERNEL_RW20" && pwd)"; shift 2 ;;
        --update-kernel-rpi3) UPDATE_KERNEL_OUT3="${2:-}"; [[ -d "$UPDATE_KERNEL_OUT3" ]] || { echo "--update-kernel-rpi3 needs a kernel build output directory: ${2:-}"; usage; }; UPDATE_KERNEL_OUT3="$(cd "$UPDATE_KERNEL_OUT3" && pwd)"; shift 2 ;;
        --update-kernel-rpi4) UPDATE_KERNEL_OUT4="${2:-}"; [[ -d "$UPDATE_KERNEL_OUT4" ]] || { echo "--update-kernel-rpi4 needs a kernel build output directory: ${2:-}"; usage; }; UPDATE_KERNEL_OUT4="$(cd "$UPDATE_KERNEL_OUT4" && pwd)"; shift 2 ;;
        --rootfs-build) ROOTFS_BUILD="${2:-}"; [[ -n "$ROOTFS_BUILD" ]] || { echo "--rootfs-build needs a value"; usage; }; shift 2 ;;
        --uboot-src)  UBOOT_SRC="${2:-}";    [[ -n "$UBOOT_SRC" ]]    || { echo "--uboot-src needs a value"; usage; }; shift 2 ;;
        --cache)      CACHE_DIR="${2:-}";    [[ -n "$CACHE_DIR" ]]    || { echo "--cache needs a value"; usage; }; shift 2 ;;
        --source-out) SOURCE_OUT="${2:-}"; [[ -n "$SOURCE_OUT" ]] || { echo "--source-out needs a value"; usage; }; shift 2 ;;
        --image)      [[ -n "${2:-}" && -f "$2" ]] || { echo "no such image file: ${2:-}"; usage; }
                      IMAGES+=("$(cd "$(dirname "$2")" && pwd)/$(basename "$2")"); shift 2 ;;
        --tag)        TAG="${2:-}";  [[ -n "$TAG" ]]  || { echo "--tag needs a value"; usage; }; shift 2 ;;
        --out)        OUT="${2:-}";  [[ -n "$OUT" ]]  || { echo "--out needs a value"; usage; }; shift 2 ;;
        --notes)      NOTES_FILE="${2:-}"; [[ -f "$NOTES_FILE" ]] || { echo "no such notes file: ${2:-}"; usage; }; shift 2 ;;
        --component)
            [[ -n "${2:-}" ]] || { echo "--component needs a value"; usage; }
            # Validated against the list rather than passed through: an unknown
            # name would otherwise stage nothing and produce an empty bundle that
            # installs cleanly and delivers no apps.
            found=0
            for c in "${RELEASE_COMPONENTS[@]}"; do [[ "$c" == "$2" ]] && found=1; done
            [[ $found -eq 1 ]] || { echo "Unknown component: $2"; echo ""; usage; }
            COMPONENTS+=("$2"); shift 2 ;;
        --help|-h)    usage ;;
        *)            echo "Unknown option: $1"; echo ""; usage ;;
    esac
done

[[ ${#COMPONENTS[@]} -gt 0 ]] || COMPONENTS=("${RELEASE_COMPONENTS[@]}")

if [[ $STAGE_ONLY -eq 0 && -z "$TAG" ]]; then
    echo "Give either --stage-only or --tag <tag>."
    echo ""
    usage
fi
if [[ $STAGE_ONLY -eq 1 && -n "$TAG" ]]; then
    err "--stage-only and --tag are mutually exclusive"
fi
if [[ ${#IMAGES[@]} -gt 0 && $SOURCE_OFFER -eq 0 ]]; then
    err "--image needs --source-offer: a card image is not published without its source."
fi
# The offer's own inputs: they are handed to make-source-offer.sh, which runs only with the flag.
if [[ -n "$ROOTFS_BUILD" && $SOURCE_OFFER -eq 0 ]]; then
    err "--rootfs-build needs --source-offer: it is an input to the source offer, which is not made without it."
fi
if [[ -n "$UBOOT_SRC" && $SOURCE_OFFER -eq 0 ]]; then
    err "--uboot-src needs --source-offer: it is an input to the source offer, which is not made without it."
fi
if [[ -n "$CACHE_DIR" && $SOURCE_OFFER -eq 0 ]]; then
    err "--cache needs --source-offer: it is an input to the source offer, which is not made without it."
fi
# Board payloads (lib/arca-payload.sh): each board's update asset carries them, so each tar is resolved and judged
# here, before anything is built. A name outside the table is refused; a missing tar is refused unless opted out.
declare -A PAYLOAD_TAR=()
for pl_n in "${!PAYLOAD_GIVEN[@]}" "${!PAYLOAD_OFF[@]}"; do
    arca_payload_field "$pl_n" name >/dev/null 2>&1 || err "--payload/--no-payload $pl_n: no such payload (known: $(arca_payload_table | cut -f1 | tr '\n' ' ')). Nothing was built."
done
for pl_b in $ARCA_BOARDS; do
    for pl_n in $(arca_payloads_of "$pl_b"); do
        [[ -z "${PAYLOAD_OFF[$pl_n]:-}" ]] || continue
        pl_t="${PAYLOAD_GIVEN[$pl_n]:-$(arca_payload_default_tar "$pl_n")}"
        [[ -f "$pl_t" ]] || err "no $pl_n payload for board $pl_b: $pl_t is absent. Build it with $(arca_payload_field "$pl_n" script), pass --payload $pl_n=<tar>, or opt out with --no-payload $pl_n. Nothing was built."
        pl_why="$(arca_payload_check "$pl_n" "$pl_t" 2>&1)" || err "$pl_n payload $pl_t refused: $pl_why. Nothing was built."
        PAYLOAD_TAR[$pl_n]="$pl_t"
    done
done
# A publish carries the bundle's binaries and, with --image, the card image: both are under
# GPL/LGPL obligations that the source offer meets. A release without one is refused here,
# before anything is built. --stage-only publishes nothing and is not affected.
if [[ -n "$TAG" && $SOURCE_OFFER -eq 0 ]]; then
    err "--tag needs --source-offer: a release is not published without the source of what it ships. Nothing was built."
fi
# The user-model generation: a release of a later generation than the units' is reached only by a flash, so
# its notes must say so. Refused here, before anything is built, for notes given with --notes; the notes the
# script generates carry the line themselves, and the check is repeated just before the publish.
MODEL_GEN=$(arca_model_gen "$SCRIPT_DIR") || err "rootfs/board/arca/model-gen is unreadable. Nothing was built."
if [[ -n "$TAG" && -n "$NOTES_FILE" ]] && ! arca_notes_switch_ok "$NOTES_FILE" "$MODEL_GEN"; then
    err "this release is user-model generation $MODEL_GEN: units reach it only by a flash, and the notes must say so (back up, flash and restore). Nothing was built."
fi
# The Wine Cellar component ships Wine, box86 and Debian packages: LGPL/GPL binaries whose source has to go out with them.
[[ -z "$WINLAB_SRC" || -n "$WINLAB_DIR" ]] || err "--winlab-sources needs --winlab: it is the source of that component. Nothing was built."
if [[ -n "$TAG" && -n "$WINLAB_DIR" && -z "$WINLAB_SRC" ]]; then
    err "--tag with --winlab needs --winlab-sources: a release is not published without the source of what it ships. Nothing was built."
fi
if [[ $SOURCE_OFFER -eq 1 ]]; then
    [[ -f "$SCRIPT_DIR/rootfs/make-source-offer.sh" ]] \
        || err "rootfs/make-source-offer.sh not found — --source-offer cannot run"
    # The same refusal make-source-offer.sh makes, hoisted: it would otherwise come after
    # the host gate. The offer is ~0.7 GB and group D of doc_check counts what is in the tree.
    SOURCE_OUT_PARENT="$(cd "$(dirname "$SOURCE_OUT")" 2>/dev/null && pwd -P)" \
        || err "the parent of --source-out ($SOURCE_OUT) does not exist"
    case "$SOURCE_OUT_PARENT/$(basename "$SOURCE_OUT")/" in
        "$(pwd -P)"/*) err "--source-out is inside the repository ($SOURCE_OUT): choose a directory outside it" ;;
    esac
fi

# ── the update asset's signing key: a local refusal, before anything is built ─
# The device refuses an unsigned asset, so producing one by accident is a release that
# updates nobody. The key is a PATH in an env var; its content is never read here, copied
# or printed. --unsigned-update is the explicit, loud opt-out and cannot be published.
UPDATE_KEY="${ARCA_UPDATE_SIGNING_KEY:-}"
if [[ $UNSIGNED_UPDATE -eq 1 ]]; then
    [[ -z "$UPDATE_KEY" ]] || err "--unsigned-update and ARCA_UPDATE_SIGNING_KEY are both given: choose one. Nothing was built."
    [[ -z "$TAG" ]] || err "--unsigned-update cannot be published (--tag): devices refuse an unsigned asset. Nothing was built."
else
    [[ -n "$UPDATE_KEY" ]] \
        || err "no update signing key: set ARCA_UPDATE_SIGNING_KEY to the private key (pem), or give --unsigned-update (devices will refuse that asset). Nothing was built."
    [[ -f "$UPDATE_KEY" && -r "$UPDATE_KEY" ]] \
        || err "ARCA_UPDATE_SIGNING_KEY is not a readable file. Nothing was built."
fi
# The update is HYBRID: devices demand an Ed25519 signature (.sig) AND an ML-DSA-65 signature (.sig2),
# so a break of either primitive alone cannot forge an update. The second key is a PATH in an env var,
# handled like the first. ML-DSA is only in OpenSSL >= 3.5, which is newer than the system library on
# the usual build hosts (Ubuntu 20.04 has 1.1.1), so the signer is built against
# ARCA_OPENSSL_PREFIX=<dir with include/ lib/ bin/openssl> or, failing that, the PATH openssl when >= 3.5.
UPDATE_KEY2="${ARCA_UPDATE_SIGNING_KEY_MLDSA:-}"
SIGN_CF=(); SIGN_LF=(-lcrypto)
if [[ $UNSIGNED_UPDATE -eq 1 ]]; then
    [[ -z "$UPDATE_KEY2" ]] || err "--unsigned-update and ARCA_UPDATE_SIGNING_KEY_MLDSA are both given: choose one. Nothing was built."
else
    [[ -n "$UPDATE_KEY2" ]] \
        || err "no ML-DSA update signing key: set ARCA_UPDATE_SIGNING_KEY_MLDSA to the ML-DSA-65 private key (pem); devices refuse an update without the second signature. Nothing was built."
    [[ -f "$UPDATE_KEY2" && -r "$UPDATE_KEY2" ]] \
        || err "ARCA_UPDATE_SIGNING_KEY_MLDSA is not a readable file. Nothing was built."
    SSL_BIN=openssl
    if [[ -n "${ARCA_OPENSSL_PREFIX:-}" ]]; then
        SSL_BIN="$ARCA_OPENSSL_PREFIX/bin/openssl"
        SIGN_CF=(-I"$ARCA_OPENSSL_PREFIX/include"); SIGN_LF=(-L"$ARCA_OPENSSL_PREFIX/lib" "-Wl,-rpath,$ARCA_OPENSSL_PREFIX/lib" -lcrypto)
        export LD_LIBRARY_PATH="$ARCA_OPENSSL_PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    fi
    case "$("$SSL_BIN" version 2>/dev/null | awk '{print $2}')" in
        3.[5-9]*|3.[1-9][0-9]*|[4-9].*) ;;
        *) err "no OpenSSL >= 3.5 to sign with (ML-DSA): set ARCA_OPENSSL_PREFIX=<dir with include/ lib/ bin/openssl>. Nothing was built." ;;
    esac
fi
[[ -f "$SCRIPT_DIR/native_apps/update/arca_sigtool.c" ]] \
    || err "native_apps/update/arca_sigtool.c not found — the update asset cannot be built or signed"

# ── --update-kernel-rpi3/-rpi4: the kernel parts of the shared Pi asset, refused here when an input is wrong ─
# The rpi4 asset serves the Pi 4 family and the Pi 3 and carries one kernel part per model: the 32-bit
# *-v7 for the Pi 3 (kernel/rpi4/build-image.sh --board rpi3) and *-v7l for the Pi 4 (--board rpi4). A unit runs
# arca-update, which installs only its own model part (update/kernel-<model>/) and never the other model modules.
# Both or neither: one part alone would leave the other model on its old kernel while the module trees diverge.
UPDATE_KERNEL_REL3=""; UPDATE_KERNEL_REL4=""; UPDATE_KERNEL_ANY=0
if [[ -n "$UPDATE_KERNEL_OUT3$UPDATE_KERNEL_OUT4" ]]; then
    UPDATE_KERNEL_ANY=1
    [[ -n "$UPDATE_KERNEL_OUT3" ]] || err "--update-kernel-rpi4 needs --update-kernel-rpi3 as well (both parts or none). Nothing was built."
    [[ -n "$UPDATE_KERNEL_OUT4" ]] || err "--update-kernel-rpi3 needs --update-kernel-rpi4 as well (both parts or none). Nothing was built."
    [[ -z "${ARCA_UPDATE_KERNEL_DIR:-}" ]] \
        || err "--update-kernel-rpi3/-rpi4 and ARCA_UPDATE_KERNEL_DIR are both given: choose one. Nothing was built."
    case " $ARCA_BOARDS " in *" rpi4 "*) ;; *) err "--update-kernel-rpi3/-rpi4: no rpi4 asset is built (ARCA_BOARDS=$ARCA_BOARDS). Nothing was built." ;; esac
    UPDATE_DEPMOD="${ARCA_DEPMOD:-$(command -v depmod || command -v /sbin/depmod || true)}"
    [[ -n "$UPDATE_DEPMOD" ]] || err "--update-kernel-rpi3/-rpi4 need depmod on this host (kmod). Nothing was built."
    # check_update_kernel_out <flag> <dir> <suffix> <model label> <dtb prefixes...>: sets UKO_REL
    check_update_kernel_out() {
        local flag="$1" d="$2" suf="$3" label="$4" rel p found=0; shift 4
        [[ -s "$d/kernel.release" ]] \
            || err "$flag: $d has no kernel.release (the --out of kernel/rpi4/build-image.sh). Nothing was built."
        rel="$(head -n 1 "$d/kernel.release")"
        [[ -n "$rel" && "$rel" != *[!A-Za-z0-9._+-]* ]] || err "$flag: kernel.release holds no usable release string. Nothing was built."
        case "$suf:$rel" in
            -v7:*-v7l) err "$flag: release $rel is the Pi 4 kernel, not a $label (*$suf) kernel. Nothing was built." ;;
            -v7:*-v7|-v7l:*-v7l) ;;
            *) err "$flag: release $rel is not a $label (*$suf) kernel. Nothing was built." ;;
        esac
        [[ -s "$d/zImage" && -d "$d/modules/lib/modules/$rel" && -f "$d/modules-extra/hid-xpadneo.ko" ]] \
            || err "$flag: $d needs zImage, modules/lib/modules/$rel and modules-extra/hid-xpadneo.ko. Nothing was built."
        ls "$d"/dtbs/*.dtb >/dev/null 2>&1 || err "$flag: $d has no dtbs/*.dtb. Nothing was built."
        for p in "$@"; do ls "$d"/dtbs/"$p"*.dtb >/dev/null 2>&1 && found=1; done
        [[ "$found" -eq 1 ]] || err "$flag: $d has no $* DTB for the $label (dtbs/ holds the other model). Nothing was built."
        UKO_REL="$rel"
    }
    check_update_kernel_out --update-kernel-rpi3 "$UPDATE_KERNEL_OUT3" -v7 "Pi 3" bcm2710- bcm2837-; UPDATE_KERNEL_REL3="$UKO_REL"
    check_update_kernel_out --update-kernel-rpi4 "$UPDATE_KERNEL_OUT4" -v7l "Pi 4" bcm2711-; UPDATE_KERNEL_REL4="$UKO_REL"
    # The image's config.txt rides in both parts: arca-update builds the candidate's config.txt from it (the card image installs
    # the same file, rootfs/make-card-image.sh), so a line added there reaches an installed unit with the kernel.
    UPDATE_PI_CONFIG="$SCRIPT_DIR/rootfs/board/rpi4/boot/config.txt"
    [[ -s "$UPDATE_PI_CONFIG" ]] || err "--update-kernel-rpi3/-rpi4: $UPDATE_PI_CONFIG is missing or empty (the Pi config.txt the kernel parts carry). Nothing was built."
    # The Pi 4 part adds the card image's video= word to the slot command line (arca-update's args file): vc4 KMS reads it
    # from there, and an updated unit keeps the command line it was installed with.
    UPDATE_PI4_CMDLINE="$SCRIPT_DIR/rootfs/board/rpi4/boot/cmdline.txt"
    grep -q '\(^\| \)video=' "$UPDATE_PI4_CMDLINE" 2>/dev/null \
        || err "--update-kernel-rpi3/-rpi4: $UPDATE_PI4_CMDLINE is missing or has no video= word (the Pi 4 part's args). Nothing was built."
fi

echo ""
echo "════════════════════════════════════════"
echo " $PRODUCT_NAME release"
echo "════════════════════════════════════════"
info "Components: ${COMPONENTS[*]}"
info "Staging to: $OUT"
[[ -n "$TAG" ]] && info "Tag:        $TAG"

# ── git provenance ──────────────────────────────────────────────────────────
# Measured here rather than beside the bundle metadata that consumes it, because
# the publish preflight below needs it and the whole point of the preflight is to
# run before the component loop.  These read the working tree's git state only —
# no build artifact, no $OUT_ABS.
GIT_REV="$(git -C "$SCRIPT_DIR" rev-parse --short HEAD 2>/dev/null || echo unknown)"
# The full SHA as well, for gh --target only.  GitHub's API takes a branch name or
# a 40-character SHA for target_commitish and rejects an abbreviated one outright:
# a short rev there fails the whole publish with "HTTP 422 Validation Failed:
# Release.target_commitish is invalid", after the build and the staging are done.
GIT_REV_FULL="$(git -C "$SCRIPT_DIR" rev-parse HEAD 2>/dev/null || echo unknown)"
GIT_DIRTY=""
# ⚠️ BOTH forms are needed, and the second was missing.  `git diff --quiet` compares
# the working tree against the INDEX, so it exits 0 while a modification sits STAGED
# — measured in a throwaway repo, where `git add -A` then `git diff --quiet` exits 0
# and `git diff --cached --quiet` exits 1.  Staged-and-uncommitted is the normal
# shape of a tree mid-commit, so `git add -A && ./release.sh --tag …` would publish a
# release whose NOTICE offers source that is in no commit.  `--cached` compares the
# index against HEAD and is what sees it.
if ! git -C "$SCRIPT_DIR" diff --quiet 2>/dev/null \
   || ! git -C "$SCRIPT_DIR" diff --cached --quiet 2>/dev/null; then
    GIT_DIRTY=" (dirty)"
fi

# One name for the release's tag, used by the bundle tarball, NOTICE and the source file, so
# that they cannot disagree: without --tag it is ARCA_RELEASE_TAG (build-env/run.sh --tag: a stage-only build in a
# clone that has no tags) and otherwise the date, as the tarball always was.
RELEASE_TAG="${TAG:-${ARCA_RELEASE_TAG:-$(date -u '+%Y%m%d')}}"
case "$RELEASE_TAG" in *[!A-Za-z0-9._-]*) err "the release tag may contain only letters, digits, . _ -" ;; esac
# The tag the licence documents name (the source file the offer points at): the bundle.info rule below, so the card image
# (--source-tag from bundle.info) and the update asset print the same text. NOT TAG alone: under ARCA_RELEASE_TAG (the
# Docker release build) TAG is empty and the update said "made without a release tag". Untagged stays empty.
OFFER_TAG="${TAG:-${ARCA_RELEASE_TAG:-$(git -C "$SCRIPT_DIR" describe --tags --exact-match HEAD 2>/dev/null || true)}}"
case "$OFFER_TAG" in *[!A-Za-z0-9._-]*) OFFER_TAG="" ;; esac
# make-source-offer.sh appends -dev to a development build, which is what a dirty tree is.
SOURCE_FILE="${PRODUCT_STEM}-source-${RELEASE_TAG}${GIT_DIRTY:+-dev}.tar"
# ── publish preflight ───────────────────────────────────────────────────────
# Every refusal `--tag` can raise from LOCAL state is raised here, before the first
# component builds.  These checks used to sit after the tarball, so `--tag` on a
# host without gh, or on an unpushed commit, spent a full four-component rebuild to
# print a message it could have printed in a second.
#
# ⚠️ Deliberately network-free, and that is the boundary for what belongs here: gh's
# presence, origin's URL and the local remote-tracking refs are all readable
# offline.  `gh auth status` and "does this tag already exist" are NOT hoisted —
# they would let a flaky network refuse a release that is otherwise fine — and both
# still refuse at `gh release create` below, after the build.
if [[ $STAGE_ONLY -eq 0 ]]; then
    command -v gh >/dev/null 2>&1 \
        || err "gh is not installed — install it, or use --stage-only. Nothing was built."

    # gh resolves owner/repo from the remote URL and CANNOT resolve this one:
    # `origin` is an SSH host alias (git@github.com-personal:owner/repo.git), and
    # gh rejects the whole repository with "none of the git remotes configured for
    # this repository point to a known GitHub host".  Measured, not anticipated —
    # every gh call here therefore needs an explicit --repo.
    #
    # ⚠️ The derivation itself lives in lib/arca-release.sh and there is ONE of it,
    # because the fetch side needs exactly the same answer: a fork must fetch from
    # the fork it published to.  Do not write a second copy here.
    GH_REPO="$(arca_release_repo "$SCRIPT_DIR" 2>/dev/null || true)"
    case "$GH_REPO" in
        */*) ;;
        *)   err "could not derive owner/repo from origin
     ('$(git -C "$SCRIPT_DIR" remote get-url origin 2>/dev/null)').
     gh cannot resolve it either, so pass a tarball to 'gh release create --repo
     <owner>/<repo>' by hand. Nothing was built." ;;
    esac

    # A tag whose commit is not on the remote makes the bundle's NOTICE false.
    # NOTICE carries a GPL written offer — "the complete corresponding source ...
    # available from the repository this release was published from" — for ScummVM
    # (GPLv3+), LibVNCClient (GPLv2+) and three kernel modules (GPL-2.0-only).  An
    # unpushed or dirty tree does not satisfy that offer, and the failure is silent:
    # gh would tag the remote default branch's HEAD instead, so the release would
    # name a commit that builds different binaries.
    [[ -z "$GIT_DIRTY" ]] || err "the working tree is dirty, so the source for these
     binaries is not in any commit — and NOTICE offers exactly that source. Commit
     first. Nothing was built."
    if [[ -z "$(git -C "$SCRIPT_DIR" branch -r --contains HEAD 2>/dev/null)" ]]; then
        err "HEAD ($GIT_REV) is on no remote branch, so the corresponding source
     NOTICE offers is unpublished. Push first. Nothing was built."
    fi
    ok "Preflight: gh present, $GH_REPO, $GIT_REV pushed and clean"
fi

# ── stage ───────────────────────────────────────────────────────────────────
# A whole-directory wipe, because a bundle assembled on top of a previous one can
# carry a file no manifest names — which arca_bundle_check then reports, but only
# after the operator has already been told the release is ready.
#
# Guarded rather than trusted: $OUT comes from the command line and this is an
# `rm -rf`.  The guard refuses root, a path
# containing `..`, a non-directory, and a non-empty directory that is not a bundle.
#
# Normalise before comparing, so that "//" and "/." cannot spell root past a
# string test — arca_offline_base_ok does exactly this, for exactly this reason,
# and both spellings pass an un-normalised comparison.
OUT_NORM="$(printf '%s' "$OUT" | sed -e 's:/\{2,\}:/:g' -e 's:/\.$:/:' -e 's:\(.\)/$:\1:')"
case "$OUT_NORM" in
    ""|"/") err "refusing to stage into '$OUT' — that resolves to this host's root" ;;
esac
[[ "$OUT" == *".."* ]] && err "refusing to stage into a path containing '..': $OUT"
if [[ -e "$OUT" && ! -d "$OUT" ]]; then
    err "$OUT exists and is not a directory"
fi

# ⚠️ This is the check that makes the `rm -rf` below safe, and it is the one that
# was missing.  Containment under a base is not available here, because --out is
# legitimately anywhere the operator wants to stage.  So the guard is
# OWNERSHIP: an existing $OUT must be something this script made —
# a previous bundle, or an empty directory — and `--out /usr` is refused rather
# than destroyed.
#
# What was here before listed ""|"/"|"/*", and a QUOTED "/*" in a case pattern is
# the literal two-character string, not a glob.  So of those three patterns only
# "/" could ever fire: "" is already refused when --out is parsed, and a bare /*
# is expanded by the caller's shell long before this sees it.
if [[ -d "$OUT" && -n "$(ls -A "$OUT" 2>/dev/null)" ]]; then
    if [[ ! -d "$OUT/root" || ! -d "$OUT/manifest.d" ]]; then
        err "refusing to 'rm -rf' '$OUT' — it is not empty and is not a staged bundle
     (no root/ and no manifest.d/). Stage into a new or empty directory, or remove
     that one yourself if you did mean it."
    fi
fi
rm -rf "$OUT"
mkdir -p "$OUT"
OUT_ABS="$(cd "$OUT" && pwd)"

# ── the host gate, immediately before the first component builds ────────────
#
# ⚠️ Placement is load-bearing and was wrong once. This must come AFTER every
# local refusal — --out '/', the non-empty-directory ownership check, the
# publish preflight — and BEFORE the first build. Put earlier, it preempts
# those refusals: arca_release_test.sh runs this script in a temp tree with no
# tests/ directory, so `bash …/run-all.sh` returned 127, the gate "failed",
# and release.sh exited before reaching any --out case. That suite went 40/0
# to 10/30, its own A0 control reporting every refusal below it as
# unfalsifiable. Measured 2026-09-08, by this gate on its first real run.
#
# --scope defaults to all, not deploy: a release bundle carries the
# documentation, so doc_check.sh is in scope here even though deploy-all.sh
# omits it. Measured 2026-09-08 on this host: ~190 s, against a four-component
# ARM cross-build that costs several minutes more.
#
# ⚠️ Exit 2 means the gate could not judge, not that a test failed. Shipping a
# bundle nothing could grade is worse than shipping one with a red test, so
# both stop here.
if [[ $SKIP_TESTS -eq 1 ]]; then
    warn "host gate SKIPPED (--skip-tests) — this bundle has been graded by nobody"
else
    info "Host gate: tests/run-all.sh  (~190 s; --skip-tests to bypass)"
    gate_rc=0
    bash "$SCRIPT_DIR/tests/run-all.sh" || gate_rc=$?
    case "$gate_rc" in
        0) : ;;
        2) err "host gate could not judge (exit 2) — fix the harness. Nothing was built." ;;
        *) err "host gate FAILED — refusing to stage a release. Override with --skip-tests." ;;
    esac
fi

# The leak gate's deny file is local and uncommitted; a release without it cannot be judged.
# Asked here, before the long build, and NOT skippable by --skip-tests.
bash "$SCRIPT_DIR/tests/leak_gate.sh" --check \
    || err "leak gate cannot judge — create the local deny file (see tests/leak_gate.sh header). Nothing was built."

# ── the source offer, before the long build ─────────────────────────────────
# It reads caches and the git tree, never a build output of this run, so it can come first:
# a missing cache or a refusal then costs seconds, not a four-component cross-build. The tag
# is the release's own, and make-source-offer.sh enforces the rest of the preflight (clean
# tree, commit on a remote branch). --stage-only publishes nothing, so there it is a
# development build.
SOURCE_ARGS=()
if [[ $SOURCE_OFFER -eq 1 ]]; then
    echo ""
    echo "────────────────────────────────────────"
    echo " Source offer"
    echo "────────────────────────────────────────"
    SOURCE_ARGS=(--tag "$RELEASE_TAG" --out "$SOURCE_OUT")
    [[ $STAGE_ONLY -eq 0 ]] || SOURCE_ARGS+=(--allow-dev)
    for img in "${IMAGES[@]}"; do SOURCE_ARGS+=(--image "$img"); done
    # Each offer input is given only when set, so make-source-offer.sh's own defaults stay in force.
    if [[ -n "$ROOTFS_BUILD" ]]; then SOURCE_ARGS+=(--rootfs-build "$ROOTFS_BUILD"); fi
    if [[ -n "$UBOOT_SRC" ]]; then SOURCE_ARGS+=(--uboot-src "$UBOOT_SRC"); fi
    if [[ -n "$CACHE_DIR" ]]; then SOURCE_ARGS+=(--cache "$CACHE_DIR"); fi
    bash "$SCRIPT_DIR/rootfs/make-source-offer.sh" "${SOURCE_ARGS[@]}" \
        || err "rootfs/make-source-offer.sh failed — nothing was built"
    [[ -s "$SOURCE_OUT/$SOURCE_FILE" && -s "$SOURCE_OUT/$SOURCE_FILE.sha256" ]] \
        || err "make-source-offer.sh succeeded but $SOURCE_OUT/$SOURCE_FILE (and .sha256) is not there"
    ok "Source: $SOURCE_OUT/$SOURCE_FILE"
fi

for comp in "${COMPONENTS[@]}"; do
    echo ""
    echo "────────────────────────────────────────"
    echo " $comp"
    echo "────────────────────────────────────────"
    [[ -x "$SCRIPT_DIR/$comp/build-and-deploy.sh" || -f "$SCRIPT_DIR/$comp/build-and-deploy.sh" ]] \
        || err "$comp/build-and-deploy.sh not found"

    # `bash <script>`, never ./<script>: a fresh clone can land without the
    # executable bit and /mnt/c cannot even show whether it has one (CLAUDE.md).
    ( cd "$SCRIPT_DIR/$comp" && bash ./build-and-deploy.sh --bundle "$OUT_ABS" ) \
        || err "$comp --bundle failed"
done

# ── strip the staged ARM executables ────────────────────────────────────────
# One place, after every component's own check-arm-safe.sh run (which cannot judge a
# stripped binary and returns 2) and before the manifests are final: debug info carries
# the build tree's absolute paths.  Only ET_EXEC/ET_DYN ARM ELF files are touched (not
# kernel modules, not objects), and only the staged copy.  The bundle's md5 lists were
# written when each file was staged, so they are rewritten from the stripped bytes.
STRIP_TOOL="${ARCA_STRIP:-arm-linux-gnueabihf-strip}"
if command -v "$STRIP_TOOL" >/dev/null 2>&1; then
    STRIPPED=0
    while IFS= read -r -d '' f; do
        case "$f" in *.ko) continue ;; esac
        hdr="$(head -c 20 "$f" 2>/dev/null | od -An -tx1 | tr -d ' \n')"
        # 7f 45 4c 46 (ELF), e_type at offset 16 (02 exec / 03 dyn), e_machine at 18 (28 00 = ARM)
        case "$hdr" in
            7f454c46????????????????????????0[23]002800) "$STRIP_TOOL" --strip-unneeded "$f" && STRIPPED=$((STRIPPED + 1)) ;;
        esac
    done < <(find "$OUT_ABS/root" -type f -print0)
    if [[ $STRIPPED -gt 0 ]]; then
        for m in "$OUT_ABS"/manifest.d/*.md5; do
            [[ -f "$m" ]] || continue
            while read -r _ dev; do
                printf '%s  %s\n' "$(md5sum "$OUT_ABS/root$dev" | cut -d' ' -f1)" "$dev"
            done < "$m" > "$m.new" && mv "$m.new" "$m"
        done
    fi
    ok "Stripped $STRIPPED staged ARM executable(s)"
else
    warn "$STRIP_TOOL not found — staged binaries keep their debug info"
fi

# ── bundle metadata ─────────────────────────────────────────────────────────
echo ""
echo "────────────────────────────────────────"
echo " Bundle"
echo "────────────────────────────────────────"

{
    echo "tag=${TAG:-${ARCA_RELEASE_TAG:-$(git -C "$SCRIPT_DIR" describe --tags --exact-match HEAD 2>/dev/null || echo untagged)}}"
    echo "built=$(date -u '+%Y-%m-%dT%H:%M:%SZ')"
    echo "commit=${GIT_REV}${GIT_DIRTY}"
    echo "components=$(arca_bundle_components "$OUT_ABS" | tr '\n' ' ')"
} > "$OUT_ABS/manifest.d/bundle.info"

# ── the same bytes, installed on the device ─────────────────────────────────
# Until this existed, no unit could answer "what am I running?": bundle.info lived
# in manifest.d/, which the installers read and never write, so the tag and commit
# reached the operator's terminal and nothing else.  Staging it as an ordinary
# bundle artifact is what puts it on the device — arca_bundle_entries drives BOTH
# installers (arca_bundle_install_ssh for --from-bundle/--from-release, and
# commission-offline.sh's put() loop), so one manifest line covers every bundle
# path and gets the file md5-verified on each of them for free.
#
# ⚠️ Same file, not a second rendering of the same facts: a stamp that disagreed
# with the bundle it shipped in would be worse than no stamp at all.
#
# ⚠️ $ARCA_BUNDLE_META_COMPONENT, not one of the four real components. Manifests are
# per-component and this file belongs to none of them; the reserved name is what
# keeps it out of every "Components:" line — see lib/arca-bundle.sh.
arca_bundle_init "$OUT_ABS" "$ARCA_BUNDLE_META_COMPONENT"
arca_bundle_add  "$OUT_ABS" "$ARCA_BUNDLE_META_COMPONENT" 0644 \
    "$OUT_ABS/manifest.d/bundle.info" "$ARCA_BUNDLE_STAMP" \
    || err "could not stage the provenance stamp"
arca_bundle_finish "$OUT_ABS" "$ARCA_BUNDLE_META_COMPONENT" >/dev/null

# ── NOTICE: the two licence obligations a published bundle carries ──────────
# Three pieces: the opening, the source offer (which depends on --source-offer: NOTICE must
# not offer a file the release does not carry), and the per-component sections.
{
cat <<'NOTICE'
@PRODUCT@ app bundle
=====================

This bundle contains statically linked ARM binaries for @PRODUCT@
(TI OMAP3503, Cortex-A8, kernel 7.3.4).  It contains NO vendor firmware and NO
device configuration.

NOTICE
if [[ $SOURCE_OFFER -eq 1 ]]; then
cat <<'NOTICE'
Corresponding source (written offer)
------------------------------------
The complete corresponding source of every program in this bundle that is licensed
under the GNU GPL or LGPL, and of everything else on the @PRODUCT@ card image
published under the same release tag, is the file

    @SOURCE_FILE@

with its checksum file @SOURCE_FILE@.sha256, attached to the same release as this
bundle.  It holds the upstream sources at the exact versions built, this project's
patches and build scripts, and a README-SOURCE.txt that says where the source of each
program is.  This is a written offer under section 3(a) of the GNU General Public
License, version 2 (and the matching terms of the LGPL 2.1 and GPL 3), honoured for the
lifetime of the release.  The per-component offers below name the same sources one by
one; that file is the one place that holds all of them.

NOTICE
else
cat <<'NOTICE'
Corresponding source
--------------------
This bundle was staged without a source file (release.sh was run without
--source-offer).  The source of the programs in it is the repository this release was
published from, at the commit named in manifest.d/bundle.info, together with the
upstream releases named below.

NOTICE
fi
cat <<'NOTICE'
ScummVM
-------
The `scummvm` binary is a build of ScummVM, which is licensed under the GNU
General Public License, version 3 or later.  (Measured, not assumed: the upstream
tree's COPYING is GPLv3 and its source headers read "either version 3 of the
License, or (at your option) any later version".)  The complete corresponding
source for this binary is the upstream ScummVM tree plus this project's backend
port in `scummvm-arca/backend-files/`; both are in the source file named under
"Corresponding source" above or, for a bundle staged without one, available from
the repository this release was published from.  Written offers for the source are
honoured for the lifetime of the release.

Data files travel with it and are ALSO GPLv3+, not this project's own:
`scummremastered.zip`, `gui-icons.dat` and the engine data files are staged
verbatim out of the ScummVM tree, and `vkeybd_arca.zip` is a 2x scaled derivative
of ScummVM's `vkeybd_small.zip`.  Same corresponding-source offer.

The binary also links, statically, zlib (zlib licence), libpng (PNG Reference
Library License), libogg, Tremor and libFLAC (BSD-3-Clause), libjpeg-turbo (IJG,
BSD-3-Clause, zlib), FreeType (FTL or GPLv2+) and libmad (GPLv2+,
compatible with the GPLv3+ whole).  Their sources are in the same source file,
under scummvm-deps/ (libjpeg-turbo: vnc_client/).

vnc_client
----------
Links LibVNCClient (GPLv2+), zlib (zlib licence) and libjpeg-turbo
(IJG / BSD-3-Clause).  Same corresponding-source offer as above.

native_apps
-----------
This project's own code (MIT — see LICENSE.md), statically linked against glibc
(LGPL-2.1+).  `terminal` also contains libvterm 0.3.3, linked statically and
licensed under the MIT license: Copyright (c) 2008 Paul Evans.

Audio assets  ⚠️ NOT FOR COMMERCIAL USE
---------------------------------------
The sound effects installed to /opt/sound as `fx_*.wav` (eleven files) are AI-
generated audio from https://elevenlabs.io, produced on a FREE account, which
does not grant commercial use.  They are the only content in this bundle that is
narrower than its code licence: THIS BUNDLE MAY NOT BE USED OR REDISTRIBUTED
COMMERCIALLY unless those eleven files are removed or replaced.  Removing them is
safe — every game falls back to its built-in note tables.

ATTRIBUTION, REQUIRED — this credit must travel with the bundle:

    Sound effects generated with ElevenLabs — elevenlabs.io.

Both obligations were confirmed by ElevenLabs and relayed by the author on
2026-08-23, and they are the whole of what is established: non-commercial use,
plus that credit.  See LICENSE.md, which is the repo-level half of this notice
and must agree with it.

The music beds installed to /opt/sound as `<stem><n>-mono.wav` (one set per game)
are AI-generated and are not this project's composition.  All of them are from
musely.ai and ARE royalty-free for commercial use per that generator's FAQ, with
no attribution requirement — so they are NOT a restriction on this bundle.  Two
limits: the FAQ asserts clearance but not ownership, so they cannot be licensed
onward as this project's own, and every bed carries the string "made with suno" in
its WAV metadata, which is consistent with musely.ai being a Suno front end and is
not a separate licence claim.  LICENSE.md is the repo-level half of this and must
agree with it.  Removing any bed is safe — a game whose configured bed is missing
plays its effects and carries on.

usb_host
--------
This bundle ships no kernel modules: the Xbox pad, USB audio, USB storage and Bluetooth
drivers are modules of the kernel image built by `kernel/build-image.sh`, and the image is
not part of this bundle.  WRITTEN OFFER FOR SOURCE for that kernel (GPL-2.0-only): the
complete corresponding source is the unmodified upstream Linux 7.3.4 tree, as published at

    https://cdn.kernel.org/pub/linux/kernel/v7.x/linux-7.3.4.tar.xz

together with the patches in `kernel/patches/`, `kernel/config-7.3.4`, the device tree
`kernel/dts/rw20.dts` and the build script `kernel/build-image.sh` in this project's
repository (the tree plus those patches is the source).  This offer is honoured for the lifetime of the release.

bluetooth
---------
`bluetoothd`, `bluetoothctl` and `libbluetooth.so.3` are BlueZ 5.66, licensed
under the GNU General Public License, version 2 or later (GPL-2.0-or-later, per
the SPDX lines of the sources they are built from; the tree's COPYING is GPLv2).
WRITTEN OFFER FOR SOURCE: the complete corresponding source is the unmodified
upstream release

    https://www.kernel.org/pub/linux/bluetooth/bluez-5.66.tar.xz

together with the build script in this project's repository at
`bluetooth/build-bluez.sh`.

`bluealsa`, `bluealsa-aplay` and the ALSA plugins libasound_module_pcm_bluealsa.so
and libasound_module_ctl_bluealsa.so are BlueALSA 4.3.1, licensed under the MIT
license: Copyright (c) 2016-2023 Arkadiusz Bokowy.  The same licence covers its
dbus policy and ALSA configuration file installed under /etc.  `bluealsa` also
contains the SBC codec library, sbc 2.0 (LGPL-2.1-or-later), linked statically.
WRITTEN OFFER FOR SOURCE (and relinking, LGPL-2.1 section 6): the complete
corresponding source is the unmodified upstream releases

    https://github.com/arkq/bluez-alsa/archive/refs/tags/v4.3.1.tar.gz
    https://www.kernel.org/pub/linux/bluetooth/sbc-2.0.tar.xz

together with the build script in this project's repository at
`bluetooth/build-bluealsa.sh`, which rebuilds both.


`rtl8761cu_fw.bin` and `rtl8761cu_config.bin` in /lib/firmware/rtl_bt are Realtek
firmware from linux-firmware, redistributed unmodified under the Realtek licence
installed beside them as `LICENCE.rtlwifi_firmware.txt`:

    Copyright (c) 2010, Realtek Semiconductor Corporation. All rights reserved.
    Redistribution in binary form, without modification, is permitted; the full
    conditions and disclaimer are in that file.

wifi
----
`wpa_supplicant` (`/usr/sbin/wpa_supplicant`) is version 2.12, licensed under the BSD
3-clause licence (BSD-3-Clause), the option taken from its BSD/GPL dual licence.  The
shared libraries `libnl-3.so.200` and `libnl-genl-3.so.200` are libnl 3.11.0, licensed
under the GNU Lesser General Public License, version 2.1 (LGPL-2.1).  Both are built by
Buildroot from `rootfs/configs/arca_defconfig`, via `rootfs/build-rootfs.sh`; the
`wifi/` component stages them from that build.
WRITTEN OFFER FOR SOURCE (and relinking, LGPL-2.1 section 6): the complete
corresponding source is the unmodified upstream releases

    https://w1.fi/releases/wpa_supplicant-2.12.tar.gz
    https://github.com/thom311/libnl/releases/download/libnl3_11_0/libnl-3.11.0.tar.gz

together with the Buildroot configuration `rootfs/configs/arca_defconfig` and the
build script `rootfs/build-rootfs.sh` in this project's repository, which rebuild both.

screen_mirror
-------------
`arca_mirror` links LibVNCServer 0.9.14 (GPLv2+), zlib 1.2.13 (zlib licence) and
libjpeg-turbo 2.1.5.1 (IJG / BSD-3-Clause) statically; the corresponding source is the
unmodified upstream releases named in `vnc_client/build-deps.sh`, with `screen_mirror/` in
this project's repository.  The web viewer in /opt/screen_mirror/www is noVNC 1.7.0, whose
core is MPL-2.0, whose HTML and CSS are BSD-2-Clause, whose font is SIL OFL 1.1 and whose
images are CC-BY-SA 3.0; its `LICENSE.txt` (the per-file list) is installed beside it.
`screen_mirror/fetch-novnc.sh` changes it in three places: one line in `app/ui.js`, one
script tag in `vnc.html` (which loads this project's `relative-mouse.js`) and the removal of
an Inkscape export path from the SVG images.  Source:

    https://github.com/novnc/noVNC/archive/refs/tags/v1.7.0.tar.gz

retro
-----
The libretro cores in /opt/arca/retro/cores are third-party emulators, each under
its own licence: FCEUmm, PCSX-ReARMed, uae4arm, DOSBox Pure, a5200 and gpSP under the GPL
(version 2 or later, or 2 only for FCEUmm and PCSX-ReARMed); the AROS Kickstart replacement inside
uae4arm under the AROS Public License; the open replacement GBA BIOS inside gpSP under the
GPL 2; the AltirraOS 5200 ROM inside a5200 under its author's royalty-free copying notice;
MAME 2003-Plus (classic MAME non-commercial
licence), snes9x2002 (Snes9x non-commercial licence) and PicoDrive (non-commercial
licence) for non-commercial use only.  The pinned upstream commits and the licence file
read for each are listed in `retro/README.md`, and the build recipe is
`retro/build-cores.sh`, which together with the patches in `retro/patches/` is the
corresponding source for the GPL cores.  No game, and no console maker's BIOS or ROM image, is included.  The
Enterprise, ZX Spectrum and Commodore 64 cores embed ROMs without a redistribution grant
and are deliberately NOT part of this bundle (`retro/README.md`, "Cores not in the image").

NOTICE
if [[ -n "$WINLAB_DIR" ]]; then
cat <<'NOTICE'
Wine Cellar (optional component, Raspberry Pi 4 and 400 only)
-------------------------------------------------------------
This bundle does not contain it.  The release carries it as a separate signed asset,
@STEM@-update-winlab-rpi4.tar.gz, which installs a Debian 12 armhf root
filesystem holding Wine 9.0 (i386, LGPL 2.1 or later), box86 (MIT), VirtualGL
3.1.5 (wxWindows Library Licence 3.1, the LGPL 2 or later with an exception for
object code) and the Debian packages they need, each under its own licence (the
list is in /usr/share/doc/*/copyright inside it).  `ddraw.dll` and `wincd-define.exe`
in it are built from the Wine 9.0 source, with this project's patch for the first,
by MinGW (Debian package mingw-w64).  The patches to box86, VirtualGL and Wine are in
`windows_apps/` in this project's repository.  The corresponding source is the file

    @STEM@-update-winlab-rpi4-sources.tar

with its .sha256, attached to the same release: the Debian source package of every
installed package at the installed version, the box86 and VirtualGL sources at the
pinned versions, wine-9.0.tar.xz and the patches.  Same written offer terms as above.
No Windows program, and no part of Windows, is included.

NOTICE
fi
cat <<'NOTICE'
Not included
------------
No device configuration is published, deliberately: /etc/hosts carries a
host-name mapping that exists in order to be removed, and vnc_client.conf carries
a plaintext VNC password.  Create the latter on the device after installing.

No vendor firmware is published either.  In particular this bundle does NOT
contain `uImage-system` or any other file from the boot partition.
NOTICE
} > "$OUT_ABS/NOTICE"
# The name is data (lib/product.sh); the heredocs above are quoted so their backticks stay literal.
sed -i -e "s|@PRODUCT@|$PRODUCT_NAME|g" -e "s|@SOURCE_FILE@|$SOURCE_FILE|g" -e "s|@STEM@|$PRODUCT_STEM|g" "$OUT_ABS/NOTICE"

# ── structural + policy checks on what was staged ───────────────────────────
info "Checking bundle structure..."
if ! CHECK_OUT="$(arca_bundle_check "$OUT_ABS")"; then
    echo "$CHECK_OUT"
    err "bundle is not self-consistent"
fi
ok "Every manifest entry is staged, and every staged file is in a manifest"

# The publish-no-configs rule, enforced rather than trusted.  Each component's
# --bundle already declines to stage its config; this is the negative control
# that would catch a future component that forgot.
info "Checking that no device config was staged..."
CONFIG_HITS="$(arca_bundle_entries "$OUT_ABS" | awk '{print $2}' | grep -E '\.conf$|/etc/hosts$|/etc/hostname$|arca_config|touch_calibration|input_config' || true)"
if [[ -n "$CONFIG_HITS" ]]; then
    echo "$CONFIG_HITS" | sed 's/^/    /'
    err "a release must publish binaries only, never device config"
fi
ok "No config files staged"

# The never-publish-the-vendor-kernel rule, enforced rather than trusted, and the
# reason a bundle stays 5.2 MB smaller.  usb_host/.gitignore already calls
# uImage-system* "Copyrighted device-specific files"; this repo is meant to be
# published, so a component that decided to stage one anyway must not get past
# here.
#
# Matched on the BASENAME, not on a path: p1 is not a bundle path at all, so a
# staged copy would arrive at some invented location like /opt/arca/ — the
# hazard is the bytes, wherever they are put.
info "Checking that no vendor firmware was staged..."
FIRMWARE_HITS="$(arca_bundle_entries "$OUT_ABS" | awk '{print $2}' \
    | grep -E '(^|/)(uImage[^/]*|mlo|MLO|u-boot[^/]*|ctrlblock[^/]*)$' || true)"
if [[ -n "$FIRMWARE_HITS" ]]; then
    echo "$FIRMWARE_HITS" | sed 's/^/    /'
    err "a release must never publish the vendor kernel or boot chain — it is a third
     party's copyright"
fi
ok "No vendor firmware staged"

FILE_COUNT="$(arca_bundle_entries "$OUT_ABS" | grep -c . || true)"
info "$FILE_COUNT file(s) staged:"
arca_bundle_components "$OUT_ABS" | while read -r c; do
    printf '    %-22s %s file(s)\n' "$c" "$(grep -c . "$OUT_ABS/manifest.d/$c.list")"
done

# ── tar ─────────────────────────────────────────────────────────────────────
# --owner/--group/--numeric-owner so the archive does not carry whoever built it,
# and so two builds differ only in the artifacts.  Modes inside the tar are NOT
# the authority — manifest.d/*.list is (see lib/arca-bundle.sh); on /mnt/c every file
# reads 0777 and the tar would say so.
TARBALL="$SCRIPT_DIR/build/${PRODUCT_STEM}-apps-${RELEASE_TAG}.tar.gz"
mkdir -p "$(dirname "$TARBALL")"
info "Creating $TARBALL"
# --sort=name and a fixed mtime (and gzip -n, no name or time in the header) so two builds of
# one commit differ only in the artifacts.  Owner 0/0 by number, as above.
SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-$(git -C "$SCRIPT_DIR" log -1 --format=%ct 2>/dev/null || echo 0)}"
tar --sort=name --mtime="@$SOURCE_DATE_EPOCH" --owner=0 --group=0 --numeric-owner \
    -cf - -C "$OUT_ABS" root manifest.d NOTICE | gzip -n > "$TARBALL"
rc_tar=("${PIPESTATUS[@]}")
[[ "${rc_tar[0]}" -eq 0 && "${rc_tar[1]}" -eq 0 ]] || err "tar failed (${rc_tar[*]})"
ok "Tarball: $(du -h "$TARBALL" | cut -f1)"

# ── the update asset ────────────────────────────────────────────────────────
# What device-files/arca-update downloads: <stem>-update-<board>.tar.gz, plus a detached
# signature. Layout (arca-update is the consumer, tests/arca_release_test.sh the check):
#   update/plan          TSV `kind mode target src`, compiled by lib/arca-provision.sh —
#                        the compiler provision.sh uses, so there is no second installer
#   update/executor.sh   arca_provision_online_script: the live executor, run on the unit
#   update/MODEL_GEN     the user-model generation (lib/arca-model.sh); a unit takes only its own, a flash moves it
#   update/MANIFEST.md5  md5sum -c format, paths relative to the asset root, covering
#                        root/** and update/plan + update/executor.sh
#   root/<device path>   the bytes: the bundle's artifacts plus every file the rules install
# The bundle's files enter the plan as install records (mode from manifest.d/*.list, the
# declared authority), after the rules' own installs and before their links.
# One asset per runtime board (ARCA_BOARDS): the bundle is one soft-float build for every board,
# what differs is the provision groups (arca_provision_board_groups) and update/BOARD, which the
# device checks against its own board before it unpacks into /.
UPDATE_BOARDS="$ARCA_BOARDS"
UPDATE_ASSETS=(); UPDATE_SIGS=(); UPDATE_SIGS2=()
UPDATE_SIGTOOL=""
UPDATE_WORK="$(mktemp -d /tmp/arca-update-asset.XXXXXX)" || err "cannot make a work directory for the update asset"

# --update-kernel-rpi3/-rpi4: lay each build output out as $ARCA_UPDATE_KERNEL_DIR/rpi4/<model>/{KERNEL,zImage,dtb/,overlays/,modules/<release>/,config.txt}, and for the Pi 4 an args file.
# The module tree gets what the card image gets (xpadneo under extra/, no build/source symlinks into the
# build host, a depmod run), because the unit has no depmod step after an update.
stage_update_kernel() {   # stage_update_kernel <model> <out dir> <release>
    local m="$1" src="$2" rel="$3" uk ukm
    uk="$UPDATE_WORK/kernel/rpi4/$m"; ukm="$uk/modules/$rel"
    mkdir -p "$uk/dtb" "$ukm" || err "update kernel: cannot make $uk"
    { cp "$src/zImage" "$uk/zImage" && cp "$src"/dtbs/*.dtb "$uk/dtb/" \
        && (cd "$src/modules/lib/modules/$rel" && tar --exclude=./build --exclude=./source -cf - .) | tar -xf - -C "$ukm" --no-same-owner \
        && mkdir -p "$ukm/extra" && cp "$src"/modules-extra/*.ko "$ukm/extra/"; } \
        || err "update kernel: cannot stage $src"
    if [[ -d "$src/overlays" ]]; then
        { mkdir -p "$uk/overlays" && cp -R "$src/overlays/." "$uk/overlays/"; } || err "update kernel: cannot stage $src/overlays"
    fi
    ( mkdir -p "$UPDATE_WORK/depmod-root-$m/lib/modules" && cp -a "$ukm" "$UPDATE_WORK/depmod-root-$m/lib/modules/$rel" \
        && "$UPDATE_DEPMOD" -b "$UPDATE_WORK/depmod-root-$m" "$rel" \
        && cp "$UPDATE_WORK/depmod-root-$m/lib/modules/$rel"/modules.*  "$ukm/" ) >/dev/null 2>&1 \
        || err "update kernel: depmod failed for $rel"
    [[ -f "$ukm/modules.dep" ]] || err "update kernel: no modules.dep after depmod"
    echo "$rel" > "$uk/KERNEL"
    cp "$UPDATE_PI_CONFIG" "$uk/config.txt" || err "update kernel: cannot stage $UPDATE_PI_CONFIG"
    if [[ "$m" == rpi4 ]]; then
        tr ' ' '\n' < "$UPDATE_PI4_CMDLINE" | grep '^video=' > "$uk/args" || err "update kernel: cannot stage the $m args"
    fi
    ok "Update kernel part ($m): $rel, $(find "$uk" -type f | wc -l | tr -d ' ') file(s), rpi4 asset only"
}
if [[ "$UPDATE_KERNEL_ANY" -eq 1 ]]; then
    stage_update_kernel rpi3 "$UPDATE_KERNEL_OUT3" "$UPDATE_KERNEL_REL3"
    stage_update_kernel rpi4 "$UPDATE_KERNEL_OUT4" "$UPDATE_KERNEL_REL4"
    export ARCA_UPDATE_KERNEL_DIR="$UPDATE_WORK/kernel"
fi

# --update-kernel-rw20: the kernel part of the rw20 asset: $ARCA_UPDATE_KERNEL_DIR/rw20/rw20/{KERNEL,uImage,modules/<release>/}. The release is read from the
# build's own module tree (kernel/build-image.sh leaves exactly one lib/modules/<release>); the image must carry the U-Boot legacy magic the unit checks.
if [[ -n "$UPDATE_KERNEL_RW20" ]]; then
    case " $ARCA_BOARDS " in *" rw20 "*) ;; *) err "--update-kernel-rw20: no rw20 asset is built (ARCA_BOARDS=$ARCA_BOARDS). Nothing was built." ;; esac
    if [[ -n "${ARCA_UPDATE_KERNEL_DIR:-}" && "$UPDATE_KERNEL_ANY" -ne 1 ]]; then err "--update-kernel-rw20 and ARCA_UPDATE_KERNEL_DIR are both given: choose one. Nothing was built."; fi
    [[ -n "${UPDATE_DEPMOD:-}" ]] || UPDATE_DEPMOD="${ARCA_DEPMOD:-$(command -v depmod || command -v /sbin/depmod || true)}"
    [[ -n "$UPDATE_DEPMOD" ]] || err "--update-kernel-rw20 needs depmod on this host (kmod). Nothing was built."
    ukimg="$UPDATE_KERNEL_RW20/uImage-test"
    [[ -s "$ukimg" ]] || err "--update-kernel-rw20: $UPDATE_KERNEL_RW20 has no uImage-test (the --out of kernel/build-image.sh). Nothing was built."
    [[ "$(dd if="$ukimg" bs=4 count=1 2>/dev/null | od -An -tx1 | tr -d ' \n')" = 27051956 ]] \
        || err "--update-kernel-rw20: $ukimg has no U-Boot legacy image magic (27051956). Nothing was built."
    ukrels=()
    for ukd in "$UPDATE_KERNEL_RW20"/modules/lib/modules/*/; do [[ -d "$ukd" ]] && ukrels+=("$(basename "$ukd")"); done
    [[ "${#ukrels[@]}" -eq 1 ]] || err "--update-kernel-rw20: $UPDATE_KERNEL_RW20/modules/lib/modules must hold exactly one release directory (found ${#ukrels[@]}). Nothing was built."
    ukrel="${ukrels[0]}"
    [[ "$ukrel" != *[!A-Za-z0-9._+-]* ]] || err "--update-kernel-rw20: release directory name '$ukrel' is not usable. Nothing was built."
    ukp="$UPDATE_WORK/kernel/rw20/rw20"; ukm="$ukp/modules/$ukrel"
    mkdir -p "$ukm" || err "update kernel: cannot make $ukp"
    { cp "$ukimg" "$ukp/uImage" \
        && (cd "$UPDATE_KERNEL_RW20/modules/lib/modules/$ukrel" && tar --exclude=./build --exclude=./source -cf - .) | tar -xf - -C "$ukm" --no-same-owner; } \
        || err "update kernel: cannot stage $UPDATE_KERNEL_RW20"
    if compgen -G "$UPDATE_KERNEL_RW20/modules-extra/*.ko" >/dev/null; then
        { mkdir -p "$ukm/extra" && cp "$UPDATE_KERNEL_RW20"/modules-extra/*.ko "$ukm/extra/"; } || err "update kernel: cannot stage modules-extra"
    fi
    ( mkdir -p "$UPDATE_WORK/depmod-root-rw20/lib/modules" && cp -a "$ukm" "$UPDATE_WORK/depmod-root-rw20/lib/modules/$ukrel" \
        && "$UPDATE_DEPMOD" -b "$UPDATE_WORK/depmod-root-rw20" "$ukrel" \
        && cp "$UPDATE_WORK/depmod-root-rw20/lib/modules/$ukrel"/modules.* "$ukm/" ) >/dev/null 2>&1 \
        || err "update kernel: depmod failed for $ukrel"
    [[ -f "$ukm/modules.dep" ]] || err "update kernel: no modules.dep after depmod"
    echo "$ukrel" > "$ukp/KERNEL"
    export ARCA_UPDATE_KERNEL_DIR="$UPDATE_WORK/kernel"
    ok "Update kernel part (rw20): $ukrel, $(find "$ukp" -type f | wc -l | tr -d ' ') file(s), rw20 asset only"
fi

# --update-uboot-rw20: the boot-loader part of the rw20 asset: $ARCA_UPDATE_BOOTLOADER_DIR/rw20/rw20/{BOOTLOADER,u-boot.img}. BOOTLOADER is the
# marker id read out of the image itself (arca_uboot=<id>), so a stale or wrong image cannot be labelled with another id.
if [[ -n "$UPDATE_UBOOT_IMG" ]]; then
    case " $ARCA_BOARDS " in *" rw20 "*) ;; *) err "--update-uboot-rw20: no rw20 asset is built (ARCA_BOARDS=$ARCA_BOARDS). Nothing was built." ;; esac
    [[ -z "${ARCA_UPDATE_BOOTLOADER_DIR:-}" ]] || err "--update-uboot-rw20 and ARCA_UPDATE_BOOTLOADER_DIR are both given: choose one. Nothing was built."
    ubid="$(grep -ao 'arca_uboot=[0-9][0-9]*' "$UPDATE_UBOOT_IMG" | head -n 1 | cut -d= -f2)"
    [[ -n "$ubid" ]] || err "--update-uboot-rw20: $UPDATE_UBOOT_IMG carries no arca_uboot=<id> marker. Nothing was built."
    if ! { mkdir -p "$UPDATE_WORK/bootloader/rw20/rw20" && cp "$UPDATE_UBOOT_IMG" "$UPDATE_WORK/bootloader/rw20/rw20/u-boot.img" \
        && echo "$ubid" > "$UPDATE_WORK/bootloader/rw20/rw20/BOOTLOADER"; }; then err "update boot loader: cannot stage $UPDATE_UBOOT_IMG"; fi
    export ARCA_UPDATE_BOOTLOADER_DIR="$UPDATE_WORK/bootloader"
    ok "Update boot-loader part (rw20): arca_uboot=$ubid"
fi

# the host signer: the same source the device verifies with, plus the signing half
if [[ $UNSIGNED_UPDATE -eq 0 ]]; then
    UPDATE_SIGTOOL="$UPDATE_WORK/arca_sigtool"
    gcc -O1 -DARCA_SIGNER "${SIGN_CF[@]}" -o "$UPDATE_SIGTOOL" "$SCRIPT_DIR/native_apps/update/arca_sigtool.c" "${SIGN_LF[@]}" \
        || err "cannot build the host signer (needs gcc and libssl-dev) — see tests/arca_sigtool_test.sh"
fi

# build_update_asset BOARD: stage and tar the asset for one board
build_update_asset() {
    local ub="$1" uw="$UPDATE_WORK/$1" ua
    ua="$SCRIPT_DIR/build/${PRODUCT_STEM}-update-${ub}.tar.gz"
    UPDATE_ASSETS+=("$ua"); UPDATE_SIGS+=("$ua.sig"); UPDATE_SIGS2+=("$ua.sig2")
    info "Update asset: $ua"
    mkdir -p "$uw/a/update" "$uw/a/root"
    echo "$ub" > "$uw/a/update/BOARD"
    echo "$MODEL_GEN" > "$uw/a/update/MODEL_GEN"   # arca-update refuses an asset whose generation differs from the unit's: a flash moves between them

    # plan: the rules' unlinks and installs, then the bundle's installs, then the rules' links
    local groups
    groups="$(arca_provision_default_groups) $(arca_provision_board_groups "$ub")"
    arca_provision_plan "$SCRIPT_DIR/device-files/provision-rules.conf" "$groups" > "$uw/rules.plan" \
        || err "the provision rules do not compile for board $ub — no update asset"
    # the rules' installs: bytes under root/<target>
    while IFS=$'\t' read -r u_kind u_mode u_tgt u_src <&3; do
        [[ "$u_kind" == install ]] || continue
        [[ -f "$SCRIPT_DIR/$u_src" ]] || err "update asset: the rules install $u_tgt from $u_src, which does not exist"
        mkdir -p "$uw/a/root$(dirname "$u_tgt")"
        cp "$SCRIPT_DIR/$u_src" "$uw/a/root$u_tgt" || err "update asset: cannot stage $u_src"
    done 3< "$uw/rules.plan"
    # the bundle's artifacts, refusing a target the rules also install (one of the two would win silently)
    arca_bundle_entries "$OUT_ABS" | while read -r u_mode u_tgt; do
        printf 'install\t%s\t%s\tbundle\n' "$u_mode" "$u_tgt"
    done > "$uw/bundle.plan"
    # the image's os-release, generated by the same script the rootfs build uses (lib/arca-os-release.sh):
    # without it an update would leave the version of the image first flashed. It joins the bundle plan
    # so the duplicate check below covers it; /etc/os-release stays the link it is on the device.
    mkdir -p "$uw/a/root/usr/lib"
    sh "$SCRIPT_DIR/lib/arca-os-release.sh" "$SCRIPT_DIR" > "$uw/a/root/usr/lib/os-release" \
        || err "update asset: cannot generate usr/lib/os-release"
    printf 'install\t0644\t/usr/lib/os-release\tgenerated\n' >> "$uw/bundle.plan"
    local dups
    dups="$(cut -f3 "$uw/rules.plan" "$uw/bundle.plan" | LC_ALL=C sort | uniq -d)"
    [[ -z "$dups" ]] || err "update asset: both the rules and the bundle install: $dups"
    cp -a "$OUT_ABS/root/." "$uw/a/root/" || err "update asset: cannot copy the bundle's files"
    # board payloads, onto the bundle's tree: arca_payload_install refuses a file the bundle or the rules already put there
    local pl_n pl_cnt pl_names="" pl_rcpt="" pl_i=0
    for pl_n in $(arca_payloads_of "$ub"); do
        [[ -z "${PAYLOAD_OFF[$pl_n]:-}" ]] || { pl_rcpt="${pl_rcpt:+$pl_rcpt, }none (--no-payload $pl_n)"; continue; }
        pl_cnt="$(arca_payload_install "${PAYLOAD_TAR[$pl_n]}" "$uw/a/root" "$uw/payload-$pl_n")" \
            || err "update asset ($ub): cannot install the $pl_n payload ${PAYLOAD_TAR[$pl_n]}"
        pl_names="${pl_names:+$pl_names }$pl_n"
        pl_rcpt="${pl_rcpt:+$pl_rcpt, }$pl_n from $(basename "${PAYLOAD_TAR[$pl_n]}"), $pl_cnt file(s)"
    done
    [[ -n "$pl_rcpt" ]] || pl_rcpt="none (no payload for this board)"
    # the licence documents: the legal-info tree describes the Buildroot rootfs, which an update does not replace
    arca_licence_docs_install "$uw/a/root" "$SCRIPT_DIR" unit "$OFFER_TAG" "" "$ub" "$pl_names" \
        || err "update asset ($ub): cannot write the licence documents"
    # everything under root/ must be a target arca-update accepts (not only the payloads': the device would refuse the whole asset)
    local pl_f
    while IFS= read -r -d '' pl_f; do
        arca_update_target_ok "/${pl_f#./}" || err "update asset ($ub): /${pl_f#./} is a target arca-update would refuse to install"
        pl_i=$((pl_i + 1))
    done < <(cd "$uw/a/root" && find . \( -type f -o -type l \) -print0)
    [[ $pl_i -gt 0 ]] || err "update asset ($ub): root/ holds no file to check"
    ok "Update payloads ($ub): $pl_rcpt"
    {
        awk -F'\t' '$1 != "link" && $1 != "link-opt"' "$uw/rules.plan"
        cat "$uw/bundle.plan"
        awk -F'\t' '$1 == "link" || $1 == "link-opt"' "$uw/rules.plan"
    } > "$uw/a/update/plan"
    arca_provision_online_script > "$uw/a/update/executor.sh"
    # the post-update self-test: arca-update runs it after the trial boot (no SSH)
    cp "$SCRIPT_DIR/device-files/arca-selftest" "$uw/a/update/selftest.sh" || err "update asset: cannot stage device-files/arca-selftest"
    # optional kernel parts: $ARCA_UPDATE_KERNEL_DIR/<board>/<model>/{KERNEL, zImage, dtb/*.dtb, [overlays/], [args], [config.txt], modules/<release>/};
    # absent = apps-only asset. Each model part lands in update/kernel-<model>/ (no top-level update/KERNEL).
    local kd="${ARCA_UPDATE_KERNEL_DIR:-}/$ub" krel km kp
    if [[ -n "${ARCA_UPDATE_KERNEL_DIR:-}" && -d "$kd" ]]; then
        for kp in "$kd"/*/; do
            [[ -f "${kp}KERNEL" ]] || continue
            kp="${kp%/}"; km="$(basename "$kp")"
            krel="$(head -n 1 "$kp/KERNEL")"
            [[ -n "$krel" && "$krel" != *[!A-Za-z0-9._+-]* ]] || err "update asset: $kp/KERNEL holds no usable release string"
            if [[ "$ub" = rw20 ]]; then
                # rw20: one legacy U-Boot image (zImage and DTB are inside it), no dtb/ directory
                [[ -s "$kp/uImage" && -d "$kp/modules/$krel" ]] || err "update asset: $kp needs uImage and modules/$krel"
                mkdir -p "$uw/a/update/kernel-$km" "$uw/a/root/lib/modules"
                if ! { cp "$kp/KERNEL" "$uw/a/update/kernel-$km/KERNEL" && cp "$kp/uImage" "$uw/a/update/kernel-$km/uImage" \
                    && cp -a "$kp/modules/$krel" "$uw/a/root/lib/modules/$krel"; }; then err "update asset: cannot stage the $km kernel part"; fi
            else
                [[ -s "$kp/zImage" && -d "$kp/modules/$krel" ]] || err "update asset: $kp needs zImage and modules/$krel"
                ls "$kp"/dtb/*.dtb >/dev/null 2>&1 || err "update asset: $kp has no dtb/*.dtb"
                mkdir -p "$uw/a/update/kernel-$km/dtb" "$uw/a/root/lib/modules"
                if ! { cp "$kp/KERNEL" "$uw/a/update/kernel-$km/KERNEL" && cp "$kp/zImage" "$uw/a/update/kernel-$km/zImage" && cp "$kp"/dtb/*.dtb "$uw/a/update/kernel-$km/dtb/" \
                    && cp -a "$kp/modules/$krel" "$uw/a/root/lib/modules/$krel"; }; then err "update asset: cannot stage the $km kernel part"; fi
            fi
            if [[ -d "$kp/overlays" ]]; then
                { mkdir -p "$uw/a/update/kernel-$km/overlays" && cp -R "$kp/overlays/." "$uw/a/update/kernel-$km/overlays/"; } || err "update asset: cannot stage the $km overlays"
            fi
            [[ ! -f "$kp/args" ]] || cp "$kp/args" "$uw/a/update/kernel-$km/args" || err "update asset: cannot stage the $km kernel args"
            [[ ! -f "$kp/config.txt" ]] || cp "$kp/config.txt" "$uw/a/update/kernel-$km/config.txt" || err "update asset: cannot stage the $km config.txt"
            # the rootfs carries a copy of the part too: a unit whose installed updater drops the part (an older rule) gets it from here at `keep` (arca-update, kernel_pending_trial)
            if ! { mkdir -p "$uw/a/root/usr/lib/arca/kernel-$km" && cp -a "$uw/a/update/kernel-$km/." "$uw/a/root/usr/lib/arca/kernel-$km/"; }; then err "update asset: cannot stage the $km part copy for the rootfs"; fi
        done
    fi
    # optional boot-loader parts: $ARCA_UPDATE_BOOTLOADER_DIR/<board>/<model>/{BOOTLOADER, files...}. Only the rootfs copy exists: the unit's updater reads it at
    # `keep` (arca-update, "boot-loader part"), and an updater that does not know the part could not act on an update/ copy anyway.
    local bd="${ARCA_UPDATE_BOOTLOADER_DIR:-}/$ub" bp bm
    if [[ -n "${ARCA_UPDATE_BOOTLOADER_DIR:-}" && -d "$bd" ]]; then
        for bp in "$bd"/*/; do
            [[ -s "${bp}BOOTLOADER" ]] || continue
            bp="${bp%/}"; bm="$(basename "$bp")"
            if ! { mkdir -p "$uw/a/root/usr/lib/arca/bootloader-$bm" && cp -a "$bp/." "$uw/a/root/usr/lib/arca/bootloader-$bm/"; }; then err "update asset: cannot stage the $bm boot-loader part"; fi
        done
    fi
    # deterministic file modes in the archive: the checkout's own are DrvFs's 0777
    chmod -R u+rwX,go+rX,go-w "$uw/a"
    ( cd "$uw/a" && { find root update/kernel-* -type f -print0 2>/dev/null; printf 'update/plan\0update/executor.sh\0update/BOARD\0update/MODEL_GEN\0update/selftest.sh\0'; } \
        | LC_ALL=C sort -z | xargs -0 md5sum > update/MANIFEST.md5 ) \
        || err "update asset: cannot write MANIFEST.md5"
    [[ -s "$uw/a/update/MANIFEST.md5" ]] || err "update asset: MANIFEST.md5 is empty"
    tar --sort=name --mtime="@$SOURCE_DATE_EPOCH" --owner=0 --group=0 --numeric-owner \
        -cf - -C "$uw/a" update root | gzip -n > "$ua"
    local rc_tar=("${PIPESTATUS[@]}")
    [[ "${rc_tar[0]}" -eq 0 && "${rc_tar[1]}" -eq 0 ]] || err "update asset: tar failed (${rc_tar[*]})"
    ok "Update asset ($ub): $(du -h "$ua" | cut -f1), $(grep -c . "$uw/a/update/plan") plan record(s)"
}
for ub in $UPDATE_BOARDS; do build_update_asset "$ub"; done
# The optional Wine Cellar component (windows_apps/build-component.sh output): <stem>-update-winlab-rpi4.tar.gz and a one-line id file beside it. They join
# UPDATE_ASSETS so the leak gate scans them and the signing loop gives each its .sig and .sig2, with the same two keys as the update asset. The tar holds the
# runtime tree only: the Wine prefix is made on the unit, so nothing from it can reach the leak gate. Consumer: arca-update `component`, tests/arca_update_component_test.sh.
WINLAB_EXTRA=()
if [[ -n "$WINLAB_DIR" ]]; then
    wl="$SCRIPT_DIR/build/${PRODUCT_STEM}-update-winlab-rpi4"
    info "Winlab component: $wl.tar.gz from $WINLAB_DIR"
    gzip -nc "$WINLAB_DIR/winlab-rpi4.tar" > "$wl.tar.gz" || err "winlab: cannot compress $WINLAB_DIR/winlab-rpi4.tar"
    head -n 1 "$WINLAB_DIR/winlab.id" | tr -d '\r\n' > "$wl.id"; echo >> "$wl.id"
    [[ "$(cat "$wl.id")" =~ ^[A-Za-z0-9._-]{1,72}$ ]] || err "winlab: $WINLAB_DIR/winlab.id holds no usable id"
    WINLAB_EXTRA=("$wl.tar.gz" "$wl.id")
    for wl_f in "${WINLAB_EXTRA[@]}"; do UPDATE_ASSETS+=("$wl_f"); UPDATE_SIGS+=("$wl_f.sig"); UPDATE_SIGS2+=("$wl_f.sig2"); done
    ok "Winlab component: $(du -h "$wl.tar.gz" | cut -f1), id $(cat "$wl.id")"
fi
# Its corresponding source (build-component.sh --sources): one plain tar (the members are already compressed) and a sha256 beside it, published like the
# source offer and so neither signed nor leak-scanned: it is upstream source, which is what the Wine, box86 and Debian licences ask for.
WINLAB_SRC_TAR=""
if [[ -n "$WINLAB_SRC" ]]; then
    WINLAB_SRC_TAR="$SCRIPT_DIR/build/${PRODUCT_STEM}-update-winlab-rpi4-sources.tar"
    info "Winlab sources: $WINLAB_SRC_TAR from $WINLAB_SRC"
    tar -cf "$WINLAB_SRC_TAR" -C "$WINLAB_SRC" . || err "winlab: cannot tar $WINLAB_SRC"
    ( cd "$(dirname "$WINLAB_SRC_TAR")" && sha256sum "$(basename "$WINLAB_SRC_TAR")" > "$WINLAB_SRC_TAR.sha256" ) || err "winlab: sha256sum of the sources tar failed"
    ok "Winlab sources: $(du -h "$WINLAB_SRC_TAR" | cut -f1)"
fi

# ── the build-host leak gate ────────────────────────────────────────────────
# After the tar, before anything is published: no artifact may carry the build host's
# user, paths or names.  Fail closed: a leak (1) and a gate that could not judge (2)
# both remove what was staged and stop.  Scans the tarball and each --image; the source
# offer is upstream source and is not scanned.  Preflight for a missing deny file is above.
info "Leak gate: tests/leak_gate.sh"
leak_rc=0
bash "$SCRIPT_DIR/tests/leak_gate.sh" "$TARBALL" "${UPDATE_ASSETS[@]}" "${IMAGES[@]}" || leak_rc=$?
if [[ $leak_rc -ne 0 ]]; then
    rm -f "$TARBALL" "${UPDATE_ASSETS[@]}" "${UPDATE_SIGS[@]}" "${UPDATE_SIGS2[@]}"
    rm -rf "${UPDATE_WORK:?}"
    rm -rf "${OUT_ABS:?}"
    err "leak gate exited $leak_rc — the staged bundle and tarball were removed. Nothing was published."
fi
ok "No build-host leak in the artifacts"

# ── sign the update assets: after the leak gate, so a leaking asset is never signed ──
rm -f "${UPDATE_SIGS[@]}" "${UPDATE_SIGS2[@]}"
if [[ $UNSIGNED_UPDATE -eq 1 ]]; then
    warn "UNSIGNED UPDATE ASSETS: no .sig was written and every device will REFUSE them. Local testing only."
else
    for i in "${!UPDATE_ASSETS[@]}"; do
        u_a="${UPDATE_ASSETS[$i]}"; u_s="${UPDATE_SIGS[$i]}"
        "$UPDATE_SIGTOOL" sign "$UPDATE_KEY" "$u_a" "$u_s" \
            || { rm -f "${UPDATE_ASSETS[@]}" "${UPDATE_SIGS[@]}" "${UPDATE_SIGS2[@]}"; err "signing the update asset failed — they were removed. Nothing was published."; }
        [[ "$(wc -c < "$u_s")" -eq 64 ]] || { rm -f "${UPDATE_ASSETS[@]}" "${UPDATE_SIGS[@]}" "${UPDATE_SIGS2[@]}"; err "the update signature is not 64 bytes — removed"; }
        u_s2="${UPDATE_SIGS2[$i]}"
        "$UPDATE_SIGTOOL" sign "$UPDATE_KEY2" "$u_a" "$u_s2" \
            || { rm -f "${UPDATE_ASSETS[@]}" "${UPDATE_SIGS[@]}" "${UPDATE_SIGS2[@]}"; err "ML-DSA signing of the update asset failed — they were removed. Nothing was published."; }
        [[ "$(wc -c < "$u_s2")" -eq 3309 ]] || { rm -f "${UPDATE_ASSETS[@]}" "${UPDATE_SIGS[@]}" "${UPDATE_SIGS2[@]}"; err "the ML-DSA-65 signature is not 3309 bytes — removed"; }
        # Each fresh signature is verified with this same tool under the public half of the key that made it, so a
        # signer that wrote well-sized garbage cannot publish.
        for k in "$UPDATE_KEY:$u_s" "$UPDATE_KEY2:$u_s2"; do
            if ! { "$SSL_BIN" pkey -in "${k%%:*}" -pubout -out "$UPDATE_WORK/chk.pem" 2>/dev/null \
                    && "$UPDATE_SIGTOOL" verify "$UPDATE_WORK/chk.pem" "$u_a" "${k#*:}" >/dev/null 2>&1; }; then
                rm -f "${UPDATE_ASSETS[@]}" "${UPDATE_SIGS[@]}" "${UPDATE_SIGS2[@]}"; err "a fresh update signature does not verify under its own key — removed"
            fi
        done
        ok "Update asset signed ($(basename "$u_s"), $(basename "$u_s2"))"
    done
fi
rm -rf "${UPDATE_WORK:?}"

md5sum "$TARBALL" "${UPDATE_ASSETS[@]}" | sed 's/^/    /'
[[ $SOURCE_OFFER -eq 0 ]] || echo "    source: $SOURCE_OUT/$SOURCE_FILE"

# ── publish ─────────────────────────────────────────────────────────────────
if [[ $STAGE_ONLY -eq 1 ]]; then
    echo ""
    ok "Staged only — nothing was published."
    echo ""
    echo "  Put it on a card image (the other inputs: rootfs/make-card-image.sh --help):"
    echo "    sudo ./rootfs/make-card-image.sh --bundle $TARBALL <other options> <rootfs.tar> <out.img>"
    echo ""
    echo "  Or publish it:"
    echo "    $0 --tag <tag>"
else
    echo ""
    echo "────────────────────────────────────────"
    echo " Publishing"
    echo "────────────────────────────────────────"
    info "Publishing to $GH_REPO"

    # Re-measured, because the preflight above ran on the PRE-build tree.  A
    # component build that modified a TRACKED file would otherwise publish a tag
    # whose commit does not contain the source these binaries were built from —
    # exactly the falsehood the preflight's dirty check exists to prevent.
    #
    # ⚠️ No build step in this repo is known to do that; every build output is
    # gitignored.  So this is a guard against a future one, not a recorded failure,
    # and it is here rather than hoisted because it can only be measured now.
    # ⚠️ Both forms, for the reason given beside the preflight's own check: the
    # worktree-vs-index comparison alone cannot see a staged change.
    if ! git -C "$SCRIPT_DIR" diff --quiet 2>/dev/null \
       || ! git -C "$SCRIPT_DIR" diff --cached --quiet 2>/dev/null; then
        err "a component build modified a
     tracked file, so HEAD no longer matches the source for these binaries. The
     tarball is already built: $TARBALL"
    fi

    if [[ -z "$NOTES_FILE" ]]; then
        NOTES_FILE="$(mktemp)"
        {
            echo "Statically linked ARM binaries for $PRODUCT_NAME."
            echo ""
            echo "Put these binaries on a card image, with no toolchain:"
            echo ""
            echo '```'
            echo "sudo ./rootfs/make-card-image.sh --bundle $(basename "$TARBALL") <other options> <rootfs.tar> <out.img>"
            echo '```'
            echo ""
            echo "Built from ${GIT_REV}${GIT_DIRTY}. Components:"
            arca_bundle_components "$OUT_ABS" | sed 's/^/- /'
            echo ""
            echo "See NOTICE inside the tarball for licence obligations (ScummVM is GPLv3+)."
            if [[ "$MODEL_GEN" -gt 1 ]]; then
                echo ""
                echo "**This release changes the user model and cannot be installed as an update.** Back up your settings and data, flash the new image, then restore the backup."
            fi
            if [[ $SOURCE_OFFER -eq 1 ]]; then
                echo ""
                echo "Corresponding source (GPLv2 section 3(a)): \`$SOURCE_FILE\`, attached to this"
                echo "release, with its sha256 beside it."
                for img in "${IMAGES[@]}"; do echo "Card image: \`$(basename "$img")\`"; done
            fi
        } > "$NOTES_FILE"
    fi

    arca_notes_switch_ok "$NOTES_FILE" "$MODEL_GEN" \
        || err "the release notes do not say backup, flash and restore, which a user-model generation $MODEL_GEN release needs. The tarball is already built: $TARBALL"
    ASSETS=("$TARBALL"); for ub in $UPDATE_BOARDS; do ASSETS+=("$SCRIPT_DIR/build/${PRODUCT_STEM}-update-${ub}.tar.gz" "$SCRIPT_DIR/build/${PRODUCT_STEM}-update-${ub}.tar.gz.sig" "$SCRIPT_DIR/build/${PRODUCT_STEM}-update-${ub}.tar.gz.sig2"); done   # --tag refuses --unsigned-update, so the .sig and .sig2 exist
    for wl_f in ${WINLAB_EXTRA[@]+"${WINLAB_EXTRA[@]}"}; do ASSETS+=("$wl_f" "$wl_f.sig" "$wl_f.sig2"); done
    [[ -z "$WINLAB_SRC_TAR" ]] || ASSETS+=("$WINLAB_SRC_TAR" "$WINLAB_SRC_TAR.sha256")
    if [[ $SOURCE_OFFER -eq 1 ]]; then
        ASSETS+=("$SOURCE_OUT/$SOURCE_FILE" "$SOURCE_OUT/$SOURCE_FILE.sha256")
        ASSETS+=("${IMAGES[@]}")
    fi

    info "gh release create $TAG"
    # --target pins the tag to the commit the binaries were actually built from.
    # Without it gh tags the remote default branch's HEAD, which is a different
    # commit whenever anything landed on main after this build started.
    gh release create "$TAG" "${ASSETS[@]}" \
        --repo "$GH_REPO" \
        --target "$GIT_REV_FULL" \
        --title "$PRODUCT_NAME apps $TAG" \
        --notes-file "$NOTES_FILE" \
        || err "gh release create failed — the tarball is still at $TARBALL"
    ok "Published $TAG"
    gh release view "$TAG" --repo "$GH_REPO" --json url --jq .url 2>/dev/null | sed 's/^/    /'
fi

_ELAPSED=$(( $(date +%s) - _START_SECONDS ))
echo ""
printf "  Total time: %dm%02ds\n" $((_ELAPSED / 60)) $((_ELAPSED % 60))
echo ""
