#!/bin/sh
# xstart.sh - installed as /usr/local/bin/xstart in the lab chroot: start a bare Xorg on /dev/fb0 as :0
# (xorg-fbdev.conf) and wait until it answers. Stop the unit's own app first (/etc/init.d/arca-app stop
# on the host); both draw to the same framebuffer.
pkill -x Xorg 2>/dev/null && sleep 1
rm -f /tmp/.X0-lock /tmp/.X11-unix/X0
Xorg :0 -config /etc/X11/xorg-fbdev.conf -nolisten tcp -noreset -novtswitch -sharevts vt1 \
    -logfile /root/xorg.log >/root/xorg.out 2>&1 &
i=0
while [ "$i" -lt 30 ]; do
    if DISPLAY=:0 xset q >/dev/null 2>&1; then
        echo "X up"
        exit 0
    fi
    sleep 1
    i=$((i + 1))
done
echo "X failed" >&2
tail -20 /root/xorg.log >&2
exit 1
