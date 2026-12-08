#!/bin/bash
# build-and-deploy.sh — screen mirror for Arca: arca_mirror and the noVNC web viewer.
#
# Usage:
#   ./build-and-deploy.sh                    # build only
#   ./build-and-deploy.sh <ip>               # build + deploy + start it now (no reboot)
#   ./build-and-deploy.sh --bundle <dir>     # build + stage into an offline bundle
#
# Builds arca_mirror (make, static, against ../vnc_client/deps) and fetches the pinned noVNC
# into www/ when it is absent or was made by another fetch-novnc.sh. Run in WSL.
#
# ── What goes where ─────────────────────────────────────────────────────────
#   built artifacts (this script, and the bundle):
#     /opt/screen_mirror/arca_mirror and /opt/screen_mirror/www/
#   verbatim device files (device-files/provision-rules.conf, group `mirror`):
#     /etc/init.d/screen-mirror and its S93 rc5.d link
#
# The init script is installed by this script AND by provision.sh / commission-offline.sh,
# from the same records. The mirror stays off until the Control Panel writes screen_mirror=on;
# this script never touches /opt/screen_mirror/password or the config.

# shellcheck source-path=SCRIPTDIR
# shellcheck disable=SC2029 # the remote commands expand $REMOTE_DIR here on purpose
set -e
_START_SECONDS=$(date +%s)

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
REMOTE_DIR="/opt/screen_mirror"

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
    echo "  <ip>             Device IPv4 address; omit to build without deploying."
    echo "                   Deploying restarts /etc/init.d/screen-mirror; no reboot."
    echo "  --bundle <dir>   Build, then stage the artifacts under <dir>/root/ with a"
    echo "                   declared-mode manifest. No device needed. The password file"
    echo "                   is never staged."
    echo ""
    echo "  The init script and its rc5.d link are device-files/provision-rules.conf's"
    echo "  \`mirror\` group: this script runs that plan, and ./provision.sh <ip> and"
    echo "  commission-offline.sh install it too, from the same records."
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
echo " $PRODUCT_NAME screen mirror"
echo "════════════════════════════════════════"
ts "Started — $(date '+%Y-%m-%d %H:%M:%S')"
[[ -n "$BUNDLE_DIR" ]] && info "Staging a bundle: $BUNDLE_DIR"
[[ -n "$DEVICE_IP" ]] && info "Target: $DEVICE"
echo ""

# ── 0. SSH, before any build ────────────────────────────────────────────────
ts "[0/4] Prerequisites"
if [[ -n "$DEVICE_IP" ]]; then
    arca_ssh_gate "$DEVICE" || err "Cannot continue without SSH to $DEVICE"
    ok "SSH to $DEVICE"
    arca_bundle_clear_stamp "$DEVICE" \
        || warn "could not clear /opt/arca/bundle.info — it may still name an older release"
fi
command -v arm-linux-gnueabihf-gcc >/dev/null 2>&1 \
    || err "ARM cross-compiler not found. Install every host prerequisite with setup-build-env.sh, at the repo root."
[[ -f ../vnc_client/deps/lib/libvncserver.a ]] \
    || err "../vnc_client/deps/lib/libvncserver.a is missing — run ../vnc_client/build-deps.sh"
echo ""

# ── 1. the web viewer ───────────────────────────────────────────────────────
# www/ is gitignored; it is fetched when absent or when the fetch-novnc.sh that made it
# (www/.fetch-id) is not the current one, so a pin bump there is the only step to a new noVNC.
ts "[1/4] noVNC"
PIN=$(sed -n 's/^VERSION="\(.*\)"$/\1/p' fetch-novnc.sh)
[[ -n "$PIN" ]] || err "no VERSION in fetch-novnc.sh"
if [[ -f www/vnc.html && "$(cat www/.fetch-id 2>/dev/null)" == "$(cat fetch-novnc.sh relative-mouse.js | sha256sum | cut -d' ' -f1)" ]]; then
    ok "www/ is noVNC $PIN"
else
    info "fetching noVNC $PIN"
    bash ./fetch-novnc.sh || err "fetch-novnc.sh failed"
    ok "www/ is noVNC $PIN"
fi
# The tracked index.vnc is copied on every build, so an edit to it reaches www/ without a refetch.
cp index.vnc relative-mouse.js www/ || err "could not copy index.vnc and relative-mouse.js into www/"
echo ""

# ── 2. build ────────────────────────────────────────────────────────────────
ts "[2/4] Build"
make clean
make 2>&1 | tail -4
[[ -f arca_mirror_stripped ]] || err "make did not produce arca_mirror_stripped"
ok "arca_mirror ($(du -h arca_mirror_stripped | cut -f1))"
echo ""

# ── 3. the ARM-safety gate ──────────────────────────────────────────────────
# Checks the UNSTRIPPED binary: without symbols objdump reads literal pools as code.
ts "[3/4] ARM-safety gate (no sdiv/udiv)"
arm_rc=0
bash "$REPO_ROOT/native_apps/check-arm-safe.sh" arca_mirror || arm_rc=$?
case "$arm_rc" in
    0) ok "hard zero" ;;
    2) err "the gate could not judge arca_mirror (stripped?) — refusing to deploy or bundle" ;;
    *) err "arca_mirror would SIGILL on this device — refusing to deploy or bundle" ;;
esac
echo ""

# ── 4. --bundle: stage and stop ─────────────────────────────────────────────
# Modes are DECLARED, never read off disk: /mnt/c reports every file 0777.
if [[ -n "$BUNDLE_DIR" ]]; then
    ts "[4/4] Staging → $BUNDLE_DIR"
    arca_bundle_init "$BUNDLE_DIR" screen_mirror || err "could not prepare $BUNDLE_DIR"
    arca_bundle_add "$BUNDLE_DIR" screen_mirror 0755 arca_mirror_stripped "$REMOTE_DIR/arca_mirror" \
        || err "staging failed: arca_mirror"
    while IFS= read -r -d '' f; do
        rel="${f#www/}"
        arca_bundle_add "$BUNDLE_DIR" screen_mirror 0644 "$f" "$REMOTE_DIR/www/$rel" \
            || err "staging failed: www/$rel"
    done < <(find www -type f ! -name '.fetch-id' -print0)
    warn "The init script is provision-rules.conf's, not the bundle's; the password is made on the unit"
    ok "Staged $(arca_bundle_finish "$BUNDLE_DIR" screen_mirror) file(s)"
    echo ""
    exit 0
fi

if [[ -z "$DEVICE_IP" ]]; then
    echo "No IP supplied — built only. To deploy:"
    echo "  ./build-and-deploy.sh <ip>"
    exit 0
fi

# ── 5. deploy ───────────────────────────────────────────────────────────────
# The `mirror` group of the provision plan: the same records and executor provision.sh uses.
ts "[4/4] Init script and boot link (provision-rules.conf, group mirror)"
# shellcheck source=../lib/arca-identify.sh
. "$REPO_ROOT/lib/arca-identify.sh"
# shellcheck source=../lib/arca-provision.sh
. "$REPO_ROOT/lib/arca-provision.sh"

PROV_RULES="$REPO_ROOT/device-files/provision-rules.conf"
if ! PCHECK="$(arca_provision_validate "$PROV_RULES" "$REPO_ROOT")"; then
    echo "$PCHECK"; err "provision-rules.conf does not validate"
fi

MIRROR_PLAN=$(mktemp)
trap 'rm -f "$MIRROR_PLAN"' EXIT INT TERM
arca_provision_plan_component "$PROV_RULES" mirror > "$MIRROR_PLAN" \
    || err "could not compile the mirror provision plan"
info "$(arca_provision_plan_summary "$MIRROR_PLAN")"
arca_provision_push_installs "$MIRROR_PLAN" "$REPO_ROOT" "$DEVICE" \
    || err "could not copy the mirror provision sources to the device"
ssh "$DEVICE" "cat > /tmp/arca-mirror-plan" < "$MIRROR_PLAN"
arca_provision_online_script | ssh "$DEVICE" "cat > /tmp/arca-mirror-provision.sh"
ssh "$DEVICE" "sh /tmp/arca-mirror-provision.sh /tmp/arca-mirror-plan; rc=\$?; rm -f /tmp/arca-mirror-provision.sh /tmp/arca-mirror-plan; exit \$rc" \
    || err "the mirror provision step failed on the device"
ok "init script installed, S93screen-mirror linked"

# Stop first so the new binary is the one start runs. The tree is unpacked with root ownership
# (the tar carries uid 0), and www/ is replaced as one unit so no stale file survives a noVNC bump.
info "Stopping, then copying"
ssh "$DEVICE" "/etc/init.d/screen-mirror stop" || warn "stop reported a failure"
ssh "$DEVICE" "mkdir -p $REMOTE_DIR && rm -rf $REMOTE_DIR/www.new" || err "could not prepare $REMOTE_DIR"
scp -q arca_mirror_stripped "$DEVICE:$REMOTE_DIR/arca_mirror.arca-new" || err "could not copy arca_mirror"
ssh "$DEVICE" "chown 0:0 $REMOTE_DIR/arca_mirror.arca-new && chmod 0755 $REMOTE_DIR/arca_mirror.arca-new && mv -f $REMOTE_DIR/arca_mirror.arca-new $REMOTE_DIR/arca_mirror" \
    || err "could not install arca_mirror"
tar -C www --owner=0 --group=0 --exclude='.fetch-id' -cf - . \
    | ssh "$DEVICE" "mkdir -p $REMOTE_DIR/www.new && tar -xf - -C $REMOTE_DIR/www.new" \
    || err "could not copy www/"
ssh "$DEVICE" "rm -rf $REMOTE_DIR/www && mv $REMOTE_DIR/www.new $REMOTE_DIR/www" \
    || err "could not install www/"
want=$(md5sum arca_mirror_stripped | cut -d' ' -f1)
got=$(ssh "$DEVICE" "md5sum $REMOTE_DIR/arca_mirror" | cut -d' ' -f1)
[[ "$want" == "$got" ]] || err "md5 mismatch for arca_mirror (local $want, device $got)"
want=$(md5sum www/vnc.html | cut -d' ' -f1)
got=$(ssh "$DEVICE" "md5sum $REMOTE_DIR/www/vnc.html" | cut -d' ' -f1)
[[ "$want" == "$got" ]] || err "md5 mismatch for www/vnc.html (local $want, device $got)"
ok "arca_mirror and www/ copied and md5-verified"

# start does nothing while screen_mirror is off
ssh "$DEVICE" "/etc/init.d/screen-mirror start" || warn "start reported a failure (screen_mirror=on and the daemon did not run?)"
ssh "$DEVICE" "/etc/init.d/screen-mirror status; ls -l /etc/rc5.d/S93screen-mirror" || true
echo ""
echo "  The mirror stays off until screen_mirror=on is set (Control Panel)."

_ELAPSED=$(( $(date +%s) - _START_SECONDS ))
echo ""
echo "════════════════════════════════════════"
printf "  Done — %dm%02ds (no reboot needed)\n" $((_ELAPSED / 60)) $((_ELAPSED % 60))
echo "════════════════════════════════════════"
echo ""
