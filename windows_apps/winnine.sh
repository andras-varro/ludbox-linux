#!/bin/sh
# winnine.sh - installed as /usr/local/bin/winnine in the lab chroot: switch one program's Direct3D 9 between
# Wine's own (wined3d on GL through VirtualGL) and Gallium Nine, which runs Direct3D 9 natively on V3D. "on"
# links the Nine bridge into the program's folder as d3d9.dll and sets the program's d3d9 load order to
# native; "off" removes both. Wine looks a native DLL up in the program's folder first, and the override goes
# by the program's file name. wine.sh sets the environment the bridge and the adapter read.
# Usage: winnine on|off|status <the program's .exe, as a path in the chroot>
BRIDGE=/usr/local/lib/wine-nine/d3d9-nine.dll.so

case ${1:-} in
on | off | status) ;;
*)
    echo "usage: winnine on|off|status <program.exe path>" >&2
    exit 2
    ;;
esac
exe=${2:-}
if [ ! -f "$exe" ]; then
    echo "winnine: no such program '$exe'" >&2
    exit 1
fi
dir=$(dirname "$exe")
name=$(basename "$exe")
link="$dir/d3d9.dll"
key="HKCU\\Software\\Wine\\AppDefaults\\$name\\DllOverrides"

ours() {
    [ -L "$link" ] && [ "$(readlink "$link")" = "$BRIDGE" ]
}

case $1 in
on)
    if [ ! -f "$BRIDGE" ]; then
        echo "winnine: the lab has no Nine bridge ($BRIDGE)" >&2
        exit 1
    fi
    if [ -e "$link" ] && ! ours; then
        echo "winnine: $link belongs to the program, left as it is" >&2
        exit 1
    fi
    ln -sfn "$BRIDGE" "$link"
    # native,builtin: another program of the same file name without the link keeps Wine's own d3d9.
    WINEDEBUG=-all wine reg add "$key" /v d3d9 /d native,builtin /f > /dev/null
    echo "winnine: $name uses Gallium Nine"
    ;;
off)
    if ours; then
        rm -f "$link"
    fi
    WINEDEBUG=-all wine reg delete "$key" /v d3d9 /f > /dev/null 2>&1
    echo "winnine: $name uses Wine's Direct3D 9"
    ;;
status)
    if ours; then
        echo "nine"
    else
        echo "wined3d"
    fi
    ;;
esac
