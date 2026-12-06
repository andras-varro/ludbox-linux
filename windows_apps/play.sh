#!/bin/sh
# play.sh - run one Windows program on the panel the way the unit runs one of its apps: stop the unit's
# app, start Xorg, run the program on V3D, and when it exits (or Ctrl+Alt+Backspace stops Xorg) stop Wine
# and Xorg and start the unit's app again. setup.sh installs it as <lab>/play.sh. WINLAB names the lab
# directory (default /home/root/winlab). The program's output goes to /root/play.log in the chroot.
# Usage: play.sh <directory under C:\> <program>.exe [<argument>...]
LAB="${WINLAB:-/home/root/winlab}"
if [ $# -lt 2 ]; then
    echo "usage: play.sh <directory under C:\\> <program>.exe [<argument>...]" >&2
    exit 2
fi
dir=$1
exe=$2
shift 2

restore() {
    "$LAB/run.sh" "wineserver -k; pkill -x Xorg"
    /etc/init.d/arca-app start
}
trap restore EXIT
trap 'exit 130' INT TERM HUP

/etc/init.d/arca-app stop
"$LAB/run.sh" xstart || exit 1
# A capped log: an emulator error loop prints the same line without end.
"$LAB/run.sh" "cd '/root/.wine/drive_c/$dir' && DISPLAY=:0 WINEDEBUG=-all /opt/VirtualGL/bin/vglrun -d egl wine '$exe' $* 2>&1 | head -c 50000000 > /root/play.log"
