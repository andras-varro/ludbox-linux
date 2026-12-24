#!/usr/bin/env bash
# Screenshot a unit's screen as a PNG at the device's own geometry. One ssh call.
# A KMS board (Pi): the app scans out its own DRM buffer, so /dev/fb0 is stale; the device's
# "arca_mirror --snapshot" reads the live scanout as a PPM. Otherwise (RW20, or no arca_mirror
# deployed, or no readable scanout): first line "stride,width,height,bpp,yoffset,xoffset" read
# from the device (sysfs stride + pan, fbset), then raw /dev/fb0; fb565_to_png.py --header
# decodes it. The path used is printed. Needs python3 + PIL, which in this repo's host means WSL.
#   ./fbshot.sh <ip> [out.png]      (default ./fb.png; keep it outside the repo)
set -u
case "${1:-}" in ""|-h|--help) sed -n '2,9p' "$0"; exit 1;; esac
ip=$1; out=${2:-fb.png}
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
raw="${out%.png}.fbcap"
# shellcheck disable=SC2016  # runs on the device
ssh "root@$ip" 'm=/opt/screen_mirror/arca_mirror; s=/tmp/arca-snap.ppm
if [ -x $m ] && ls /dev/dri/card* >/dev/null 2>&1 && $m --snapshot $s 2>/dev/null; then
echo kms; cat $s; rm -f $s; exit 0; fi
rm -f $s
d=/sys/class/graphics/fb0
g=$(fbset | sed -n "s/.*geometry \([0-9]*\) \([0-9]*\) [0-9]* [0-9]* \([0-9]*\)\$/\1,\2,\3/p")
p=$(cat $d/pan)
echo fb
echo "$(cat $d/stride),$g,${p#*,},${p%,*}"
cat /dev/fb0' > "$raw" || { echo "fbshot: ssh failed" >&2; rm -f "$raw"; exit 1; }
path=$(head -n 1 "$raw")
# drop the path line, leaving a PPM (kms) or the geometry line + raw fb0 (fb)
tail -n +2 "$raw" > "$raw.2" && mv "$raw.2" "$raw"
case "$path" in
kms)
    echo "fbshot: KMS scanout via arca_mirror --snapshot"
    python3 -c 'import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])' "$raw" "$out"; rc=$?;;
fb)
    echo "fbshot: /dev/fb0"
    # geometry line is "stride,xres,yres,bpp,y,x"
    python3 "$here/fb565_to_png.py" "$raw" "$out" --header; rc=$?;;
*)  echo "fbshot: unexpected reply from the device" >&2; rc=1;;
esac
rm -f "$raw"
exit $rc
