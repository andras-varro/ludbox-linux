#!/bin/sh
# xstart.sh - installed as /usr/local/bin/xstart in the lab chroot: start a bare Xorg on /dev/fb0 as :0
# and wait until it answers. The configuration is xorg-fbdev.conf, which adds keyboards and mice as they come
# and go through the unit's udev; without udev data, one evdev device per keyboard and mouse present now. A
# game pad (a js handler) is left out either way. Nothing else may draw to the framebuffer
# meanwhile: the unit's launcher waits for its child (win.sh), or /etc/init.d/arca-app is stopped. The
# screen is the framebuffer's size at the start. The largest desktop size that held while this Xorg runs is
# kept in /tmp/xstart-desktop as "<width> <height>".
DESKTOP_MAX=/tmp/xstart-desktop
pkill -x Xorg 2>/dev/null && sleep 1
rm -f /tmp/.X0-lock /tmp/.X11-unix/X0 "$DESKTOP_MAX"
conf=/tmp/xorg-lab.conf
if [ -d /run/udev/data ]; then
    # Xorg adds and removes the keyboards and mice itself (xorg-fbdev.conf), including the ones present now.
    cp /etc/X11/xorg-fbdev.conf "$conf"
else
{
    sed 's/"Auto\(Add\|Enable\)Devices" "true"/"Auto\1Devices" "false"/' /etc/X11/xorg-fbdev.conf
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
Xorg :0 -config "$conf" -nolisten tcp -noreset -novtswitch -sharevts vt1 \
    -logfile /root/xorg.log >/root/xorg.out 2>&1 &
xorg=$!

# Wine resizes its virtual desktop to the display mode a program sets, and with no window manager the
# window stays in the screen's top-left corner. While this Xorg runs, a desktop that fits the screen is
# kept centred.
centre_desktops() {
    mw=0
    mh=0
    seen=
    while kill -0 "$xorg" 2>/dev/null; do
        geo=$(xdotool getdisplaygeometry 2>/dev/null) || geo=
        now=
        for w in $(xdotool search --name 'Wine desktop$' 2>/dev/null); do
            eval "$(xdotool getwindowgeometry --shell "$w")"
            now="$now $w:${WIDTH}x$HEIGHT"
            # A new desktop window has the screen's size until Wine sets its own, so a size counts once two
            # samples in a row agree.
            case "$seen " in
            *" $w:${WIDTH}x$HEIGHT "*)
                if [ "$WIDTH" -gt "$mw" ] || [ "$HEIGHT" -gt "$mh" ]; then
                    if [ "$WIDTH" -gt "$mw" ]; then
                        mw=$WIDTH
                    fi
                    if [ "$HEIGHT" -gt "$mh" ]; then
                        mh=$HEIGHT
                    fi
                    echo "$mw $mh" > "$DESKTOP_MAX"
                fi
                ;;
            esac
            x=$(( (${geo% *} - WIDTH) / 2 ))
            y=$(( (${geo#* } - HEIGHT) / 2 ))
            if [ "$x" -lt 0 ]; then
                x=0
            fi
            if [ "$y" -lt 0 ]; then
                y=0
            fi
            if [ "$X" != "$x" ] || [ "$Y" != "$y" ]; then
                xdotool windowmove "$w" "$x" "$y"
            fi
        done
        seen=$now
        sleep 1
    done
}

i=0
while [ "$i" -lt 30 ]; do
    if DISPLAY=:0 xset q >/dev/null 2>&1; then
        DISPLAY=:0 centre_desktops </dev/null >/dev/null 2>&1 &
        echo "X up"
        exit 0
    fi
    sleep 1
    i=$((i + 1))
done
echo "X failed" >&2
tail -20 /root/xorg.log >&2
exit 1
