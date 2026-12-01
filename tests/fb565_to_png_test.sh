#!/bin/bash
#
# fb565_to_png_test.sh — regression for fb565_to_png.py row stride handling
#
# Host-only, no device, no root; needs python3 + PIL (WSL here). Run it:
#
#   wsl.exe -e bash -lc "cd /mnt/c/work/roomwizard && ./tests/fb565_to_png_test.sh"
#
# WHAT IT COVERS: synthetic raw frames written at a PADDED row stride (omapfb on the
# RW20 reports 8192 bytes for an 800-pixel row) with a distinct colour at known
# pixels, decoded and read back:
#   32bpp at stride 8192, 16bpp at a padded stride, a --header input (geometry
#   line + frame), a non-zero pan offset, and a short capture (must exit nonzero).
# FB_DECODER=<path> runs the same cases against another copy of the decoder, which is
# how the cases were shown to fail against the pre-stride one.
# WHAT IT CANNOT SEE: what a real device reports for stride; that is fbshot.sh's job.

set -u
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
dec=${FB_DECODER:-$here/../fb565_to_png.py}
pass=0; fail=0
ok()  { pass=$((pass+1)); echo "  PASS  $*"; }
bad() { fail=$((fail+1)); echo "  FAIL  $*"; }

python3 -c 'import PIL' >/dev/null 2>&1 || { echo "  skip fb565_to_png_test: python3 with PIL not available"; exit 0; }
d=$(mktemp -d) || exit 2
trap 'rm -rf "$d"' EXIT

# gen <out> <bpp> <stride> <yoffset> [header]: 800x480 frame, pixel (x,y) = R x%256, G y%256, B 77.
gen() {
    python3 - "$@" <<'PY'
import sys
out, bpp, stride, yoff = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4])
hdr = len(sys.argv) > 5
W, H = 800, 480
buf = bytearray(b"\xee" * (stride * (H + yoff)))
for y in range(H):
    for x in range(W):
        r, g, b = x % 256, y % 256, 77
        o = (y + yoff) * stride + x * bpp // 8
        if bpp == 32:
            buf[o:o + 4] = bytes((b, g, r, 0))
        else:
            v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
            buf[o:o + 2] = bytes((v & 255, v >> 8))
with open(out, "wb") as f:
    if hdr:
        f.write(("%d,%d,%d,%d,%d,0\n" % (stride, W, H, bpp, yoff)).encode())
    f.write(buf)
PY
}

# px <png> <x> <y>: "r g b"
px() { python3 -c 'import sys; from PIL import Image; print(*Image.open(sys.argv[1]).convert("RGB").getpixel((int(sys.argv[2]), int(sys.argv[3]))))' "$@"; }

# check <label> <png> <x> <y> <expected "r g b"> [tolerance]
check() {
    local got; got=$(px "$2" "$3" "$4") || got="unreadable"
    if [ "$got" = "$5" ]; then ok "$1 ($3,$4) = $got"; else bad "$1 ($3,$4) = $got, want $5"; fi
}

gen "$d/a.raw" 32 8192 0
python3 "$dec" "$d/a.raw" "$d/a.png" --stride 8192 >/dev/null 2>&1 || bad "A decode exited nonzero"
check "A 32bpp stride 8192" "$d/a.png" 10 300 "10 44 77"
check "A 32bpp stride 8192" "$d/a.png" 799 479 "31 223 77"

gen "$d/b.raw" 16 2048 0
python3 "$dec" "$d/b.raw" "$d/b.png" --bpp 16 --stride 2048 >/dev/null 2>&1 || bad "B decode exited nonzero"
# RGB565 expands 5/6-bit fields: x=200 -> r5=25 -> 206 ; y=100 -> g6=25 -> 101 ; b=77 -> b5=9 -> 74
check "B 16bpp stride 2048" "$d/b.png" 200 100 "206 101 74"

gen "$d/c.raw" 32 8192 0 hdr
python3 "$dec" "$d/c.raw" "$d/c.png" --header >/dev/null 2>&1 || bad "C decode exited nonzero"
check "C --header" "$d/c.png" 10 300 "10 44 77"

gen "$d/e.raw" 32 8192 480 hdr
python3 "$dec" "$d/e.raw" "$d/e.png" --header >/dev/null 2>&1 || bad "E decode exited nonzero"
check "E --header pan y=480" "$d/e.png" 10 300 "10 44 77"

head -c 1000000 "$d/a.raw" > "$d/s.raw"
python3 "$dec" "$d/s.raw" "$d/s.png" --stride 8192 >/dev/null 2>&1; rc=$?
if [ "$rc" -ne 0 ]; then ok "D short capture exits nonzero ($rc)"; else bad "D short capture exited 0"; fi

echo "  $pass passed, $fail failed, $((pass+fail)) total"
[ "$fail" -eq 0 ]
