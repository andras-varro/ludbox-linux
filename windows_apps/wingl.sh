#!/bin/sh
# wingl.sh - installed as /usr/local/bin/wingl in the lab chroot: the OpenGL extension year of one program.
# OpenGL programs of the late 1990s and early 2000s copy the whole GL_EXTENSIONS string into a fixed buffer, and
# Mesa's list is far longer than any of that time, so they stop on a buffer overrun. A program can only use the
# extensions that existed when it was linked, so winsession sets Mesa's MESA_EXTENSION_MAX_YEAR to the year of
# the program's PE header, and Mesa then lists only the extensions of that year and before. Direct3D programs are
# left out: Wine's Direct3D runs on OpenGL and needs the newer extensions. ddraw.dll does not count, because
# OpenGL programs load it to read the size of the video memory.
# Usage: wingl year <the program's .exe, as a path in the chroot>: prints the year, or nothing for no limit.

case ${1:-} in
year) ;;
*)
    echo "usage: wingl year <program.exe path>" >&2
    exit 2
    ;;
esac
exe=${2:-}
if [ ! -f "$exe" ]; then
    echo "wingl: no such program '$exe'" >&2
    exit 1
fi
dir=$(dirname "$exe")

# link_year: the year of the link time stamp in the PE file header, or nothing for a file that is not a PE image.
link_year() {
    if [ "$(head -c 2 "$exe")" != MZ ]; then
        return 0
    fi
    pe=$(od -A n -t u4 -j 60 -N 4 "$exe" 2> /dev/null | tr -d ' ')
    if [ -z "$pe" ] || [ "$(od -A n -c -j "$pe" -N 4 "$exe" 2> /dev/null | tr -d ' ')" != 'PE\0\0' ]; then
        return 0
    fi
    date -u -d "@$(od -A n -t u4 -j $((pe + 8)) -N 4 "$exe" | tr -d ' ')" +%Y
}

# names <extended regular expression>: the program, or a DLL in its folder or one level below, carries it as an
# import or as a LoadLibrary string. Other programs in the folder (set-up and launcher tools) are not read.
names() {
    { printf '%s\n' "$exe"; find "$dir" -maxdepth 2 -type f -iname '*.dll' -size -40M 2> /dev/null; } \
        | while IFS= read -r f; do
            if grep -a -i -q -E "$1" "$f"; then
                echo yes
                break
            fi
        done | grep -q yes
}

year=$(link_year)
# Some linkers write a fixed stamp from 1992 instead of the link time; a stamp after today is no link time either.
if [ -z "$year" ] || [ "$year" -lt 1995 ] || [ "$year" -gt "$(date -u +%Y)" ]; then
    exit 0
fi
if names 'opengl32' && ! names 'd3d[0-9][0-9_]*\.dll'; then
    echo "$year"
fi
