#!/bin/bash
# make-card-image.sh --mlo <MLO> --uboot <u-boot.img> --kernel <uImage> [--uenv <file>] [--modules <dir>]
#                    (--modules-tree <dir> | --no-modules)
#                    [--bundle <b> | --no-bundle] <rootfs.tar> <out.img>
# make-card-image.sh --board rpi4 --kernel-out <dir> [--firmware <dir>]
#                    [--bundle <b> | --no-bundle] <rootfs.tar> <out.img>
#
# Builds a whole SD-card IMAGE FILE for an Arca, from nothing but our own parts: one kind of
# image, generic and publishable, with no file of the vendor's on it and nothing of any unit's.
# Inputs: our boot chain (MLO and u-boot.img from uboot/build.sh, a uImage kernel from
# kernel/build-image.sh), a Buildroot rootfs.tar, and a directory of kernel modules (*.ko, built by
# kernel/build-modules.sh --out <dir>; default ~/rw-kmods of the invoking user, i.e. $SUDO_USER under
# sudo; cy8ctmg120_ts.ko must be there).
#
# Run as ROOT in WSL (wsl.exe -u root -e bash -lc ...), on the native WSL fs:
# DrvFs (/mnt/c) keeps no symlinks, modes or device nodes, so the image is
# refused there and copied to Windows afterwards. The only block device this
# script touches is the loop device it creates itself on the image file; it
# never opens /dev/mmcblk* or any other disk, and any argument that is a
# block device is refused.
#
# The partition table is written here by sfdisk from ARCA_LAYOUT in lib/arca-identify.sh (the one
# copy of it, which that library also identifies a card by): MBR, three primary partitions and
# nothing else. p3 is the last, so a bigger card can extend it (and resize2fs its filesystem). The
# image ends where p3 ends, 3293184 sectors (1.57 GiB), and fits a 2 GB card.
#
# p1 is formatted FAT32 here and holds exactly: MLO (written first, into the root directory, where
# the OMAP3 boot ROM looks), u-boot.img, uImage-system, uImage-fallback and uEnv.txt. The fallback is
# a second copy of the same kernel: the boot script tries it when the first fails to load, so it
# only guards against a damaged file until the operator stages a different kernel as uImage-system.
# p2 (the log partition, 1 GiB, mounted on /home/root/log) is made fresh and EMPTY; p3 gets the
# rootfs and the kernel modules. There is no data partition and no swap: /home/root/data is a plain
# directory on p3.
#
# --uboot is refused unless its compiled-in root= names p3 (lib/arca-identify.sh
# arca_uboot_root_ok), and so is an uncommented bootargs= in --uenv whose root= is not p3: a card
# with its root on p3 under a U-Boot that boots another partition panics with no log. Both
# refusals come before the root check, so they need no root.
#
# p3 also gets the licence documents under /usr/share/doc/arca-licenses/, so a unit carries the
# licence texts of what it runs: LICENSE.md (this repository's per-file licence record), Buildroot's
# legal-info manifest.csv and licenses/ (from --legal-info), and SOURCE-OFFER.txt, the written offer
# that names the source file published under the same release tag (rootfs/make-source-offer.sh).
#
# No SSH key material of any kind may be in the rootfs tar, on p3, or from the bundle (refused, never
# filtered), and the image has no host name of its own: the unit names itself and makes its SSH host
# key on the first boot.
#
# Unless --no-bundle, it takes a bundle (--bundle <dir|tar>, else build/release left by release.sh
# --stage-only) and then mounts p3 and p2
# as <base>/{root,log} and runs rootfs/commission-offline.sh
# over them: the boot scripts, their links and every component's files go in, and that
# script's own verify pass checks them. It asks nothing and cleans nothing: the tree is
# ours, with no vendor stack. p1 is not mounted by that step.
#
# --board rpi4 builds the same three partitions for the one shared Raspberry Pi card (a Pi 3 and a Pi 4/400/CM4 boot the same (The default board is rw20, the RoomWizard; everything above describes it.)
# image; there is no --board rpi3, and no U-Boot on a Pi). p1 then holds the GPU firmware of both models and its licence from
# rootfs/board/rpi4/firmware.list (each file checked against its pinned sha256 in --firmware, the
# directory rootfs/board/rpi4/fetch-firmware.sh fills), config.txt and cmdline.txt from
# rootfs/board/rpi4/boot, kernel7l.img (the Pi 4 zImage), kernel7.img (the Pi 3 zImage), both models' DTBs and the
# overlays/ of kernel/rpi4/build-image.sh's out directories (--kernel-out is the --board rpi4 build, release -v7l, and
# supplies the overlays; --kernel-out-rpi3 the --board rpi3 build, release -v7). cmdline.txt must name the root role as
# root=. p3 gets the rootfs, both out directories' module trees (depmod runs on each), the p3 entries of
# firmware.list (Wi-Fi and Bluetooth firmware, their licence files) and the rpi4 board group of the provision plan, the
# files of rootfs/board/rpi4/overlay: through commission-offline.sh --board rpi4 with a bundle, and
# through the same offline executor without one. The Pi card (--board rpi4, shared by the Pi 3 and the Pi 4 family; not rw20) also gets
# the GPU payload of rootfs/board/rpi4/build-gpu.sh (--gpu): Mesa with the V3D driver, libdrm, the GPU
# cores and their systems (N64); each of its files is new to the rootfs.
set -u

die() { echo "FAIL: $*" >&2; exit 1; }

usage() {
    cat <<'USAGE'
Usage: make-card-image.sh --mlo <MLO> --uboot <u-boot.img> --kernel <uImage> [--uenv <file>]
                          [--modules <dir>] (--modules-tree <dir> | --no-modules)
                          [--bundle <dir|tar> | --no-bundle] [--legal-info <dir>]
                          [--source-tag <tag>] [--source-url <url>] <rootfs.tar> <out.img>
       make-card-image.sh --board rpi4 --kernel-out <v7l dir> --kernel-out-rpi3 <v7 dir> [--firmware <dir>]
                          [--gpu <tar> | --no-gpu] (rpi4 only)
                          [--bundle <dir|tar> | --no-bundle] [--legal-info <dir>]
                          [--source-tag <tag>] [--source-url <url>] <rootfs.tar> <out.img>

  --board <board>  the board the card is for: rw20 (default, the RoomWizard) or rpi4 (the one Raspberry Pi card: Pi 3, 4,
                   400 and CM4 boot the same image, each its own kernel; same rootfs, apps and rpi4 provision group)
                   --mlo, --uboot, --kernel, --uenv, --modules, --modules-tree and --no-modules
                   are rw20's; --kernel-out, --kernel-out-rpi3 and --firmware are rpi4's
  --kernel-out <d> rpi4: the out directory of kernel/rpi4/build-image.sh --board rpi4 (release -v7l: zImage, dtbs/,
                   overlays/, modules/lib/modules/<release>, kernel.release). Becomes p1/kernel7l.img, the bcm2711
                   DTBs and overlays/. Required for rpi4
  --kernel-out-rpi3 <d> rpi4: the out directory of kernel/rpi4/build-image.sh --board rpi3 (release -v7). Becomes
                   p1/kernel7.img and the three Pi 3 DTBs. Required for rpi4
  --firmware <dir> rpi4: the files of rootfs/board/rpi4/firmware.list, each named by its sha256
                   (rootfs/board/rpi4/fetch-firmware.sh; default ~/arca-rpi4-dl/firmware of the
                   invoking user)
  --gpu <tar>      rpi4 only: the GPU payload, gpu-rpi4.tar of rootfs/board/rpi4/build-gpu.sh (Mesa V3D,
                   libdrm, the GPU cores and their systems: N64), installed on p3 (default
                   ~/rpi4-gpu/gpu-rpi4.tar of the invoking user, refused when it is not there)
  --no-gpu         rpi4 only: build the card without the GPU payload (no N64; the default is on)
  --mlo <file>     the SPL (MLO) from uboot/build.sh; becomes p1/MLO, written first
  --uboot <file>   u-boot.img from uboot/build.sh (a legacy uImage); becomes p1/u-boot.img. Refused
                   unless it boots root=/dev/mmcblk0p3 (rebuild it with uboot/build.sh)
  --kernel <file>  our kernel, a uImage from kernel/build-image.sh; becomes p1/uImage-system and,
                   as a second copy, p1/uImage-fallback
  --uenv <file>    p1/uEnv.txt (default: uboot/uEnv.txt, the all-commented template)
  --modules <dir>  directory of kernel modules (*.ko) copied to p3
                   /lib/modules/7.3.4/extra/ (default: ~/rw-kmods of the
                   invoking user, $SUDO_USER under sudo). cy8ctmg120_ts.ko is required.
  --modules-tree <d>  the in-tree module tree of kernel/build-image.sh: <out>/modules (or its
                   lib/modules/7.3.4, or the 7.3.4 directory itself). Installed into p3
                   /lib/modules/7.3.4 (the build/source symlinks are dropped) and depmod -b runs on the
                   result, so modprobe works (btusb, xpad, snd-usb-audio, usb-storage ...). Needs depmod
                   on this host. REQUIRED unless --no-modules: a card without it has none of those.
  --no-modules     build the image without the in-tree module tree: no Bluetooth, Xbox pad, USB audio or
                   USB storage on that unit (only the --modules *.ko go on)
  --bundle <b>     a release.sh --stage-only bundle (directory or .tar.gz), installed with
                   rootfs/commission-offline.sh (no prompt), so the card boots with every component and
                   no provision.sh or deploy-all.sh afterwards. Default: build/release of this
                   repository (where release.sh --stage-only stages), refused when it is not a staged
                   bundle. Needs arm-linux-gnueabihf-objdump (that script's ARM check).
  --no-bundle      build the bare base image instead: no components, no device files; run
                   provision.sh and deploy-all.sh after the first boot
  --legal-info <d> Buildroot's legal-info tree (make legal-info): its manifest.csv and licenses/ are
                   copied to p3 /usr/share/doc/arca-licenses/ (default: br-rw/legal-info of the
                   invoking user, when it is there). Without one the image carries no package
                   licence texts and the summary says it must not be published.
  --source-tag <t> the release tag the source file (<product>-source-<tag>.tar, from
                   rootfs/make-source-offer.sh) is published under; named in SOURCE-OFFER.txt on
                   p3. Default: the tag of --bundle, when it has one.
  --source-url <u> the release page URL, written into SOURCE-OFFER.txt as well (optional)
  -h, --help       this text

The image is the same for every unit: no vendor file, no SSH key, no host name (the unit picks
one and generates its host key on first boot). It is 3293184 sectors (1.57 GiB) and fits a 2 GB card.
USAGE
}
KVER="7.3.4"   # kernel release of kernel/build-image.sh (its LOCALVERSION is empty); names /lib/modules/<release>
MODDIR=""
MODTREE=""
NO_MODULES=0
BUNDLE=""
NO_BUNDLE=0
MLO=""
UBOOT=""
KERNEL=""
UENV=""
LEGAL=""
SOURCE_TAG=""
SOURCE_URL=""
BOARD="rw20"
KOUT=""
KOUT3=""
FIRMWARE=""
GPU=""
NO_GPU=0
need_val() { [ "$1" -ge 2 ] || { usage >&2; exit 2; }; }
while [ $# -gt 0 ]; do
    case "$1" in
        -h|--help) usage; exit 0 ;;
        --board) need_val $#; BOARD="$2"; shift 2 ;;
        --board=*) BOARD="${1#--board=}"; shift ;;
        --kernel-out) need_val $#; KOUT="$2"; shift 2 ;;
        --kernel-out=*) KOUT="${1#--kernel-out=}"; shift ;;
        --kernel-out-rpi3) need_val $#; KOUT3="$2"; shift 2 ;;
        --kernel-out-rpi3=*) KOUT3="${1#--kernel-out-rpi3=}"; shift ;;
        --firmware) need_val $#; FIRMWARE="$2"; shift 2 ;;
        --firmware=*) FIRMWARE="${1#--firmware=}"; shift ;;
        --gpu) need_val $#; GPU="$2"; shift 2 ;;
        --gpu=*) GPU="${1#--gpu=}"; shift ;;
        --no-gpu) NO_GPU=1; shift ;;
        --mlo) need_val $#; MLO="$2"; shift 2 ;;
        --mlo=*) MLO="${1#--mlo=}"; shift ;;
        --uboot) need_val $#; UBOOT="$2"; shift 2 ;;
        --uboot=*) UBOOT="${1#--uboot=}"; shift ;;
        --kernel) need_val $#; KERNEL="$2"; shift 2 ;;
        --kernel=*) KERNEL="${1#--kernel=}"; shift ;;
        --uenv) need_val $#; UENV="$2"; shift 2 ;;
        --uenv=*) UENV="${1#--uenv=}"; shift ;;
        --modules) need_val $#; MODDIR="$2"; shift 2 ;;
        --modules=*) MODDIR="${1#--modules=}"; shift ;;
        --modules-tree) need_val $#; MODTREE="$2"; shift 2 ;;
        --modules-tree=*) MODTREE="${1#--modules-tree=}"; shift ;;
        --no-modules) NO_MODULES=1; shift ;;
        --bundle) need_val $#; BUNDLE="$2"; shift 2 ;;
        --bundle=*) BUNDLE="${1#--bundle=}"; shift ;;
        --no-bundle) NO_BUNDLE=1; shift ;;
        --legal-info) need_val $#; LEGAL="$2"; shift 2 ;;
        --legal-info=*) LEGAL="${1#--legal-info=}"; shift ;;
        --source-tag) need_val $#; SOURCE_TAG="$2"; shift 2 ;;
        --source-tag=*) SOURCE_TAG="${1#--source-tag=}"; shift ;;
        --source-url) need_val $#; SOURCE_URL="$2"; shift 2 ;;
        --source-url=*) SOURCE_URL="${1#--source-url=}"; shift ;;
        --) shift; break ;;
        -*) usage >&2; exit 2 ;;
        *) break ;;
    esac
done
[ $# -eq 2 ] || { usage >&2; exit 2; }
SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
# shellcheck disable=SC1090,SC1091
. "$SCRIPT_DIR/../lib/arca-board.sh" || die "cannot source arca-board.sh"
[ "$BOARD" != rpi3 ] || { echo "there is no --board rpi3: --board rpi4 builds the one card for the Pi 3 and the Pi 4 family (--kernel-out <v7l> --kernel-out-rpi3 <v7>)" >&2; exit 2; }
arca_board_known "$BOARD" || { echo "--board takes one of: $ARCA_BOARDS" >&2; exit 2; }
case "$BOARD" in
    rw20)
        if [ -n "$KOUT$KOUT3$FIRMWARE" ]; then
            echo "--kernel-out, --kernel-out-rpi3 and --firmware are for --board rpi4" >&2; exit 2
        fi
        if [ -z "$MLO" ] || [ -z "$UBOOT" ] || [ -z "$KERNEL" ]; then
            echo "--mlo, --uboot and --kernel are all required" >&2; usage >&2; exit 2
        fi
        ;;
    rpi4)
        if [ -n "$MLO$UBOOT$KERNEL$UENV$MODDIR$MODTREE" ] || [ "$NO_MODULES" -eq 1 ]; then
            echo "--mlo, --uboot, --kernel, --uenv, --modules, --modules-tree and --no-modules are for --board rw20; rpi4 takes its kernel, DTBs, overlays and modules from --kernel-out" >&2
            exit 2
        fi
        if [ -z "$KOUT" ] || [ -z "$KOUT3" ]; then echo "--board rpi4 needs --kernel-out <dir> (kernel/rpi4/build-image.sh --board rpi4) and --kernel-out-rpi3 <dir> (--board rpi3): one card carries both kernels" >&2; exit 2; fi
        ;;
    *) echo "no card recipe for board $BOARD" >&2; exit 2 ;;
esac
[ "$NO_BUNDLE" -eq 0 ] || [ -z "$BUNDLE" ] || { echo "--bundle and --no-bundle exclude each other" >&2; exit 2; }
[ "$NO_GPU" -eq 0 ] || [ -z "$GPU" ] || { echo "--gpu and --no-gpu exclude each other" >&2; exit 2; }
if [ "$BOARD" != rpi4 ] && { [ -n "$GPU" ] || [ "$NO_GPU" -eq 1 ]; }; then
    echo "--gpu and --no-gpu are for --board rpi4: the GPU stack (Mesa V3D, the N64 core) is a Raspberry Pi card feature" >&2; exit 2
fi
[ "$NO_MODULES" -eq 0 ] || [ -z "$MODTREE" ] || { echo "--modules-tree and --no-modules exclude each other" >&2; exit 2; }
if [ "$BOARD" = rw20 ] && [ "$NO_MODULES" -eq 0 ]; then
    [ -n "$MODTREE" ] || { echo "FAIL: no --modules-tree: a card without the in-tree modules has no Bluetooth, Xbox pad, USB audio or USB storage (pass --modules-tree <out>/modules from kernel/build-image.sh, or --no-modules to build it that way)" >&2; exit 2; }
fi
ROOTTAR="$1"; OUT="$2"
UHOME=$HOME
if [ -n "${SUDO_USER:-}" ]; then UHOME=$(getent passwd "$SUDO_USER" | cut -d: -f6); fi
if [ "$BOARD" = rw20 ]; then
    [ -n "$UENV" ] || UENV="$SCRIPT_DIR/../uboot/uEnv.txt"
    [ -n "$MODDIR" ] || MODDIR="$UHOME/rw-kmods"
else
    [ -n "$FIRMWARE" ] || FIRMWARE="$UHOME/arca-rpi4-dl/firmware"
fi
if [ "$BOARD" = rpi4 ] && [ "$NO_GPU" -eq 0 ]; then
    [ -n "$GPU" ] || GPU="$UHOME/rpi4-gpu/gpu-rpi4.tar"
fi
# The licence arguments are checked here, ahead of the root check, so a refusal does not depend on
# who runs the script. An explicit --legal-info that is not a legal-info tree is refused; the
# default is used only when it is there, and its absence is reported in the summary.
LEGAL_GIVEN=0
if [ -n "$LEGAL" ]; then
    LEGAL_GIVEN=1
else
    UH="${UHOME:-$HOME}"
    if [ -n "${SUDO_USER:-}" ]; then UH=$(getent passwd "$SUDO_USER" | cut -d: -f6); fi
    [ ! -f "$UH/br-rw/legal-info/manifest.csv" ] || LEGAL="$UH/br-rw/legal-info"
fi
if [ "$LEGAL_GIVEN" -eq 1 ] && { [ ! -f "$LEGAL/manifest.csv" ] || [ ! -d "$LEGAL/licenses" ]; }; then
    die "--legal-info $LEGAL has no manifest.csv and licenses/ (run 'make legal-info' in the Buildroot build tree)"
fi
case "$SOURCE_TAG" in *[!A-Za-z0-9._-]*) die "--source-tag may contain only letters, digits, . _ -" ;; esac

# The boot chain must agree with the layout: the root partition number is compiled into U-Boot
# (and may be forced by an uncommented bootargs= in uEnv.txt). Checked here, ahead of the
# block-device loop and the root check, so a refusal does not depend on who runs the script.
# shellcheck disable=SC1090,SC1091
. "$SCRIPT_DIR/../lib/arca-identify.sh" || die "cannot source arca-identify.sh"
ROOT_PART=""
for r in $ARCA_PART_ROLES; do [ "${r#*:}" = "root" ] && ROOT_PART="${r%%:*}"; done
[ -n "$ROOT_PART" ] || die "ARCA_PART_ROLES names no root partition"
if [ "$BOARD" = rw20 ]; then
    arca_uboot_root_ok "$UBOOT" || die "--uboot $UBOOT does not boot the root partition of this card layout (above); no image was written"
    if [ -f "$UENV" ] && grep -Eq '^[[:space:]]*bootargs=' "$UENV"; then
        UENV_ROOT=$(grep -E '^[[:space:]]*bootargs=' "$UENV" | grep -o 'root=/dev/mmcblk0p[0-9]*' | head -1)
        if [ "$UENV_ROOT" != "root=/dev/mmcblk0p$ROOT_PART" ]; then
            die "--uenv $UENV has an uncommented bootargs= whose root= is [${UENV_ROOT:-none}], not root=/dev/mmcblk0p$ROOT_PART; comment the line out or fix it (no image was written)"
        fi
    fi
else
    # The Pi firmware hands the kernel the first line of cmdline.txt and nothing else.
    PIBOOT="$SCRIPT_DIR/board/rpi4/boot"
    [ "$(wc -l < "$PIBOOT/cmdline.txt")" -eq 1 ] || die "$PIBOOT/cmdline.txt is not exactly one line"
    PI_ROOT=$(tr ' ' '\n' < "$PIBOOT/cmdline.txt" | grep '^root=')
    [ "$PI_ROOT" = "root=/dev/mmcblk0p$ROOT_PART" ] \
        || die "$PIBOOT/cmdline.txt has [${PI_ROOT:-no root=}], not root=/dev/mmcblk0p$ROOT_PART (no image was written)"
fi

for a in "$ROOTTAR" "$OUT" "$MLO" "$UBOOT" "$KERNEL" "$UENV" "$KOUT" "$KOUT3" "$FIRMWARE"; do
    [ -z "$a" ] || [ ! -b "$a" ] || die "$a is a block device; this script only writes an image file"
done
MODSRC=""
# The DTBs of the card's own boards: the rpi4 family from --kernel-out, the three Pi 3 boards from --kernel-out-rpi3;
# any other DTB stays off p1.
PI_DTBS="bcm2711-rpi-4-b.dtb bcm2711-rpi-400.dtb bcm2711-rpi-cm4.dtb"
PI_DTBS3="bcm2710-rpi-3-b.dtb bcm2710-rpi-3-b-plus.dtb bcm2837-rpi-3-a-plus.dtb"
KVER3=""
MODSRC3=""
# pi_kernel_check <label> <out dir> <release suffix> <dtbs...>: one kernel/rpi4/build-image.sh out directory is a
# kernel of the right model, with its DTBs and a complete module tree. Sets PI_KVER and PI_MODSRC.
pi_kernel_check() {
    local label="$1" dir="$2" suffix="$3" d m; shift 3
    [ -s "$dir/kernel.release" ] || die "$label $dir has no kernel.release: not the out directory of kernel/rpi4/build-image.sh"
    PI_KVER=$(cat "$dir/kernel.release")
    case "$PI_KVER" in ''|*[!A-Za-z0-9._+-]*) die "$label $dir: kernel.release [$PI_KVER] is not a kernel release" ;; esac
    # Modules are stamped with the release: -v7l is the LPAE Pi 4 build, -v7 the Pi 3's.
    case "$PI_KVER" in *"$suffix") ;; *) die "$label $dir is release $PI_KVER, not a $suffix kernel (kernel/rpi4/build-image.sh --board $([ "$suffix" = -v7l ] && echo rpi4 || echo rpi3))" ;; esac
    # An ARM zImage carries the magic 0x016f2818 at offset 0x24.
    [ -s "$dir/zImage" ] || die "no $dir/zImage"
    [ "$(od -An -tx1 -j 36 -N 4 "$dir/zImage" | tr -d ' \n')" = "18286f01" ] || die "$dir/zImage is not an ARM zImage (bad magic)"
    for d in "$@"; do
        [ -s "$dir/dtbs/$d" ] || die "$label $dir has no dtbs/$d"
    done
    PI_MODSRC="$dir/modules/lib/modules/$PI_KVER"
    [ -d "$PI_MODSRC/kernel" ] || die "$label $dir holds no $PI_KVER module tree (no modules/lib/modules/$PI_KVER/kernel)"
    for m in btusb.ko xpad.ko usb-storage.ko snd-usb-audio.ko snd-bcm2835.ko brcmfmac.ko hci_uart.ko; do
        [ -n "$(find "$PI_MODSRC/kernel" -name "$m" -print -quit)" ] || die "$label $PI_MODSRC has no $m: not a complete kernel/rpi4/build-image.sh module tree"
    done
}
if [ "$BOARD" = rpi4 ]; then
    # kernel/rpi4/build-image.sh's out directories; checked ahead of the root check (no root needed).
    # shellcheck disable=SC2086
    pi_kernel_check --kernel-out "$KOUT" -v7l $PI_DTBS
    KVER="$PI_KVER"; MODSRC="$PI_MODSRC"
    # shellcheck disable=SC2086
    pi_kernel_check --kernel-out-rpi3 "$KOUT3" -v7 $PI_DTBS3
    KVER3="$PI_KVER"; MODSRC3="$PI_MODSRC"
    # The firmware applies rpi-ft5406 itself when the DSI display is there; that is the touch.
    # The overlays are one source tree for both builds; the Pi 4 build's set goes on p1.
    [ -s "$KOUT/overlays/rpi-ft5406.dtbo" ] || die "--kernel-out $KOUT has no overlays/rpi-ft5406.dtbo"
    while IFS= read -r o; do
        [ -s "$KOUT/overlays/$o.dtbo" ] || die "$PIBOOT/config.txt loads $o, and --kernel-out $KOUT has no overlays/$o.dtbo (rebuild it with kernel/rpi4/build-image.sh)"
    done < <(sed -n 's/^dtoverlay=\([^,:]*\).*/\1/p' "$PIBOOT/config.txt")
    # firmware.list: <dest> <sha256> <url>; dest p1:<name> or p3:<absolute path>. Every file is
    # checked against its pin here, before any image exists.
    FW_LIST="$SCRIPT_DIR/board/rpi4/firmware.list"
    [ -d "$FIRMWARE" ] || die "no firmware directory $FIRMWARE (run rootfs/board/rpi4/fetch-firmware.sh)"
    FW_P1=""; FW_P3=""
    while read -r dest sha url extra; do
        case "$dest" in ''|'#'*) continue ;; esac
        if [ -z "$url" ] || [ -n "$extra" ] || ! printf '%s' "$sha" | grep -Eqx '[0-9a-f]{64}'; then
            die "$FW_LIST: malformed line for $dest"
        fi
        case "$dest" in
            p1:*/*|p1:) die "$FW_LIST: $dest is not a file name on p1" ;;
            p1:*) FW_P1="$FW_P1 ${dest#p1:}=$sha" ;;
            p3:*/../*|p3:*/..) die "$FW_LIST: $dest leaves the root" ;;
            p3:/?*) FW_P3="$FW_P3 ${dest#p3:}=$sha" ;;
            *) die "$FW_LIST: $dest is neither p1:<name> nor p3:/<path>" ;;
        esac
        [ -f "$FIRMWARE/$sha" ] || die "no $FIRMWARE/$sha for $dest (run rootfs/board/rpi4/fetch-firmware.sh)"
        [ "$(sha256sum "$FIRMWARE/$sha" | cut -d' ' -f1)" = "$sha" ] || die "$FIRMWARE/$sha does not hash to its pin ($dest)"
    done < "$FW_LIST"
    # The Pi 4 family boots from its EEPROM into start4.elf; the Pi 3 (BCM2837) has none and boots bootcode.bin,
    # start.elf and fixup.dat from p1. The one card carries both sets.
    for f in bootcode.bin start.elf fixup.dat start4.elf fixup4.dat; do
        case " $FW_P1 " in *" $f="*) ;; *) die "$FW_LIST puts no $f on p1" ;; esac
    done
    # Both models' kernels are named in config.txt (and are the firmware's own defaults for them); no U-Boot.
    grep -qx 'kernel=kernel7.img' "$PIBOOT/config.txt" || die "$PIBOOT/config.txt does not say kernel=kernel7.img (the Pi 3 kernel)"
    grep -qx 'kernel=kernel7l.img' "$PIBOOT/config.txt" || die "$PIBOOT/config.txt does not say kernel=kernel7l.img (the Pi 4 kernel)"
    # The Pi 3 has its own command line (quiet loglevel=3 against the Bluetooth UART overrun): one line, same root=, named by cmdline= under [pi3].
    [ "$(wc -l < "$PIBOOT/cmdline-pi3.txt")" -eq 1 ] || die "$PIBOOT/cmdline-pi3.txt is not exactly one line"
    [ "$(tr ' ' '\n' < "$PIBOOT/cmdline-pi3.txt" | grep '^root=')" = "$PI_ROOT" ] || die "$PIBOOT/cmdline-pi3.txt has another root= than cmdline.txt"
    grep -qx 'cmdline=cmdline-pi3.txt' "$PIBOOT/config.txt" || die "$PIBOOT/config.txt does not say cmdline=cmdline-pi3.txt (under [pi3])"
    [ "$KVER" != "$KVER3" ] || die "--kernel-out and --kernel-out-rpi3 are the same release $KVER"
    DEPMOD=$(command -v depmod || command -v /sbin/depmod || true)
    [ -n "$DEPMOD" ] || die "depmod not installed on this host (package kmod); it is needed to write modules.dep into the image"
    if [ -n "$GPU" ]; then
        # gpu-rpi4.tar of rootfs/board/rpi4/build-gpu.sh: members in these directories only, one level deep.
        [ -f "$GPU" ] || die "no GPU payload $GPU (rootfs/board/rpi4/build-gpu.sh builds it; --no-gpu builds the card without N64)"
        GPU_LIST=$(tar -tf "$GPU") || die "--gpu $GPU is not a readable tar"
        ! grep -Eq '(^|/)\.\.?(/|$)' <<<"$GPU_LIST" || die "--gpu $GPU has a member with a . or .. component"
        GPU_DIRS='usr|usr/lib|usr/lib/dri|usr/share|usr/share/drirc\.d|usr/share/doc|usr/share/doc/arca-licenses|usr/share/doc/arca-licenses/gpu|home|home/root|home/root/data|home/root/data/retro|home/root/data/retro/cores|home/root/data/retro/systems'
        GPU_FILE_DIRS='usr/lib|usr/lib/dri|usr/share/drirc\.d|usr/share/doc/arca-licenses/gpu|home/root/data/retro/cores|home/root/data/retro/systems'
        GPU_ODD=$(grep -Evx "($GPU_DIRS)/|($GPU_FILE_DIRS)/[^/]+" <<<"$GPU_LIST")
        [ -z "$GPU_ODD" ] || die "--gpu $GPU has members outside the GPU payload's directories: $(head -n 3 <<<"$GPU_ODD" | tr '\n' ' ')"
        for f in usr/lib/dri/v3d_dri.so usr/lib/libEGL.so.1 usr/lib/libGLESv2.so.2 usr/lib/libdrm.so.2 \
                 usr/share/doc/arca-licenses/gpu/mesa-license.rst usr/share/doc/arca-licenses/gpu/libdrm-license.txt; do
            grep -qFx "$f" <<<"$GPU_LIST" || die "--gpu $GPU has no $f: not a rootfs/board/rpi4/build-gpu.sh payload"
        done
        grep -q '^home/root/data/retro/systems/[^/]*\.sys$' <<<"$GPU_LIST" || die "--gpu $GPU carries no system file"
    fi
fi
if [ "$BOARD" = rw20 ] && [ "$NO_MODULES" -eq 0 ]; then
    # build-image.sh leaves <out>/modules/lib/modules/<release>; accept that, lib/modules/<release>
    # under it, or the release directory itself. Checked ahead of the root check (no root needed).
    for c in "$MODTREE" "$MODTREE/$KVER" "$MODTREE/lib/modules/$KVER"; do
        if [ -d "$c/kernel" ]; then MODSRC="$c"; break; fi
    done
    [ -n "$MODSRC" ] || die "--modules-tree $MODTREE holds no $KVER module tree (no kernel/ directory in it, in $KVER/ or in lib/modules/$KVER/); pass <out>/modules from kernel/build-image.sh"
    for m in btusb.ko xpad.ko usb-storage.ko snd-usb-audio.ko; do
        [ -n "$(find "$MODSRC/kernel" -name "$m" -print -quit)" ] || die "--modules-tree $MODSRC has no $m: not a complete build-image.sh module tree"
    done
    DEPMOD=$(command -v depmod || command -v /sbin/depmod || true)
    [ -n "$DEPMOD" ] || die "depmod not installed on this host (package kmod); it is needed to write modules.dep into the image, or pass --no-modules"
fi
[ "$(id -u)" -eq 0 ] || die "run as root (wsl.exe -u root ...)"
OUTABS=$(realpath -m -- "$OUT")
case "$OUTABS" in
    /mnt/*) die "$OUTABS is on DrvFs (no symlinks, modes or device nodes); build on the native WSL fs and copy the finished image out" ;;
    /dev/*) die "$OUTABS is under /dev" ;;
esac
[ ! -e "$OUTABS" ] || [ -f "$OUTABS" ] || die "$OUTABS exists and is not a regular file"
[ -f "$ROOTTAR" ] || die "no rootfs tar $ROOTTAR"
if [ "$BOARD" = rw20 ]; then
    [ -f "$MODDIR/cy8ctmg120_ts.ko" ] || die "no $MODDIR/cy8ctmg120_ts.ko (build with kernel/build-modules.sh --out <dir>, or pass --modules)"
    [ -s "$MLO" ] || die "no MLO $MLO"
    [ -f "$UENV" ] || die "no uEnv.txt $UENV"
    # u-boot.img and the kernel are legacy uImages: magic 0x27051956 in the first four bytes.
    for f in "$UBOOT" "$KERNEL"; do
        [ -s "$f" ] || die "no $f"
        [ "$(head -c 4 "$f" | od -An -tx1 | tr -d ' \n')" = "27051956" ] || die "$f is not a uImage (bad magic)"
    done
fi
for t in sfdisk losetup mke2fs e2fsck fsck.vfat mkfs.vfat truncate; do
    command -v "$t" > /dev/null || die "$t not installed"
done
BUNDLE_TAG=""
# A complete image is the default. With no --bundle, the bundle is the one release.sh --stage-only
# leaves in build/release (its default --out): the only place this repository stages one, so nothing is
# built or guessed here. A directory that is not a staged bundle is refused rather than skipped, so a
# card is never silently built bare.
if [ "$NO_BUNDLE" -eq 0 ] && [ -z "$BUNDLE" ]; then
    BUNDLE="$SCRIPT_DIR/../build/release"
    [ -f "$BUNDLE/manifest.d/bundle.info" ] || die "no staged bundle in $BUNDLE: run ./release.sh --stage-only, pass --bundle <dir|tar>, or --no-bundle for the bare base image"
fi
if [ "$NO_BUNDLE" -eq 0 ]; then
    # Absolute, because commission-offline.sh runs from the repo root. Checked here,
    # before any image exists, rather than after p3 is filled.
    [ -e "$BUNDLE" ] || die "no bundle $BUNDLE"
    BUNDLE=$(realpath -- "$BUNDLE") || die "realpath $BUNDLE"
    command -v "${OBJDUMP:-arm-linux-gnueabihf-objdump}" > /dev/null \
        || die "${OBJDUMP:-arm-linux-gnueabihf-objdump} not installed; commission-offline.sh refuses unverified ARM binaries"
    if [ -d "$BUNDLE" ]; then
        INFO=$(cat "$BUNDLE/manifest.d/bundle.info" 2>/dev/null) || INFO=""
    else
        INFO=$(tar -xzOf "$BUNDLE" --wildcards '*manifest.d/bundle.info' 2>/dev/null) || INFO=""
    fi
    BUNDLE_TAG=$(printf '%s\n' "$INFO" | awk -F= '$1=="tag"{t=$2} $1=="commit"{c=$2} $1=="built"{b=$2}
        END{ if (t != "") printf "%s (commit %s, built %s)", t, c, b }')
    [ -n "$BUNDLE_TAG" ] || BUNDLE_TAG="untagged (no manifest.d/bundle.info)"
    # The image and its source file are published under one tag: the bundle's tag is the default.
    if [ -z "$SOURCE_TAG" ]; then
        SOURCE_TAG=$(printf '%s\n' "$INFO" | awk -F= '$1=="tag"{print $2}')
        case "$SOURCE_TAG" in untagged|*[!A-Za-z0-9._-]*) SOURCE_TAG="" ;; esac
    fi
fi

# shellcheck disable=SC1090,SC1091
. "$SCRIPT_DIR/../lib/product.sh" || die "cannot source product.sh"
# shellcheck disable=SC1090,SC1091
. "$SCRIPT_DIR/../lib/arca-state.sh" || die "cannot source arca-state.sh"
# Without a bundle, the board's group of the provision plan (if it has one) is installed here, with
# the offline executor commission-offline.sh uses; compiled now, before any image exists.
BOARD_PLAN=""
if [ "$NO_BUNDLE" -eq 1 ]; then
    # shellcheck disable=SC1090,SC1091
    . "$SCRIPT_DIR/../lib/arca-provision.sh" || die "cannot source arca-provision.sh"
    BOARD_PLAN=$(arca_provision_plan_board "$SCRIPT_DIR/../device-files/provision-rules.conf" "$BOARD") \
        || die "could not compile the $BOARD board group of the provision plan"
fi

# board_overlay_check <root> — every file of rootfs/board/<board>/overlay is on the card, byte for byte.
board_overlay_check() {
    local ov="$SCRIPT_DIR/board/$BOARD/overlay" f n=0
    [ "$BOARD" != rw20 ] || return 0
    while IFS= read -r f; do
        cmp -s "$ov/$f" "$1/$f" || { echo "FAIL: $f of the $BOARD board overlay is not on the card" >&2; return 1; }
        n=$((n + 1))
    done < <(cd "$ov" && find . -type f | sed 's|^\./||')
    [ "$n" -gt 0 ] || { echo "FAIL: the $BOARD board overlay $ov has no file" >&2; return 1; }
    echo "board overlay:   $n file(s) of rootfs/board/$BOARD/overlay on p3"
}

# The partition table is ARCA_LAYOUT (lib/arca-identify.sh, sourced above): <n>:<start>:<size>:<type>,
# 512-byte sectors, three primaries, identical on every card. Nothing is restated here. The image
# ends where the last partition (p3, the growable one) ends. Sectors 1..62 stay zero.
DISK_SECT=$(arca_layout_end)
case "$DISK_SECT" in ''|*[!0-9]*|0) die "arca_layout_end gave [$DISK_SECT]" ;; esac
# p2 and p3 start on 4 MiB (8192-sector) boundaries, for the card's erase blocks; p1 stays at 63,
# where the boot ROM expects it.
for e in $ARCA_LAYOUT; do
    IFS=: read -r n s _ _ <<< "$e"
    [ "$n" = 1 ] || [ $((s % 8192)) -eq 0 ] || die "ARCA_LAYOUT: p$n starts at $s, not on an 8192-sector boundary"
done

# ssh_scan <dir>... — the refusal over what lands on the card: the rootfs tar is listed below
# before any image exists, this runs on the mounted trees (the bundle can carry files the tar does
# not). Never crosses a mount.
ssh_scan() {
    local d hits
    for d in "$@"; do
        if ! hits=$(cd "$d" && find . -xdev ! -type d ! -type l | arca_state_ssh_keys_deny); then
            echo "FAIL: SSH key material on the card under $d:" >&2
            printf '%s\n' "$hits" | sed 's/^/  /' >&2
            return 1
        fi
    done
    return 0
}

# The image gate, before any image exists. Symlinks are left out: they carry no key bytes, and the
# image deliberately links etc/ssh/ssh_host_*_key into /home/root/data (on p3), where each unit makes its own.
tar -tf "$ROOTTAR" > /dev/null || die "$ROOTTAR does not list"
# A stale tar from before an overlay fix passes every check below and ships the old behaviour, so
# the layout check runs here too, not only after a Buildroot build.
bash "$SCRIPT_DIR/check-rootfs.sh" "$ROOTTAR" > /dev/null || die "$ROOTTAR fails rootfs/check-rootfs.sh (run it for the list)"
ROOT_LIST=$(tar -tvf "$ROOTTAR" | awk '$1 !~ /^l/ { $1 = $2 = $3 = $4 = $5 = ""; sub(/^ +/, ""); print }')
if ! KEYS_DENIED=$(printf '%s\n' "$ROOT_LIST" | arca_state_ssh_keys_deny); then
    echo "FAIL: $ROOTTAR carries SSH key material a card image may not hold:" >&2
    printf '%s\n' "$KEYS_DENIED" | sed 's/^/  /' >&2
    echo "No image was written. Rebuild the rootfs without it." >&2
    exit 1
fi

# table_of <image> — "<n>:<start>:<size>:<type>" per partition from sfdisk -d, plus " boot" on p1 if active.
table_of() {
    sfdisk -d "$1" | awk '
        $0 ~ /^[^ ]+[0-9] *:/ {
            n = $1; sub(/^.*[^0-9]/, "", n)
            match($0, /start= *[0-9]+/); s = substr($0, RSTART, RLENGTH); gsub(/[^0-9]/, "", s)
            match($0, /size= *[0-9]+/);  z = substr($0, RSTART, RLENGTH); gsub(/[^0-9]/, "", z)
            match($0, /type=[0-9a-f]+/); t = substr($0, RSTART + 5, RLENGTH - 5)
            printf "%s:%s:%s:%s%s\n", n, s, z, t, ($0 ~ /bootable/ ? " boot" : "")
        }' | tr '\n' ' ' | sed 's/ $//'
}

LOOP=""
MNT=$(mktemp -d /tmp/arca-card-mnt.XXXXXX) || die "mktemp"
cleanup() {
    local rc=$?
    set +e
    if mountpoint -q "$MNT/p"; then umount "$MNT/p"; fi
    for r in root log; do
        if mountpoint -q "$MNT/base/$r"; then umount "$MNT/base/$r"; fi
    done
    if [ -n "$LOOP" ]; then losetup -d "$LOOP"; fi
    rm -rf "$MNT"
    exit $rc
}
trap cleanup EXIT INT TERM

echo "== creating sparse $OUTABS ($DISK_SECT sectors)"
mkdir -p "$(dirname "$OUTABS")" || die "mkdir"
rm -f "$OUTABS"
truncate -s $((DISK_SECT * 512)) "$OUTABS" || die "truncate"

echo "== partition table"
arca_layout_sfdisk_script > "$MNT/table.sfdisk" || die "arca_layout_sfdisk_script"
sfdisk --no-reread --no-tell-kernel "$OUTABS" < "$MNT/table.sfdisk" > "$MNT/sfdisk.log" 2>&1 \
    || { cat "$MNT/sfdisk.log" >&2; die "sfdisk"; }

echo "== partition table of the image"
sfdisk -d "$OUTABS"
WANT_TABLE=""
for e in $ARCA_LAYOUT; do WANT_TABLE="$WANT_TABLE${WANT_TABLE:+ }${e}$([ "${e%%:*}" = 1 ] && echo ' boot')"; done
GOT_TABLE=$(table_of "$OUTABS")
[ "$GOT_TABLE" = "$WANT_TABLE" ] || die "partition table differs: want [$WANT_TABLE], got [$GOT_TABLE]"
arca_is_card_disk "$OUTABS" || die "arca_is_card_disk says the image does not carry the Arca layout"
echo "arca_is_card_disk: yes; all three partitions match ARCA_LAYOUT"
# Sectors 1..62 (between the MBR and p1) are zero on every unit.
[ "$(dd if="$OUTABS" bs=512 skip=1 count=62 status=none | tr -d '\000' | wc -c)" -eq 0 ] || die "sectors 1..62 are not zero"

LOOP=$(losetup -P --show -f "$OUTABS") || die "losetup"
echo "== loop device $LOOP"
for n in 1 2 3; do
    PD=$(arca_part_dev "$LOOP" "$n")
    for _ in 1 2 3 4 5 6 7 8 9 10; do [ -b "$PD" ] && break; sleep 0.5; done
    # A container has no udev: the kernel made the partition (sysfs has its numbers) but /dev has no node.
    if [ ! -b "$PD" ] && [ -r "/sys/class/block/${PD##*/}/dev" ]; then
        IFS=: read -r maj min < "/sys/class/block/${PD##*/}/dev" && mknod "$PD" b "$maj" "$min"
    fi
    [ -b "$PD" ] || die "$PD did not appear"
done

echo "== mkfs"
# ext4 features are limited to what kernel 7.3.4 mounts and what an older
# e2fsck understands: no metadata_csum, no 64bit. Labels are informational;
# nothing identifies a partition by label or UUID.
# -b 4096 is explicit: mke2fs picks 1 KiB blocks for a filesystem under 512 MiB, and a 4 KiB block
# size is what p3 keeps when it is grown to a bigger card.
mkext() { mke2fs -F -q -t "$1" -b 4096 -O "$2" -L "$3" -m 1 "$4" || die "mke2fs $4"; }
mkext ext4 ^metadata_csum,^64bit arca-log "$(arca_part_dev "$LOOP" 2)"
mkext ext4 ^metadata_csum,^64bit arca-root "$(arca_part_dev "$LOOP" 3)"

echo "== p1: FAT32, our boot files only"
P1DEV=$(arca_part_dev "$LOOP" 1)
# A fixed volume id keeps two builds of the same inputs identical on this partition.
mkfs.vfat -F 32 -n ARCABOOT -i 41524331 "$P1DEV" > /dev/null || die "mkfs.vfat $P1DEV"
mkdir "$MNT/p" || die "mkdir mnt"
mount -t vfat "$P1DEV" "$MNT/p" || die "mount p1"
if [ "$BOARD" = rw20 ]; then
    # MLO first: the boot ROM reads it from the root directory of the first FAT partition.
    P1_WANT="MLO u-boot.img uImage-system uImage-fallback uEnv.txt"
    cp "$MLO" "$MNT/p/MLO" || die "copy MLO"
    cp "$UBOOT" "$MNT/p/u-boot.img" || die "copy u-boot.img"
    cp "$KERNEL" "$MNT/p/uImage-system" || die "copy uImage-system"
    cp "$KERNEL" "$MNT/p/uImage-fallback" || die "copy uImage-fallback"
    cp "$UENV" "$MNT/p/uEnv.txt" || die "copy uEnv.txt"
else
    P1_WANT=""
    for e in $FW_P1; do
        cp "$FIRMWARE/${e#*=}" "$MNT/p/${e%%=*}" || die "copy ${e%%=*}"
        [ "$(sha256sum "$MNT/p/${e%%=*}" | cut -d' ' -f1)" = "${e#*=}" ] || die "p1/${e%%=*} does not hash to its pin"
        P1_WANT="$P1_WANT ${e%%=*}"
    done
    cp "$PIBOOT/config.txt" "$MNT/p/config.txt" || die "copy config.txt"
    cp "$PIBOOT/cmdline.txt" "$MNT/p/cmdline.txt" || die "copy cmdline.txt"
    cp "$PIBOOT/cmdline-pi3.txt" "$MNT/p/cmdline-pi3.txt" || die "copy cmdline-pi3.txt"
    # Each model's own kernel under the firmware's default name for it (config.txt also names them).
    cp "$KOUT/zImage" "$MNT/p/kernel7l.img" || die "copy kernel7l.img"
    cp "$KOUT3/zImage" "$MNT/p/kernel7.img" || die "copy kernel7.img"
    P1_WANT="$P1_WANT config.txt cmdline.txt cmdline-pi3.txt kernel7.img kernel7l.img"
    for d in $PI_DTBS; do
        cp "$KOUT/dtbs/$d" "$MNT/p/$d" || die "copy $d"
        P1_WANT="$P1_WANT $d"
    done
    for d in $PI_DTBS3; do
        cp "$KOUT3/dtbs/$d" "$MNT/p/$d" || die "copy $d"
        P1_WANT="$P1_WANT $d"
    done
    cp -r "$KOUT/overlays" "$MNT/p/overlays" || die "copy overlays"
    diff -r "$KOUT/overlays" "$MNT/p/overlays" > /dev/null || die "p1/overlays differs from $KOUT/overlays"
    P1_WANT="${P1_WANT# } overlays"
fi
sync
echo "p1 final listing:"
ls -la "$MNT/p"
P1_HAVE=$(find "$MNT/p" -mindepth 1 -maxdepth 1 -printf '%f\n' | LC_ALL=C sort | tr '\n' ' ' | sed 's/ $//')
P1_EXPECT=$(echo "$P1_WANT" | tr ' ' '\n' | LC_ALL=C sort | tr '\n' ' ' | sed 's/ $//')
[ "$P1_HAVE" = "$P1_EXPECT" ] || die "p1 holds [$P1_HAVE], expected [$P1_EXPECT]"
umount "$MNT/p" || die "umount p1"

# licence_docs_install <p3 root> <repo dir> <legal-info dir or ""> <source tag or ""> <release url or "">
# Writes <p3 root>/usr/share/doc/arca-licenses/: LICENSE.md, SOURCE-OFFER.txt and, with a legal-info
# tree, manifest.csv and licenses/. The source file named is the one rootfs/make-source-offer.sh
# writes: <product stem>-source-<tag>.tar, with a .sha256 beside it. Without a tag the offer says the
# image was made for local use and must not be redistributed.
licence_docs_install() {
    local root="$1" repo="$2" legal="$3" tag="$4" url="$5" d asset
    d="$root/usr/share/doc/arca-licenses"
    asset="${PRODUCT_STEM}-source-${tag}.tar"
    # A Pi card's offer is the one make-source-offer.sh --board rpi names, with -rpi on its stem.
    [ "${BOARD:-rw20}" = rw20 ] || asset="${PRODUCT_STEM}-source-${tag}-rpi.tar"
    mkdir -p "$d" || return 1
    [ -f "$repo/LICENSE.md" ] || { echo "no $repo/LICENSE.md" >&2; return 1; }
    install -m 0644 "$repo/LICENSE.md" "$d/LICENSE.md" || return 1
    if [ -n "$legal" ]; then
        if [ ! -f "$legal/manifest.csv" ] || [ ! -d "$legal/licenses" ]; then
            echo "$legal is not a legal-info tree" >&2; return 1
        fi
        install -m 0644 "$legal/manifest.csv" "$d/manifest.csv" || return 1
        cp -r --no-preserve=mode,ownership "$legal/licenses" "$d/licenses" || return 1
        chmod -R u=rwX,go=rX "$d/licenses" || return 1
    fi
    {
        echo "${PRODUCT_NAME}: written offer for source code"
        echo "============================================="
        echo
        if [ -n "$tag" ]; then
            echo "The programs on this card include free software under the GNU General Public License"
            echo "and the GNU Lesser General Public License (the Linux kernel, U-Boot, BusyBox, bash,"
            echo "glibc and others). The complete corresponding source of all of them is the file"
            echo
            echo "    $asset"
            echo
            echo "with its checksum file $asset.sha256, attached to the release tagged"
            echo "$tag of the project this image was downloaded from."
            [ -z "$url" ] || echo "Release page: $url"
            echo
            echo "This is a written offer under section 3(a) of the GNU General Public License, version 2,"
            echo "honoured for the lifetime of that release. The file holds the upstream sources at the"
            echo "versions built, this project's patches and build scripts, and a README-SOURCE.txt that"
            echo "says where the source of each program on the card is."
        else
            echo "This image was made without a release tag, so no source file is named. It was built"
            echo "for local use and must not be passed on without the source of the programs on it."
        fi
        echo
        echo "Beside this file:"
        echo "  LICENSE.md     the project's per-file licence record"
        [ -z "${GPU:-}" ] || echo "  gpu/           the licence texts of the GPU payload (Mesa, libdrm) and the N64 core"
        if [ -n "$legal" ]; then
            echo "  manifest.csv   every package the root filesystem was built from, with its licence"
            echo "  licenses/      the licence texts of those packages"
        else
            echo "(this image carries no package licence texts: it was made without --legal-info.)"
        fi
    } > "$d/SOURCE-OFFER.txt" || return 1
}

p3_fail() { umount "$MNT/p"; rm -f "$OUTABS"; die "$*; the image is deleted"; }
# gpu_install <payload tar> <root> <staging dir>: put the GPU payload onto a rootfs tree. The payload is judged
# first: files, directories and links only, no link out of its own directory, no set-id or sticky mode, and the
# core of every system it carries. Then it is copied file by file, never over an entry of the rootfs, and the
# directories the rootfs already has keep their metadata. Prints the number of files; non-zero with a reason.
gpu_install() {
    local tar="$1" root="$2" g="$3" odd s c rel t n=0
    if ! mkdir "$g" || ! tar -xf "$tar" -C "$g" --no-same-owner; then
        echo "could not extract $tar" >&2; return 1
    fi
    odd=$(cd "$g" && find . -mindepth 1 \( ! -type f ! -type d ! -type l \) -o -perm /7000 -o \( -type l -lname '*/*' \))
    if [ -n "$odd" ]; then
        echo "special files, set-id or sticky modes, or links out of their directory: $(printf '%s' "$odd" | head -n 3 | tr '\n' ' ')" >&2; return 1
    fi
    for s in "$g"/home/root/data/retro/systems/*.sys; do
        c=$(sed -n 's/^core=//p' "$s")
        if [ ! -f "$g/home/root/data/retro/cores/$c" ]; then
            echo "$(basename "$s") names core $c, which the payload does not carry" >&2; return 1
        fi
    done
    while IFS= read -r rel; do
        t="$root/$rel"
        if [ -d "$g/$rel" ] && [ ! -L "$g/$rel" ]; then
            if [ -L "$t" ] || { [ -e "$t" ] && [ ! -d "$t" ]; }; then
                echo "the rootfs has /$rel, and it is not a directory" >&2; return 1
            fi
            if [ ! -d "$t" ]; then
                mkdir -m 0755 "$t" || return 1
            fi
            continue
        fi
        if [ -e "$t" ] || [ -L "$t" ]; then
            echo "the rootfs already has /$rel; the GPU payload may not replace a file of it" >&2; return 1
        fi
        cp -a "$g/$rel" "$t" || return 1
        n=$((n + 1))
    done < <(cd "$g" && find . -mindepth 1 -printf '%P\n' | sort)
    rm -rf "$g"
    echo "$n"
}
fill() {   # fill <partnum> <rootfs tar>
    local n="$1"
    mount "$(arca_part_dev "$LOOP" "$n")" "$MNT/p" || die "mount p$n"
    # The rootfs keeps its owners (dbus, avahi and the like are real users there).
    tar --numeric-owner -xpf "$2" -C "$MNT/p" || die "extract $2 into p$n"
    if [ "$n" = 3 ]; then
        # p2 (log) mounts on home/root/log, so that stays an empty mount point; home/root/data is a plain
        # directory on this filesystem and must exist in the tree.
        mkdir -p "$MNT/p/home/root/data" "$MNT/p/home/root/log"
        [ ! -d "$MNT/p/home/root/.ssh" ] || chmod 700 "$MNT/p/home/root/.ssh"
        # The image keeps the build-time placeholder host name: the first boot replaces it.
        EXTRA="$MNT/p/lib/modules/$KVER/extra"
        if [ "$NO_MODULES" -eq 0 ]; then
            mkdir -p "$MNT/p/lib/modules/$KVER" || die "mkdir lib/modules/$KVER"
            # build/ and source/ are symlinks to the kernel build host's tree: never on a card.
            (cd "$MODSRC" && tar --owner=0 --group=0 --exclude=./build --exclude=./source -cf - .) \
                | tar -xpf - -C "$MNT/p/lib/modules/$KVER" --no-same-owner || die "install the module tree $MODSRC"
        fi
        NKO=0
        if [ "$BOARD" = rw20 ]; then
            mkdir -p "$EXTRA" || die "mkdir $EXTRA"
            for ko in "$MODDIR"/*.ko; do
                [ -f "$ko" ] || continue
                install -m 0644 -o 0 -g 0 "$ko" "$EXTRA/" || die "install $ko"
                NKO=$((NKO + 1))
            done
            [ -f "$EXTRA/cy8ctmg120_ts.ko" ] || die "cy8ctmg120_ts.ko did not land in p3"
            [ -f "$EXTRA/hid-xpadneo.ko" ] || die "hid-xpadneo.ko did not land in p3 (kernel/build-modules.sh builds it into --modules)"
        else
            # Pi: the third-party modules kernel/rpi4/build-image.sh built against the tree, same extra/ directory.
            mkdir -p "$EXTRA" || die "mkdir $EXTRA"
            for ko in "$KOUT"/modules-extra/*.ko; do
                [ -f "$ko" ] || continue
                install -m 0644 -o 0 -g 0 "$ko" "$EXTRA/" || die "install $ko"
                NKO=$((NKO + 1))
            done
            [ -f "$EXTRA/hid-xpadneo.ko" ] || die "hid-xpadneo.ko did not land in p3 (rebuild --kernel-out with kernel/rpi4/build-image.sh)"
        fi
        if [ "$BOARD" != rw20 ]; then
            # The Pi 3's -v7 tree beside the Pi 4 family's -v7l one: each model loads only its own release.
            mkdir -p "$MNT/p/lib/modules/$KVER3/extra" || die "mkdir lib/modules/$KVER3"
            (cd "$MODSRC3" && tar --owner=0 --group=0 --exclude=./build --exclude=./source -cf - .) \
                | tar -xpf - -C "$MNT/p/lib/modules/$KVER3" --no-same-owner || die "install the module tree $MODSRC3"
            for ko in "$KOUT3"/modules-extra/*.ko; do
                [ -f "$ko" ] || continue
                install -m 0644 -o 0 -g 0 "$ko" "$MNT/p/lib/modules/$KVER3/extra/" || die "install $ko"
            done
            [ -f "$MNT/p/lib/modules/$KVER3/extra/hid-xpadneo.ko" ] || die "hid-xpadneo.ko did not land in p3 for $KVER3 (rebuild --kernel-out-rpi3 with kernel/rpi4/build-image.sh --board rpi3)"
        fi
        if [ "$NO_MODULES" -eq 0 ]; then
            # After the extra/ copy, so modules.dep names the touch driver too.
            "$DEPMOD" -b "$MNT/p" "$KVER" || die "depmod -b $MNT/p $KVER failed"
            [ -s "$MNT/p/lib/modules/$KVER/modules.dep" ] || die "no modules.dep on p3 after depmod"
            grep -q '^kernel/.*btusb\.ko' "$MNT/p/lib/modules/$KVER/modules.dep" || die "modules.dep on p3 does not list btusb.ko"
        fi
        if [ "$BOARD" != rw20 ]; then
            "$DEPMOD" -b "$MNT/p" "$KVER3" || die "depmod -b $MNT/p $KVER3 failed"
            [ -s "$MNT/p/lib/modules/$KVER3/modules.dep" ] || die "no modules.dep on p3 for $KVER3 after depmod"
            grep -q '^kernel/.*btusb\.ko' "$MNT/p/lib/modules/$KVER3/modules.dep" || die "modules.dep for $KVER3 does not list btusb.ko"
        fi
        if ! licence_docs_install "$MNT/p" "$SCRIPT_DIR/.." "$LEGAL" "$SOURCE_TAG" "$SOURCE_URL"; then
            umount "$MNT/p"; rm -f "$OUTABS"
            die "could not install the licence documents; the image is deleted"
        fi
        # After the licence documents, which make the directory the firmware licence files go in.
        NFW=0
        for e in ${FW_P3:-}; do   # set only on a Pi card
            t="$MNT/p${e%%=*}"
            if [ -e "$t" ] || [ -L "$t" ]; then
                umount "$MNT/p"; rm -f "$OUTABS"
                die "the rootfs tar already has ${e%%=*}; firmware.list may not replace a file of it (the image is deleted)"
            fi
            install -D -m 0644 -o 0 -g 0 "$FIRMWARE/${e#*=}" "$t" || die "install ${e%%=*}"
            NFW=$((NFW + 1))
        done
        # The GPU payload (the Pi card), after the firmware files.
        NGPU=0
        if [ -n "$GPU" ]; then
            NGPU=$(gpu_install "$GPU" "$MNT/p" "$MNT/gpu") || p3_fail "the GPU payload $GPU did not install (above)"
        fi
        if [ "$BOARD" = rw20 ]; then
            echo "p3 holds $(find "$MNT/p" -xdev | wc -l) entries; $NKO kernel modules in /lib/modules/$KVER/extra"
        else
            echo "p3 holds $(find "$MNT/p" -xdev | wc -l) entries; the $KVER and $KVER3 module trees; $NFW firmware files; $NGPU GPU payload files"
        fi
        if ! ssh_scan "$MNT/p"; then
            umount "$MNT/p"; rm -f "$OUTABS"
            die "SSH key material on the image; the image is deleted"
        fi
    fi
    sync
    umount "$MNT/p" || die "umount p$n"
}
echo "== filling p3 (p2, the log partition, stays empty)"
fill 3 "$ROOTTAR"

if [ "$NO_BUNDLE" -eq 0 ]; then
    echo "== installing bundle $BUNDLE_TAG"
    # The layout arca_check_card_mounts and arca_offline_path expect: p3 as root, p2 as log,
    # mounted, so a bundle path under /home/root/log lands on p2 and not in p3's empty mount point;
    # a path under /home/root/data is under root. p1 is not mounted.
    for rp in root:3 log:2; do
        mkdir -p "$MNT/base/${rp%%:*}" || die "mkdir base"
        mount "$(arca_part_dev "$LOOP" "${rp#*:}")" "$MNT/base/${rp%%:*}" || die "mount p${rp#*:} as ${rp%%:*}"
    done
    if ! bash "$SCRIPT_DIR/commission-offline.sh" --bundle "$BUNDLE" --board "$BOARD" \
            --base "$MNT/base" < /dev/null; then
        rm -f "$OUTABS"
        die "commission-offline.sh failed (above); the image is deleted, write nothing"
    fi
    sync
    if ! ssh_scan "$MNT/base/root" "$MNT/base/log"; then
        rm -f "$OUTABS"
        die "the bundle put SSH key material on the image; the image is deleted"
    fi
    # The tarball check let the links to provision-installed scripts dangle; on the finished tree none may.
    bash "$SCRIPT_DIR/check-rootfs.sh" --tree "$MNT/base/root" || { rm -f "$OUTABS"; die "an rc link on the finished image does not resolve (above); the image is deleted"; }
    board_overlay_check "$MNT/base/root" || { rm -f "$OUTABS"; die "the image is deleted"; }
    for r in root log; do umount "$MNT/base/$r" || die "umount base/$r"; done
elif [ -n "$BOARD_PLAN" ]; then
    echo "== installing the $BOARD board group of the provision plan"
    for rp in root:3 log:2; do
        mkdir -p "$MNT/base/${rp%%:*}" || die "mkdir base"
        mount "$(arca_part_dev "$LOOP" "${rp#*:}")" "$MNT/base/${rp%%:*}" || die "mount p${rp#*:} as ${rp%%:*}"
    done
    printf '%s\n' "$BOARD_PLAN" > "$MNT/board.plan" || die "write the board plan"
    if ! arca_provision_apply_offline "$MNT/base" "$MNT/board.plan" "$SCRIPT_DIR/.."; then
        rm -f "$OUTABS"
        die "the $BOARD board group did not install (above); the image is deleted"
    fi
    sync
    board_overlay_check "$MNT/base/root" || { rm -f "$OUTABS"; die "the image is deleted"; }
    for r in root log; do umount "$MNT/base/$r" || die "umount base/$r"; done
fi

echo "== fsck"
FSCK_BAD=0
for n in 2 3; do
    if e2fsck -fn "$(arca_part_dev "$LOOP" "$n")" > "$MNT/fsck.$n" 2>&1; then
        echo "p$n: clean ($(tail -n 1 "$MNT/fsck.$n"))"
    else
        echo "p$n: e2fsck reported problems"; cat "$MNT/fsck.$n"; FSCK_BAD=1
    fi
done
if fsck.vfat -n "$P1DEV" > "$MNT/fsck.1" 2>&1; then
    echo "p1: clean ($(tail -n 1 "$MNT/fsck.1"))"
else
    echo "p1: fsck.vfat reported problems"; cat "$MNT/fsck.1"; FSCK_BAD=1
fi

losetup -d "$LOOP" && LOOP=""
sync

echo "== table check after the fill"
[ "$(table_of "$OUTABS")" = "$WANT_TABLE" ] || die "partition table changed while filling"

echo
echo "==================== SUMMARY ===================="
echo "image:           $OUTABS"
echo "board:           $BOARD"
echo "size:           $(stat -c %s "$OUTABS") bytes apparent ($DISK_SECT sectors), $(du -h "$OUTABS" | awk '{print $1}') allocated"
echo "rootfs tar:      $ROOTTAR ($(stat -c %y "$ROOTTAR"))"
echo "p1:              $P1_WANT"
echo "fsck:            $([ "$FSCK_BAD" -eq 0 ] && echo 'p1, p2, p3 clean' || echo 'PROBLEMS, see above')"
echo "bundle:          ${BUNDLE_TAG:-none (--no-bundle: run provision.sh and deploy-all.sh after the first boot)}"
if [ "$BOARD" = rpi4 ]; then
    echo "GPU:             $([ -n "$GPU" ] && echo "$GPU ($NGPU files: Mesa V3D, libdrm, the GPU cores; a Pi 3 hides it at runtime)" || echo 'none (--no-gpu: no N64)')"
fi
echo "licences:        /usr/share/doc/arca-licenses: LICENSE.md, SOURCE-OFFER.txt$([ -n "$LEGAL" ] && echo ", manifest.csv, licenses/")"
if [ -z "$LEGAL" ]; then
    echo "WARNING:         no --legal-info: the package licence texts are NOT on this image. Do not publish it."
fi
if [ -n "$SOURCE_TAG" ]; then
    offer="${PRODUCT_STEM}-source-${SOURCE_TAG}.tar"
    [ "$BOARD" = rw20 ] || offer="${PRODUCT_STEM}-source-${SOURCE_TAG}-rpi.tar"
    echo "source offer:    names $offer: publish that file under release $SOURCE_TAG with this image"
else
    echo "WARNING:         no source tag (--source-tag, or a tagged --bundle): the offer names no source file. Do not publish it."
fi
echo
echo "Next, on Windows: copy the image out of WSL, e.g."
printf '  copy \\\\wsl$\\<distro>%s <dest>\\card.img\n' "$OUTABS"
echo "(outside the repo), write it with Rufus, balenaEtcher or Win32 Disk Imager to a"
echo "card of 2 GB or more, then put it in the unit. The image holds no key and root has no"
echo "password: SSH is opened from the unit's Control Panel, SSH page (README.md, 'Reaching the unit over SSH')."
[ "$FSCK_BAD" -eq 0 ]
