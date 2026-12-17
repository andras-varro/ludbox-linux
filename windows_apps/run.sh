#!/bin/sh
# run.sh - run a command inside the lab chroot, mounting the kernel filesystems and the installer folder
# once. The installer folder /home/root/data/windows is /mnt/d in the chroot, drive D: for Wine. setup.sh
# installs it as <lab>/run.sh. WINLAB names the lab directory (default /home/root/winlab).
# Usage: run.sh "<command>"
R="${WINLAB:-/home/root/winlab}/root"
D=/home/root/data/windows
CELLAR=/home/root/data/winecellar
if [ ! -x "$R/bin/sh" ]; then
    echo "run.sh: no chroot at $R" >&2
    exit 1
fi
grep -q " $R/proc " /proc/mounts || mount -t proc proc "$R/proc"
grep -q " $R/sys " /proc/mounts || mount -t sysfs sys "$R/sys"
grep -q " $R/dev " /proc/mounts || mount --bind /dev "$R/dev"
grep -q " $R/dev/pts " /proc/mounts || mount -t devpts devpts "$R/dev/pts"
grep -q " $R/dev/shm " /proc/mounts || { mkdir -p "$R/dev/shm" && mount -t tmpfs shm "$R/dev/shm"; }
grep -q " $R/tmp " /proc/mounts || mount -t tmpfs tmp "$R/tmp"
# The unit's udev database: Xorg reads it to add a keyboard or mouse plugged in during a session.
if [ -d /run/udev ]; then
    grep -q " $R/run/udev " /proc/mounts || { mkdir -p "$R/run/udev" && mount --bind /run/udev "$R/run/udev"; }
fi
# The unit's system bus: the chroot's ALSA Bluetooth plugin (libasound2-plugin-bluez) talks to the unit's
# bluealsa over it when win.sh routes Wine's sound to a headset.
if [ -d /run/dbus ]; then
    grep -q " $R/run/dbus " /proc/mounts || { mkdir -p "$R/run/dbus" && mount --bind /run/dbus "$R/run/dbus"; }
fi
if [ -d "$D" ]; then
    grep -q " $R/mnt/d " /proc/mounts || { mkdir -p "$R/mnt/d" && mount --bind "$D" "$R/mnt/d"; }
fi
# The Wine Cellar (the bottles) is bound at its own absolute path, so the links /root/.wine and
# /ludbox/* that arca-winlab makes resolve the same on the unit and in the chroot.
if [ -d "$CELLAR" ]; then
    grep -q " $R$CELLAR " /proc/mounts || { mkdir -p "$R$CELLAR" && mount --bind "$CELLAR" "$R$CELLAR"; }
fi
# A bottle restored from a backup has no links (arca-backup copies regular files only), so the drives of
# the prefix are made again here: C: and Z: always, D: the installer folder (winsession maps the sticks).
P=$R/root/.wine
if [ -d "$P/drive_c" ]; then
    mkdir -p "$P/dosdevices"
    [ -L "$P/dosdevices/c:" ] || ln -sfn ../drive_c "$P/dosdevices/c:"
    [ -L "$P/dosdevices/z:" ] || ln -sfn / "$P/dosdevices/z:"
    [ -L "$P/dosdevices/d:" ] || ln -sfn /mnt/d "$P/dosdevices/d:"
    [ -L "$P/dosdevices/com1" ] || ln -sfn /dev/ttyS0 "$P/dosdevices/com1"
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
        chroot "$R" /usr/bin/env -i HOME=/root TERM=linux LANG=C.UTF-8 WINEDEBUG=-all \
            PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
            /bin/sh -c "wine reg import 'Z:\\usr\\local\\share\\winlab\\prefix.reg' $WAITARG" \
            && cp "$REG" "$P/.arca-prefix.reg"
    fi
    # 16-bit programs: otvdm in C:\otvdm and its winevdm.exe stand-in over Wine's in system32. Wine starts
    # every 16-bit program through system32\winevdm.exe, and wineboot --update can put Wine's own back, so
    # this runs on every entry: the shim is compared each time (one small file), the otvdm tree once per
    # component build (.arca-otvdm.id beside the prefix). Wine's original is kept once as winevdm.exe.wine.
    OT=$R/usr/local/share/winlab
    S32=$P/drive_c/windows/system32
    if [ -f "$OT/winevdm.exe" ] && [ -d "$S32" ]; then
        if ! cmp -s "$OT/winevdm.exe" "$S32/winevdm.exe"; then
            [ -e "$S32/winevdm.exe.wine" ] || [ ! -e "$S32/winevdm.exe" ] || cp -p "$S32/winevdm.exe" "$S32/winevdm.exe.wine"
            cp "$OT/winevdm.exe" "$S32/winevdm.exe"
        fi
        if [ -d "$OT/otvdm-tree" ] && [ "$(cat "$OT/otvdm.id" 2>/dev/null)" != "$(cat "$P/.arca-otvdm.id" 2>/dev/null)" ]; then
            rm -rf "$P/drive_c/otvdm"
            cp -a "$OT/otvdm-tree" "$P/drive_c/otvdm" && cp "$OT/otvdm.id" "$P/.arca-otvdm.id"
        fi
    fi
fi
exec chroot "$R" /usr/bin/env -i HOME=/root TERM=linux LANG=C.UTF-8 \
    PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin /bin/sh -c "$*"
