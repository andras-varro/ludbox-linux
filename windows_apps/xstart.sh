#!/bin/sh
# xstart.sh - installed as /usr/local/bin/xstart in the lab chroot: start a bare Xorg on /dev/fb0 as :0
# (xorg-fbdev.conf) and wait until it answers. Stop the unit's own app first (/etc/init.d/arca-app stop
# on the host); both draw to the same framebuffer.
pkill -x Xorg 2>/dev/null && sleep 1
rm -f /tmp/.X0-lock /tmp/.X11-unix/X0
Xorg :0 -config /etc/X11/xorg-fbdev.conf -nolisten tcp -noreset -novtswitch -sharevts vt1 \
    -logfile /root/xorg.log >/root/xorg.out 2>&1 &
xorg=$!

# Wine resizes its virtual desktop to the display mode a program sets, and with no window manager the
# window stays in the screen's top-left corner. While this Xorg runs, a desktop that fits the screen is
# kept centred.
centre_desktops() {
    while kill -0 "$xorg" 2>/dev/null; do
        geo=$(xdotool getdisplaygeometry 2>/dev/null) || geo=
        for w in $(xdotool search --name 'Wine desktop$' 2>/dev/null); do
            eval "$(xdotool getwindowgeometry --shell "$w")"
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
