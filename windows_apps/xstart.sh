#!/bin/sh
# xstart.sh - installed as /usr/local/bin/xstart in the lab chroot: start a bare Xorg as :0 (on the KMS card when the
# kernel has one, else on /dev/fb0) and
# wait until its socket is there; `xstart stop` stops it. Xorg is the one root process of a Wine session (it
# needs the console and the framebuffer; the unit's Debian does the same through Xorg.wrap), so run.sh --x runs
# this as root before the session, which runs as the wine account, and again with stop afterwards. Every X
# client (the programs, winsession's desktop centring) is the wine account's. Xorg's log is /var/log/xorg.log
# and /var/log/xorg.out, its pid /run/xstart.pid (a directory only root writes, so the account cannot point
# `stop` at another process). The configuration is xorg-lab.conf, which adds keyboards and mice as they come
# and go through the unit's udev; without udev data, one evdev device per keyboard and mouse present now. A
# game pad (a js handler) is left out either way. Nothing else may draw to the framebuffer
# meanwhile: the unit's launcher waits for its child (win.sh), or /etc/init.d/arca-app is stopped. The
# screen is the framebuffer's size at the start (on KMS the connector's preferred mode; win.sh sets a tile's size
# with xrandr). The largest desktop size that held while this Xorg runs is
# kept in /tmp/xstart-desktop as "<width> <height>" (winsession writes it).
PIDFILE=/run/xstart.pid
LOG=/var/log/xorg.log
OUT=/var/log/xorg.out

# stop_xorg: the Xorg this script started (the pid file names it; /proc says it is an Xorg), TERM then KILL.
stop_xorg() {
    pid=$(cat "$PIDFILE" 2>/dev/null) || pid=
    rm -f "$PIDFILE"
    case $pid in
    "" | *[!0-9]*) return 0 ;;
    esac
    [ "$(cat "/proc/$pid/comm" 2>/dev/null)" = Xorg ] || return 0
    kill "$pid" 2>/dev/null
    i=0
    while [ -d "/proc/$pid" ] && [ "$i" -lt 20 ]; do
        sleep 0.5
        i=$((i + 1))
    done
    [ -d "/proc/$pid" ] && kill -9 "$pid" 2>/dev/null
    return 0
}

if [ "${1:-}" = stop ]; then
    stop_xorg
    exit 0
fi

stop_xorg
pkill -x Xorg 2>/dev/null && sleep 1
# The wine account owns /tmp too (1777): root never follows or reuses anything it finds there. A name that is not
# what root would make is removed with GNU rm, which follows no link (a rename would land INSIDE a directory the
# account planted a link to as the new name). x_aside <path>: leave <path> as it is only when it is a real root-owned
# <type> (d or f); else remove it.
x_uid=0
x_aside() {
    [ -e "$1" ] || [ -L "$1" ] || return 0
    if [ ! -L "$1" ] && [ "$(stat -c %u "$1" 2>/dev/null)" = "$x_uid" ]; then
        case $2 in
        d) [ -d "$1" ] && return 0 ;;
        f) [ -f "$1" ] && return 0 ;;
        esac
    fi
    rm -rf -- "$1" 2>/dev/null
    [ ! -e "$1" ] && [ ! -L "$1" ]
}
x_aside /tmp/.X11-unix d || { echo "xstart: cannot remove /tmp/.X11-unix" >&2; exit 1; }
[ -d /tmp/.X11-unix ] || mkdir -m 1777 /tmp/.X11-unix || { echo "xstart: cannot make /tmp/.X11-unix" >&2; exit 1; }
if [ -L /tmp/.X11-unix ] || [ "$(stat -c %u /tmp/.X11-unix 2>/dev/null)" != "$x_uid" ]; then
    echo "xstart: /tmp/.X11-unix is not root's" >&2
    exit 1
fi
x_aside /tmp/.X0-lock f || exit 1
rm -f /tmp/.X0-lock /tmp/.X11-unix/X0 /tmp/xstart-desktop
# The configuration is made fresh in /run, which only root writes (the pid file is there for the same reason).
mkdir -p /run /var/log
conf=/run/xorg-lab.conf
base=/run/xorg-base.conf
rm -f "$conf" "$base"
# A KMS card is a DRM card with a connector (vc4 on a Pi 4 with the KMS overlay); the V3D render node has none.
kms=
for c in /sys/class/drm/card[0-9]*-*; do
    if [ -e "$c" ]; then
        c=${c##*/}
        kms=/dev/dri/${c%%-*}
        break
    fi
done
if [ -n "$kms" ]; then
    sed -e 's|^    Device "fb"$|    Device "kms"|' -e "s|@KMSDEV@|$kms|" /etc/X11/xorg-lab.conf > "$base"
    grep -q '^    Device "kms"$' "$base" || { echo "xstart: xorg-lab.conf has no screen on device fb" >&2; exit 1; }
else
    # Xorg loads the driver of every Device section, so on fbdev the kms one goes, or modesetting opens @KMSDEV@.
    awk '
        $0 == "Section \"Device\"" { held = $0; next }
        held != "" {
            if ($0 == "    Identifier \"kms\"") {
                skip = 1
            } else {
                print held
            }
            held = ""
        }
        skip {
            if ($0 == "EndSection") {
                skip = 0
            }
            next
        }
        { print }
    ' /etc/X11/xorg-lab.conf > "$base"
fi
if [ -d /run/udev/data ]; then
    # Xorg adds and removes the keyboards and mice itself (xorg-lab.conf), including the ones present now.
    cp "$base" "$conf"
else
{
    sed 's/"Auto\(Add\|Enable\)Devices" "true"/"Auto\1Devices" "false"/' "$base"
    awk '
        function emit() {
            if (h ~ /(kbd|mouse)/ && h !~ /js[0-9]/ && match(h, /event[0-9]+/)) {
                ev = substr(h, RSTART, RLENGTH)
                printf "\nSection \"InputDevice\"\n    Identifier \"%s\"\n    Driver \"evdev\"\n", ev
                printf "    Option \"Device\" \"/dev/input/%s\"\n", ev
                printf "    Option \"XkbOptions\" \"terminate:ctrl_alt_bksp\"\nEndSection\n"
                layout = layout "    InputDevice \"" ev "\" \"SendCoreEvents\"\n"
            }
            h = ""
        }
        /^H: Handlers=/ { h = $0 " " }
        /^$/ { emit() }
        END { emit(); printf "\nSection \"ServerLayout\"\n    Identifier \"l\"\n    Screen \"s\"\n%sEndSection\n", layout }
    ' /proc/bus/input/devices
} > "$conf"
fi
# -nolisten local: the filesystem socket in the chroot's /tmp only, not the abstract one every process of the unit reaches.
Xorg :0 -config "$conf" -nolisten tcp -nolisten local -noreset -novtswitch -sharevts vt1 \
    -logfile "$LOG" > "$OUT" 2>&1 < /dev/null &
echo $! > "$PIDFILE"

i=0
while [ "$i" -lt 30 ]; do
    if [ -S /tmp/.X11-unix/X0 ]; then
        echo "X up"
        exit 0
    fi
    if ! kill -0 "$(cat "$PIDFILE")" 2>/dev/null; then
        break
    fi
    sleep 1
    i=$((i + 1))
done
echo "X failed" >&2
tail -20 "$LOG" >&2
stop_xorg
exit 1
