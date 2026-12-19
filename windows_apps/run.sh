#!/bin/sh
# run.sh - run a command inside the lab chroot as the wine account (never as root), mounting the kernel
# filesystems, the wine home, the installer folder and the sticks once. The command enters the chroot
# through /opt/games/arca_priv wine-exec, which drops root before any Windows code runs. D: is /mnt/d in
# the chroot, the default user's data/windows folder. setup.sh installs it as <lab>/run.sh. WINLAB names the
# lab directory (default /home/root/winlab).
# Usage: run.sh "<command>"            as the wine account
#        run.sh --x "<command>"        the same, with Xorg on the framebuffer for the command: Xorg is the one
#                                      process started as root (xstart, in the chroot, before the command) and is
#                                      stopped when the command ends; every X client is the wine account's
#        run.sh --xstop "<command>"    the same without starting Xorg: only the stop afterwards (a session that
#                                      was cut short; win.sh and play.sh end through it)
#        run.sh --root "<command>"     as root in the chroot (setup.sh only: packages and builds; no Windows code)
R="${WINLAB:-/home/root/winlab}/root"
HELPER=${ARCA_PRIV:-/opt/games/arca_priv}
ROOTMODE=
XMODE=
case "${1:-}" in
--root)
    ROOTMODE=1
    shift
    ;;
--x | --xstop)
    XMODE=$1
    shift
    ;;
esac
# shellcheck source=/dev/null
. "${ARCA_USER_SH:-/usr/lib/arca/user.sh}"
WINE_HOME=${WINE_HOME:-$ARCA_WINE_HOME}
if [ ! -x "$R/bin/sh" ]; then
    echo "run.sh: no chroot at $R" >&2
    exit 1
fi
grep -q " $R/proc " /proc/mounts || mount -t proc proc "$R/proc"
grep -q " $R/sys " /proc/mounts || mount -t sysfs sys "$R/sys"
grep -q " $R/dev " /proc/mounts || mount --bind /dev "$R/dev"
grep -q " $R/dev/pts " /proc/mounts || mount -t devpts devpts "$R/dev/pts"
grep -q " $R/dev/shm " /proc/mounts || { mkdir -p "$R/dev/shm" && mount -t tmpfs -o mode=1777 shm "$R/dev/shm"; }
grep -q " $R/tmp " /proc/mounts || mount -t tmpfs -o mode=1777 tmp "$R/tmp"
# The unit's udev database: Xorg reads it to add a keyboard or mouse plugged in during a session.
if [ -d /run/udev ]; then
    grep -q " $R/run/udev " /proc/mounts || { mkdir -p "$R/run/udev" && mount --bind /run/udev "$R/run/udev"; }
fi
# The unit's system bus: the chroot's ALSA Bluetooth plugin (libasound2-plugin-bluez) talks to the unit's
# bluealsa over it when win.sh routes Wine's sound to a headset.
if [ -d /run/dbus ]; then
    grep -q " $R/run/dbus " /proc/mounts || { mkdir -p "$R/run/dbus" && mount --bind /run/dbus "$R/run/dbus"; }
fi
# bind_owned <base> <name> <target> <user>: bind <base>/<name> onto <target>, but only a real directory that <user>
# owns and that no link leads to (the user can rename it away and put a link in its place, and mount --bind follows
# a link as root). The path is resolved with pwd -P and must equal the base's own resolution plus the name; the
# bind is made on that resolved path, and afterwards the mounted directory must be the very inode checked. The
# one race left is a swap between the check and the mount: it ends in the mounted inode differing, and the mount
# is undone and refused, so a link is never left bound.
bind_owned() {
    bo_src=$1/$2
    grep -q " $3 " /proc/mounts && return 0
    [ -d "$bo_src" ] && [ ! -L "$bo_src" ] || return 1
    bo_base=$(cd -P "$1" 2>/dev/null && pwd -P) || return 1
    bo_real=$(cd -P "$bo_src" 2>/dev/null && pwd -P) || return 1
    [ "$bo_real" = "$bo_base/$2" ] || { echo "run.sh: $bo_src is not where it should be, not mounted" >&2; return 1; }
    [ "$(stat -c %u "$bo_real" 2>/dev/null)" = "$(id -u "$4" 2>/dev/null)" ] || { echo "run.sh: $bo_src is not owned by $4, not mounted" >&2; return 1; }
    bo_ino=$(stat -c %d:%i "$bo_real" 2>/dev/null) || return 1
    mkdir -p "$3" && mount --bind "$bo_real" "$3" || return 1
    if [ "$(stat -L -c %d:%i "$3" 2>/dev/null)" != "$bo_ino" ]; then
        umount "$3" 2>/dev/null
        echo "run.sh: $bo_src changed while it was mounted, unmounted" >&2
        return 1
    fi
}
# wsh <command>: a shell command as the wine account (setup.sh's --root mode has no helper yet and no Windows code: plain sh).
wsh() {
    if [ -n "$ROOTMODE" ]; then sh -c "$1"; else "$HELPER" wine-exec / "$1"; fi
}
# wine_read <file> <bytes>: at most <bytes> of a regular, non-link file, read AS the wine account (the helper drops
# root first). A link, a FIFO or a missing file gives nothing and never blocks; root does not open the file.
# The twin of wine_read in win.sh (they are installed apart, so each carries its own copy).
wine_read() {
    f=$(printf '%s' "$1" | sed "s/'/'\\\\''/g")
    wsh "[ -f '$f' ] && [ ! -L '$f' ] && head -c $2 '$f'"
}
# wine_same <root file> <wine file>: true when the wine account's regular, non-link file holds the same bytes as
# the root-owned one. The compare runs as the wine account, so root never opens the wine-side file.
wine_same() {
    a=$(printf '%s' "$1" | sed "s/'/'\\\\''/g")
    b=$(printf '%s' "$2" | sed "s/'/'\\\\''/g")
    wsh "[ -f '$b' ] && [ ! -L '$b' ] && cmp -s '$a' '$b'"
}
bind_owned "$ARCA_HOME" data/windows "$R/mnt/d" "$ARCA_USER"
# The wine home is bound at its own absolute path (the bottles and the links .wine, added and desktop-held
# resolve the same on the unit and in the chroot), and its apps folder, which the Control Panel writes too,
# is /ludbox/apps. Nothing in either is ever executed by root. The wine home is wine's to rename: both binds
# are made through bind_owned.
if [ -d "$WINE_HOME" ]; then
    bind_owned "$(dirname "$WINE_HOME")" "$(basename "$WINE_HOME")" "$R$WINE_HOME" "$ARCA_WINE_USER"
    bind_owned "$WINE_HOME" apps "$R/ludbox/apps" "$ARCA_WINE_USER"
fi
# The USB sticks: /media recursively, slave propagation, so a stick mounted later shows up inside while
# nothing mounted inside reaches the unit.
if [ -d /media ] && ! grep -q " $R/media " /proc/mounts; then
    mkdir -p "$R/media" && mount --rbind /media "$R/media" && mount --make-rslave "$R/media"
fi
# The chroot knows the wine account by number only until its passwd has the entry: Wine and ls want a name.
for f in passwd group; do
    grep -q "^$ARCA_WINE_USER:" "$R/etc/$f" 2>/dev/null || grep "^$ARCA_WINE_USER:" "/etc/$f" >> "$R/etc/$f" 2>/dev/null
done
# What runs inside: the wine account by default, root only for the setup.
# as_w <command...>: a prefix file operation as the wine account, with no chroot (the prefix path is the same on the unit).
as_w() {
    if [ -n "$ROOTMODE" ]; then "$@"; else "$HELPER" wine-exec / "$*"; fi
}
# chroot_root <command>: root in the chroot (setup.sh's --root mode, and Xorg's start and stop for --x: the one
# root process of a session, never a Windows program).
chroot_root() {
    chroot "$R" /usr/bin/env -i HOME=/root TERM=linux LANG=C.UTF-8 \
        PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin /bin/sh -c "$1"
}
chroot_run() {
    if [ -n "$ROOTMODE" ]; then
        chroot_root "$1"
    else
        "$HELPER" wine-exec "$R" "$1"
    fi
}
# A bottle restored from a backup has no links (arca-backup copies regular files only), so the drives of
# the prefix are made again here: C: and Z: always, D: the installer folder (winsession maps the sticks).
P=$R$WINE_HOME/.wine
if [ -d "$P/drive_c" ]; then
    as_w mkdir -p "$P/dosdevices"
    [ -L "$P/dosdevices/c:" ] || as_w ln -sfn ../drive_c "$P/dosdevices/c:"
    [ -L "$P/dosdevices/z:" ] || as_w ln -sfn / "$P/dosdevices/z:"
    [ -L "$P/dosdevices/d:" ] || as_w ln -sfn /mnt/d "$P/dosdevices/d:"
    [ -L "$P/dosdevices/com1" ] || as_w ln -sfn /dev/ttyS0 "$P/dosdevices/com1"
    # A bottle made before the component's registry defaults changed (or restored from a backup) imports
    # them once; the copy beside the prefix records which defaults it holds.
    REG=$R/usr/local/share/winlab/prefix.reg
    # The import waits (wineserver -w) until the registry is on disk, but only when no wineserver was up
    # before it: inside a running session the programs keep the server up, -w never returns and every
    # call hangs. A live server holds the registry and saves it when it exits, so there the import is
    # recorded without the wait. The check runs before the import, which starts a server of its own.
    WAITARG="&& wineserver -w"
    if cat /proc/[0-9]*/comm 2>/dev/null | grep -qx wineserver; then WAITARG=""; fi
    if [ -f "$REG" ] && ! wine_same "$REG" "$P/.arca-prefix.reg"; then
        chroot_run "WINEDEBUG=-all wine reg import 'Z:\\usr\\local\\share\\winlab\\prefix.reg' $WAITARG" \
            && as_w cp "$REG" "$P/.arca-prefix.reg"
    fi
    # 16-bit programs: otvdm in C:\otvdm and its winevdm.exe stand-in over Wine's in system32. Wine starts
    # every 16-bit program through system32\winevdm.exe, and wineboot --update can put Wine's own back, so
    # this runs on every entry: the shim is compared each time (one small file), the otvdm tree once per
    # component build (.arca-otvdm.id beside the prefix). Wine's original is kept once as winevdm.exe.wine.
    OT=$R/usr/local/share/winlab
    S32=$P/drive_c/windows/system32
    if [ -f "$OT/winevdm.exe" ] && [ -d "$S32" ]; then
        if ! wine_same "$OT/winevdm.exe" "$S32/winevdm.exe"; then
            [ -e "$S32/winevdm.exe.wine" ] || [ ! -e "$S32/winevdm.exe" ] || as_w cp -p "$S32/winevdm.exe" "$S32/winevdm.exe.wine"
            as_w cp "$OT/winevdm.exe" "$S32/winevdm.exe"
        fi
        if [ -d "$OT/otvdm-tree" ] && [ "$(cat "$OT/otvdm.id" 2>/dev/null)" != "$(wine_read "$P/.arca-otvdm.id" 64 2>/dev/null)" ]; then
            as_w rm -rf "$P/drive_c/otvdm"
            as_w cp -R "$OT/otvdm-tree" "$P/drive_c/otvdm" && as_w cp "$OT/otvdm.id" "$P/.arca-otvdm.id"
        fi
    fi
fi
# The CPU governor, on the host (root; the wine account cannot write sysfs). The same sysfs is bound at $R/sys,
# so the host path is the chroot's /sys/... too. ondemand raises the clock to the maximum only while the busiest
# core is nearly always busy, which an emulated program that waits on each frame seldom is; a session holds the
# maximum with performance. The previous value is saved root-only under /run, once, until the session ends.
GOV=/sys/devices/system/cpu/cpufreq/policy0/scaling_governor
GOV_SAVED=/run/arca-winlab-governor
governor_hold() {
    [ -s "$GOV_SAVED" ] || cat "$GOV" > "$GOV_SAVED"
    echo performance > "$GOV"
}
governor_restore() {
    if [ -s "$GOV_SAVED" ]; then
        cat "$GOV_SAVED" > "$GOV" && rm -f "$GOV_SAVED"
    fi
}
if [ "$XMODE" = --x ]; then
    chroot_root "xstart" || exit 1
fi
if [ -n "$XMODE" ]; then
    # Whatever ends the command (a signal included), Xorg goes with it and the governor is put back.
    trap 'governor_restore; chroot_root "xstart stop"' EXIT
    trap 'exit 143' INT TERM HUP
fi
if [ "$XMODE" = --x ]; then
    governor_hold
fi
chroot_run "$*"
rc=$?
exit "$rc"
