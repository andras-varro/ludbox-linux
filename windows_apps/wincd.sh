#!/bin/sh
# wincd.sh - installed as /usr/local/bin/wincd in the lab chroot: CD images as Wine CD drives. A drive from
# I: on is an ISO 9660 or UDF image mounted read-only through a loop device at /mnt/cd/<letter>, with the
# dosdevices links <letter>: (the files) and <letter>:: (the device, from which Wine reads the volume label
# and serial). prefix.reg marks I: to L: as CD-ROM drives and opens an .iso or .cue double-clicked in Wine
# with `wincd insert`. A .cue (a .bin/.cue image, its data track the disc) goes through wincue: a data
# track of 2048-byte sectors is mounted from its .bin as it is, any other (MODE1/2352, MODE2/2352) is
# cooked once into an ISO in the cache $CACHE, keyed by the .bin's path, size and modification time, and
# the ISO is mounted. The session's discs keep the .cue path, and while drive <l> holds a cue image
# $STATE/<l>.cue is a symbolic link to the .cue (an absolute Unix path; Wine's CD audio code reads it to
# find the audio tracks); it is removed on eject and when an ISO replaces the cue. Wine's mount manager
# reads a drive's label and serial when it defines the drive, at the wineserver start, so after a disc
# change wincd-define has it define I: again with its loop device.
#   wincd drives [<image>...]   before Wine starts: each image (a Unix path) on its own drive from I:, or
#                               an empty I:; the images are the session's discs
#   wincd insert <image>        put <image> (a Windows or a Unix path) into I:, add it to the session's
#                               discs, have an install session give its Inno Setup installers Windows 10
#                               (winsession inno-scan) and open the drive in Wine's file browser
#   wincd eject                 unmount every drive, free its loop device, remove its links
#   wincd discs                 the session's discs, one Unix path per line
set -u
PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin
DOS=/root/.wine/dosdevices
MNT=/mnt/cd
STATE=/tmp/wincd
CACHE=/home/root/data/winecellar/cdcache
LETTERS='i j k l'

die() {
    echo "wincd: $*" >&2
    exit 1
}

# unix_path <path>: a Windows path through its drive's dosdevices link; a Unix path as it is.
unix_path() {
    case $1 in
    /*)
        printf '%s\n' "$1"
        ;;
    [A-Za-z]:\\*)
        l=$(printf '%s' "$1" | cut -c1 | tr '[:upper:]' '[:lower:]')
        root=$(readlink -f "$DOS/$l:") || return 1
        printf '%s/%s\n' "${root%/}" "$(printf '%s' "${1#??\\}" | tr '\134' /)"
        ;;
    *)
        return 1
        ;;
    esac
}

# mounted <letter>: whether a disc is mounted on the drive. mountpoint(1) is no use here: a 32-bit stat of a
# file on a large ISO fails with EOVERFLOW (inode numbers past 32 bits), which reads as "not mounted".
mounted() {
    grep -q " $MNT/$1 " /proc/mounts
}

# claim <letter>: a free loop device for the drive and its two links.
claim() {
    dev=$(losetup -f) || die "no free loop device"
    mkdir -p "$STATE" "$MNT/$1"
    echo "$dev" > "$STATE/$1.loop"
    ln -sfn "$MNT/$1" "$DOS/$1:"
    ln -sfn "$dev" "$DOS/$1::"
}

# is_cue <image>: true for a .cue, whatever the case of the extension.
is_cue() {
    case $1 in
    *.[cC][uU][eE]) return 0 ;;
    *) return 1 ;;
    esac
}

# image_file <image>: the file to loop-mount for <image>. An ISO is its own file. A .cue is the .bin itself
# when its data track has 2048-byte sectors, else the cached ISO that wincue cooks from the data track (the
# first use of an image takes tens of seconds, the later ones none).
image_file() {
    if ! is_cue "$1"; then
        printf '%s\n' "$1"
        return 0
    fi
    f=$(wincue --data-file "$1")
    rc=$?
    if [ "$rc" -eq 0 ]; then
        printf '%s\n' "$f"
        return 0
    fi
    [ "$rc" -eq 3 ] || return 1
    key=$(wincue --key "$1") || return 1
    key=$(printf '%s\n%s\n' "$1" "$key" | md5sum | cut -c1-16)
    iso=$CACHE/$key.iso
    if [ ! -f "$iso" ]; then
        mkdir -p "$CACHE" || return 1
        echo "wincd: cooking $1 into an ISO (once, it can take a minute)" >&2
        wincue "$1" "$iso" || return 1
    fi
    printf '%s\n' "$iso"
}

# attach <letter> <file> <image>: mount <file> (from image_file) as the drive's disc; <image> is what the
# user gave, and when it is a .cue the drive's link $STATE/<letter>.cue points to it.
attach() {
    dev=$(cat "$STATE/$1.loop")
    losetup -r "$dev" "$2" || return 1
    if ! mount -r "$dev" "$MNT/$1"; then
        losetup -d "$dev"
        return 1
    fi
    if is_cue "$3"; then
        case $3 in
        /*) ln -sfn "$3" "$STATE/$1.cue" ;;
        *) ln -sfn "$PWD/$3" "$STATE/$1.cue" ;;
        esac
    else
        rm -f "$STATE/$1.cue"
    fi
}

# release <letter>: unmount the drive and free its loop device; fails while a file on the disc is open.
release() {
    if mounted "$1"; then
        umount "$MNT/$1" 2>/dev/null || return 1
    fi
    dev=$(cat "$STATE/$1.loop" 2>/dev/null) || return 0
    if losetup "$dev" >/dev/null 2>&1; then
        losetup -d "$dev"
    fi
}

eject() {
    for l in $LETTERS; do
        if mounted "$l" && ! umount "$MNT/$l" 2>/dev/null; then
            umount -l "$MNT/$l"
        fi
        dev=$(cat "$STATE/$l.loop" 2>/dev/null) && losetup "$dev" >/dev/null 2>&1 && losetup -d "$dev"
        rm -f "$DOS/$l:" "$DOS/$l::" "$STATE/$l.loop" "$STATE/$l.cue"
    done
}

drives() {
    eject
    mkdir -p "$STATE"
    : > "$STATE/discs"
    if [ $# -eq 0 ]; then
        claim i
        return 0
    fi
    n=0
    for img in "$@"; do
        n=$((n + 1))
        l=$(echo "$LETTERS" | cut -d' ' -f"$n")
        if [ -z "$l" ]; then
            echo "wincd: no drive left for $img" >&2
            break
        fi
        claim "$l"
        if file=$(image_file "$img") && attach "$l" "$file" "$img"; then
            echo "$img" >> "$STATE/discs"
        else
            echo "wincd: cannot mount $img" >&2
            rm -f "$DOS/$l:" "$DOS/$l::" "$STATE/$l.loop" "$STATE/$l.cue"
            n=$((n - 1))
        fi
    done
}

insert() {
    img=$(unix_path "$1") || die "cannot map '$1' to a Unix path"
    if [ ! -f "$img" ]; then
        die "no image $img"
    fi
    file=$(image_file "$img") || die "cannot read $img"
    if [ ! -f "$STATE/i.loop" ]; then
        claim i
    elif ! release i; then
        # A program still has a file open on the old disc: it stays readable for that program, and the new
        # disc goes on another loop device.
        umount -l "$MNT/i"
        claim i
    fi
    attach i "$file" "$img" || die "cannot mount $img"
    if ! grep -qxF "$img" "$STATE/discs" 2>/dev/null; then
        echo "$img" >> "$STATE/discs"
    fi
    if ! WINEDEBUG=-all wine /usr/local/lib/wincd-define.exe i "$MNT/i" "$(cat "$STATE/i.loop")" < /dev/null; then
        echo "wincd: I: keeps the label and serial of the disc before" >&2
    fi
    # In an install session the session reports Windows 98, which an Inno Setup installer on the disc refuses.
    winsession inno-scan "$MNT/i"
    if [ -n "${DISPLAY:-}" ]; then
        WINEDEBUG=-all wine explorer "I:\\" > /dev/null 2>&1 < /dev/null &
    fi
}

case ${1:-} in
drives)
    shift
    drives "$@"
    ;;
insert)
    if [ $# -ne 2 ]; then
        echo "usage: wincd insert <image>" >&2
        exit 2
    fi
    insert "$2"
    ;;
eject)
    eject
    ;;
discs)
    cat "$STATE/discs" 2>/dev/null
    ;;
*)
    echo "usage: wincd drives [<image>...] | insert <image> | eject | discs" >&2
    exit 2
    ;;
esac
