#!/bin/sh
# winentries.sh - installed as /usr/local/bin/winentries in the lab chroot: make the Wine Cellar folder
# of the unit's launcher, /ludbox/apps. It holds the Install, Uninstall, Files and Add program tiles (pinned first), one tile per
# program shortcut that an installer put in a Start Menu or on a Desktop, and one per added program
# (/ludbox/added). A tile is the
# manifest <id>.app (privileged=yes: the launcher runs /opt/games/arca_priv wine-launch <id>, which re-validates the id), the run
# file <id>.run (kind and Unix path, read by winsession), the icon <id>.ppm when one is found, the
# screen size <id>.screen and the OpenGL extension year <id>.gl once the tile has run (winsession), and the
# disc images <id>.cd (one Unix path per line, the CD drives of its sessions) of a tile that an install from
# disc images made. Paths in a manifest are the unit's.
#   winentries                          make the folder again
#   winentries add <program> [<name>]   add a program (a Unix path in the chroot), make the folder, and
#                                       pick its Direct3D path (winnine auto)
#   winentries new <list> [<discs>]     after an install: add the programs of drive C: that are not in
#                                       <list> (winsession snapshot) when it put no shortcut, make the
#                                       folder, give each new tile the images listed in <discs>, and pick
#                                       the Direct3D path of each new tile's program
#   winentries hide <path>              hold the Desktop shortcuts for a play session and print where
#                                       <path> is meanwhile
#   winentries target <.lnk>            print the Unix path of the program a shortcut starts
#   winentries show                     put the held Desktop shortcuts back
#   winentries remove <tile id>         delete the added program a tile (w-...) was made from and make the folder again
#   winentries folder-icon <file>       draw the Wine Cellar tile icon (the component build runs it as root)
set -u
# LUDBOX is /ludbox in the chroot; the tests point it at a fixture. HOME is the wine account's home (run.sh
# sets it): the bottle link .wine, the added and desktop-held folders live there, the tiles in APPS.
LUDBOX=${LUDBOX:-/ludbox}
APPS=$LUDBOX/apps
HELPER=/opt/games/arca_priv
ADD_SH=/opt/arca/wine-add.sh   # the Add program wrapper (a manifest args= cannot carry the page flag)
WUSER=${WINUSER:-$(id -un 2>/dev/null || echo wine)}
ADDED=$HOME/added
HELD=$HOME/desktop-held
DRIVE_C=$HOME/.wine/drive_c
MENUS="$DRIVE_C/ProgramData/Microsoft/Windows/Start Menu/Programs
$DRIVE_C/users/$WUSER/AppData/Roaming/Microsoft/Windows/Start Menu/Programs"
PUBLIC_DESKTOP=$DRIVE_C/users/Public/Desktop
USER_DESKTOP=$DRIVE_C/users/$WUSER/Desktop
XDG_APPS=$HOME/.local/share/applications/wine/Programs
XDG_ICONS=$HOME/.local/share/icons/hicolor
TILE_BG='#2d2d3c'
# Shortcuts and programs that are not the game: uninstallers, documents, links, set-up and config tools.
NOT_GAME='(^|[^a-z])(un-?install|unins[0-9]*|uninst|deinstall|remove|readme|read me|manual|documentation|help|faq|website|web site|homepage|on the web|register|registration|license|licence|setup|dxsetup|directx|vcredist|install|config|configure|configuration|support|update|updater|patcher|patch notes|safe mode|(start|play|join|go|connect)[ _-]*(online|on-line|internet|web)|(online|on-line|internet)[ _-]*(game|games|play|multiplayer|help|support|registration|update|updates|service)|multiplayer[ _-]*(server|lobby|game)|check for updates|(internet|on-line|online)[ _-]*(sign-?up|services?)|(web|internet)[ _-]*(update|updates|patch))([^a-z]|$)'
MAX_NEW=6

HOST_APPS=$HOME/apps

not_game() {
    printf '%s\n' "$1" | grep -qiE "$NOT_GAME"
}

# in_temp <path or shortcut text>: a program that a setup copied into a Temp directory to run from there.
in_temp() {
    printf '%s\n' "$1" | grep -qiE '[/\\]temp[/\\]'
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

# tile <kind> <path> <name> <.desktop file or empty> <source: lnk or added>
# The source decides what the tile menu offers: an added program is removed by `arca_priv wine-remove` (removeverb=), a program
# an installer put a shortcut for is removed in Windows, so its manifest only says so (removehint=).
tile() {
    id=w-$(slug "$3")-$(printf '%s' "$2" | cksum | awk '{printf "%08x", $1}')
    if grep -qxF "$id" "$SEEN" || grep -qxiF "$3" "$NAMES"; then
        return 0
    fi
    echo "$id" >> "$SEEN"
    echo "$3" >> "$NAMES"
    printf '%s\n%s\n' "$1" "$2" > "$APPS/$id.run"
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
        echo "exec=$HELPER"
        if [ -s "$ppm" ]; then
            echo "icon=$HOST_APPS/$id.ppm"
        fi
        echo "privileged=yes"   # the launcher starts it as `arca_priv wine-launch <stem>`; exec= only names the helper
        echo "settings=/opt/games/control_panel --game-settings"   # GAME SETTINGS... in the tile menu: screen size, pad
        case ${5:-} in
        added) echo "removeverb=wine-remove" ;;
        lnk) printf "removehint=%s\n" "UNINSTALL IN WINDOWS TO REMOVE" ;;
        esac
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
        # A shortcut to a document or a web page names no program: Wine writes the program's path as a string
        # ending in a NUL; a web address (any ://) names no program, and a DOS .com one cannot run under Wine here.
        if ! tr '\000' '\n' < "$lnk" | grep -aiE '\.(exe|bat)$' | grep -qv '://'; then
            continue
        fi
        # A setup that runs a copy of itself from Temp may leave a shortcut to that copy.
        if in_temp "$(tr -d '\000' < "$lnk")"; then
            continue
        fi
        df=
        if [ -n "$2" ]; then
            df=$2/$rel.desktop
        fi
        tile lnk "$lnk" "$name" "$df" lnk
    done
}

# Drawn icons for the Install, Uninstall, Files and Add program tiles (the Wine Cellar tile's is folder_icon, at the build).
static_icons() {
    if [ ! -s "$APPS/install.ppm" ]; then
        convert -size 96x96 "xc:$TILE_BG" -fill '#d0d0d8' -draw 'roundrectangle 10,14 86,82 6,6' \
            -fill '#3060c0' -draw 'rectangle 12,16 84,28' -fill "$TILE_BG" -draw 'rectangle 14,32 82,78' \
            -fill '#60c060' -draw 'rectangle 42,38 54,56' -draw 'polygon 32,56 64,56 48,72' \
            -depth 8 "ppm:$APPS/install.ppm"
    fi
    if [ ! -s "$APPS/uninstall.ppm" ]; then
        convert -size 96x96 "xc:$TILE_BG" -fill '#d0d0d8' -draw 'roundrectangle 10,14 86,82 6,6' \
            -fill '#3060c0' -draw 'rectangle 12,16 84,28' -fill "$TILE_BG" -draw 'rectangle 14,32 82,78' \
            -stroke '#e04030' -strokewidth 8 -draw 'line 36,43 60,67' -draw 'line 60,43 36,67' \
            -depth 8 "ppm:$APPS/uninstall.ppm"
    fi
    if [ ! -s "$APPS/files.ppm" ]; then
        convert -size 96x96 "xc:$TILE_BG" -fill '#c89a30' -draw 'roundrectangle 8,22 88,80 6,6' \
            -fill '#e0b848' -draw 'polygon 8,30 36,30 42,20 8,20' -draw 'roundrectangle 8,32 88,80 6,6' \
            -fill '#fff0c0' -draw 'rectangle 20,44 76,48' -draw 'rectangle 20,56 76,60' -draw 'rectangle 20,68 56,72' \
            -depth 8 "ppm:$APPS/files.ppm"
    fi
    if [ ! -s "$APPS/add.ppm" ]; then
        # The Files folder with a green plus: a program put in from a folder.
        convert -size 96x96 "xc:$TILE_BG" -fill '#c89a30' -draw 'roundrectangle 8,22 88,80 6,6' \
            -fill '#e0b848' -draw 'polygon 8,30 36,30 42,20 8,20' -draw 'roundrectangle 8,32 88,80 6,6' \
            -fill '#60c060' -draw 'rectangle 42,40 54,74' -draw 'rectangle 31,51 65,63' \
            -depth 8 "ppm:$APPS/add.ppm"
    fi
}

# folder_icon <file>: the unit's Wine Cellar tile icon, drawn once at the component build (root, in the chroot) and copied to the
# launcher by arca-winlab; the wine account never writes /ludbox itself.
folder_icon() {
    # A cellar: an upright arched window of four panes in one glass colour beside a wine bottle. It hints at
    # Windows programs without copying Microsoft's skewed four-colour flag, which is their trademark.
    convert -size 96x96 "xc:$TILE_BG" \
        -fill '#8a5a2b' -draw 'circle 38,32 38,8' -draw 'rectangle 14,32 62,86' \
        -fill '#9cc8e8' -draw 'circle 38,32 38,13' -draw 'rectangle 19,32 57,81' \
        -fill '#8a5a2b' -draw 'rectangle 36,13 40,81' -draw 'rectangle 19,45 57,49' \
        -fill '#5a1a2a' -draw 'roundrectangle 65,50 85,88 4,4' -draw 'rectangle 71,32 79,52' \
        -fill '#c8a070' -draw 'rectangle 71,25 79,32' \
        -fill '#e8dcc0' -draw 'rectangle 67,62 83,75' \
        -depth 8 "ppm:$1"
}

make_folder() {
    desk_show
    mkdir -p "$APPS" "$ADDED"
    SEEN=$(mktemp)
    NAMES=$(mktemp)
    rm -f "$APPS"/w-*.app "$APPS"/w-*.sh "$APPS"/w-*.run
    static_icons
    for t in install:Install uninstall:Uninstall files:Files; do
        printf 'name=%s\nexec=%s\nicon=%s/%s.ppm\nprivileged=yes\npinned=yes\n' "${t#*:}" "$HELPER" \
            "$HOST_APPS" "${t%%:*}" > "$APPS/${t%%:*}.app"
        [ "${t%%:*}" != files ] || echo keep=yes >> "$APPS/files.app"   # Files stays when every other tile is hidden
        # Install opens the game settings (screen size, Windows version, pad) before it starts; they are the session's and
        # the programs it adds inherit them (winentries new).
        [ "${t%%:*}" != install ] || echo "settings=/opt/games/control_panel --game-settings" >> "$APPS/install.app"
    done
    # Add program: the Control Panel page that copies a program without an installer in (winadd.sh); it needs no root.
    printf 'name=Add program\nexec=%s\nicon=%s/add.ppm\npinned=yes\n' "$ADD_SH" "$HOST_APPS" \
        > "$APPS/add.app"
    printf '%s\n' "$MENUS" | while IFS= read -r m; do
        shortcuts "$m" "$XDG_APPS"
    done
    # winemenubuilder writes the .desktop files of Desktop shortcuts to the user's Desktop.
    shortcuts "$PUBLIC_DESKTOP" "$USER_DESKTOP"
    shortcuts "$USER_DESKTOP" "$USER_DESKTOP"
    for a in "$ADDED"/*.run; do
        if [ -f "$a" ]; then
            { IFS= read -r kind; IFS= read -r path; IFS= read -r name; } < "$a"
            if [ -f "$path" ] && ! in_temp "$path"; then
                tile "$kind" "$path" "$name" "" added
            fi
        fi
    done
    # Icons, screen sizes (winsession, the settings page), extension years (winsession) and disc lists of tiles
    # that are gone.
    for p in "$APPS"/w-*.ppm "$APPS"/w-*.screen "$APPS"/w-*.size "$APPS"/w-*.gl "$APPS"/w-*.w16 "$APPS"/w-*.cd; do
        if [ -f "$p" ] && [ ! -f "${p%.*}.app" ]; then
            rm -f "$p"
        fi
    done
    # The helper runs this with umask 077, and the launcher reads the manifests and icons as the default user through the
    # group of the wine account's home, so those two kinds are group-readable; run and disc files stay private.
    chmod 0640 "$APPS"/*.app "$APPS"/*.ppm 2> /dev/null
    rm -f "$SEEN" "$NAMES"
}

# Wine's virtual desktop draws an icon for each shortcut directly in the user's or the public Desktop, which
# shows while a program starts, so a play session holds them in $HELD (desk_hide) and puts them back
# afterwards (desk_show); every folder build puts back what a stopped session left there.
# move_lnk <from> <to> <mv option>
move_lnk() {
    if [ -d "$1" ]; then
        mkdir -p "$2"
        find "$1" -mindepth 1 -maxdepth 1 -type f -iname '*.lnk' -exec mv "$3" {} "$2/" \;
    fi
}

desk_show() {
    move_lnk "$HELD/public" "$PUBLIC_DESKTOP" -n
    move_lnk "$HELD/user" "$USER_DESKTOP" -n
}

desk_hide() {
    desk_show
    move_lnk "$PUBLIC_DESKTOP" "$HELD/public" -f
    move_lnk "$USER_DESKTOP" "$HELD/user" -f
}

# held_path <path>: where <path> is while the Desktop shortcuts are held.
held_path() {
    rel=
    case $1 in
    "$PUBLIC_DESKTOP"/*/* | "$USER_DESKTOP"/*/*) ;;
    "$PUBLIC_DESKTOP"/*) rel=public/${1#"$PUBLIC_DESKTOP"/} ;;
    "$USER_DESKTOP"/*) rel=user/${1#"$USER_DESKTOP"/} ;;
    esac
    case $rel in
    *.[lL][nN][kK]) echo "$HELD/$rel" ;;
    *) echo "$1" ;;
    esac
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

# remove <tile id>: delete the added program that tile was made from (one $ADDED/*.run) and make the folder again, so the tile
# stays gone after the next install.  The id is only compared with the ids of the run files, never used as a path.
remove() {
    case $1 in
    w-*) ;;
    *) echo "winentries: '$1' is not a tile id" >&2; return 2 ;;
    esac
    case $1 in
    *[!a-z0-9-]*) echo "winentries: '$1' is not a tile id" >&2; return 2 ;;
    esac
    found=
    for a in "$ADDED"/*.run; do
        [ -f "$a" ] || continue
        { IFS= read -r _; IFS= read -r path; IFS= read -r name; } < "$a"
        rid=w-$(slug "$name")-$(printf '%s' "$path" | cksum | awk '{printf "%08x", $1}')
        if [ "$rid" = "$1" ]; then
            rm -f "$a"
            found=1
        fi
    done
    if [ -z "$found" ]; then
        echo "winentries: no added program behind $1" >&2
        return 1
    fi
    make_folder
}

# lnk_target <.lnk>: the Unix path of the program a shortcut starts, from the link information's base path (an
# ANSI string ending in a NUL, which Wine and Windows both write for a local program), when that file exists.
# winepath resolves the short 8.3 names and the letter case that installers write.
lnk_target() {
    LC_ALL=C tr '\000' '\n' < "$1" | LC_ALL=C grep -aoE '[A-Za-z]:\\[^[:cntrl:]]*\.[eE][xX][eE]$' \
        | while IFS= read -r w; do
            u=$(WINEDEBUG=-all wine winepath -u "$w" 2> /dev/null)
            if [ -f "$u" ]; then
                echo "$u"
                break
            fi
        done
}

# nine <program>: its Direct3D path (winnine auto: Gallium Nine for Direct3D 9).
nine() {
    winnine auto "$1" >&2 || echo "winentries: winnine auto failed for $1" >&2
}

# api <.run>: the Direct3D path of a new tile's program.
api() {
    { IFS= read -r rkind; IFS= read -r rpath; } < "$1"
    prog=$rpath
    if [ "$rkind" = lnk ]; then
        prog=$(lnk_target "$rpath")
    fi
    if [ -z "$prog" ]; then
        echo "winentries: no program found behind $rpath" >&2
        return 0
    fi
    nine "$prog"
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
    add "$2" "${3:-}" && make_folder && nine "$2"
    ;;
new)
    if [ $# -lt 2 ] || [ ! -f "$2" ]; then
        echo "usage: winentries new <list> [<discs>]" >&2
        exit 2
    fi
    after=$(mktemp)
    tiles=$(mktemp)
    find "$APPS/" -maxdepth 1 -name 'w-*.app' | sort > "$tiles"
    find "$DRIVE_C" -path "$DRIVE_C/windows" -prune -o \( -iname '*.exe' -o -iname '*.lnk' \) -print 2>/dev/null \
        | sort > "$after"
    fresh=$(comm -13 "$2" "$after")
    rm -f "$after"
    if ! printf '%s\n' "$fresh" | grep -qi '\.lnk$'; then
        printf '%s\n' "$fresh" | grep -i '\.exe$' | while IFS= read -r exe; do
            if ! not_game "$(basename "$exe" | sed 's/\.[eE][xX][eE]$//')" && ! in_temp "$exe"; then
                echo "$exe"
            fi
        done | head -n "$MAX_NEW" | while IFS= read -r exe; do
            add "$exe"
        done
    fi
    make_folder
    find "$APPS/" -maxdepth 1 -name 'w-*.app' | sort | comm -13 "$tiles" - | while IFS= read -r app; do
        if [ -s "${3:-}" ]; then
            cp "$3" "${app%.app}.cd"
        fi
        # The settings the user chose for the install session (install.size, .winver, .pad) go to each program it added.
        for ext in size winver pad; do
            if [ -s "$APPS/install.$ext" ]; then
                cp "$APPS/install.$ext" "${app%.app}.$ext"
            fi
        done
        api "${app%.app}.run"
    done
    rm -f "$tiles"
    ;;
hide)
    if [ $# -lt 2 ]; then
        echo "usage: winentries hide <path>" >&2
        exit 2
    fi
    desk_hide
    held_path "$2"
    ;;
target)
    if [ $# -ne 2 ]; then
        echo "usage: winentries target <.lnk>" >&2
        exit 2
    fi
    lnk_target "$2"
    ;;
folder-icon)
    if [ $# -ne 2 ]; then
        echo "usage: winentries folder-icon <file>" >&2
        exit 2
    fi
    folder_icon "$2"
    ;;
remove)
    if [ $# -ne 2 ]; then
        echo "usage: winentries remove <tile id>" >&2
        exit 2
    fi
    remove "$2"
    ;;
show)
    desk_show
    ;;
*)
    echo "usage: winentries [add <program> [<name>] | new <list> [<discs>] | remove <tile id> | hide <path> | target <.lnk> | show | folder-icon <file>]" >&2
    exit 2
    ;;
esac
