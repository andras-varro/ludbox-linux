#!/bin/bash
# fetch-firmware.sh - Download the Raspberry Pi 4 (or, with --board rpi3, Pi 3) firmware pinned in firmware.list into <dir>/<sha256>,
# checking every file's sha256 before it is moved into place. A file already there with the right hash
# is kept, so a second run downloads nothing. rootfs/make-card-image.sh --board rpi4 --firmware <dir>
# reads the same list and checks each hash again.
set -euo pipefail

BOARD=rpi4
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DIR="${HOME}/arca-rpi4-dl/firmware"

usage() {
    cat <<'USAGE'
Usage: rootfs/board/rpi4/fetch-firmware.sh [--board rpi4|rpi3] [--dir <dir>]

  --board <b>   Whose firmware.list: rpi4 (default) or rpi3 (rootfs/board/rpi3/firmware.list).
  --dir <dir>   Where the files go, each named by its sha256 (default: ~/arca-rpi4-dl/firmware).
                Refused under /mnt: DrvFs is no place for a download cache.
  -h, --help    This text.
USAGE
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --board)   shift; BOARD="${1:?--board needs rpi4 or rpi3}" ;;
        --dir)     shift; DIR="${1:?--dir needs a directory}" ;;
        -h|--help) usage; exit 0 ;;
        *)         echo "Unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
    shift
done
case "$BOARD" in rpi4|rpi3) ;; *) echo "Unknown board: $BOARD (rpi4 or rpi3)" >&2; exit 2 ;; esac
LIST="$ROOT/$BOARD/firmware.list"
case "$(realpath -m "$DIR")" in
    /mnt/*) echo "ERROR: ${DIR} is on DrvFs. Use a path under \$HOME." >&2; exit 1 ;;
esac
command -v curl >/dev/null || { echo "ERROR: curl not found." >&2; exit 1; }
mkdir -p "$DIR"

fetched=0 kept=0
while read -r dest sha url extra; do
    case "$dest" in ''|'#'*) continue ;; esac
    if [ -z "$url" ] || [ -n "$extra" ] || ! [[ "$sha" =~ ^[0-9a-f]{64}$ ]]; then
        echo "ERROR: ${LIST}: malformed line for ${dest}" >&2
        exit 1
    fi
    out="${DIR}/${sha}"
    if [ -f "$out" ] && [ "$(sha256sum "$out" | cut -d' ' -f1)" = "$sha" ]; then
        kept=$((kept + 1))
        continue
    fi
    echo "  ${dest}  <-  ${url}"
    rm -f "${out}.part"
    if ! curl -fsSL --retry 3 -o "${out}.part" "$url"; then
        rm -f "${out}.part"
        echo "ERROR: download failed: ${url}" >&2
        exit 1
    fi
    got="$(sha256sum "${out}.part" | cut -d' ' -f1)"
    if [ "$got" != "$sha" ]; then
        rm -f "${out}.part"
        echo "ERROR: ${url}: sha256 ${got}, pinned ${sha}" >&2
        exit 1
    fi
    mv "${out}.part" "$out"
    fetched=$((fetched + 1))
done < "$LIST"
echo "Firmware in ${DIR}: ${fetched} downloaded, ${kept} already there."
