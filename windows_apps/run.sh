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
#        run.sh --job-busy             exit 75 (and say so) while a Control Panel job runs, else 0; win.sh asks before it touches anything
#        run.sh --root "<command>"     as root in the chroot (setup.sh only: packages and builds; no Windows code)
#        run.sh --cd drives [<image>...]   the root half of wincd: the images (chroot Unix paths) on the CD drives from I:,
#        run.sh --cd eject                 mounted read-only as the wine account's own readable regular files; or the unmount (win.sh, play.sh)
# job_busy: success while a Control Panel job of the wine account (a bottle made, copied or imported, a program copied) is
# running. Such a job holds an exclusive flock on WINJOB_LOCK for its whole life (arca-winlab, winadd.sh), so a crash
# frees it by itself and nothing stale can block a session. The test is a shared flock -n: it creates nothing, and a
# file that is not a plain file (the wine account owns the directory entry) is never opened. A session start refuses
# while one runs, because wine_kill would end the job halfway through its copy. No flock binary: not busy.
WINJOB_LOCK=${WINJOB_LOCK:-/tmp/arca-winjob.lock}
job_busy() {
    [ -f "$WINJOB_LOCK" ] && [ ! -L "$WINJOB_LOCK" ] || return 1
    command -v flock > /dev/null 2>&1 || return 1
    # Opened read-only here, not by the flock command: it opens with O_CREAT, which root may not do on a file the wine
    # account owns in a sticky directory (fs.protected_regular, measured on the Pi: EACCES, read as "busy").
    (exec 8< "$WINJOB_LOCK" || exit 2; flock -s -n 8) > /dev/null 2>&1
    jb=$?
    [ "$jb" -eq 1 ]
}
# 75 (EX_TEMPFAIL): the launcher shows its notice for this status.
JOB_BUSY_STATUS=75
JOB_BUSY_MSG="a Wine Cellar job (a bottle or a program copy) is running; wait until it ends"
R="${WINLAB:-/home/root/winlab}/root"
HELPER=${ARCA_PRIV:-/opt/games/arca_priv}
ROOTMODE=
XMODE=
CDMODE=
case "${1:-}" in
--job-busy)
    job_busy && { echo "run.sh: $JOB_BUSY_MSG" >&2; exit "$JOB_BUSY_STATUS"; }
    exit 0
    ;;
--root)
    ROOTMODE=1
    shift
    ;;
--cd)
    CDMODE=1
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
# The lab directory is searchable by root and the wine account's group only (0710): the chroot's /tmp and its X socket
# are reachable through it, and no other account of the unit may connect to the root-run Xorg (which has no
# authority) or look into the tree.
lab_private() {
    lp_dir=$(dirname "$R")
    lp_gid=$(id -g "$ARCA_WINE_USER" 2> /dev/null) || return 0
    chgrp "$lp_gid" "$lp_dir" 2> /dev/null && chmod 0710 "$lp_dir"
}
lab_private
grep -q " $R/proc " /proc/mounts || mount -t proc proc "$R/proc"
grep -q " $R/sys " /proc/mounts || mount -t sysfs sys "$R/sys"
# ---- The chroot's /dev: its own tmpfs holding only what Wine and Xorg open, each node or directory bound from the
# unit's /dev (so the node is the unit's own, with its owner and mode, and the input and sound directories follow a
# plugged device). The raw disks, /dev/mem, the mtd nodes and the watchdog are not there at all, so a permission
# slip on one of them is not reachable from Windows code. null/zero/full/random/urandom/tty/ptmx are the usual set;
# console, tty0 and tty1 are Xorg's (it is root, -sharevts vt1); fb0 is its display; input, snd and dri are the
# pad, keyboard and mouse, ALSA and the V3D render node. A loop device is bound while a CD image is on it
# (dev_node_bind, below); the list is DEV_NODES in dev_setup. PROC_MOUNTS and HOSTDEV only move for the host test (tests/win_dev_test.sh).
dev_mounted() { grep -q " $1 " "${PROC_MOUNTS:-/proc/mounts}"; }
# dev_node_bind <unit /dev node>: only a loop device; bound onto a file of the same name in the chroot's /dev.
dev_node_bind() {
    dn_src=$1
    case ${1##*/} in
    loop[0-9]*) ;;
    *) return 1 ;;
    esac
    dev_mounted "$R/dev/${1##*/}" && return 0
    [ -e "$dn_src" ] || return 1
    : > "$R/dev/${1##*/}" && mount --bind "$dn_src" "$R/dev/${dn_src##*/}"
}
dev_node_unbind() {
    dev_mounted "$R/dev/${1##*/}" && { umount "$R/dev/${1##*/}" 2> /dev/null || umount -l "$R/dev/${1##*/}"; }
    rm -f "$R/dev/${1##*/}"
}
dev_setup() {
    ds_host=${HOSTDEV:-/dev}
    DEV_NODES="null zero full random urandom tty ptmx console tty0 tty1 fb0 input snd dri"
    # An earlier run.sh bound the whole /dev (and left devpts and shm on it): take that down first.
    if dev_mounted "$R/dev" && ! grep -q "^tmpfs $R/dev tmpfs " "${PROC_MOUNTS:-/proc/mounts}"; then
        for ds_m in "$R/dev/shm" "$R/dev/pts" "$R/dev"; do
            ! dev_mounted "$ds_m" || umount "$ds_m" 2> /dev/null || umount -l "$ds_m"
        done
    fi
    dev_mounted "$R/dev" || mount -t tmpfs -o mode=755,nosuid,noexec,nodev,size=1m tmpfs "$R/dev" || return 1
    for ds_n in $DEV_NODES; do
        dev_mounted "$R/dev/$ds_n" && continue
        [ -e "$ds_host/$ds_n" ] || continue
        if [ -d "$ds_host/$ds_n" ]; then mkdir -p "$R/dev/$ds_n"; else : > "$R/dev/$ds_n"; fi
        mount --bind "$ds_host/$ds_n" "$R/dev/$ds_n"
    done
    ln -sfn /proc/self/fd "$R/dev/fd"
    ln -sfn /proc/self/fd/0 "$R/dev/stdin"
    ln -sfn /proc/self/fd/1 "$R/dev/stdout"
    ln -sfn /proc/self/fd/2 "$R/dev/stderr"
    dev_mounted "$R/dev/pts" || { mkdir -p "$R/dev/pts" && mount -t devpts devpts "$R/dev/pts"; }
    dev_mounted "$R/dev/shm" || { mkdir -p "$R/dev/shm" && mount -t tmpfs -o mode=1777 shm "$R/dev/shm"; }
}
dev_setup || { echo "run.sh: cannot set up the chroot's /dev" >&2; exit 1; }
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
# nothing mounted inside reaches the unit. A slave copy receives mounts only from a SHARED source, and the
# unit's mounts are all private (no shared: tag in /proc/self/mountinfo): so /media is first made a shared
# mount point of its own, or a stick mounted after the first session since boot never appears inside. A copy
# without a master: tag (made before this rule, or by an older component) is replaced.
# mi_has <mount point> <tag>: the mount at exactly that point carries the propagation tag (field 5 is the point).
mi_has() { awk -v p="$1" -v t="$2" '$5 == p { for (i = 7; $i != "-"; i++) if (index($i, t) == 1) f = 1 } END { exit !f }' /proc/self/mountinfo; }
if [ -d /media ]; then
    if ! mi_has /media shared:; then
        if ! mountpoint -q /media; then
            # /media becomes a mount point of its own WITHOUT --rbind: a recursive self-bind copies every stick
            # mounted below it and leaves the originals shadowed but listed in /proc/mounts, so each stick showed up
            # twice in every app that reads it. The sticks are moved aside, /media is bound plainly, they move back.
            MV="/run/arca-media-mv.$$"
            mkdir -p "$MV"
            awk '$2 ~ /^\/media\/usb[0-9]+$/ { print $2 }' /proc/mounts | sort -u > "$MV.list"
            while read -r m; do
                mkdir -p "$MV/${m##*/}" && mount --move "$m" "$MV/${m##*/}"
            done < "$MV.list"
            rm -f "$MV.list"
            mount --bind /media /media
            mount --make-rshared /media
            for m in "$MV"/*; do
                [ -d "$m" ] || continue
                mkdir -p "/media/${m##*/}" && mount --move "$m" "/media/${m##*/}"
                rmdir "$m"
            done
            rmdir "$MV"
        fi
        mount --make-rshared /media
    fi
    if grep -q " $R/media " /proc/mounts && ! mi_has "$R/media" master:; then
        umount -l "$R/media"
    fi
    if ! grep -q " $R/media " /proc/mounts; then
        mkdir -p "$R/media" && mount --rbind /media "$R/media" && mount --make-rslave "$R/media"
    fi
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
# wine_kill: every process of the wine account, KILLed (before Xorg starts and after the session): /tmp and the X
# socket directory are shared with it, so nothing of an earlier session may still run while root works there. The
# account itself does it in one step, `kill -9 -1` (every process it may signal, which is its own and nobody else's;
# a pkill snapshot can be outrun by a process that forks). Then the chroot's pgrep must find none, else wine_kill fails
# and run.sh does not start Xorg. Uid 0 or an unknown account is refused, and so is root mode (kill -1 would be everyone's).
# It would also end the wine jobs of the Control Panel (a bottle made or copied, a program copied): such a job holds the flock
# job_busy looks at, and a session start refuses while it is held (win.sh asks first, and --x before this runs). A folder
# refresh holds no lock and is still ended.
wine_kill() {
    [ -z "$ROOTMODE" ] || return 0
    wk_uid=$(id -u "$ARCA_WINE_USER" 2> /dev/null) || return 0
    case $wk_uid in
    "" | 0 | *[!0-9]*) return 0 ;;
    esac
    wk_n=0
    while [ "$wk_n" -lt 10 ]; do
        "$HELPER" wine-exec "$R" "kill -9 -1" > /dev/null 2>&1
        chroot_root "pgrep -U $wk_uid > /dev/null 2>&1" || return 0
        wk_n=$((wk_n + 1))
        sleep 0.2
    done
    echo "run.sh: processes of $ARCA_WINE_USER survive kill -9 -1, no session started" >&2
    return 1
}
# ---- CD drives (run.sh --cd): the privileged half of wincd, on the root side. Loop devices and mounts need root;
# the wine account does everything else (cooking a .cue into an ISO, the dosdevices links, the state under /tmp/wincd)
# through wincd inside the chroot. A disc is mounted read-only, nosuid,nodev,noexec, as iso9660 or udf only, at
# /mnt/cd/<letter> of the chroot, and only from a regular file the wine account can read: the path is resolved and
# the file tested AS the wine account (in the chroot's own view), then looked at again as root before losetup.
# Verbs: run.sh --cd drives [<image>...]   eject, then each image (a Unix path in the chroot) on its own drive from I:,
#                                          or one empty I: (a loop device named, nothing mounted); prints nothing
#        run.sh --cd eject                 unmount every drive and free its loop device
# The root-only record of what is mounted is $CD_STATE/<letter>.loop (the wine account cannot write /run).
CD_STATE=/run/arca-winlab-cd
CD_LETTERS='i j k l'
# shq <text>: single-quoted for a shell.
shq() { printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"; }
# cd_release <letter>: unmount the drive (lazily when a program holds a file open on it) and free its loop device.
cd_release() {
    if grep -q " $R/mnt/cd/$1 " /proc/mounts && ! umount "$R/mnt/cd/$1" 2>/dev/null; then
        umount -l "$R/mnt/cd/$1"
    fi
    dev=$(cat "$CD_STATE/$1.loop" 2>/dev/null) || dev=
    case $dev in
    /dev/loop[0-9]*)
        cd_unshare "$1" "$dev"
        dev_node_unbind "$dev"
        losetup "$dev" > /dev/null 2>&1 && losetup -d "$dev" ;;
    esac
    rm -f "$CD_STATE/$1.loop"
}
# cd_share <letter> <loop device>: the wine account may read the loop device node (its group, mode 0640, nothing more),
# so Wine can read the disc's volume label and serial; the node's earlier owner, group and mode are kept in
# $CD_STATE/<letter>.perm for cd_unshare. Called only once the attached file passed every check.
cd_share() {
    cs_gid=$(id -g "$ARCA_WINE_USER" 2>/dev/null) || return 0
    cs_old=$(stat -c '%u:%g:%a' "$2" 2>/dev/null) || cs_old=0:0:660
    echo "$cs_old" > "$CD_STATE/$1.perm"
    chgrp "$cs_gid" "$2" && chmod 0640 "$2"
}
# cd_unshare <letter> <loop device>: the node's owner, group and mode back to what cd_share found.
cd_unshare() {
    [ -f "$CD_STATE/$1.perm" ] || return 0
    cu_old=$(cat "$CD_STATE/$1.perm")
    rm -f "$CD_STATE/$1.perm"
    chown "${cu_old%%:*}:$(echo "$cu_old" | cut -d: -f2)" "$2" 2>/dev/null
    chmod "${cu_old##*:}" "$2" 2>/dev/null
}
cd_eject() {
    for l in $CD_LETTERS; do
        cd_release "$l"
    done
    chroot_run "wincd eject"
}
# cd_image <image>: the regular, readable, resolved file to attach for <image>; nothing and status 1 otherwise.
# wincd resolve (the wine account) names the file: the image itself, a .bin with 2048-byte sectors, or the cooked ISO.
cd_image() {
    ci_file=$(chroot_run "wincd resolve $(shq "$1")") || return 1
    ci_real=$(chroot_run "readlink -f $(shq "$ci_file")") || return 1
    case $ci_real in
    /dev/* | /proc/* | /sys/* | /run/*) return 1 ;;
    /*) ;;
    *) return 1 ;;
    esac
    chroot_run "[ -f $(shq "$ci_real") ] && [ ! -L $(shq "$ci_real") ] && [ -r $(shq "$ci_real") ]" || return 1
    [ -f "$R$ci_real" ] && [ ! -L "$R$ci_real" ] || return 1
    printf '%s\n' "$ci_real"
}
# cd_mount <letter> <chroot path>: attach and mount; prints the loop device. The file is in the wine account's tree, which
# it can swap at any moment, so the attach is checked afterwards: the kernel's own record of what the loop device
# holds (LOOP_SYS/loopN/loop/backing_file, the real path that was opened) must be the path checked before, and that
# path must still be the same inode; otherwise the device is detached and the mount refused. losetup runs under
# timeout (when the unit has one) so a FIFO swapped in at the last moment cannot hold root forever.
# What stays: a swap to another file at the very same path and back again between the open and the check.
LOOP_SYS=/sys/block
cd_mount() {
    mkdir -p "$CD_STATE" "$R/mnt/cd/$1" || return 1
    # The privilege helper that runs this as root sets umask 077, so the folders just made are 0700 root; the wine account
    # must traverse them to reach the mount (Wine shows drive I: empty otherwise), so they are set explicitly.
    chmod 0755 "$R/mnt/cd" "$R/mnt/cd/$1" || return 1
    # Just before the attach: no component of the path is a link (the wine account can swap one in after cd_image's
    # checks), and the file is still a regular one.
    cm_want=$(readlink -f "$R$2") || return 1
    [ "$cm_want" = "$(readlink -f "$R")$2" ] && [ -f "$R$2" ] && [ ! -L "$R$2" ] || return 1
    cm_ino=$(stat -c %d:%i "$R$2" 2>/dev/null) || return 1
    cm_t=
    command -v timeout > /dev/null 2>&1 && cm_t="timeout 10"
    # The unit's BusyBox losetup has no --show and prints nothing for -f FILE, so the free device is asked for first
    # and then attached by name; another attach can take it in between, so a refused attach asks again (a few times).
    cm_dev=
    cm_n=0
    while [ "$cm_n" -lt 5 ] && [ -z "$cm_dev" ]; do
        cm_n=$((cm_n + 1))
        cm_free=$(losetup -f 2>/dev/null) || return 1
        case $cm_free in
        /dev/loop[0-9]*) ;;
        *) return 1 ;;
        esac
        # shellcheck disable=SC2086  # cm_t is a command prefix or nothing
        if $cm_t losetup -r "$cm_free" "$R$2" > /dev/null 2>&1; then cm_dev=$cm_free; fi
    done
    [ -n "$cm_dev" ] || return 1
    # Recorded at once, so that a cd_mount killed from here on (cd_watch_stop) leaves a device that cd_eject frees.
    echo "$cm_dev" > "$CD_STATE/$1.loop"
    # vfat and exfat are case-insensitive and the kernel reports the CACHED name (whoever looked a folder up first sets
    # its case, e.g. usb1/windows for usb1/Windows), so the recorded path is compared without case; the inode check
    # below still refuses a swapped file.
    cm_back=$(tr '[:upper:]' '[:lower:]' 2>/dev/null < "$LOOP_SYS/${cm_dev#/dev/}/loop/backing_file")
    cm_wantl=$(printf '%s' "$cm_want" | tr '[:upper:]' '[:lower:]')
    if [ "$cm_back" != "$cm_wantl" ] ||
        [ "$(stat -c %d:%i "$R$2" 2>/dev/null)" != "$cm_ino" ] || [ ! -f "$R$2" ] || [ -L "$R$2" ]; then
        losetup -d "$cm_dev" > /dev/null 2>&1
        rm -f "$CD_STATE/$1.loop"
        echo "run.sh: $2 changed while it was attached, detached" >&2
        return 1
    fi
    # The attached inode must be one the wine account could have read itself: its own, or readable by everyone (a
    # hardlink swapped in to a root-only file passes the path checks above).
    cm_mode=$(stat -c %a "$R$2" 2>/dev/null)
    cm_own=$(stat -c %u "$R$2" 2>/dev/null)
    cm_wu=$(id -u "$ARCA_WINE_USER" 2>/dev/null)
    if [ -z "$cm_mode" ] || { [ "$cm_own" != "$cm_wu" ] && case $cm_mode in *[4567]) false ;; *) true ;; esac; }; then
        losetup -d "$cm_dev" > /dev/null 2>&1
        rm -f "$CD_STATE/$1.loop"
        echo "run.sh: $2 is neither the wine account's nor world-readable, detached" >&2
        return 1
    fi
    if ! mount -r -t iso9660,udf -o ro,nosuid,nodev,noexec "$cm_dev" "$R/mnt/cd/$1"; then
        losetup -d "$cm_dev"
        rm -f "$CD_STATE/$1.loop"
        return 1
    fi
    cd_share "$1" "$cm_dev"
    dev_node_bind "$cm_dev"
    printf '%s\n' "$cm_dev"
}
cd_drives() {
    cd_eject
    mkdir -p "$CD_STATE"
    if [ $# -eq 0 ]; then
        cd_dev=$(losetup -f) || { echo "run.sh: no free loop device" >&2; return 1; }
        echo "$cd_dev" > "$CD_STATE/i.loop"
        dev_node_bind "$cd_dev"
        chroot_run "wincd link i $(shq "$cd_dev")"
        return 0
    fi
    cd_n=0
    for cd_img in "$@"; do
        cd_n=$((cd_n + 1))
        cd_l=$(echo "$CD_LETTERS" | cut -d' ' -f"$cd_n")
        [ -n "$cd_l" ] || { echo "run.sh: no drive left for $cd_img" >&2; break; }
        if cd_f=$(cd_image "$cd_img") && cd_dev=$(cd_mount "$cd_l" "$cd_f"); then
            chroot_run "wincd link $cd_l $(shq "$cd_dev") $(shq "$cd_img")"
        else
            echo "run.sh: cannot mount $cd_img" >&2
            cd_n=$((cd_n - 1))
        fi
    done
}
# ---- The disc watcher: a disc put in while Wine runs (wincd insert, from a double-click on an .iso or .cue). It lives
# in the root shell of run.sh --x/--xstop and ends with it (the EXIT trap). The wine account has no route to root, so
# it leaves a request in $CD_REQ (made by root, 0700, owned by the wine account): the file "req" is the drive letter
# on line 1 and the image's chroot Unix path on line 2, at most CD_REQ_MAX bytes. The watcher polls once a second (a
# stat, no process; no inotifywait on the unit [unverified]), takes the request, checks it with cd_image (the same
# checks as --cd drives), and replaces the letter's disc with cd_mount. It answers in "res": "ok <loop device>" or
# "refused <reason>". Everything inside that directory is read and written AS the wine account (wine_read, wsh),
# since the account can rename the directory and plant links there; root only tests whether "req" exists.
CD_REQ=/tmp/.wincd-req
CD_REQ_MAX=512
CD_POLL=1
CD_WATCH_PID=
# cd_reply <text>: the result file, written and renamed into place by the wine account.
cd_reply() {
    wsh "printf '%s\\n' $(shq "$1") > $(shq "$R$CD_REQ/res.tmp") && mv -f $(shq "$R$CD_REQ/res.tmp") $(shq "$R$CD_REQ/res")"
}
# cd_request: handle the request file that is there; always answers.
cd_request() {
    cq_body=$(wine_read "$R$CD_REQ/req" $((CD_REQ_MAX + 1)))
    wsh "rm -f $(shq "$R$CD_REQ/req")"
    if [ -z "$cq_body" ] || [ "${#cq_body}" -gt "$CD_REQ_MAX" ]; then
        cd_reply "refused request empty, not a plain file, or too large"
        return 1
    fi
    cq_l=$(printf '%s\n' "$cq_body" | sed -n 1p)
    cq_img=$(printf '%s\n' "$cq_body" | sed -n 2p)
    case $cq_l in
    i | j | k | l) ;;
    *)
        cd_reply "refused bad drive letter"
        return 1
        ;;
    esac
    case $cq_img in
    /*) ;;
    *)
        cd_reply "refused image path is not absolute"
        return 1
        ;;
    esac
    if ! cq_f=$(cd_image "$cq_img"); then
        cd_reply "refused image not a readable regular file"
        return 1
    fi
    cd_release "$cq_l"
    if ! cq_dev=$(cd_mount "$cq_l" "$cq_f"); then
        cd_reply "refused cannot mount the image"
        return 1
    fi
    cd_reply "ok $cq_dev"
}
CD_PARENT=
# cd_parent_ok: this shell's own parent (field 4 of /proc/self/stat, read after the last ")" since the name in field 2 may
# hold spaces and parentheses) is still the shell that started the watcher. Not a command substitution: /proc/self would
# then be its subshell. A pid that merely exists (reused) does not count; a watcher orphaned to init does not match.
cd_parent_ok() {
    read -r cp_l < /proc/self/stat || return 1
    cp_r=${cp_l##*) }
    cp_r=${cp_r#* }
    [ "${cp_r%% *}" = "$CD_PARENT" ]
}
cd_watch() {
    while :; do
        sleep "$CD_POLL"
        cd_parent_ok || exit 0
        [ -e "$R$CD_REQ/req" ] || continue
        cd_request
    done
}
# cd_kill_tree <pid>: KILL every descendant of <pid> (a cd_mount under way is a chain: substitution, timeout, losetup),
# found by parent pid in /proc, all collected before the first is killed. <pid> itself is left to the caller.
cd_kill_tree() {
    ct_all=$1
    ct_new=$1
    while [ -n "$ct_new" ]; do
        ct_next=
        for ct_s in /proc/[0-9]*/stat; do
            { read -r ct_l < "$ct_s"; } 2> /dev/null || continue   # the redirect fails when the process is gone
            ct_r=${ct_l##*) }
            ct_r=${ct_r#* }
            for ct_n in $ct_new; do
                [ "${ct_r%% *}" = "$ct_n" ] || continue
                ct_d=${ct_s#/proc/}
                ct_next="$ct_next ${ct_d%/stat}"
            done
        done
        ct_all="$ct_all$ct_next"
        ct_new=$ct_next
    done
    for ct_p in $ct_all; do
        [ "$ct_p" = "$1" ] || kill -9 "$ct_p" 2> /dev/null
    done
}
# cd_req_clear: the request directory is the wine account's tree (it can put anything in it, or a link in its place):
# its contents are deleted AS the wine account, and root only takes the empty directory away with rmdir.
cd_req_clear() {
    if [ -e "$R$CD_REQ" ] || [ -L "$R$CD_REQ" ]; then
        wsh "rm -rf $(shq "$R$CD_REQ")"
        rmdir "$R$CD_REQ" 2> /dev/null
    fi
}
cd_watch_start() {
    cd_req_clear
    mkdir -m 0700 "$R$CD_REQ" && chown "$ARCA_WINE_USER" "$R$CD_REQ" || return 1
    # This shell's own pid (field 1 of /proc/self/stat; $$ is the main shell's, which differs inside a subshell).
    read -r cs_l < /proc/self/stat
    CD_PARENT=${cs_l%% *}
    ( trap - EXIT; cd_watch ) &
    CD_WATCH_PID=$!
}
# cd_watch_stop: no request is handled after it (the directory is gone, so wincd insert finds no session), and a
# cd_mount the watcher was in the middle of is killed with it, so no disc is attached or mounted after cd_eject.
cd_watch_stop() {
    if [ -n "$CD_WATCH_PID" ]; then
        kill -STOP "$CD_WATCH_PID" 2> /dev/null
        cd_kill_tree "$CD_WATCH_PID"
        kill -9 "$CD_WATCH_PID" 2> /dev/null
        wait "$CD_WATCH_PID" 2> /dev/null
        CD_WATCH_PID=
    fi
    cd_req_clear
}
if [ -n "$CDMODE" ]; then
    case ${1:-} in
    drives)
        shift
        cd_drives "$@"
        ;;
    eject) cd_eject ;;
    *)
        echo "usage: run.sh --cd drives [<image>...] | eject" >&2
        exit 2
        ;;
    esac
    exit $?
fi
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
    # LAV Filters (the DirectShow splitter and decoders Wine's own cannot replace): one shared copy in the component,
    # registered in each bottle once by regsvr32, with the files left where they are (Z:), so a bottle holds only
    # registry keys. The copy beside the prefix records which release is registered; a bottle made earlier gets it
    # here too. A failed registration is tried again at the next entry.
    LAV=$R/usr/local/share/winlab
    if [ -f "$LAV/lav.id" ] && ! wine_same "$LAV/lav.id" "$P/.arca-lav.id"; then
        LAVZ='Z:\usr\local\share\winlab\lav'
        chroot_run "WINEDEBUG=-all wine regsvr32 /s '$LAVZ\\LAVSplitter.ax' '$LAVZ\\LAVVideo.ax' '$LAVZ\\LAVAudio.ax' $WAITARG" \
            && as_w cp "$LAV/lav.id" "$P/.arca-lav.id"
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
        # The id is ~172 bytes, so the read must hold it whole (64 never matched and re-copied the tree on every entry).
        # Root debug mode (--root) skips this copy: as_w would leave root-owned files in the bottle.
        if [ -z "$ROOTMODE" ] && [ -d "$OT/otvdm-tree" ] && [ "$(cat "$OT/otvdm.id" 2>/dev/null)" != "$(wine_read "$P/.arca-otvdm.id" 4096 2>/dev/null)" ]; then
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
    # Before the trap below: a refused start must not kill what the job is doing.
    if job_busy; then echo "run.sh: $JOB_BUSY_MSG, no session started" >&2; exit "$JOB_BUSY_STATUS"; fi
    wine_kill || exit 1
    chroot_root "xstart" || exit 1
fi
if [ -n "$XMODE" ]; then
    # Whatever ends the command (a signal included), the disc watcher ends, what the wine account left running is
    # killed (a Wine process can outlive its session and would hold a disc or the X socket), the discs are ejected,
    # Xorg goes with it and the governor is put back.
    trap 'cd_watch_stop; wine_kill; cd_eject; governor_restore; chroot_root "xstart stop"' EXIT
    trap 'exit 143' INT TERM HUP
fi
if [ "$XMODE" = --x ]; then
    governor_hold
fi
if [ -n "$XMODE" ]; then
    cd_watch_start || echo "run.sh: no disc watcher (wincd insert will refuse)" >&2
fi
chroot_run "$*"
rc=$?
exit "$rc"
