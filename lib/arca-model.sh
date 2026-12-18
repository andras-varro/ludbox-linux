#!/bin/sh
# arca-model.sh — the user-model generation of a release, for host scripts. Sourced, never executed.
#
# The generation is DATA in one repo file, rootfs/board/arca/model-gen (one integer). The rootfs build
# installs it as /usr/lib/arca/model (post-build.sh), release.sh stamps it into every update asset as
# update/MODEL_GEN, and arca-update compares the two: a unit never moves between generations by an
# update, only by a flash. A unit or an asset without the file is generation 1.
#
#   arca_model_gen [REPO_ROOT]       print the generation of this tree (1 when the file is absent)
#   arca_notes_switch_ok FILE GEN    0 when a release of generation GEN may carry the notes FILE:
#                                    generation 1 anything; later ones need back up, flash and restore in the notes
arca_model_gen() {
    _amg_f="${1:-$(cd "$(dirname "$0")/.." && pwd)}/rootfs/board/arca/model-gen"
    [ -r "$_amg_f" ] || { echo 1; return 0; }
    _amg_v=$(head -n 1 "$_amg_f" | tr -d ' \r')
    case "$_amg_v" in ''|*[!0-9]*|0*) echo "arca-model: $_amg_f must hold one positive integer" >&2; return 1 ;; esac
    echo "$_amg_v"
}
arca_notes_switch_ok() {
    [ "$2" -le 1 ] 2>/dev/null && return 0
    [ -r "$1" ] || return 1
    for _ans_w in "back ?up" flash restore; do grep -qiE "$_ans_w" "$1" || return 1; done
    return 0
}
