#!/bin/sh
# winentries.sh - installed as /usr/local/bin/winentries in the lab chroot: make the Windows Games folder
# of the unit's launcher, /ludbox/apps. It holds an Install tile, one tile per program shortcut that an
# installer put in a Start Menu or on a Desktop, and one per added program (/ludbox/added). A tile is the
# manifest <id>.app, the script <id>.sh that the launcher starts (win.sh play <id> on the unit), the run
# file <id>.run (kind and Unix path, read by winsession), the icon <id>.ppm when one is found, and the
# screen size <id>.screen once the tile has run (winsession). Paths in a manifest are the unit's, under
# the lab directory named in /ludbox/host-lab.
#   winentries                          make the folder again
#   winentries add <program> [<name>]   add a program (a Unix path in the chroot), then make the folder
#   winentries new <list>               after an install that put no shortcut, add the programs of drive C:
#                                       that are not in <list> (winsession snapshot), then make the folder
set -u
APPS=/ludbox/apps
ADDED=/ludbox/added
DRIVE_C=/root/.wine/drive_c
MENUS="$DRIVE_C/ProgramData/Microsoft/Windows/Start Menu/Programs
$DRIVE_C/users/root/AppData/Roaming/Microsoft/Windows/Start Menu/Programs"
DESKTOPS="$DRIVE_C/users/Public/Desktop
$DRIVE_C/users/root/Desktop"
XDG_APPS=/root/.local/share/applications/wine/Programs
XDG_ICONS=/root/.local/share/icons/hicolor
TILE_BG='#2d2d3c'
# Shortcuts and programs that are not the game: uninstallers, documents, links, set-up and config tools.
NOT_GAME='(^|[^a-z])(un-?install|unins[0-9]*|uninst|deinstall|remove|readme|read me|manual|help|faq|website|web site|homepage|on the web|register|registration|license|licence|setup|dxsetup|directx|vcredist|install|config|configure|configuration|support|update)([^a-z]|$)'
MAX_NEW=6

LAB=$(cat /ludbox/host-lab 2>/dev/null) || LAB=
if [ -z "$LAB" ]; then
    echo "winentries: /ludbox/host-lab names no lab directory" >&2
    exit 1
fi
HOST_APPS=$LAB/root$APPS

not_game() {
    printf '%s\n' "$1" | grep -qiE "$NOT_GAME"
}

slug() {
    printf '%s' "$1" | tr '[:upper:]' '[:lower:]' | tr -c 'a-z0-9' '-' | tr -s '-' | sed 's/^-//; s/-$//' \
        | cut -c1-24
}

# to_ppm <image> <ppm>: the largest frame of an image, flattened on the tile colour, at 96x96.
to_ppm() {
    w=$(identify -format '%w\n' "$1" 2>/dev/null | sort -n | tail -1)
    if [ -z "$w" ]; then
        return 1
    fi
    n=$(identify -format '%w %p\n' "$1" | sort -n | tail -1 | cut -d' ' -f2)
    if [ "$w" -le 96 ]; then
        filter=point
    else
        filter=Lanczos
    fi
    convert "$1[$n]" -background "$TILE_BG" -alpha remove -alpha off -filter "$filter" -resize 96x96 \
        -gravity center -extent 96x96 -depth 8 "ppm:$2"
}

# icon_png <.desktop file>: the widest PNG that winemenubuilder saved for a shortcut. Its size
# directories follow the program's icons, which need not be square.
icon_png() {
    ic=$(sed -n 's/^Icon=//p' "$1" 2>/dev/null | head -1)
    if [ -z "$ic" ]; then
        return 1
    fi
    if [ -f "$ic" ]; then
        echo "$ic"
        return 0
    fi
    best=
    bw=0
    for p in "$XDG_ICONS"/*/apps/"$ic".png; do
        if [ -f "$p" ]; then
            w=$(identify -format '%w' "$p" 2>/dev/null)
            if [ "${w:-0}" -gt "$bw" ]; then
                bw=$w
                best=$p
            fi
        fi
    done
    if [ -z "$best" ]; then
        return 1
    fi
    echo "$best"
}

# icon_exe <program> <ppm>: the program's own icon, with icoutils.
icon_exe() {
    if ! command -v wrestool >/dev/null; then
        return 1
    fi
    t=$(mktemp -d)
    wrestool -x -t 14 -o "$t" "$1" 2>/dev/null
    for ico in "$t"/*.ico; do
        if [ -f "$ico" ]; then
            to_ppm "$ico" "$2" && break
        fi
    done
    rm -rf "$t"
    [ -s "$2" ]
}

# tile <kind> <path> <name> <.desktop file or empty>
tile() {
    id=w-$(slug "$3")-$(printf '%s' "$2" | cksum | awk '{printf "%08x", $1}')
    if grep -qxF "$id" "$SEEN" || grep -qxiF "$3" "$NAMES"; then
        return 0
    fi
    echo "$id" >> "$SEEN"
    echo "$3" >> "$NAMES"
    printf '%s\n%s\n' "$1" "$2" > "$APPS/$id.run"
    printf '#!/bin/sh\nexec %s/win.sh play %s\n' "$LAB" "$id" > "$APPS/$id.sh"
    chmod 755 "$APPS/$id.sh"
    ppm=$APPS/$id.ppm
    if [ ! -s "$ppm" ]; then
        rm -f "$ppm"
        if [ -n "$4" ] && png=$(icon_png "$4"); then
            to_ppm "$png" "$ppm" || rm -f "$ppm"
        elif [ "$1" = exe ]; then
            icon_exe "$2" "$ppm" || rm -f "$ppm"
        fi
    fi
    {
        echo "name=$3"
        echo "exec=$HOST_APPS/$id.sh"
        if [ -s "$ppm" ]; then
            echo "icon=$HOST_APPS/$id.ppm"
        fi
        echo "args=none"
    } > "$APPS/$id.app"
}

# shortcuts <root> <.desktop root or empty>: a tile for each game shortcut under <root>.
shortcuts() {
    find -H "$1" -iname '*.lnk' 2>/dev/null | sort | while IFS= read -r lnk; do
        rel=${lnk#"$1"/}
        rel=$(printf '%s' "$rel" | sed 's/\.[lL][nN][kK]$//')
        name=${rel##*/}
        if not_game "$name"; then
            continue
        fi
        # A shortcut to a document or a web page names no program.
        if ! tr -d '\000' < "$lnk" | grep -aqiE '\.(exe|bat|com)'; then
            continue
        fi
        df=
        if [ -n "$2" ]; then
            df=$2/$rel.desktop
        fi
        tile lnk "$lnk" "$name" "$df"
    done
}

# Drawn icons for the Install tile and the unit's Windows Games tile.
static_icons() {
    if [ ! -s "$APPS/install.ppm" ]; then
        convert -size 96x96 "xc:$TILE_BG" -fill '#d0d0d8' -draw 'roundrectangle 10,14 86,82 6,6' \
            -fill '#3060c0' -draw 'rectangle 12,16 84,28' -fill "$TILE_BG" -draw 'rectangle 14,32 82,78' \
            -fill '#60c060' -draw 'rectangle 42,38 54,56' -draw 'polygon 32,56 64,56 48,72' \
            -depth 8 "ppm:$APPS/install.ppm"
    fi
    if [ ! -s /ludbox/windows_games.ppm ]; then
        convert -size 96x96 "xc:$TILE_BG" -fill '#d0d0d8' -draw 'roundrectangle 10,14 86,82 6,6' \
            -fill '#3060c0' -draw 'rectangle 12,16 84,28' -fill "$TILE_BG" -draw 'rectangle 14,32 82,78' \
            -fill '#e0b030' -draw 'polygon 40,40 40,72 66,56' \
            -depth 8 ppm:/ludbox/windows_games.ppm
    fi
}

make_folder() {
    mkdir -p "$APPS" "$ADDED"
    SEEN=$(mktemp)
    NAMES=$(mktemp)
    rm -f "$APPS"/w-*.app "$APPS"/w-*.sh "$APPS"/w-*.run
    static_icons
    printf '#!/bin/sh\nexec %s/win.sh install\n' "$LAB" > "$APPS/install.sh"
    chmod 755 "$APPS/install.sh"
    printf 'name=Install\nexec=%s/install.sh\nicon=%s/install.ppm\nargs=none\n' "$HOST_APPS" "$HOST_APPS" \
        > "$APPS/install.app"
    printf '%s\n' "$MENUS" | while IFS= read -r m; do
        shortcuts "$m" "$XDG_APPS"
    done
    printf '%s\n' "$DESKTOPS" | while IFS= read -r m; do
        shortcuts "$m" /root/Desktop
    done
    for a in "$ADDED"/*.run; do
        if [ -f "$a" ]; then
            { IFS= read -r kind; IFS= read -r path; IFS= read -r name; } < "$a"
            if [ -f "$path" ]; then
                tile "$kind" "$path" "$name" ""
            fi
        fi
    done
    # Icons and screen sizes (winsession) of tiles that are gone.
    for p in "$APPS"/w-*.ppm "$APPS"/w-*.screen; do
        if [ -f "$p" ] && [ ! -f "${p%.*}.app" ]; then
            rm -f "$p"
        fi
    done
    rm -f "$SEEN" "$NAMES"
}

# add <program> [<name>]
add() {
    case $1 in
    /*) ;;
    *)
        echo "winentries: '$1' is not an absolute path" >&2
        return 2
        ;;
    esac
    if [ ! -f "$1" ]; then
        echo "winentries: no program $1" >&2
        return 1
    fi
    name=${2:-$(basename "$1" | sed 's/\.[eE][xX][eE]$//')}
    mkdir -p "$ADDED"
    printf 'exe\n%s\n%s\n' "$1" "$name" > "$ADDED/$(slug "$name")-$(printf '%s' "$1" | cksum | awk '{printf "%08x", $1}').run"
}

case ${1:-} in
"")
    make_folder
    ;;
add)
    if [ $# -lt 2 ]; then
        echo "usage: winentries add <program> [<name>]" >&2
        exit 2
    fi
    add "$2" "${3:-}" && make_folder
    ;;
new)
    if [ $# -lt 2 ] || [ ! -f "$2" ]; then
        echo "usage: winentries new <list>" >&2
        exit 2
    fi
    after=$(mktemp)
    find "$DRIVE_C" -path "$DRIVE_C/windows" -prune -o \( -iname '*.exe' -o -iname '*.lnk' \) -print 2>/dev/null \
        | sort > "$after"
    fresh=$(comm -13 "$2" "$after")
    rm -f "$after"
    if ! printf '%s\n' "$fresh" | grep -qi '\.lnk$'; then
        printf '%s\n' "$fresh" | grep -i '\.exe$' | while IFS= read -r exe; do
            if ! not_game "$(basename "$exe" | sed 's/\.[eE][xX][eE]$//')"; then
                echo "$exe"
            fi
        done | head -n "$MAX_NEW" | while IFS= read -r exe; do
            add "$exe"
        done
    fi
    make_folder
    ;;
*)
    echo "usage: winentries [add <program> [<name>] | new <list>]" >&2
    exit 2
    ;;
esac
