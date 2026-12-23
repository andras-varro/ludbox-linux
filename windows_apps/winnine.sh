#!/bin/sh
# winnine.sh - installed as /usr/local/bin/winnine in the lab chroot: switch one program's Direct3D 9 and 8 between
# Wine's own (wined3d on GL through VirtualGL) and Gallium Nine, which runs Direct3D 9 natively on V3D. "on" links
# the Nine bridge into the program's folder as d3d9.dll and d3d8to9, which turns Direct3D 8 into Direct3D 9 calls,
# as d3d8.dll, and sets both load orders to native; a d3d8.dll of the program's own stays in charge of Direct3D 8.
# "off" removes what "on" made. Wine looks a native DLL up in the program's folder first, and the override goes by
# the program's file name. wine.sh sets the environment the bridge and the adapter read. "auto" (winentries, after
# an install or an add) does "on" when the program uses Direct3D 9 or 8 and leaves it as it is otherwise.
# Usage: winnine on|off|status|auto <the program's .exe, as a path in the chroot>
# WINNINE_BRIDGE, WINNINE_D3D8: the tests point them at fixtures.
BRIDGE=${WINNINE_BRIDGE:-/usr/local/lib/wine-nine/d3d9-nine.dll.so}
D3D8=${WINNINE_D3D8:-/usr/local/lib/wine-nine/d3d8to9.dll}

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
link8="$dir/d3d8.dll"
key="HKCU\\Software\\Wine\\AppDefaults\\$name\\DllOverrides"

# ours <path> <target>: the path is a link winnine made to that target.
ours() {
    [ -L "$1" ] && [ "$(readlink "$1")" = "$2" ]
}

# own_dll <name>...: the first DLL of these names, in any letter case, in the program's folder that winnine did not
# link there.
own_dll() {
    for n in "$@"; do
        find "$dir" -maxdepth 1 -iname "$n"
    done | while IFS= read -r f; do
        if ! ours "$f" "$BRIDGE" && ! ours "$f" "$D3D8"; then
            echo "$f"
            break
        fi
    done
}

# names_d3d: the program, or a DLL in its folder or one level below, names d3d9.dll or d3d8.dll as an import or as
# a LoadLibrary string. Other programs in the folder (set-up and launcher tools) are not read.
names_d3d() {
    { printf '%s\n' "$exe"; find "$dir" -maxdepth 2 -type f -iname '*.dll' -size -40M 2> /dev/null; } \
        | while IFS= read -r f; do
            if grep -a -i -q 'd3d[89]\.dll' "$f"; then
                echo yes
                break
            fi
        done | grep -q yes
}

if [ "$verb" = auto ]; then
    if ! ours "$link" "$BRIDGE"; then
        # A d3d9.dll, d3d8.dll or ddraw.dll of the program's own is a wrapper it ships with, and stays in charge.
        own=$(own_dll d3d9.dll d3d8.dll ddraw.dll)
        if [ -n "$own" ]; then
            echo "winnine: $name ships its own $(basename "$own"), left as it is"
            exit 0
        fi
        if ! names_d3d; then
            echo "winnine: $name does not use Direct3D 9 or 8, left as it is"
            exit 0
        fi
    fi
    verb=on
fi

case $verb in
on)
    if [ ! -f "$BRIDGE" ]; then
        echo "winnine: the lab has no Nine bridge ($BRIDGE)" >&2
        exit 1
    fi
    if [ ! -f "$D3D8" ]; then
        echo "winnine: the lab has no d3d8to9 ($D3D8)" >&2
        exit 1
    fi
    own=$(own_dll d3d9.dll)
    if [ -n "$own" ]; then
        echo "winnine: $own belongs to the program, left as it is" >&2
        exit 1
    fi
    ln -sfn "$BRIDGE" "$link"
    # native,builtin: another program of the same file name without the link keeps Wine's own DLL.
    WINEDEBUG=-all wine reg add "$key" /v d3d9 /d native,builtin /f > /dev/null
    if [ -z "$(own_dll d3d8.dll)" ]; then
        ln -sfn "$D3D8" "$link8"
        WINEDEBUG=-all wine reg add "$key" /v d3d8 /d native,builtin /f > /dev/null
    fi
    echo "winnine: $name uses Gallium Nine"
    ;;
off)
    if ours "$link" "$BRIDGE"; then
        rm -f "$link"
    fi
    WINEDEBUG=-all wine reg delete "$key" /v d3d9 /f > /dev/null 2>&1
    if ours "$link8" "$D3D8"; then
        rm -f "$link8"
        WINEDEBUG=-all wine reg delete "$key" /v d3d8 /f > /dev/null 2>&1
    fi
    echo "winnine: $name uses Wine's Direct3D"
    ;;
status)
    if ours "$link" "$BRIDGE"; then
        echo "nine"
    else
        echo "wined3d"
    fi
    ;;
esac
