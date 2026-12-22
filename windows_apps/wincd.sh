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
# The wine account runs this; the loop device and the mount need root and are the unit's `run.sh --cd`, which
# calls `wincd resolve` and `wincd link` through the chroot and mounts between them. A disc put in while Wine
# runs is a request file in $REQ, which the root shell of the session (run.sh's disc watcher) answers in "res".
#   wincd resolve <image>       the file run.sh mounts for <image> (a Unix path): the image, the .bin, or the cooked ISO
#   wincd link <l> <loop> [<image>]  after run.sh --cd has mounted the disc: the drive's links and records
#   wincd insert <image>        a Windows or Unix path: ask the session's watcher to mount it on I:, then link, define, scan, show
#   wincd eject                 remove the links and records (run.sh --cd eject unmounts and frees the loops)
#   wincd discs                 the session's discs, one Unix path per line
set -u
PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin
DOS=$HOME/.wine/dosdevices
MNT=/mnt/cd
STATE=/tmp/wincd
CACHE=$HOME/cdcache
LETTERS='i j k l'
REQ=/tmp/.wincd-req

die() {
    echo "wincd: $*" >&2
    exit 1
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

# link <letter> <loop device> [<image>]: the drive's links and records, as the wine account; run.sh --cd (root)
# has mounted the disc on $MNT/<letter> and names the loop device. <image> is what the user gave, and when it is
# a .cue the drive's link $STATE/<letter>.cue points to it.
link() {
    mkdir -p "$STATE" "$DOS" || die "cannot write $STATE"
    echo "$2" > "$STATE/$1.loop"
    ln -sfn "$MNT/$1" "$DOS/$1:"
    ln -sfn "$2" "$DOS/$1::"
    if [ $# -lt 3 ]; then
        rm -f "$STATE/$1.cue"
        return 0
    fi
    if is_cue "$3"; then
        case $3 in
        /*) ln -sfn "$3" "$STATE/$1.cue" ;;
        *) ln -sfn "$PWD/$3" "$STATE/$1.cue" ;;
        esac
    else
        rm -f "$STATE/$1.cue"
    fi
    if ! grep -qxF "$3" "$STATE/discs" 2>/dev/null; then
        echo "$3" >> "$STATE/discs"
    fi
}

# eject: the wine account's half of an eject, the links and records. The unmount and the loop device are the root
# side's (run.sh --cd eject).
eject() {
    for l in $LETTERS; do
        rm -f "$DOS/$l:" "$DOS/$l::" "$STATE/$l.loop" "$STATE/$l.cue"
    done
    rm -f "$STATE/discs"
}

# unix_path <path>: a Windows path through its drive's dosdevices link; a Unix path as it is.
unix_path() {
    case $1 in
    /*) printf '%s\n' "$1" ;;
    [A-Za-z]:\\*)
        l=$(printf '%s' "$1" | cut -c1 | tr '[:upper:]' '[:lower:]')
        root=$(readlink -f "$DOS/$l:") || return 1
        printf '%s/%s\n' "${root%/}" "$(printf '%s' "${1#??\\}" | tr '\134' /)"
        ;;
    *) return 1 ;;
    esac
}

# insert <image>: the loop device and the mount are root's, so the image goes to the disc watcher in the session's
# root shell (run.sh): a request file, then a wait of up to 20 s for its answer. A .cue is cooked here first (the
# cache is ours), so the watcher's own `wincd resolve` finds the ISO ready.
insert() {
    img=$(unix_path "$1") || die "cannot map '$1' to a Unix path"
    case $img in
    *'
'*) die "a path with a line break cannot be inserted" ;;
    esac
    [ -f "$img" ] || die "no image $img"
    image_file "$img" > /dev/null || die "cannot read $img"
    [ -d "$REQ" ] || die "no session is running, so the disc cannot be changed"
    rm -f "$REQ/res"
    { printf 'i\n%s\n' "$img" > "$REQ/req.$$" && mv -f "$REQ/req.$$" "$REQ/req"; } || die "cannot write the request"
    n=0
    while [ ! -f "$REQ/res" ]; do
        n=$((n + 1))
        if [ "$n" -gt 20 ]; then
            rm -f "$REQ/req" "$REQ/req.$$"
            die "the session did not answer; $img is not mounted"
        fi
        sleep 1
    done
    res=$(head -c 200 "$REQ/res")
    rm -f "$REQ/res"
    case $res in
    "ok /dev/loop"*) ;;
    *) die "$img: $res" ;;
    esac
    link i "${res#ok }" "$img"
    if ! WINEDEBUG=-all wine /usr/local/lib/wincd-define.exe i "$MNT/i" "${res#ok }" < /dev/null; then
        echo "wincd: I: keeps the label and serial of the disc before" >&2
    fi
    # In an install session the session reports Windows ME, which an Inno Setup installer on the disc refuses.
    winsession inno-scan "$MNT/i"
    if [ -n "${DISPLAY:-}" ]; then
        WINEDEBUG=-all wine explorer "I:\\" > /dev/null 2>&1 < /dev/null &
    fi
}

case ${1:-} in
resolve)
    if [ $# -ne 2 ]; then
        echo "usage: wincd resolve <image>" >&2
        exit 2
    fi
    [ -f "$2" ] || die "no image $2"
    image_file "$2"
    ;;
link)
    if [ $# -lt 3 ] || [ $# -gt 4 ]; then
        echo "usage: wincd link <letter> <loop device> [<image>]" >&2
        exit 2
    fi
    case $2 in
    [ijkl]) ;;
    *) die "bad drive letter $2" ;;
    esac
    shift
    link "$@"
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
    echo "usage: wincd resolve <image> | link <letter> <loop device> [<image>] | insert <image> | eject | discs" >&2
    exit 2
    ;;
esac
