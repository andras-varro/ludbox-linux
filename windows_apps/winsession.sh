#!/bin/sh
# winsession.sh - installed as /usr/local/bin/winsession in the lab chroot: one session of Windows programs
# on the panel. Xorg is already running on the framebuffer, started as root by `run.sh --x` (xstart); the
# session and every X client are the wine account's. The program runs on V3D, and the session lasts
# until every Windows process has exited or Xorg has stopped (Ctrl+Alt+Backspace); then Wine is stopped and
# run.sh stops Xorg. D: is /mnt/d (the installer folder, bound by run.sh); each USB stick bound under /media is the
# next letter from E:; CD drives start at I: (wincd). Program output goes to $HOME/session.log (the wine home), capped.
#   winsession play <id>             the tile <id> of the Wine Cellar folder (winentries) with its discs
#                                    (<id>.cd) in the CD drives, the Desktop shortcuts held (winentries
#                                    hide) and its program's OpenGL extension year (<id>.gl, wingl), then
#                                    set or remove its own Windows version (<id>.winver, version_apply), then
#                                    set DirectSound's cheaper resampler for the session when <id>.audio says so (audio_apply), then
#                                    record the tile's screen size (screen_record)
#   winsession install               Wine's file browser on D:, reporting Windows ME (Windows 10 to Inno
#                                    Setup 5.5 and later installers and the programs they carry), with an
#                                    empty CD drive I: (a disc cannot be changed once Wine runs); afterwards
#                                    the folder is made again, and the new tiles keep the session's discs
#   winsession files                 Wine's file browser on C:, a normal session (no Windows ME, no installer scan)
#   winsession uninstall             Wine's Add/Remove Programs list, whose Remove runs a program's own
#                                    uninstaller; afterwards the folder is made again
#   winsession run <directory under C:\> <program>.exe [<argument>...]
#   winsession stop                  stop Wine (run.sh --x or --xstop stops Xorg)
APPS=/ludbox/apps
DRIVE_C=$HOME/.wine/drive_c
LOG=$HOME/session.log
VERSION_OLD=/tmp/winsession-version
INNO_KEYS=$HOME/winsession-inno
VERKEYS=$HOME/winver-keys
AUDIOMARK=$HOME/winver-keys.audio
INSTALL_MARK=/tmp/winsession-install
DESKTOP_MAX=/tmp/xstart-desktop

# stop_wine: the start-of-session cleanup (no disc is touched: run.sh --cd drives made the drives just before).
stop_wine() {
    rm -f "$INSTALL_MARK"
    wineserver -k 2>/dev/null
}

# stop: the end of a session, which also unlinks the discs (the unmount is run.sh --cd eject).
stop() {
    stop_wine
    wincd eject
}

drives() {
    d=$HOME/.wine/dosdevices
    ln -sfn /mnt/d "$d/d:"
    rm -f "$d/e:" "$d/f:" "$d/g:" "$d/h:"
    set -- e f g h
    for m in /media/usb*; do
        if [ "$#" -gt 0 ] && mountpoint -q "$m"; then
            ln -sfn "$m" "$d/$1:"
            shift
        fi
    done
    # The CD drives (I: on) were mounted by run.sh --cd (root) before this session and linked by wincd link.
}

# Wine resizes its virtual desktop to the display mode a program sets, and with no window manager the
# window stays in the screen's top-left corner. While this Xorg runs, a desktop that fits the screen is
# kept centred.
centre_desktops() {
    mw=0
    mh=0
    seen=
    while xset q >/dev/null 2>&1; do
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

# fit_desktop: the Wine desktop (Explorer\Desktops Default, 800x480 from prefix.reg) is the size of the X screen at
# every start, whether win.sh set the tile's size with xrandr, xrandr refused it, or no size was chosen: a bottle
# keeps the size of an earlier session otherwise, and a desktop larger than the screen hangs off it. The size is
# compared with the bottle's own user.reg (written when the wineserver that stop_wine ended exited), so each bottle is
# written once and a changed screen size is written again. The root window gets an arrow pointer where xsetroot is installed.
fit_desktop() {
    if command -v xsetroot >/dev/null 2>&1; then
        DISPLAY=:0 xsetroot -cursor_name left_ptr 2>/dev/null
    fi
    geo=$(DISPLAY=:0 xdotool getdisplaygeometry 2>/dev/null) || geo=
    case $geo in
    [0-9]*" "[0-9]*) want=${geo% *}x${geo#* } ;;
    *) return 0 ;;
    esac
    if sed -n '/^\[Software\\\\Wine\\\\Explorer\\\\Desktops\]/,/^$/p' "$HOME/.wine/user.reg" 2>/dev/null \
        | grep -qx "\"Default\"=\"$want\""; then
        return 0
    fi
    WINEDEBUG=-all wine reg add 'HKCU\Software\Wine\Explorer\Desktops' /v Default /d "$want" /f >> "$LOG" 2>&1 < /dev/null
}

# x_wait: the X server run.sh --x started answers this account (up to 30 s).
x_wait() {
    i=0
    while [ "$i" -lt 30 ]; do
        if DISPLAY=:0 xset q >/dev/null 2>&1; then
            return 0
        fi
        sleep 1
        i=$((i + 1))
    done
    echo "winsession: no X server on :0 (run it through run.sh --x)" >&2
    return 1
}

# session <command>...: run the command (under VirtualGL unless the X server has GPU GL) in the current directory and
# wait for the end.
session() {
    stop_wine
    : > "$LOG"
    x_wait >> "$LOG" 2>&1 || return 1
    # A 16-bit program's first session (win.sh had no marker yet) is on the unit's or the probe size: switch it now,
    # unless the X screen already has the size. fit_desktop below then sizes the Wine desktop to it.
    if [ -n "${W16_SCREEN:-}" ] && [ "$(DISPLAY=:0 xdotool getdisplaygeometry 2>/dev/null | tr ' ' x)" != "$W16_SCREEN" ]; then
        DISPLAY=:0 xrandr -s "$W16_SCREEN" >> "$LOG" 2>&1 || echo "winsession: $W16_SCREEN is not a display mode, the session keeps the current one" >> "$LOG"
    fi
    fit_desktop
    DISPLAY=:0 centre_desktops </dev/null >/dev/null 2>&1 &
    drives
    (
        while pgrep -x Xorg >/dev/null; do
            sleep 1
        done
        wineserver -k 2>/dev/null
    ) &
    watch=$!
    # The pipe stays open until the last Windows process exits, and the cap stops an error loop. The frame is
    # read back off the program's rendering thread (virtualgl-async-readback.patch) unless VGL_READBACK is set.
    # An X server that renders GL on the GPU itself (KMS, glamor and DRI3) needs no VirtualGL; on fbdev the
    # server's GL is software only.
    vgl="/opt/VirtualGL/bin/vglrun -d egl"
    case $(DISPLAY=:0 glxinfo -B 2>/dev/null | sed -n 's/^OpenGL renderer string: //p') in
    "" | *llvmpipe* | *softpipe*) ;;
    *) vgl= ;;
    esac
    # V3D's OpenGL driver copies one texture into another on the CPU, de-tiling and re-tiling every pixel, and
    # wined3d copies surfaces of one format with glCopyImageSubData whenever GL_ARB_copy_image is offered;
    # without the extension it copies them with a framebuffer blit on the GPU. A caller's own override, even an
    # empty one, replaces this one.
    DISPLAY=:0 WINEDEBUG=-all VGL_READBACK="${VGL_READBACK:-async}" \
        MESA_EXTENSION_OVERRIDE="${MESA_EXTENSION_OVERRIDE--GL_ARB_copy_image}" \
        $vgl "$@" 2>&1 | head -c 50000000 >> "$LOG"
    wineserver -w 2>/dev/null
    kill "$watch" 2>/dev/null
    stop
}

# gl_year <year>: the program sees only the OpenGL extensions up to that year (wingl); an empty year sets no limit.
gl_year() {
    if [ -n "$1" ]; then
        export MESA_EXTENSION_MAX_YEAR="$1"
    fi
}

# The programs and shortcuts of drive C:, for winentries new.
snapshot() {
    find "$DRIVE_C" -path "$DRIVE_C/windows" -prune -o \( -iname '*.exe' -o -iname '*.lnk' \) -print 2>/dev/null \
        | sort > "$1"
}

# is_win16 <file>: success for a 16-bit Windows program, an MZ file whose header at e_lfanew (the 4 bytes at offset 60)
# starts "NE". A PE, an LE/LX (DOS extender) or a DOS program is not one; a missing file is not one.
# shellcheck disable=SC2086  # the od output is split into words on purpose
is_win16() {
    [ -f "$1" ] || return 1
    f=$1
    b=$(od -An -v -tx1 -j0 -N2 "$f" 2>/dev/null)
    set -- $b
    [ "$*" = "4d 5a" ] || return 1
    b=$(od -An -v -tu1 -j60 -N4 "$f" 2>/dev/null)
    set -- $b
    [ $# -eq 4 ] || return 1
    off=$(( $1 + $2 * 256 + $3 * 65536 + $4 * 16777216 ))
    b=$(od -An -v -tx1 -j"$off" -N2 "$f" 2>/dev/null)
    set -- $b
    [ "$*" = "4e 45" ]
}

# win16_record <id> <program>: <id>.w16 holds "16" while the tile's program is a 16-bit one (read by win.sh, which gives
# such a tile WIN16_SCREEN when it has no <id>.size) and is absent otherwise. A shortcut tile whose program is not known
# this session (<program> empty, the answer is cached) keeps its file. Only a tile with no <id>.size of its own is
# switched here on its first session, before win.sh could know: the display mode changes once, before Wine starts.
win16_record() {
    [ -n "$2" ] || return 0
    if is_win16 "$2"; then
        echo 16 > "$APPS/$1.w16"
        if [ ! -f "$APPS/$1.size" ]; then
            W16_SCREEN=1024x768
        fi
    else
        rm -f "$APPS/$1.w16"
    fi
}

# screen_record <id>: the tile's screen for its next sessions, <id>.screen ("<width>x<height>", read by
# win.sh). Wine offers a program the display modes that fit the screen, so the screen holds the largest
# desktop the session saw (centre_desktops): 5:3 like the unit's 800x480, the width a multiple of 8. It only grows,
# because a later session may end before the program sets its mode.
screen_record() {
    max=$(cat $DESKTOP_MAX 2>/dev/null) || return 0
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

# version_apply <id> <program>: the tile's own Windows version (<id>.winver, a Wine name such as win98, written by the
# Control Panel's Game settings page) as an AppDefaults key named by the program's full path (path_key; C: for
# drive_c), set at each start. No file, or a name outside the list, is the common version: the key this tile set
# last time (recorded in VERKEYS/<id>) is removed. Each change waits for the wineserver to exit (it saves the registry then; the next
# session start kills it). The file is the wine account's own and read as data only.
version_apply() {
    id=$1
    prog=$2
    want=$(head -c 16 "$APPS/$id.winver" 2>/dev/null | tr -d '\r\n')
    case $want in
    win95 | win98 | winme | win2k | winxp | win7 | win10) ;;
    *) want= ;;
    esac
    rec=$VERKEYS/$id
    old=$(head -n 1 "$rec" 2>/dev/null)
    key=
    if [ -n "$want" ] && [ -n "$prog" ]; then
        case $prog in
        "$DRIVE_C"/*) key=c:${prog#"$DRIVE_C"} ;;
        *) key=$(path_key "$prog") || key= ;;
        esac
        if [ -z "$key" ]; then
            echo "version_apply: no drive path for $prog" >> "$LOG"
        fi
    fi
    if [ -n "$old" ] && [ "$old" != "$key" ]; then
        WINEDEBUG=-all wine reg delete "HKCU\\Software\\Wine\\AppDefaults\\$old" /v Version /f >> "$LOG" 2>&1
        wineserver -w
        rm -f "$rec"
    fi
    if [ -n "$key" ]; then
        WINEDEBUG=-all wine reg add "HKCU\\Software\\Wine\\AppDefaults\\$key" /v Version /d "$want" /f >> "$LOG" 2>&1
        wineserver -w
        mkdir -p "$VERKEYS" && echo "$key" > "$rec"
    fi
}

# audio_apply <id>: FAST SOUND MIXING. With <id>.audio holding resampler=linear (written by the Control Panel's Game
# settings page) the bottle's DirectSound Resampler is linear for this session: a shortcut tile runs one program that
# starts another, and AppDefaults is keyed by file name, so only the bottle-wide key reaches the one that plays sound.
# AUDIOMARK records that the value is set, so a session killed before audio_clear is cleaned at the next start, and a
# tile that never used it makes no registry call. The file is the wine account's own and read as data only.
audio_apply() {
    if [ "$(head -c 32 "$APPS/$1.audio" 2>/dev/null | tr -d '\r\n')" = resampler=linear ]; then
        WINEDEBUG=-all wine reg add 'HKCU\Software\Wine\DirectSound' /v Resampler /d linear /f >> "$LOG" 2>&1 < /dev/null
        wineserver -w
        : > "$AUDIOMARK"
    else
        audio_clear
    fi
}

# audio_clear: remove the Resampler value if this script set it (also the end of a session).
audio_clear() {
    if [ -f "$AUDIOMARK" ]; then
        WINEDEBUG=-all wine reg delete 'HKCU\Software\Wine\DirectSound' /v Resampler /f >> "$LOG" 2>&1 < /dev/null
        wineserver -w
        rm -f "$AUDIOMARK"
    fi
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

# inno_defaults: Inno Setup refuses Windows 9x from 5.5.0 on, so while the session reports Windows ME,
# AppDefaults report Windows 10 for each such installer on D:, a stick or a mounted disc (inno_scan), and the
# <name>.tmp it starts, and for each program in its file list (innoextract) with its <name>.tmp, since an
# installer can unpack a further Inno Setup installer and run it. The setup data is in the installer's first
# MiB, or in <name>-0.bin next to an installer built without the setup loader. The installer's key is named by
# its full path (path_key, wine-ntdll-version-path.patch), because installers of every kind share names such as
# setup.exe; the others go by file name. A key that has a version of its own keeps it. The keys last only for
# the session (INNO_KEYS, inno_clear).
# A disc inserted while the session runs is scanned by `winsession inno-scan` (from wincd insert).
inno_defaults() {
    inno_clear
    inno_scan /mnt/d /media/usb* /mnt/cd/*
}

# path_key <file>: the AppDefaults key of a file on a drive whose dosdevices link is a folder: its Windows path
# with / for \ (d:/folder/setup.exe), as Wine sees a program started from that drive. Fails for another file,
# and for a key over the registry's 255 characters.
path_key() {
    for l in "$HOME"/.wine/dosdevices/?:; do
        t=$(readlink "$l") || continue
        case $1 in
        "$t"/*)
            k=$(basename "$l")${1#"$t"}
            if [ "${#k}" -le 255 ]; then
                printf '%s\n' "$k"
                return 0
            fi
            ;;
        esac
    done
    return 1
}

# inno_scan <directory>...: the Inno Setup 5.5 and later installers under the directories (three levels deep)
# get the Windows 10 version from inno_defaults' rule; their keys are appended to INNO_KEYS, and only the new
# ones are imported, without waiting for the wineserver (inside a live session it never returns).
inno_scan() {
    keys=/tmp/winsession-inno-keys
    list=/tmp/winsession-inno-list
    held=/tmp/winsession-inno-held
    new=/tmp/winsession-inno-new
    : > "$keys"
    find "$@" -maxdepth 3 -type f -iname '*.exe' 2>/dev/null | while IFS= read -r f; do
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
            b=$(basename "$f")
            if ! path_key "$f" >> "$keys"; then
                echo "inno_defaults: no drive path for $b" >> "$LOG"
            fi
            echo "${b%.*}.tmp" >> "$keys"
            if ! innoextract -l "$f" > "$list" 2>&1; then
                echo "inno_defaults: no file list from $b" >> "$LOG"
            fi
            grep -o -i -E '"[^"]*\.exe"' "$list" | tr -d '"' | sed -e 's#.*/##' -e p -e 's/\.[^.]*$/.tmp/' >> "$keys"
        fi
    done
    if [ ! -s "$keys" ]; then
        return 0
    fi
    rm -f /tmp/winsession-inno.reg
    WINEDEBUG=-all wine reg export 'HKCU\Software\Wine\AppDefaults' 'Z:\tmp\winsession-inno.reg' /y \
        > /dev/null 2>&1 < /dev/null
    tr -d '\r\000' < /tmp/winsession-inno.reg 2>/dev/null | awk '
        /^\[/ { k = $0; sub(/^\[HKEY_CURRENT_USER\\Software\\Wine\\AppDefaults\\/, "", k); sub(/\]$/, "", k); next }
        /^"Version"=/ && k !~ /\\/ { print tolower(k) }' > "$held"
    tr '[:upper:]' '[:lower:]' < "$keys" | sort -u | grep -v -x -F -f "$held" > "$new"
    if [ ! -s "$new" ]; then
        return 0
    fi
    cat "$new" >> "$INNO_KEYS"
    inno_import '"win10"' "$new"
}

# inno_clear: remove the versions that inno_scan set, also those of a session that ended early.
inno_clear() {
    if [ ! -f "$INNO_KEYS" ]; then
        return 0
    fi
    inno_import - "$INNO_KEYS"
    rm -f "$INNO_KEYS"
}

# inno_import <data> <file>: one registry import that sets Version to <data> ("win10", or - to remove it) under
# AppDefaults for each name in <file>. It waits for the wineserver to exit unless INNO_LIVE is set: that is
# for a wineserver that serves the running session, which never exits.
inno_import() {
    if [ ! -s "$2" ]; then
        return 0
    fi
    {
        echo REGEDIT4
        while IFS= read -r k; do
            printf '\n[HKEY_CURRENT_USER\\Software\\Wine\\AppDefaults\\%s]\n"Version"=%s\n' "$k" "$1"
        done < "$2"
    } > /tmp/winsession-inno.reg
    WINEDEBUG=-all wine reg import 'Z:\tmp\winsession-inno.reg' >> "$LOG" 2>&1 < /dev/null
    if [ -z "${INNO_LIVE:-}" ]; then
        wineserver -w
    fi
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
    lnk | exe) ;;
    *)
        echo "winsession: $run has kind '$kind'" >&2
        exit 1
        ;;
    esac
    path=$(winentries hide "$path") || exit 1
    # Finding a shortcut's program starts Wine (winentries target), so the tile keeps its year in <id>.gl until
    # the shortcut or the program is newer. The tile's Windows version needs the same program, and only a tile with
    # a version of its own (or one set last time) pays for it.
    gl=$APPS/$2.gl
    prog=
    if [ "$kind" = lnk ]; then
        if [ ! -f "$gl" ] || [ -n "$(find "$path" -newer "$gl")" ] || [ -f "$APPS/$2.winver" ] || [ -f "$VERKEYS/$2" ]; then
            prog=$(winentries target "$path")
        fi
    else
        prog=$path
    fi
    if [ ! -f "$gl" ] || [ -n "$(find "$path" -newer "$gl")" ]; then
        {
            if [ -n "$prog" ]; then
                wingl year "$prog"
            fi
        } > "$gl"
    fi
    version_apply "$2" "$prog"
    audio_apply "$2"
    win16_record "$2" "$prog"
    gl_year "$(cat "$gl")"
    if [ "$kind" = lnk ]; then
        cd "$HOME" && session wine start /wait /unix "$path"
    else
        cd "$(dirname "$path")" && session wine "$(basename "$path")"
    fi
    audio_clear
    winentries show
    screen_record "$2"
    ;;
install)
    before=/tmp/winsession-before
    snapshot "$before"
    # Installers of the 9x era can stop silently after their first dialog while Wine reports an NT version, and
    # an InstallScript installer refuses Windows 95, 98 and NT 4, so the session reports Windows ME, and the
    # prefix's own version comes back afterwards (version_restore).
    # A session killed before version_restore leaves the prefix at winme and its saved original here: keep that
    # file, so a second install never records winme as the prefix's own version.
    # The drive links come first: path_key names each installer by them.
    drives
    inno_defaults
    # The Install tile's settings page may have chosen a version (install.winver): that is the session's instead of winme.
    sver=$(head -c 16 "$APPS/install.winver" 2>/dev/null | tr -d '\r\n')
    case $sver in
    win95 | win98 | winme | win2k | winxp | win7 | win10) ;;
    *) sver=winme ;;
    esac
    # The marker is made inside the session, because session's stop removes it, at the start and at the end.
    cd "$HOME" && session sh -c ": > $INSTALL_MARK; [ -e $VERSION_OLD ] || wine reg query 'HKCU\\Software\\Wine' /v Version > $VERSION_OLD 2>/dev/null; \
        wine reg add 'HKCU\\Software\\Wine' /v Version /d $sver /f >/dev/null && exec wine explorer 'D:\\'"
    version_restore
    rm -f "$VERSION_OLD"
    inno_clear
    discs=/tmp/winsession-discs
    wincd discs > "$discs"
    winentries new "$before" "$discs"
    ;;
uninstall)
    cd "$HOME" && session wine uninstaller
    winentries
    ;;
files)
    # Programs run from here (set-up tools, a replaced program) can leave shortcuts: the folder is made again.
    cd "$HOME" && session wine explorer "C:\\"
    winentries
    ;;
run)
    if [ $# -lt 3 ]; then
        echo "usage: winsession run <directory under C:\\> <program>.exe [<argument>...]" >&2
        exit 2
    fi
    dir=$2
    exe=$3
    shift 3
    gl_year "$(wingl year "$DRIVE_C/$dir/$exe")"
    cd "$DRIVE_C/$dir" && session wine "$exe" "$@"
    ;;
stop)
    stop
    ;;
inno-scan)
    # From wincd insert, inside a running session: only an install session reports Windows ME.
    shift
    if [ -f "$INSTALL_MARK" ] && [ $# -gt 0 ]; then
        INNO_LIVE=1
        inno_scan "$@"
    fi
    ;;
*)
    echo "usage: winsession play <id> | install | uninstall | files | run <directory> <program>.exe [<argument>...] | stop" >&2
    exit 2
    ;;
esac
