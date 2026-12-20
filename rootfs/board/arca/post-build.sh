#!/bin/sh
# Buildroot post-build hook: runs after the overlay is copied in and before the tarball is
# made. $1 is the target directory. It does what an overlay cannot:
#   - Git on Windows stores no symlinks and no modes, and the overlay is copied from a
#     DrvFs checkout where every file looks 0777; so every link is made here and every mode
#     is set here.
#   - Buildroot's own /etc/init.d/S??* scripts are removed so nothing starts twice.
#   - /etc/passwd and /etc/shadow are edited after Buildroot has generated them.
set -eu

TARGET=${1:?usage: post-build.sh <target dir>}
OVERLAY=$(cd "$(dirname "$0")" && pwd)/overlay

# Modes. Init scripts and usr/sbin commands are executable, every other overlay file is plain data.
(cd "$OVERLAY" && find . -type d) | while read -r d; do
    chmod 0755 "$TARGET/$d"
done
(cd "$OVERLAY" && find . -type f) | while read -r f; do
    case "$f" in
        ./etc/init.d/*|./usr/sbin/*) chmod 0755 "$TARGET/$f" ;;
        *) chmod 0644 "$TARGET/$f" ;;
    esac
done

# Buildroot's own boot scripts. Ours are installed under plain names by the overlay.
rm -f "$TARGET"/etc/init.d/S??* "$TARGET"/etc/init.d/rcK

# SysV runlevel links. Relative, so they resolve inside a mounted card as well.
link() { # <runlevel dir> <link name> <script in init.d>
    mkdir -p "$TARGET/etc/$1"
    ln -sfn "../init.d/$3" "$TARGET/etc/$1/$2"
}
link rcS.d S01mountall    mountall
# After mountall by name order: seedrng writes its new seed to the root filesystem.
link rcS.d S01seedrng     seedrng
link rcS.d S02alignment   alignment
# No-RTC boards only (it exits 0 where an RTC exists): the saved clock comes back before syslog and the first log line.
# clockkeep, sshkeys and pstore-save come from device-files via provision-rules.conf, which also makes their rcS.d links (so an update gets them); the K35 link below is the card only.
link rcS.d S02clockkeep   clockkeep
link rcS.d S03udev        udev
# Sorts before S04hostname: a generic image names itself before the kernel name is set.
link rcS.d S04firstboot-hostname firstboot-hostname
link rcS.d S04hostname    hostname
link rcS.d S05sysctl      sysctl
link rcS.d S06watchdog    watchdog
# Once, on the first boot of a bigger card; after the watchdog is being fed, because a large resize can run for minutes.
link rcS.d S07growroot    growroot
# Keys left on p1 by a PC (a card with no screen): imported once, p1 mounted only for this.
link rcS.d S07sshkeys     sshkeys
# Copies a previous boot's crash record out of pstore to the log partition (a no-op without pstore).
link rcS.d S07pstore-save pstore-save
link rcS.d S07syslog      syslog
link rcS.d S08networking  networking
link rc5.d S02dbus-1      dbus-1
link rc5.d S09sshd        sshd
# mDNS from the image, so a unit that named itself is reachable as <name>.local with no
# further install. After dbus; provision-rules.conf makes the same link (ln -sf, idempotent).
link rc5.d S30avahi-daemon avahi-daemon
link rc5.d S20hwclock.sh  hwclock.sh
# bluetooth and avahi stop before dbus, or their "Lost/Disconnected from D-Bus" lines are
# logged as errors at every shutdown. The bluetooth script comes from the provision rules;
# on an image without it the link dangles and rc skips it.
for lvl in rc0.d rc6.d; do
    link $lvl K05bluetooth  bluetooth
    link $lvl K06avahi-daemon avahi-daemon
    link $lvl K10sshd       sshd
    link $lvl K20dbus-1     dbus-1
    link $lvl K30hwclock.sh hwclock.sh
    link $lvl K35clockkeep  clockkeep
    link $lvl K40syslog     syslog
    link $lvl K50seedrng    seedrng
    link $lvl K99watchdog   watchdog
done
mkdir -p "$TARGET/etc/rc1.d" "$TARGET/etc/rc2.d" "$TARGET/etc/rc3.d" "$TARGET/etc/rc4.d"

# libstdc++'s gdb auto-load script names the Buildroot host tree (a build path); a unit has no gdb.
rm -f "$TARGET"/usr/lib/libstdc++.so.*-gdb.py

# /var layout: /var/volatile is a tmpfs (fstab); the rest of the volatile directories link
# into it, /var/log is the log partition, and /run and /tmp follow /var. The skeleton makes
# /run a real directory and /var/run a link to it, so both are replaced.
rm -rf "$TARGET/run" "$TARGET/tmp" "$TARGET/var/run" "$TARGET/var/lock" \
    "$TARGET/var/tmp" "$TARGET/var/cache" "$TARGET/var/log" "$TARGET/var/volatile"
# The directories exist in the image as well as on the tmpfs: Buildroot creates the dbus
# user's home /run/dbus after this script, and mkdir through a dangling link fails.
mkdir -p "$TARGET/var/volatile/run" "$TARGET/var/volatile/lock" "$TARGET/var/volatile/tmp" \
    "$TARGET/var/volatile/cache"
ln -s volatile/run "$TARGET/var/run"
ln -s volatile/lock "$TARGET/var/lock"
ln -s volatile/tmp "$TARGET/var/tmp"
ln -s volatile/cache "$TARGET/var/cache"
ln -s /home/root/log "$TARGET/var/log"
ln -s var/run "$TARGET/run"
ln -s var/tmp "$TARGET/tmp"
# udhcpc's default script writes /etc/resolv.conf; it lands on the tmpfs.
rm -f "$TARGET/etc/resolv.conf"
ln -s /var/run/resolv.conf "$TARGET/etc/resolv.conf"

# Mount points for the SD card partitions and the app tree.
mkdir -p "$TARGET/home/root/data" "$TARGET/home/root/log" \
    "$TARGET/opt/games" "$TARGET/opt/arca" "$TARGET/media"
mkdir -p "$TARGET/home/root/.ssh"
chmod 0700 "$TARGET/home/root/.ssh"
chmod 0755 "$TARGET/home/root"

# sshd host keys live in /home/root/data, a directory on the root partition; /etc/init.d/sshd creates them there.
# Only ed25519: an RSA key added a second generation wait to first boot for no client we use.
rm -f "$TARGET/etc/ssh/ssh_host_rsa_key" "$TARGET/etc/ssh/ssh_host_rsa_key.pub"
rm -f "$TARGET/etc/ssh/ssh_host_ed25519_key" "$TARGET/etc/ssh/ssh_host_ed25519_key.pub"
ln -s /home/root/data/ssh/ssh_host_ed25519_key "$TARGET/etc/ssh/ssh_host_ed25519_key"
ln -s /home/root/data/ssh/ssh_host_ed25519_key.pub "$TARGET/etc/ssh/ssh_host_ed25519_key.pub"

# Identity marker: lib/arca-identify.sh's arca_is_rootfs recognises this tree by it, since
# none of the vendor's marker files are here.
printf 'Arca root filesystem, built from rootfs/ (Buildroot)\n' > "$TARGET/etc/arca-rootfs"
chmod 0644 "$TARGET/etc/arca-rootfs"

# /etc/arca holds the unit's own state files (system.conf, admin-mode, first-boot-done), written by arca_priv. Without the
# directory every settings write and the admin-mode switch fail; the helper also creates it if it is missing.
mkdir -p "$TARGET/etc/arca"
chmod 0755 "$TARGET/etc/arca"

# The product name and the image's own version. Buildroot's target-finalize writes usr/lib/os-release
# (NAME=Buildroot) and an /etc/os-release link BEFORE it copies the overlay and runs this hook
# (Makefile, 2025.02), so this hook has the last word: lib/arca-os-release.sh (our name file plus
# VERSION_ID (release tag) and BUILD_ID (full git describe), the one place they are computed; release.sh ships the same output
# in the update asset) replaces the generated file, and the link is re-made in case the overlay
# displaced it. native_apps/common/product.c reads NAME= and VERSION_ID= from it.
REPO_ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
mkdir -p "$TARGET/usr/lib"
sh "$REPO_ROOT/lib/arca-os-release.sh" "$REPO_ROOT" > "$TARGET/usr/lib/os-release" || { echo "post-build: os-release not generated" >&2; exit 1; }
chmod 0644 "$TARGET/usr/lib/os-release"
ln -sfn ../usr/lib/os-release "$TARGET/etc/os-release"
grep -q '^NAME=' "$TARGET/etc/os-release" || { echo "post-build: os-release not installed" >&2; exit 1; }
grep -q '^VERSION_ID="[^"]\{1,\}"$' "$TARGET/etc/os-release" || { echo "post-build: VERSION_ID not written" >&2; exit 1; }

# The user-model marker: which generation of the user model this image is (lib/arca-model.sh; the repo file
# rootfs/board/arca/model-gen is the one home). An image without the file is generation 1; arca-update
# refuses to move a unit to another generation, because that takes a flash.
# shellcheck disable=SC1090,SC1091  # a path built from REPO_ROOT; arca-model.sh is exercised by tests/arca_model_gate_test.sh
. "$REPO_ROOT/lib/arca-model.sh"
mkdir -p "$TARGET/usr/lib/arca"
MODEL_GEN=$(arca_model_gen "$REPO_ROOT") || { echo "post-build: model-gen is unreadable" >&2; exit 1; }
printf '%s\n' "$MODEL_GEN" > "$TARGET/usr/lib/arca/model"
chmod 0644 "$TARGET/usr/lib/arca/model"

# The board helper, at the path the board-gated boot scripts source it from (hwclock.sh here, the
# RoomWizard-only device files from the provision rules).
install -D -m 0644 "$REPO_ROOT/lib/arca-board.sh" "$TARGET/usr/lib/arca/arca-board.sh"
# The default user's name, for every shell script that needs it (device-files/arca-user.sh).
install -D -m 0644 "$REPO_ROOT/device-files/arca-user.sh" "$TARGET/usr/lib/arca/user.sh"

# The shared retro folder (device-files/arca-perms makes the same at first boot and re-asserts it on a unit
# that was provisioned): cores and systems are root's, system (BIOS) and games are the default user's group
# and setgid, so the user's own files in them inherit the group. The group is the default user's own, from
# the users table (the account does not exist yet: Buildroot runs mkusers later). This hook runs unprivileged,
# so chgrp can fail here; the modes and the setgid bit are what the image carries, arca-perms sets the group.
RETRO="$TARGET/opt/arca/retro"
mkdir -p "$RETRO/cores" "$RETRO/systems" "$RETRO/system" "$RETRO/games"
chmod 0755 "$RETRO" "$RETRO/cores" "$RETRO/systems"
chmod 2775 "$RETRO/system" "$RETRO/games"
# shellcheck disable=SC2016  # sed script text, the $ are literal
RETRO_USER=$(sed -n 's/^ARCA_USER=\${ARCA_USER:-\(.*\)}$/\1/p' "$REPO_ROOT/device-files/arca-user.sh")
RETRO_GID=$(awk -v u="$RETRO_USER" '$1 == u { print $4; exit }' "$(dirname "$0")/users.table")
[ -n "$RETRO_GID" ] || { echo "post-build: the default user is not in users.table" >&2; exit 1; }
chgrp "$RETRO_GID" "$RETRO/system" "$RETRO/games" 2> /dev/null || echo "post-build: chgrp $RETRO_GID not permitted here, arca-perms sets the group at first boot"

# Root: home on the card's tree, bash as the login shell (the skeleton gives BusyBox
# ash via /bin/sh), password locked (key-only login).
sed -i 's|^root:\([^:]*\):0:0:root:[^:]*:[^:]*$|root:\1:0:0:root:/home/root:/bin/bash|' "$TARGET/etc/passwd"
grep -q '^root:[^:]*:0:0:root:/home/root:/bin/bash$' "$TARGET/etc/passwd" || { echo "post-build: root passwd line not rewritten" >&2; exit 1; }
sed -i 's|^root:[^:]*:|root:*:|' "$TARGET/etc/shadow"
grep -q "^root:\*:" "$TARGET/etc/shadow" || { echo "post-build: root is not locked" >&2; exit 1; }
# The app user is not visible here: Buildroot runs mkusers on the users table later, inside the
# filesystem-image step (fs/common.mk), so rootfs/check-rootfs.sh checks the finished tar for it.

exit 0
