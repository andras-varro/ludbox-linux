#!/usr/bin/env bash
# Screenshot a unit's /dev/fb0 as a PNG at the device's own geometry.
# One ssh call: first line is "stride,width,height,bpp,yoffset,xoffset" read
# from the device (sysfs stride + pan, fbset xres/yres/bpp), then the raw
# framebuffer; fb565_to_png.py --header decodes it. Nothing is keyed on the board.
# Needs python3 + PIL, which in this repo's host means WSL.
#   ./fbshot.sh <ip> [out.png]      (default ./fb.png; keep it outside the repo)
set -u
case "${1:-}" in ""|-h|--help) sed -n '2,8p' "$0"; exit 1;; esac
ip=$1; out=${2:-fb.png}
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
raw="${out%.png}.fbcap"
# shellcheck disable=SC2016  # runs on the device
ssh "root@$ip" 'd=/sys/class/graphics/fb0
g=$(fbset | sed -n "s/.*geometry \([0-9]*\) \([0-9]*\) [0-9]* [0-9]* \([0-9]*\)\$/\1,\2,\3/p")
p=$(cat $d/pan)
echo "$(cat $d/stride),$g,${p#*,},${p%,*}"
cat /dev/fb0' > "$raw" || { echo "fbshot: ssh failed" >&2; rm -f "$raw"; exit 1; }
# geometry line is "stride,xres,yres,bpp,y,x"
python3 "$here/fb565_to_png.py" "$raw" "$out" --header; rc=$?
rm -f "$raw"
exit $rc
