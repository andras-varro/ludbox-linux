#!/bin/sh
# winnine.sh - installed as /usr/local/bin/winnine in the lab chroot: switch one program's Direct3D 9 between
# Wine's own (wined3d on GL through VirtualGL) and Gallium Nine, which runs Direct3D 9 natively on V3D. "on"
# links the Nine bridge into the program's folder as d3d9.dll and sets the program's d3d9 load order to
# native; "off" removes both. Wine looks a native DLL up in the program's folder first, and the override goes
# by the program's file name. wine.sh sets the environment the bridge and the adapter read. "auto" (winentries,
# after an install or an add) does "on" when the program uses Direct3D 9 and leaves it as it is otherwise.
# Usage: winnine on|off|status|auto <the program's .exe, as a path in the chroot>
# WINNINE_BRIDGE: the tests point it at a fixture.
BRIDGE=${WINNINE_BRIDGE:-/usr/local/lib/wine-nine/d3d9-nine.dll.so}

case ${1:-} in
on | off | status | auto) ;;
*)
    echo "usage: winnine on|off|status|auto <program.exe path>" >&2
    exit 2
    ;;
esac
verb=$1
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

# names_d3d9: the program, or a DLL in its folder or one level below, names d3d9.dll as an import or as a
# LoadLibrary string. Other programs in the folder (set-up and launcher tools) are not read.
names_d3d9() {
    { printf '%s\n' "$exe"; find "$dir" -maxdepth 2 -type f -iname '*.dll' -size -40M 2> /dev/null; } \
        | while IFS= read -r f; do
            if grep -a -i -q 'd3d9\.dll' "$f"; then
                echo yes
                break
            fi
        done | grep -q yes
}

if [ "$verb" = auto ]; then
    if ours; then
        echo "winnine: $name uses Gallium Nine"
        exit 0
    fi
    # A d3d9.dll, d3d8.dll or ddraw.dll of the program's own is a wrapper it ships with, and stays in charge.
    own=$(find "$dir" -maxdepth 1 \( -iname d3d9.dll -o -iname d3d8.dll -o -iname ddraw.dll \) | head -n 1)
    if [ -n "$own" ]; then
        echo "winnine: $name ships its own $(basename "$own"), left as it is"
        exit 0
    fi
    if ! names_d3d9; then
        echo "winnine: $name does not use Direct3D 9, left as it is"
        exit 0
    fi
    verb=on
fi

case $verb in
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
