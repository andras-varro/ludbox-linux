#!/bin/sh
# run.sh - run a command inside the lab chroot as the wine account (never as root), mounting the kernel
# filesystems, the wine home, the installer folder and the sticks once. The command enters the chroot
# through /opt/games/arca_priv wine-exec, which drops root before any Windows code runs. D: is /mnt/d in
# the chroot, the default user's data/windows folder. setup.sh installs it as <lab>/run.sh. WINLAB names the
# lab directory (default /home/root/winlab).
# Usage: run.sh "<command>"            as the wine account
#        run.sh --root "<command>"     as root in the chroot (setup.sh only: packages and builds; no Windows code)
R="${WINLAB:-/home/root/winlab}/root"
HELPER=${ARCA_PRIV:-/opt/games/arca_priv}
ROOTMODE=
if [ "${1:-}" = --root ]; then
    ROOTMODE=1
    shift
fi
# shellcheck source=/dev/null
. "${ARCA_USER_SH:-/usr/lib/arca/user.sh}"
WINE_HOME=${WINE_HOME:-$ARCA_WINE_HOME}
D=$ARCA_HOME/data/windows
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
bind_once() {
    # bind_once <source> <target>: the same path on the unit and in the chroot
    grep -q " $2 " /proc/mounts || { mkdir -p "$2" && mount --bind "$1" "$2"; }
}
[ -d "$D" ] && bind_once "$D" "$R/mnt/d"
# The wine home is bound at its own absolute path (the bottles and the links .wine, added and desktop-held
# resolve the same on the unit and in the chroot), and its apps folder, which the Control Panel writes too,
# is /ludbox/apps. Nothing in either is ever executed by root.
if [ -d "$WINE_HOME" ]; then
    bind_once "$WINE_HOME" "$R$WINE_HOME"
    [ -d "$WINE_HOME/apps" ] && bind_once "$WINE_HOME/apps" "$R/ludbox/apps"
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
chroot_run() {
    if [ -n "$ROOTMODE" ]; then
        chroot "$R" /usr/bin/env -i HOME=/root TERM=linux LANG=C.UTF-8 \
            PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin /bin/sh -c "$1"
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
    if [ -f "$REG" ] && ! cmp -s "$REG" "$P/.arca-prefix.reg"; then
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
        if ! cmp -s "$OT/winevdm.exe" "$S32/winevdm.exe"; then
            [ -e "$S32/winevdm.exe.wine" ] || [ ! -e "$S32/winevdm.exe" ] || as_w cp -p "$S32/winevdm.exe" "$S32/winevdm.exe.wine"
            as_w cp "$OT/winevdm.exe" "$S32/winevdm.exe"
        fi
        if [ -d "$OT/otvdm-tree" ] && [ "$(cat "$OT/otvdm.id" 2>/dev/null)" != "$(cat "$P/.arca-otvdm.id" 2>/dev/null)" ]; then
            as_w rm -rf "$P/drive_c/otvdm"
            as_w cp -a "$OT/otvdm-tree" "$P/drive_c/otvdm" && as_w cp "$OT/otvdm.id" "$P/.arca-otvdm.id"
        fi
    fi
fi
chroot_run "$*"
rc=$?
exit "$rc"
