#!/bin/sh
# win.sh - the unit's side of the Wine Cellar folder: one session of Windows programs on the panel,
# started from a tile of the folder (folder.sh). The launcher waits for it and has released the
# framebuffer and the input devices. USB sticks are mounted (arca-storage) and bound into the chroot,
# the session runs there (winsession), and on exit Wine, Xorg and the binds are stopped. A tile's session
# runs on a framebuffer of the size in its <id>.size (the user's choice, the Game settings page), else 1024x768 for a
# 16-bit program (<id>.w16, written by winsession), else in its
# <id>.screen (winsession records it; "full" in <id>.size means the unit's own size, no change), and on PROBE_SCREEN when there is neither; the launcher puts the unit's size back when it takes the framebuffer again. An install
# session runs on install.size and install.pad when the Install tile's settings page wrote them; an
# uninstall or files session keeps the unit's size. setup.sh installs it as <lab>/win.sh. WINLAB names the lab directory
# (default /home/root/winlab).
# /opt/games/winwatch runs for the session (exit gestures; a pad as mouse and keys).
# Usage: win.sh play <tile id> | win.sh install | win.sh uninstall | win.sh files
LAB="${WINLAB:-/home/root/winlab}"
R=$LAB/root
# shellcheck source=/dev/null
. "${ARCA_USER_SH:-/usr/lib/arca/user.sh}"
WINE_HOME=${WINE_HOME:-$ARCA_WINE_HOME}
# The tiles folder is the wine account's and the Control Panel writes it too: only read as data here
# (a size that matches NxN), never sourced or run.
APPS=$WINE_HOME/apps
PROBE_SCREEN=1280x768
WIN16_SCREEN=1024x768
# The tile's screen size reaches fbset as root (or xrandr in the session), and the wine account writes it: exactly "<w>x<h>", digits only,
# one line (a second line or a trailing word fails), each side 1 to 4 digits and 1 to 4096.
screen_ok() {
    case $1 in ''|*[!0-9x]*|*x*x*|x*|*x) return 1 ;; esac
    _w=${1%x*}
    _h=${1#*x}
    [ "${#_w}" -le 4 ] && [ "${#_h}" -le 4 ] && [ "$_w" -ge 1 ] && [ "$_w" -le 4096 ] && [ "$_h" -ge 1 ] && [ "$_h" -le 4096 ]
}
screen=
pad=
padcopy=
discs=
ARCA_PRIV=${ARCA_PRIV:-/opt/games/arca_priv}

# wine_read <file> <bytes>: at most <bytes> of a regular, non-link file, read AS the wine account (the helper drops
# root first). A link, a FIFO or a missing file gives nothing and never blocks; root does not open the file.
wine_read() {
    f=$(printf '%s' "$1" | sed "s/'/'\\\\''/g")
    "$ARCA_PRIV" wine-exec / "[ -f '$f' ] && [ ! -L '$f' ] && head -c $2 '$f'"
}

case ${1:-} in
play)
    case ${2:-} in
    "" | *[!a-z0-9-]*)
        echo "win.sh: bad tile id '${2:-}'" >&2
        exit 2
        ;;
    esac
    cmd="winsession play $2"
    # The tile's files are the wine account's: root never opens them (a link or a FIFO there would be followed
    # with root's rights). They are read as wine, size-capped, and winwatch gets a root-owned copy of the pad file.
    padcopy=$(mktemp /tmp/winpad.XXXXXX) || padcopy=
    if [ -n "$padcopy" ]; then
        wine_read "$APPS/$2.pad" 2048 > "$padcopy" 2>/dev/null || : > "$padcopy"
        pad=$padcopy
    fi
    discs=$(wine_read "$APPS/$2.cd" 8192 2>/dev/null) || discs=
    screen=$(wine_read "$APPS/$2.size" 32 2>/dev/null) || screen=
    # A 16-bit program (winsession writes <id>.w16 once it has seen the program) gets WIN16_SCREEN instead of the
    # recorded size, which grows to the unit's: redraw and idle cost scale with the window's area. <id>.size still wins.
    # <id>.size holding "full" (FULL SCREEN on the Game settings page) is the unit's own size: no size is set, as in the
    # install session, and neither <id>.w16 nor <id>.screen applies.
    case $screen in
    full) screen=full ;;
    esac
    if [ "$screen" != full ]; then
        if ! screen_ok "$screen" && [ "$(wine_read "$APPS/$2.w16" 8 2>/dev/null)" = "16" ]; then
            screen=$WIN16_SCREEN
        fi
        if ! screen_ok "$screen"; then
            screen=$(wine_read "$APPS/$2.screen" 32 2>/dev/null) || screen=
        fi
        if ! screen_ok "$screen"; then
            screen=$PROBE_SCREEN
        fi
    else
        screen=
    fi
    ;;
install)
    cmd="winsession install"
    # The settings page of the Install tile (install.size, install.pad; the Windows version is read by winsession) are this
    # session's. With no size chosen the session keeps the unit's size.
    padcopy=$(mktemp /tmp/winpad.XXXXXX) || padcopy=
    if [ -n "$padcopy" ]; then
        wine_read "$APPS/install.pad" 2048 > "$padcopy" 2>/dev/null || : > "$padcopy"
        pad=$padcopy
    fi
    screen=$(wine_read "$APPS/install.size" 32 2>/dev/null) || screen=
    screen_ok "$screen" || screen=
    ;;
uninstall)
    cmd="winsession uninstall"
    ;;
files)
    cmd="winsession files"
    ;;
*)
    echo "usage: win.sh play <tile id> | win.sh install | win.sh uninstall | win.sh files" >&2
    exit 2
    ;;
esac

# A Control Panel job (a bottle or a program copy) is running: refuse now, before the framebuffer, Xorg or the restore
# trap below (its run.sh --xstop kills the wine account's processes, the job included). 75 is the launcher's cue for its notice.
"$LAB/run.sh" --job-busy || exit $?
binds=
watcher=
restore() {
    [ -n "$watcher" ] && kill "$watcher" 2>/dev/null
    [ -n "$padcopy" ] && rm -f "$padcopy"
    "$LAB/run.sh" --xstop "winsession stop"
    "$LAB/run.sh" --cd eject
    for m in $binds; do
        umount "$R$m" 2>/dev/null || umount -l "$R$m"
    done
}
trap restore EXIT
trap 'exit 130' INT TERM HUP

/usr/sbin/arca-storage mount >/dev/null 2>&1
# The sticks are in the chroot already: run.sh binds /media recursively.
# Wine plays through the chroot's ALSA "default", which on its own is card 0 (HDMI on a Pi) and knows nothing of
# the unit's audio routing. The unit's own resolver (the same one every native app and ScummVM use, honouring
# the Control Panel's fixed device) names the PCM for this moment, and the chroot's /etc/asound.conf points
# "default" at it. Without the resolver tool, or with an answer that is not a plain PCM name, the file is
# removed and Wine keeps the chroot default.
# Two things make that work for the wine account (measured on a Pi 400 with a Bluetooth headset): this script
# runs as root under the privilege helper's umask 077, so the files it writes are 0600 root and Wine, which runs
# as the wine account, could not read asound.conf (the device then counts as absent and Wine falls back to
# HDMI), hence the chmod; and Debian's libasound2-plugin-bluez ships the plugin libraries but no ALSA
# configuration that defines pcm.bluealsa, so the unit's own definition (plain ALSA configuration, no host paths)
# is copied into the chroot for the session and a stale copy is removed when the unit has none. A link in the
# chroot's path is never followed: the copy is skipped.
audio_setup() {
    rm -f "$R/etc/asound.conf"
    AUDIO_PCM=
    for t in /opt/games/arca-audio-pcm /usr/bin/arca-audio-pcm; do
        if [ -x "$t" ]; then
            # As the arca account, not as root: the resolver reads the account's settings (fixed device, pinned
            # headset, profile) from its own home, which for root is another directory, so run as root it knows
            # none of them and answers an unpinned "plug:bluealsa" (measured on the Pi 400: with two sinks
            # connected, Wine played through the one the Audio page had not selected).
            if [ -n "${ARCA_USER:-}" ] && command -v su > /dev/null 2>&1; then
                AUDIO_PCM=$(su -s /bin/sh "$ARCA_USER" -c "$t" 2>/dev/null)
            else
                AUDIO_PCM=$("$t" 2>/dev/null)
            fi
            break
        fi
    done
    # The chroot lacks the unit's card definitions (/usr/share/alsa/cards), so a "default:CARD=x" name is unknown to
    # Wine there: the plain hardware plug on the same card is what it can open.
    case $AUDIO_PCM in
    default:CARD=*,*) ;;
    default:CARD=*) AUDIO_PCM=plughw:CARD=${AUDIO_PCM#default:CARD=},DEV=0 ;;
    esac
    # A card that cannot be opened (an HDMI display that carries no audio, say) leaves a 16-bit program with no sound
    # driver, and it ends with a fault at start. A PCM that discards the sound lets it start silent. Bluetooth is not
    # tried: opening it here would only start the connection early. An older tool without --check ignores the
    # arguments and passes.
    case $AUDIO_PCM in
    "" | plug:bluealsa | bluealsa | bluealsa:*) ;;
    *) "$t" --check "$AUDIO_PCM" >/dev/null 2>&1 || AUDIO_PCM=null ;;
    esac
    # An HDMI output that opens fine but whose monitor has no speakers (its ELD, the EDID-like block the card exports,
    # lists no audio format) is no sink: a 16-bit program finds a device, then faults at start. Treated like an
    # unopenable PCM. Only an HDMI card is judged; anything else (USB, analog, Bluetooth) and a missing amixer are
    # left alone.
    case $AUDIO_PCM in
    plughw:CARD=vc4hdmi* | plughw:CARD=*HDMI*)
        hd_card=${AUDIO_PCM#plughw:CARD=}
        hd_card=${hd_card%%,*}
        # ELD byte 5, high nibble: the count of short audio descriptors (an all-zero ELD, no monitor, is zero too)
        hd_sad=$(amixer -c "$hd_card" cget iface=PCM,name=ELD 2>/dev/null |
            awk -F'[=,]' '/: values=0x/ { print (substr($7, 3, 1) == "0") ? 0 : 1; exit }')
        [ "$hd_sad" = 0 ] && AUDIO_PCM=null
        ;;
    esac
    # Bluetooth, unpinned: "bluealsa" alone means the first PCM BlueALSA lists, and a speaker that has just come back lists its
    # A2DP sink a few seconds after the link is up (or lists another paired device first). Name the A2DP sink that is
    # there, waiting up to AUDIO_BT_WAIT seconds (10) for one, and say which in the session log.
    # The user's selected sink arrives already pinned ("bluealsa:DEV=<mac>,PROFILE=a2dp"): it is kept, only waited for.
    case $AUDIO_PCM in
    bluealsa:DEV=*,PROFILE=a2dp)
        if command -v bluealsa-aplay > /dev/null 2>&1; then
            ba_sel=${AUDIO_PCM#bluealsa:DEV=}
            ba_sel=${ba_sel%%,*}
            ba_n=0
            while :; do
                if bluealsa-aplay -L 2>/dev/null | grep -qi "^bluealsa:DEV=$ba_sel,PROFILE=a2dp"; then
                    echo "win.sh: audio: Bluetooth sink $ba_sel (A2DP, selected) after ${ba_n}s" >&2
                    break
                fi
                if [ "$ba_n" -ge "${AUDIO_BT_WAIT:-10}" ]; then
                    echo "win.sh: audio: selected Bluetooth sink $ba_sel not listed after ${ba_n}s, keeping it" >&2
                    break
                fi
                ba_n=$((ba_n + 1))
                sleep 1
            done
        fi
        ;;
    esac
    case $AUDIO_PCM in
    plug:bluealsa | bluealsa)
        if command -v bluealsa-aplay > /dev/null 2>&1; then
            ba_mac=
            ba_n=0
            while :; do
                ba_mac=$(bluealsa-aplay -L 2>/dev/null | sed -n 's/^bluealsa:DEV=\([0-9A-Fa-f:]*\),PROFILE=a2dp.*/\1/p' | head -n 1)
                if [ -n "$ba_mac" ] || [ "$ba_n" -ge "${AUDIO_BT_WAIT:-10}" ]; then
                    break
                fi
                ba_n=$((ba_n + 1))
                sleep 1
            done
            if [ -n "$ba_mac" ]; then
                echo "win.sh: audio: Bluetooth sink $ba_mac (A2DP) after ${ba_n}s" >&2
                AUDIO_PCM="bluealsa:DEV=$ba_mac,PROFILE=a2dp"
            else
                echo "win.sh: audio: no A2DP sink listed after ${ba_n}s, leaving the default Bluetooth PCM" >&2
            fi
        fi
        ;;
    esac
    case $AUDIO_PCM in
    # pcm.bluealsa is a plug already; Wine's process crashes opening a plug over it (measured), so the name goes without.
    plug:bluealsa) AUDIO_PCM=bluealsa ;;
    esac
    case $AUDIO_PCM in
    "" | *[!A-Za-z0-9:,=._-]*) ;;
    null) printf 'pcm.!default {\n    type null\n}\n' > "$R/etc/asound.conf" ;;
    *) printf 'pcm.!default {\n    type plug\n    slave.pcm "%s"\n}\n' "$AUDIO_PCM" > "$R/etc/asound.conf" ;;
    esac
    [ -f "$R/etc/asound.conf" ] && chmod 0644 "$R/etc/asound.conf"
    ba_dir="$R/etc/alsa/conf.d"
    ba_host=/etc/alsa/conf.d/20-bluealsa.conf
    rm -f "$ba_dir/20-bluealsa.conf"
    if [ -f "$ba_host" ] && [ ! -L "$R/etc/alsa" ] && [ ! -L "$ba_dir" ]; then
        mkdir -p "$ba_dir" && chmod 0755 "$R/etc/alsa" "$ba_dir" &&
            cp "$ba_host" "$ba_dir/20-bluealsa.conf" && chmod 0644 "$ba_dir/20-bluealsa.conf"
    fi
}
audio_setup
# winwatch ends the session on an exit gesture and maps a pad to mouse and keys (<tile id>.pad); it starts before Xorg
# so its virtual devices are there when Xorg looks for keyboards and mice.
if [ -x /opt/games/winwatch ]; then
    /opt/games/winwatch "$pad" > /dev/null 2>&1 &
    watcher=$!
fi
# On a kernel with KMS (a DRM card with a connector) the framebuffer is the console's, at the display mode, and
# refuses another size: the session's X server takes the tile's size instead. xrandr knows only the connector's
# modes; any other size (PROBE_SCREEN on a display without it) keeps the display mode.
kms=
for c in /sys/class/drm/card[0-9]*-*; do
    if [ -e "$c" ]; then
        kms=1
    fi
done
if [ -n "$screen" ] && [ -n "$kms" ]; then
    cmd="{ DISPLAY=:0 xrandr -s $screen || echo 'win.sh: $screen is not a display mode, the session keeps the current one' >&2; }; $cmd"
elif [ -n "$screen" ] && ! fbset -g "${screen%x*}" "${screen#*x}" "${screen%x*}" "${screen#*x}" 32; then
    echo "win.sh: the framebuffer refused $screen" >&2
    exit 1
fi
# The CD drives need root (loop device, mount): the tile's discs (<id>.cd, one Unix path per line, read as the wine
# account) go through run.sh --cd, which mounts only regular files the wine account can read; restore unmounts them.
set --
while IFS= read -r img; do
    case $img in
    /*) set -- "$@" "$img" ;;
    esac
done << DISCS
$discs
DISCS
"$LAB/run.sh" --cd drives "$@"
"$LAB/run.sh" --x "$cmd"
