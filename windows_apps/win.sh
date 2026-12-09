#!/bin/sh
# win.sh - the unit's side of the Windows Games folder: one session of Windows programs on the panel,
# started from a tile of the folder (folder.sh). The launcher waits for it and has released the
# framebuffer and the input devices. USB sticks are mounted (arca-storage) and bound into the chroot,
# the session runs there (winsession), and on exit Wine, Xorg and the binds are stopped. A tile's session
# runs on a framebuffer of the size in its <id>.screen (winsession records it), and on PROBE_SCREEN when
# there is none yet; the launcher puts the unit's size back when it takes the framebuffer again. An install
# or uninstall session keeps the unit's size. setup.sh installs it as <lab>/win.sh. WINLAB names the lab directory
# (default /home/root/winlab).
# Usage: win.sh play <tile id> | win.sh install | win.sh uninstall
LAB="${WINLAB:-/home/root/winlab}"
R=$LAB/root
PROBE_SCREEN=1280x768
screen=

case ${1:-} in
play)
    case ${2:-} in
    "" | *[!a-z0-9-]*)
        echo "win.sh: bad tile id '${2:-}'" >&2
        exit 2
        ;;
    esac
    cmd="winsession play $2"
    screen=$(cat "$R/ludbox/apps/$2.screen" 2>/dev/null) || screen=
    if ! printf '%s' "$screen" | grep -qxE '[0-9]+x[0-9]+'; then
        screen=$PROBE_SCREEN
    fi
    ;;
install)
    cmd="winsession install"
    ;;
uninstall)
    cmd="winsession uninstall"
    ;;
*)
    echo "usage: win.sh play <tile id> | win.sh install | win.sh uninstall" >&2
    exit 2
    ;;
esac

binds=
restore() {
    "$LAB/run.sh" "winsession stop"
    for m in $binds; do
        umount "$R$m" 2>/dev/null || umount -l "$R$m"
    done
}
trap restore EXIT
trap 'exit 130' INT TERM HUP

/usr/sbin/arca-storage mount >/dev/null 2>&1
while IFS= read -r m; do
    if [ -n "$m" ] && ! grep -qF " $R$m " /proc/mounts && mkdir -p "$R$m" && mount --bind "$m" "$R$m"; then
        binds="$binds $m"
    fi
done <<EOF
$(awk '$2 ~ "^/media/usb[0-9]+$" { print $2 }' /proc/mounts)
EOF
if [ -n "$screen" ] && ! fbset -g "${screen%x*}" "${screen#*x}" "${screen%x*}" "${screen#*x}" 32; then
    echo "win.sh: the framebuffer refused $screen" >&2
    exit 1
fi
"$LAB/run.sh" "$cmd"
