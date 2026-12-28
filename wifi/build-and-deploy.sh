#!/bin/bash
# build-and-deploy.sh — Wi-Fi client for Arca: wpa_supplicant and the boot start.
#
# Usage:
#   ./build-and-deploy.sh                    # stage the artifacts only
#   ./build-and-deploy.sh <ip>               # stage + deploy + start it now (no reboot)
#   ./build-and-deploy.sh --bundle <dir>     # stage into an offline bundle
#
# Nothing is compiled here. wpa_supplicant, libnl and the archive tools (bsdtar and its libraries) come from the root filesystem's own
# Buildroot target tree (WSL ~/br-rw/target, built by rootfs/build-rootfs.sh from
# rootfs/configs/arca_defconfig), so the glibc and OpenSSL ABI is identical to the unit's.
# Override the tree with BR_TARGET=<dir>. Run in WSL.
#
# ── What goes where ─────────────────────────────────────────────────────────
#   built artifacts (this script, and the bundle):
#     /usr/sbin/wpa_supplicant, /usr/lib/libnl-3.so.200, /usr/lib/libnl-genl-3.so.200, and for an updated unit
#     /usr/bin/bsdtar, /usr/lib/libarchive.so.13, /usr/lib/liblzma.so.5, /usr/lib/libbz2.so.1.0 (the card image has them; the
#     update asset takes its files from this bundle. Not xz or bzip2: on an older unit /usr/bin/xz is a BusyBox symlink, never overwritten)
#   verbatim device files (device-files/provision-rules.conf, group `wifi`):
#     /etc/init.d/wifi, its S92 rc5.d link, /usr/lib/arca/wifi-dhcp.script and the backup
#     item /opt/arca/backup.d/wifi.item
#
# The device files are installed by this script AND by provision.sh / commission-offline.sh,
# from the same records, the way bluetooth/ handles its group. Wi-Fi is off until the
# Control Panel's switch writes wifi=on; this script never writes a network or a config.
# The country helper /opt/games/wifi_country ships with native_apps, not here.

# shellcheck source-path=SCRIPTDIR
set -e
_START_SECONDS=$(date +%s)

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
STAGING="$SCRIPT_DIR/staging"
BR_TARGET="${BR_TARGET:-$HOME/br-rw/target}"

# shellcheck source=../lib/arca-ssh.sh
. "$REPO_ROOT/lib/arca-ssh.sh"
# shellcheck source=../lib/product.sh
. "$REPO_ROOT/lib/product.sh"
# shellcheck source=../lib/arca-bundle.sh
. "$REPO_ROOT/lib/arca-bundle.sh"

RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'; BLUE='\033[0;34m'; NC='\033[0m'
ok()   { echo -e "[$(date '+%H:%M:%S')] ${GREEN}  ✓ $*${NC}"; }
info() { echo -e "[$(date '+%H:%M:%S')] ${YELLOW}  → $*${NC}"; }
warn() { echo -e "[$(date '+%H:%M:%S')] ${BLUE}  ! $*${NC}"; }
err()  { echo -e "[$(date '+%H:%M:%S')] ${RED}  ✗ $*${NC}" >&2; exit 1; }
ts()   { echo "[$(date '+%H:%M:%S')] $*"; }

usage() {
    echo "Usage: $0 [<ip>]"
    echo "       $0 --bundle <dir>"
    echo ""
    echo "  <ip>             Device IPv4 address; omit to stage without deploying."
    echo "                   Deploying restarts /etc/init.d/wifi; no reboot."
    echo "  --bundle <dir>   Stage the artifacts under <dir>/root/ with a declared-mode"
    echo "                   manifest. No device needed."
    echo ""
    echo "  The artifacts are copied from the rootfs Buildroot target tree"
    echo "  (\$BR_TARGET, default ~/br-rw/target). The init script, its rc5.d link and the DHCP"
    echo "  wrapper are device-files/provision-rules.conf's \`wifi\` group:"
    echo "  this script runs that plan, and ./provision.sh <ip> and commission-offline.sh"
    echo "  install it too, from the same records."
    exit 1
}

# ── arguments ───────────────────────────────────────────────────────────────
BUNDLE_DIR=""
DEVICE_IP=""
if [[ "${1:-}" == "--bundle" ]]; then
    BUNDLE_DIR="${2:-}"
    [[ -n "$BUNDLE_DIR" ]] || { echo "--bundle requires a directory"; echo ""; usage; }
    [[ -z "${3:-}" ]] || { echo "Unexpected argument after --bundle <dir>: $3"; exit 1; }
else
    while [[ $# -gt 0 ]]; do
        case "$1" in
            --help|-h) usage ;;
            -*)        echo "Unknown option: $1"; echo ""; usage ;;
            *)
                [[ -z "$DEVICE_IP" ]] || { echo "Unexpected argument: $1"; echo ""; usage; }
                DEVICE_IP="$1"; shift ;;
        esac
    done
    IPV4_RE='^(25[0-5]|2[0-4][0-9]|1[0-9][0-9]|[1-9]?[0-9])(\.(25[0-5]|2[0-4][0-9]|1[0-9][0-9]|[1-9]?[0-9])){3}$'
    if [[ -n "$DEVICE_IP" && ! "$DEVICE_IP" =~ $IPV4_RE ]]; then
        echo "Not an IPv4 address: $DEVICE_IP"; echo ""; usage
    fi
fi
DEVICE="root@$DEVICE_IP"

echo ""
echo "════════════════════════════════════════"
echo " $PRODUCT_NAME Wi-Fi"
echo "════════════════════════════════════════"
ts "Started — $(date '+%Y-%m-%d %H:%M:%S')"
[[ -n "$BUNDLE_DIR" ]] && info "Staging a bundle: $BUNDLE_DIR"
[[ -n "$DEVICE_IP" ]] && info "Target: $DEVICE"
echo ""

# ── 0. SSH, before any staging ──────────────────────────────────────────────
ts "[0/4] Prerequisites"
if [[ -n "$DEVICE_IP" ]]; then
    arca_ssh_gate "$DEVICE" || err "Cannot continue without SSH to $DEVICE"
    ok "SSH to $DEVICE"
    arca_bundle_clear_stamp "$DEVICE" \
        || warn "could not clear /opt/arca/bundle.info — it may still name an older release"
fi
echo ""

# ── 1. stage the artifacts from the rootfs target tree ──────────────────────
# Libraries are copied under their SONAME (the name the loader asks for), dereferenced
# from the symlink, so the device gets one regular file, not a dangling link.
ts "[1/4] Artifacts from $BR_TARGET"
[[ -d "$BR_TARGET" ]] || err "no Buildroot target tree at $BR_TARGET (run in WSL after rootfs/build-rootfs.sh; or set BR_TARGET)"
rm -rf "$STAGING"; mkdir -p "$STAGING"
for pair in "wpa_supplicant|usr/sbin/wpa_supplicant" \
            "libnl-3.so.200|usr/lib/libnl-3.so.200" \
            "libnl-genl-3.so.200|usr/lib/libnl-genl-3.so.200" \
            "bsdtar|usr/bin/bsdtar" \
            "libarchive.so.13|usr/lib/libarchive.so.13" \
            "liblzma.so.5|usr/lib/liblzma.so.5" \
            "libbz2.so.1.0|usr/lib/libbz2.so.1.0"; do
    n="${pair%%|*}"; src="$BR_TARGET/${pair#*|}"
    [[ -e "$src" ]] || err "missing $src — is BR2_PACKAGE_WPA_SUPPLICANT=y in the defconfig and the rootfs rebuilt?"
    cp -L "$src" "$STAGING/$n" || err "could not stage $n"
done
ok "staging/ ($(du -ch "$STAGING"/* | tail -1 | cut -f1))"
echo ""

# ── the artifacts, declared ONCE ────────────────────────────────────────────
# "<mode>|<local path>|<device path>". The bundle and the scp deploy both read this.
# Modes are DECLARED, never read off disk: /mnt/c reports every file 0777.
WIFI_ARTIFACTS=(
    "0755|$STAGING/wpa_supplicant|/usr/sbin/wpa_supplicant"
    "0755|$STAGING/libnl-3.so.200|/usr/lib/libnl-3.so.200"
    "0755|$STAGING/libnl-genl-3.so.200|/usr/lib/libnl-genl-3.so.200"
    "0755|$STAGING/bsdtar|/usr/bin/bsdtar"
    "0755|$STAGING/libarchive.so.13|/usr/lib/libarchive.so.13"
    "0755|$STAGING/liblzma.so.5|/usr/lib/liblzma.so.5"
    "0755|$STAGING/libbz2.so.1.0|/usr/lib/libbz2.so.1.0"
)
# The gate reads the UNSTRIPPED originals, not the shipped copies: arca_defconfig sets
# BR2_STRIP_strip, so target/ is stripped and the gate cannot judge it (exit 2). Buildroot
# strips only target/; the sysroot libraries and the package build output keep symbols.
BR_TOP="$(dirname "$BR_TARGET")"
ARM_TARGETS=("$BR_TOP/staging/usr/lib/libnl-3.so.200" "$BR_TOP/staging/usr/lib/libnl-genl-3.so.200")
for n in libarchive.so.13 liblzma.so.5 libbz2.so.1.0; do ARM_TARGETS+=("$BR_TOP/staging/usr/lib/$n"); done
BSDTAR_CANDS=("$BR_TOP"/build/libarchive-*/bsdtar)   # the unstripped one, in the package build directory
[[ -f "${BSDTAR_CANDS[0]}" ]] || err "no unstripped bsdtar under $BR_TOP/build — rebuild the rootfs"
ARM_TARGETS+=("${BSDTAR_CANDS[0]}")
WPA_CANDS=("$BR_TOP"/build/wpa_supplicant-*/wpa_supplicant/wpa_supplicant)   # unmatched: stays literal
WPA_UNSTRIPPED="${WPA_CANDS[0]}"
[[ -f "$WPA_UNSTRIPPED" ]] || err "no unstripped wpa_supplicant under $BR_TOP/build — rebuild the rootfs"
ARM_TARGETS+=("$WPA_UNSTRIPPED")

# ── 2. the ARM-safety gate ──────────────────────────────────────────────────
# No hardware divide on Cortex-A8. Exit 2 ("could not judge": stripped) is a refusal.
ts "[2/4] ARM-safety gate (no sdiv/udiv)"
arm_rc=0
bash "$REPO_ROOT/native_apps/check-arm-safe.sh" "${ARM_TARGETS[@]}" || arm_rc=$?
case "$arm_rc" in
    0) ok "hard zero across ${#ARM_TARGETS[@]} artifact(s)" ;;
    2) err "the gate could not judge an artifact (stripped?) — refusing to deploy or bundle" ;;
    *) err "an artifact would SIGILL on this device — refusing to deploy or bundle" ;;
esac
echo ""

# ── 3. --bundle: stage and stop ─────────────────────────────────────────────
if [[ -n "$BUNDLE_DIR" ]]; then
    ts "[3/4] Staging → $BUNDLE_DIR"
    arca_bundle_init "$BUNDLE_DIR" wifi || err "could not prepare $BUNDLE_DIR"
    for a in "${WIFI_ARTIFACTS[@]}"; do
        mode="${a%%|*}"; rest="${a#*|}"; src="${rest%%|*}"; dev="${rest#*|}"
        arca_bundle_add "$BUNDLE_DIR" wifi "$mode" "$src" "$dev" || err "staging failed: $dev"
    done
    warn "The init script and DHCP wrapper are provision-rules.conf's, not the bundle's"
    ok "Staged $(arca_bundle_finish "$BUNDLE_DIR" wifi) file(s)"
    echo ""
    exit 0
fi

if [[ -z "$DEVICE_IP" ]]; then
    echo "No IP supplied — staged only. To deploy:"
    echo "  ./build-and-deploy.sh <ip>"
    exit 0
fi

# ── 3. the `wifi` group of the provision plan ───────────────────────────────
# The same records and the same generated executor provision.sh uses.
ts "[3/4] Init script, boot link, DHCP wrapper (provision-rules.conf, group wifi)"
# shellcheck source=../lib/arca-identify.sh
. "$REPO_ROOT/lib/arca-identify.sh"
# shellcheck source=../lib/arca-provision.sh
. "$REPO_ROOT/lib/arca-provision.sh"

PROV_RULES="$REPO_ROOT/device-files/provision-rules.conf"
if ! PCHECK="$(arca_provision_validate "$PROV_RULES" "$REPO_ROOT")"; then
    echo "$PCHECK"; err "provision-rules.conf does not validate"
fi

WIFI_PLAN=$(mktemp)
trap 'rm -f "$WIFI_PLAN"' EXIT INT TERM
arca_provision_plan_component "$PROV_RULES" wifi > "$WIFI_PLAN" \
    || err "could not compile the wifi provision plan"
info "$(arca_provision_plan_summary "$WIFI_PLAN")"
arca_provision_push_installs "$WIFI_PLAN" "$REPO_ROOT" "$DEVICE" \
    || err "could not copy the wifi provision sources to the device"
ssh "$DEVICE" "cat > /tmp/arca-wifi-plan" < "$WIFI_PLAN"
arca_provision_online_script | ssh "$DEVICE" "cat > /tmp/arca-wifi-provision.sh"
ssh "$DEVICE" "sh /tmp/arca-wifi-provision.sh /tmp/arca-wifi-plan; rc=\$?; rm -f /tmp/arca-wifi-provision.sh /tmp/arca-wifi-plan; exit \$rc" \
    || err "the wifi provision step failed on the device"
ok "init script and DHCP wrapper installed, S92wifi linked"
echo ""

# ── 4. the built artifacts, then start it through the boot path ─────────────
# The SSH session may itself run over Wi-Fi, and `wifi stop` cuts that link: every later
# ssh then fails and Wi-Fi stays off until someone restarts it on the unit (measured on a
# Pi 400 reachable only on wlan0). So the files are staged as .arca-new and verified while
# the link is up, and the stop / install / start runs as ONE detached job on the unit,
# which completes whether or not this session survives the stop.
ts "[4/4] Artifacts, then start"
swap=""
for a in "${WIFI_ARTIFACTS[@]}"; do
    mode="${a%%|*}"; rest="${a#*|}"; src="${rest%%|*}"; dev="${rest#*|}"
    scp -q "$src" "$DEVICE:$dev.arca-new" || err "could not copy $src to $dev"
    want=$(md5sum "$src" | cut -d' ' -f1)
    # shellcheck disable=SC2029 # expanded here on purpose
    got=$(ssh "$DEVICE" "md5sum '$dev.arca-new'" | cut -d' ' -f1)
    [[ "$want" == "$got" ]] || err "md5 mismatch for $dev (local $want, device $got)"
    swap="$swap chmod $mode '$dev.arca-new' && mv -f '$dev.arca-new' '$dev' || rc=1;"
done
ok "${#WIFI_ARTIFACTS[@]} file(s) staged and md5-verified"
# shellcheck disable=SC2029
ssh "$DEVICE" "nohup sh -c \"/etc/init.d/wifi stop; rc=0; $swap /etc/init.d/wifi start; echo rc=\\\$rc\" \
    </dev/null >/tmp/arca-wifi-swap.log 2>&1 &" || warn "could not start the install job"
back=""
for _ in $(seq 1 30); do
    sleep 3
    if ssh -o ConnectTimeout=5 "$DEVICE" "grep -q '^rc=' /tmp/arca-wifi-swap.log" 2>/dev/null; then
        back=1; break
    fi
done
[[ -n "$back" ]] || err "the unit did not answer within 90 s of the Wi-Fi restart"
ssh "$DEVICE" "cat /tmp/arca-wifi-swap.log; /etc/init.d/wifi status; ls -l /etc/rc5.d/S92wifi"
ssh "$DEVICE" "grep -q '^rc=0' /tmp/arca-wifi-swap.log" || err "installing the staged files failed"
echo ""
echo "  Wi-Fi stays off until wifi=on is set (Control Panel, Wi-Fi page)."

_ELAPSED=$(( $(date +%s) - _START_SECONDS ))
echo ""
echo "════════════════════════════════════════"
printf "  Done — %dm%02ds (no reboot needed)\n" $((_ELAPSED / 60)) $((_ELAPSED % 60))
echo "════════════════════════════════════════"
echo ""
