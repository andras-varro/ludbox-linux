#!/bin/sh
# winsession.sh - installed as /usr/local/bin/winsession in the lab chroot: one session of Windows programs
# on the panel. Xorg starts on the framebuffer (xstart), the program runs on V3D, and the session lasts
# until every Windows process has exited or Xorg has stopped (Ctrl+Alt+Backspace); then Wine and Xorg are
# stopped. D: is /mnt/d (the installer folder, bound by run.sh); each USB stick bound under /media is the
# next letter from E:. Program output goes to /root/session.log, capped.
#   winsession play <id>             the tile <id> of the Windows Games folder (winentries), then record
#                                    the tile's screen size (screen_record)
#   winsession install               Wine's file browser on D:, reporting Windows 98 (Windows 10 to Inno
#                                    Setup 5.5 and later installers); afterwards the folder is made again
#   winsession run <directory under C:\> <program>.exe [<argument>...]
#   winsession stop                  stop Wine and Xorg
APPS=/ludbox/apps
DRIVE_C=/root/.wine/drive_c
LOG=/root/session.log
VERSION_OLD=/tmp/winsession-version
INNO_KEYS=/root/winsession-inno

stop() {
    wineserver -k 2>/dev/null
    if pkill -x Xorg 2>/dev/null; then
        i=0
        while pgrep -x Xorg >/dev/null && [ "$i" -lt 20 ]; do
            sleep 0.5
            i=$((i + 1))
        done
    fi
}

drives() {
    d=/root/.wine/dosdevices
    ln -sfn /mnt/d "$d/d:"
    rm -f "$d/e:" "$d/f:" "$d/g:" "$d/h:"
    set -- e f g h
    for m in /media/usb*; do
        if [ "$#" -gt 0 ] && mountpoint -q "$m"; then
            ln -sfn "$m" "$d/$1:"
            shift
        fi
    done
}

# session <command>...: run the command under VirtualGL in the current directory and wait for the end.
session() {
    stop
    : > "$LOG"
    xstart >> "$LOG" 2>&1 || return 1
    drives
    (
        while pgrep -x Xorg >/dev/null; do
            sleep 1
        done
        wineserver -k 2>/dev/null
    ) &
    watch=$!
    # The pipe stays open until the last Windows process exits, and the cap stops an error loop.
    DISPLAY=:0 WINEDEBUG=-all /opt/VirtualGL/bin/vglrun -d egl "$@" 2>&1 | head -c 50000000 >> "$LOG"
    wineserver -w 2>/dev/null
    kill "$watch" 2>/dev/null
    stop
}

# The programs and shortcuts of drive C:, for winentries new.
snapshot() {
    find "$DRIVE_C" -path "$DRIVE_C/windows" -prune -o \( -iname '*.exe' -o -iname '*.lnk' \) -print 2>/dev/null \
        | sort > "$1"
}

# screen_record <id>: the tile's screen for its next sessions, <id>.screen ("<width>x<height>", read by
# win.sh). Wine offers a program the display modes that fit the screen, so the screen holds the largest
# desktop the session saw (xstart): 5:3 like the unit's 800x480, the width a multiple of 8. It only grows,
# because a later session may end before the program sets its mode.
screen_record() {
    max=$(cat /tmp/xstart-desktop 2>/dev/null) || return 0
    w=${max% *}
    h=${max#* }
    old=$(cat "$APPS/$1.screen" 2>/dev/null) || old=
    if printf '%s' "$old" | grep -qxE '[0-9]+x[0-9]+'; then
        if [ "${old%x*}" -gt "$w" ]; then
            w=${old%x*}
        fi
        if [ "${old#*x}" -gt "$h" ]; then
            h=${old#*x}
        fi
    fi
    if [ "$h" -lt 480 ]; then
        h=480
    fi
    sw=$(( (h * 5 + 2) / 3 ))
    if [ "$w" -gt "$sw" ]; then
        sw=$w
    fi
    if [ "$sw" -lt 800 ]; then
        sw=800
    fi
    echo "$(( (sw + 7) / 8 * 8 ))x$h" > "$APPS/$1.screen"
}

# version_restore: the prefix's Windows version from before the install session, as `reg query` printed it to
# VERSION_OLD; none there means the prefix had no version of its own.
version_restore() {
    old=$(tr -d '\r' 2>/dev/null < "$VERSION_OLD" | awk '$1 == "Version" { print $3 }')
    if [ -n "$old" ]; then
        WINEDEBUG=-all wine reg add 'HKCU\Software\Wine' /v Version /d "$old" /f >> "$LOG" 2>&1
    else
        WINEDEBUG=-all wine reg delete 'HKCU\Software\Wine' /v Version /f >> "$LOG" 2>&1
    fi
    wineserver -w
}

# inno_defaults: Inno Setup refuses Windows 9x from 5.5.0 on, so each such installer on D: or a stick, and the
# <name>.tmp it starts, report Windows 10 through AppDefaults while the session reports Windows 98. The setup
# data is in the installer's first MiB, or in <name>-0.bin next to an installer built without the setup
# loader. The keys go by file name, so they last only for the session (INNO_KEYS, inno_clear).
inno_defaults() {
    inno_clear
    find /mnt/d /media/usb* -maxdepth 3 -type f -iname '*.exe' 2>/dev/null | while IFS= read -r f; do
        for s in "$f" "${f%.*}-0.bin"; do
            v=$(head -c 1048576 "$s" 2>/dev/null | grep -a -o -m 1 -E 'Inno Setup Setup Data \([0-9]+\.[0-9]+' \
                | head -n 1)
            if [ -n "$v" ]; then
                break
            fi
        done
        v=${v##*\(}
        if [ -z "$v" ]; then
            continue
        fi
        major=${v%%.*}
        minor=${v#*.}
        if [ "$major" -gt 5 ] || { [ "$major" -eq 5 ] && [ "$minor" -ge 5 ]; }; then
            n=$(basename "$f")
            for k in "$n" "${n%.*}.tmp"; do
                echo "$k" >> "$INNO_KEYS"
                WINEDEBUG=-all wine reg add "HKCU\\Software\\Wine\\AppDefaults\\$k" /v Version /d win10 /f \
                    > /dev/null < /dev/null
            done
        fi
    done
    wineserver -w
}

# inno_clear: remove the versions that inno_defaults set, also those of a session that ended early.
inno_clear() {
    if [ ! -f "$INNO_KEYS" ]; then
        return 0
    fi
    sort -u "$INNO_KEYS" | while IFS= read -r k; do
        WINEDEBUG=-all wine reg delete "HKCU\\Software\\Wine\\AppDefaults\\$k" /v Version /f \
            >> "$LOG" 2>&1 < /dev/null
    done
    rm -f "$INNO_KEYS"
    wineserver -w
}

case ${1:-} in
play)
    case ${2:-} in
    "" | *[!a-z0-9-]*)
        echo "winsession: bad tile id '${2:-}'" >&2
        exit 2
        ;;
    esac
    run=$APPS/$2.run
    if [ ! -f "$run" ]; then
        echo "winsession: no tile $2" >&2
        exit 1
    fi
    { IFS= read -r kind; IFS= read -r path; } < "$run"
    case $kind in
    lnk)
        cd /root && session wine start /wait /unix "$path"
        ;;
    exe)
        cd "$(dirname "$path")" && session wine "$(basename "$path")"
        ;;
    *)
        echo "winsession: $run has kind '$kind'" >&2
        exit 1
        ;;
    esac
    screen_record "$2"
    ;;
install)
    before=/tmp/winsession-before
    snapshot "$before"
    # Installers of the 9x era can stop silently after their first dialog while Wine reports an NT version, so
    # the session reports Windows 98, and the prefix's own version comes back afterwards (version_restore).
    rm -f "$VERSION_OLD"
    inno_defaults
    cd /root && session sh -c "wine reg query 'HKCU\\Software\\Wine' /v Version > $VERSION_OLD 2>/dev/null; \
        wine reg add 'HKCU\\Software\\Wine' /v Version /d win98 /f >/dev/null && exec wine explorer 'D:\\'"
    version_restore
    inno_clear
    winentries new "$before"
    ;;
run)
    if [ $# -lt 3 ]; then
        echo "usage: winsession run <directory under C:\\> <program>.exe [<argument>...]" >&2
        exit 2
    fi
    dir=$2
    exe=$3
    shift 3
    cd "$DRIVE_C/$dir" && session wine "$exe" "$@"
    ;;
stop)
    stop
    ;;
*)
    echo "usage: winsession play <id> | install | run <directory> <program>.exe [<argument>...] | stop" >&2
    exit 2
    ;;
esac
