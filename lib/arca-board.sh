#!/bin/sh
# shellcheck shell=dash
# arca-board.sh - Which board this is, read from the device tree. Sourced, never executed: by the
# boot scripts on the device (installed as /usr/lib/arca/arca-board.sh) and by the host tools that
# ask a device or build a card for one. The C twin is native_apps/common/board.c. It uses `local`,
# which BusyBox ash, dash and bash all have.
#
# /proc/device-tree/compatible is a NUL-separated list, most specific first. The first string the
# table knows decides:
#   ti,omap3-rw20                                                       rw20
#   raspberrypi,4-model-b, raspberrypi,400, raspberrypi,4-compute-module rpi4
#   raspberrypi,3-model-b, -3-model-b-plus, -3-model-a-plus, -3-compute-module rpi4 (the Pi 3 runs
#   the rpi4 card image and bundle; only the C side tells it apart, board.c BOARD_RPI3)
# A list with none of them is an error, never a default board.

ARCA_BOARDS="rw20 rpi4"

# _arca_board_of STRING: the board one compatible string names, or nothing.
_arca_board_of() {
    case "$1" in
        ti,omap3-rw20) echo rw20 ;;
        raspberrypi,4-model-b|raspberrypi,400|raspberrypi,4-compute-module) echo rpi4 ;;
        raspberrypi,3-model-b|raspberrypi,3-model-b-plus|raspberrypi,3-model-a-plus|raspberrypi,3-compute-module) echo rpi4 ;;
    esac
}

# arca_board_known BOARD: 0 if BOARD is one of ARCA_BOARDS.
arca_board_known() {
    case "${1:-}" in
        ""|*[!a-z0-9]*) return 1 ;;
    esac
    case " $ARCA_BOARDS " in
        *" $1 "*) return 0 ;;
    esac
    return 1
}

# arca_board_from_compatible: the board of the compatible list on stdin (NUL- or newline-separated).
# Echoes the board and returns 0; an unknown or empty list prints one line on stderr and returns 1.
arca_board_from_compatible() {
    local list board entry b
    list=$(tr '\000' '\n')
    board=$(printf '%s\n' "$list" | while IFS= read -r entry; do
        b=$(_arca_board_of "$entry")
        if [ -n "$b" ]; then
            echo "$b"
            break
        fi
    done)
    if [ -z "$board" ]; then
        echo "arca-board: no known board in the compatible list '$(printf '%s' "$list" | tr '\n' ' ')'" >&2
        return 1
    fi
    echo "$board"
}

# arca_board: the board this script runs on. ARCA_BOARD_COMPAT points it at another file (host tests).
arca_board() {
    local f="${ARCA_BOARD_COMPAT:-/proc/device-tree/compatible}"
    if [ ! -r "$f" ]; then
        echo "arca-board: cannot read $f" >&2
        return 1
    fi
    arca_board_from_compatible < "$f"
}

# arca_board_only BOARD LABEL: gate for a script that belongs to one board.
# 0 on BOARD; 1 on another known board, with one line saying LABEL is skipped; 2 when the board is
# unknown or unreadable. A boot script uses it as
#   arca_board_only rw20 "<label>" || { [ $? -eq 1 ] && exit 0; exit 1; }
arca_board_only() {
    local want="$1" label="$2" have
    if ! arca_board_known "$want"; then
        echo "arca-board: '$want' is not a board ($ARCA_BOARDS)" >&2
        return 2
    fi
    have=$(arca_board) || return 2
    [ "$have" = "$want" ] && return 0
    echo "$label: $want only, this is $have; skipped"
    return 1
}
