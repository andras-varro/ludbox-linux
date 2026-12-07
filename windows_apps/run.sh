#!/bin/sh
# run.sh - run a command inside the lab chroot, mounting the kernel filesystems and the installer folder
# once. The installer folder /home/root/data/windows is /mnt/d in the chroot, drive D: for Wine. setup.sh
# installs it as <lab>/run.sh. WINLAB names the lab directory (default /home/root/winlab).
# Usage: run.sh "<command>"
R="${WINLAB:-/home/root/winlab}/root"
D=/home/root/data/windows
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
if [ -d "$D" ]; then
    grep -q " $R/mnt/d " /proc/mounts || { mkdir -p "$R/mnt/d" && mount --bind "$D" "$R/mnt/d"; }
fi
exec chroot "$R" /usr/bin/env -i HOME=/root TERM=linux LANG=C.UTF-8 \
    PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin /bin/sh -c "$*"
