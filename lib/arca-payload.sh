#!/bin/bash
# shellcheck shell=bash
# arca-payload.sh - Board payloads: what a board's card image carries beyond the bundle (today the rpi4 GPU
# stack, with the N64 core), and the licence documents. Sourced, never executed, by rootfs/make-card-image.sh
# (the card) and release.sh (the OTA update asset), so both deliver the same files through ONE mechanism and a
# future payload (WINE) is one table line plus its build script. Needs bash. The callers define PRODUCT_NAME
# and PRODUCT_STEM (lib/product.sh); arca_licence_docs_install reads them, and nothing else is global.
#
# A payload is a tar of rootfs-relative paths made by a build script. It is judged before use
# (arca_payload_check), then copied file by file onto a tree, never over an existing file
# (arca_payload_install). Every file it carries must also be one arca-update would accept
# (arca_update_target_ok): an asset the device would refuse is never built.
#
# Test seams, unset in real use: ARCA_PAYLOAD_TABLE replaces the table (a file of lines in its format),
# ARCA_PAYLOAD_HOME replaces the directory the default tars are relative to ($HOME).

_ARCA_PAYLOAD_REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"   # the repo the build scripts are relative to

# One tab-separated line per payload: name, board, default tar (relative to the invoking user's home),
# build script (repo-relative), file-dirs (comma-separated: the directories members may sit in, one level
# deep), required (comma-separated ERE, each anchored by the checker: members that must exist), description
# (the SOURCE-OFFER line). An update delivers every payload of the board; the card does too.
arca_payload_table() {
    if [ -n "${ARCA_PAYLOAD_TABLE:-}" ]; then cat "$ARCA_PAYLOAD_TABLE"; return; fi
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\n' gpu rpi4 rpi4-gpu/gpu-rpi4.tar rootfs/board/rpi4/build-gpu.sh \
        'usr/lib,usr/lib/dri,usr/share/drirc.d,usr/share/doc/arca-licenses/gpu,opt/arca/retro/cores,opt/arca/retro/systems,opt/arca/retro/ppsspp,opt/arca/retro/ppsspp/flash0,opt/arca/retro/ppsspp/flash0/font,opt/arca/retro/ppsspp/vfpu' \
        'usr/lib/dri/v3d_dri\.so,usr/lib/libEGL\.so\.1,usr/lib/libGLESv2\.so\.2,usr/lib/libdrm\.so\.2,usr/share/doc/arca-licenses/gpu/mesa-license\.rst,usr/share/doc/arca-licenses/gpu/libdrm-license\.txt,opt/arca/retro/systems/[^/]*\.sys,opt/arca/retro/ppsspp/compat\.ini' \
        'the licence texts of the GPU payload (Mesa, libdrm) and the N64 core'
}

# arca_payloads_of BOARD: the names of BOARD's payloads, one per line.
arca_payloads_of() { arca_payload_table | awk -F'\t' -v b="$1" '$2 == b {print $1}'; }

# arca_payload_field NAME FIELD: one field of NAME's line; FIELD is name, board, tar, script, dirs, required or desc.
arca_payload_field() {
    local col
    case "$2" in name) col=1 ;; board) col=2 ;; tar) col=3 ;; script) col=4 ;; dirs) col=5 ;; required) col=6 ;; desc) col=7 ;;
        *) echo "arca_payload_field: no field $2" >&2; return 2 ;; esac
    arca_payload_table | awk -F'\t' -v n="$1" -v c="$col" '$1 == n {print $c; f = 1} END {exit !f}'
}

# arca_payload_default_tar NAME: the absolute default tar of the invoking user (SUDO_USER's home under sudo).
arca_payload_default_tar() {
    local h="${ARCA_PAYLOAD_HOME:-$HOME}" rel
    rel=$(arca_payload_field "$1" tar) || return 1
    if [ -z "${ARCA_PAYLOAD_HOME:-}" ] && [ -n "${SUDO_USER:-}" ]; then h=$(getent passwd "$SUDO_USER" | cut -d: -f6); fi
    printf '%s/%s\n' "$h" "$rel"
}

# arca_update_target_ok PATH: 0 when arca-update's trial_prepare would accept PATH (absolute, no .. component,
# nothing under /home/root/data, /home/root/log or the user-writable /opt/arca/retro/{system,games}). ONE RULE IN TWO
# LANGUAGES: device-files/arca-update's case is the other copy, which cannot source this file; each carries this
# note and tests/arca_payload_test.sh compares their patterns.
arca_update_target_ok() {
    case "$1" in
        */../*|*/..|/..*|[!/]*) return 1 ;;
        /opt/arca/retro/cores/*|/opt/arca/retro/systems/*) return 0 ;;
        /opt/arca/retro/system|/opt/arca/retro/system/*|/opt/arca/retro/games|/opt/arca/retro/games/*) return 1 ;;
        /home/root/data|/home/root/data/*|/home/root/log|/home/root/log/*) return 1 ;;
    esac
    return 0
}

# arca_payload_check NAME TAR: judge the listing of TAR as NAME's payload; non-zero with the reason on stderr.
arca_payload_check() {
    local name="$1" tar="$2" list dirs fdirs d p odd req r pre reqs scr ng
    [ -f "$tar" ] || { echo "no $name payload $tar (the board's build script makes it; --no-payload $name builds without it)" >&2; return 1; }
    list=$(tar -tf "$tar") || { echo "payload $tar is not a readable tar" >&2; return 1; }
    ! grep -Eq '(^|/)\.\.?(/|$)' <<<"$list" || { echo "payload $tar has a member with a . or .. component" >&2; return 1; }
    fdirs=$(arca_payload_field "$name" dirs) || { echo "no payload named $name" >&2; return 1; }
    # every directory a file dir sits under, and the file dirs themselves, may appear as bare directory entries
    ng=0; case $- in *f*) ;; *) ng=1; set -f ;; esac   # the words below hold \. and must not glob: a caller with nullglob lost drirc\.d
    dirs=""; fdirs="${fdirs//./\\.}"
    for d in ${fdirs//,/ }; do
        pre=""
        for p in ${d//\// }; do pre="${pre:+$pre/}$p"; dirs="${dirs:+$dirs|}$pre"; done
    done
    [ "$ng" -eq 0 ] || set +f
    odd=$(grep -Evx "($dirs)/|($(tr ',' '|' <<<"$fdirs"))/[^/]+" <<<"$list") || true
    [ -z "$odd" ] || { echo "payload $tar has members outside the $name payload's directories: $(head -n 3 <<<"$odd" | tr '\n' ' ')" >&2; return 1; }
    req=$(arca_payload_field "$name" required)
    IFS=, read -ra reqs <<<"$req,usr/share/doc/arca-licenses/$name/[^/]+"
    for r in "${reqs[@]}"; do
        grep -Eqx "$r" <<<"$list" || { r="${r//\\/}"; echo "payload $tar has no $r: not a $name payload" >&2; return 1; }
    done
    # What the build script says it packs (its *_CORES and *_SYSTEMS lines) must be in the tar: a tar built before a
    # core was added to the script is a valid payload without it (the 2026-12-06 tar had no Dreamcast). A script not in
    # this tree (a fixture copy of the library) adds no rule. A core id's file is <id with - as _>_libretro.so.
    scr=$(arca_payload_field "$name" script)
    case "$scr" in /*) ;; *) scr="$_ARCA_PAYLOAD_REPO/$scr" ;; esac
    if [ -f "$scr" ]; then
        # shellcheck disable=SC2013  # the lines are lists of words
        for r in $(sed -n 's/^[A-Z0-9_]*_SYSTEMS="\(.*\)"$/\1/p' "$scr"); do
            grep -Fxq "opt/arca/retro/systems/$r" <<<"$list" || { echo "payload $tar has no opt/arca/retro/systems/$r, which $(basename "$scr") builds: rebuild it" >&2; return 1; }
        done
        # shellcheck disable=SC2013
        for r in $(sed -n 's/^[A-Z0-9_]*_CORES="\(.*\)"$/\1/p' "$scr"); do
            r="${r//-/_}_libretro.so"
            grep -Fxq "opt/arca/retro/cores/$r" <<<"$list" || { echo "payload $tar has no opt/arca/retro/cores/$r, which $(basename "$scr") builds: rebuild it" >&2; return 1; }
        done
    fi
    while IFS= read -r p; do
        case "$p" in */) continue ;; esac   # a directory entry names no file: only files and links are targets
        arca_update_target_ok "/${p%/}" || { echo "payload $tar has /${p%/}, which arca-update would refuse to install" >&2; return 1; }
    done <<<"$list"
}

# arca_payload_install TAR ROOT STAGE: put a payload onto a tree. The payload is judged first: files, directories
# and links only, no link out of its own directory, no set-id or sticky mode, and the core of every system it
# carries. Then it is copied file by file, never over an entry of the tree, and directories the tree already has
# keep their metadata. STAGE is a directory that does not exist yet (removed again). Prints the number of files
# and links; non-zero with a reason.
arca_payload_install() {
    local tar="$1" root="$2" g="$3" odd s c rel t n=0
    if ! mkdir "$g" || ! tar -xf "$tar" -C "$g" --no-same-owner; then
        echo "could not extract $tar" >&2; return 1
    fi
    odd=$(cd "$g" && find . -mindepth 1 \( ! -type f ! -type d ! -type l \) -o -perm /7000 -o \( -type l -lname '*/*' \))
    if [ -n "$odd" ]; then
        echo "special files, set-id or sticky modes, or links out of their directory: $(printf '%s' "$odd" | head -n 3 | tr '\n' ' ')" >&2; return 1
    fi
    for s in "$g"/opt/arca/retro/systems/*.sys; do
        [ -f "$s" ] || continue
        c=$(sed -n 's/^core=//p' "$s")
        if [ ! -f "$g/opt/arca/retro/cores/$c" ]; then
            echo "$(basename "$s") names core $c, which the payload does not carry" >&2; return 1
        fi
    done
    while IFS= read -r rel; do
        t="$root/$rel"
        if [ -d "$g/$rel" ] && [ ! -L "$g/$rel" ]; then
            if [ -L "$t" ] || { [ -e "$t" ] && [ ! -d "$t" ]; }; then
                echo "the rootfs has /$rel, and it is not a directory" >&2; return 1
            fi
            if [ ! -d "$t" ]; then
                mkdir -m 0755 "$t" || return 1
            fi
            continue
        fi
        if [ -e "$t" ] || [ -L "$t" ]; then
            echo "the rootfs already has /$rel; a payload may not replace a file of it" >&2; return 1
        fi
        cp -a "$g/$rel" "$t" || return 1
        n=$((n + 1))
    done < <(cd "$g" && find . -mindepth 1 -printf '%P\n' | sort)
    rm -rf "$g"
    echo "$n"
}

# arca_payload_push TAR TARGET: put a payload on a RUNNING unit (ssh target). The payload is installed onto an empty
# host tree by arca_payload_install (so it is judged the same way as for a card), and that tree's files are streamed
# into / of the unit as root. Unlike the card, files the unit already has are overwritten, so a re-run updates it.
# Prints the number of files; non-zero with a reason. The caller has judged TAR with arca_payload_check.
arca_payload_push() {
    local tar="$1" target="$2" w n st
    w=$(mktemp -d) || return 1
    mkdir "$w/root" || { rm -rf "$w"; return 1; }
    n=$(arca_payload_install "$tar" "$w/root" "$w/stage") || { rm -rf "$w"; return 1; }
    (cd "$w/root" && find . -mindepth 1 ! -type d -printf '%P\0' | tar -c --null -T - --owner=0 --group=0 -f -) \
        | ssh "$target" 'tar -x -C / -f -'
    st=("${PIPESTATUS[@]}")
    rm -rf "$w"
    if [ "${st[0]}" -ne 0 ] || [ "${st[1]}" -ne 0 ]; then echo "streaming the payload to $target failed (${st[*]})" >&2; return 1; fi
    echo "$n"
}

# arca_licence_docs_install ROOT REPO LEGAL TAG URL BOARD PAYLOADS
# Writes ROOT/usr/share/doc/arca-licenses/: LICENSE.md, SOURCE-OFFER.txt and, with a legal-info tree, manifest.csv
# and licenses/. LEGAL "unit" is the update case: manifest.csv and licenses/ describe the Buildroot rootfs, which
# an update does not replace, so they are not copied and stay as on the unit, and the offer still lists them.
# PAYLOADS: the payload names whose licence directories the offer lists (space-separated, may be empty). The source
# file named is the one rootfs/make-source-offer.sh writes: <stem>-source-<tag>.tar (-rpi on the stem off rw20),
# with a .sha256 beside it. Without a tag the offer says the image was made for local use.
arca_licence_docs_install() {
    local root="$1" repo="$2" legal="$3" tag="$4" url="$5" board="$6" payloads="$7" d asset n
    d="$root/usr/share/doc/arca-licenses"
    asset="${PRODUCT_STEM}-source-${tag}.tar"
    [ "$board" = rw20 ] || asset="${PRODUCT_STEM}-source-${tag}-rpi.tar"
    mkdir -p "$d" || return 1
    [ -f "$repo/LICENSE.md" ] || { echo "no $repo/LICENSE.md" >&2; return 1; }
    install -m 0644 "$repo/LICENSE.md" "$d/LICENSE.md" || return 1
    if [ -n "$legal" ] && [ "$legal" != unit ]; then
        if [ ! -f "$legal/manifest.csv" ] || [ ! -d "$legal/licenses" ]; then
            echo "$legal is not a legal-info tree" >&2; return 1
        fi
        install -m 0644 "$legal/manifest.csv" "$d/manifest.csv" || return 1
        cp -r --no-preserve=mode,ownership "$legal/licenses" "$d/licenses" || return 1
        chmod -R u=rwX,go=rX "$d/licenses" || return 1
    fi
    {
        echo "${PRODUCT_NAME}: written offer for source code"
        echo "============================================="
        echo
        if [ -n "$tag" ]; then
            echo "The programs on this card include free software under the GNU General Public License"
            echo "and the GNU Lesser General Public License (the Linux kernel, U-Boot, BusyBox, bash,"
            echo "glibc and others). The complete corresponding source of all of them is the file"
            echo
            echo "    $asset"
            echo
            echo "with its checksum file $asset.sha256, attached to the release tagged"
            echo "$tag of the project this image was downloaded from."
            [ -z "$url" ] || echo "Release page: $url"
            echo
            echo "This is a written offer under section 3(a) of the GNU General Public License, version 2,"
            echo "honoured for the lifetime of that release. The file holds the upstream sources at the"
            echo "versions built, this project's patches and build scripts, and a README-SOURCE.txt that"
            echo "says where the source of each program on the card is."
        else
            echo "This image was made without a release tag, so no source file is named. It was built"
            echo "for local use and must not be passed on without the source of the programs on it."
        fi
        echo
        echo "Beside this file:"
        echo "  LICENSE.md     the project's per-file licence record"
        for n in $payloads; do printf '  %-14s %s\n' "$n/" "$(arca_payload_field "$n" desc)"; done
        if [ -n "$legal" ]; then
            echo "  manifest.csv   every package the root filesystem was built from, with its licence"
            echo "  licenses/      the licence texts of those packages"
        else
            echo "(this image carries no package licence texts: it was made without --legal-info.)"
        fi
    } > "$d/SOURCE-OFFER.txt" || return 1
}
