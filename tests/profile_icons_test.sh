#!/bin/bash
#
# profile_icons_test.sh — the 12 built-in profile avatars (native_apps/app_launcher/gen_profile_icons.py)
#
# Host-only, no device; needs python3 + PIL (WSL here). Run it:
#
#   ./tests/profile_icons_test.sh   (in WSL; needs python3 with PIL)
#
# WHAT IT COVERS: the generator runs twice into temp dirs (the two outputs must be
# byte-identical), then the set is checked: profile_01..profile_12.ppm all exist, each
# is a P6 96x96 maxval-255 PPM, and every pair of avatars differs in BOTH
#   - mean colour (Euclidean RGB distance over the whole image), and
#   - silhouette (fraction of pixels where the "is it the silhouette" mask differs;
#     a pixel is silhouette when it is more than SIL_DIST from its tile colour).
# With a DIR argument the generation and determinism steps are skipped and DIR is
# checked instead: that is the negative control (a copy with profile_02 overwritten by
# profile_01 must FAIL).
# WHAT IT CANNOT SEE: how the avatars look on the panel; that is the contact sheet's job.

set -u
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
gen=$here/../native_apps/app_launcher/gen_profile_icons.py

python3 -c 'import PIL' >/dev/null 2>&1 || { echo "  skip profile_icons_test: python3 with PIL not available"; exit 0; }
d=$(mktemp -d) || exit 2
trap 'rm -rf "$d"' EXIT

fail=0
if [ $# -ge 1 ]; then
    set_dir=$1
else
    python3 "$gen" --out "$d/a" >/dev/null || { echo "  FAIL  generator run 1 exited nonzero"; exit 1; }
    python3 "$gen" --out "$d/b" >/dev/null || { echo "  FAIL  generator run 2 exited nonzero"; exit 1; }
    for f in "$d"/a/*.ppm; do
        if cmp -s "$f" "$d/b/$(basename "$f")"; then :; else echo "  FAIL  not deterministic: $(basename "$f")"; fail=1; fi
    done
    [ $fail -eq 0 ] && echo "  PASS  two generator runs are byte-identical"
    set_dir=$d/a
fi

python3 - "$set_dir" <<'PY' || fail=1
import math, os, sys

DIR = sys.argv[1]
N = 96
MEAN_MIN = 20.0      # Euclidean RGB distance between two whole-image mean colours
XOR_MIN = 0.05       # silhouette mask XOR, as a fraction of the 96*96 pixels
SIL_DIST = 60.0      # RGB distance from the tile colour that counts as silhouette
TILE_PX = (12, 12)   # inside the rounded tile, outside any silhouette

fails = []
def bad(msg):
    fails.append(msg)
    print("  FAIL  " + msg)

def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    parts, pos = [], 0
    while len(parts) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        start = pos
        while not data[pos:pos + 1].isspace():
            pos += 1
        parts.append(data[start:pos])
    pos += 1  # the single whitespace after maxval
    magic, w, h, maxval = parts[0], int(parts[1]), int(parts[2]), int(parts[3])
    if magic != b"P6" or (w, h, maxval) != (N, N, 255):
        return None, "header %r %d %d %d" % (magic, w, h, maxval)
    px = data[pos:]
    if len(px) != N * N * 3:
        return None, "payload %d bytes, want %d" % (len(px), N * N * 3)
    return [tuple(px[i:i + 3]) for i in range(0, len(px), 3)], None

def dist(a, b):
    return math.sqrt(sum((x - y) ** 2 for x, y in zip(a, b)))

sets = {}
for n in range(1, 13):
    name = "profile_%02d.ppm" % n
    path = os.path.join(DIR, name)
    if not os.path.isfile(path):
        bad("%s missing" % name)
        continue
    px, err = read_ppm(path)
    if px is None:
        bad("%s not a valid 96x96 P6 PPM: %s" % (name, err))
        continue
    tile = px[TILE_PX[1] * N + TILE_PX[0]]
    mask = [dist(p, tile) > SIL_DIST for p in px]
    mean = tuple(sum(p[c] for p in px) / float(len(px)) for c in range(3))
    sets[n] = (name, mean, mask)

min_mean = (None, None)
min_xor = (None, None)
ids = sorted(sets)
for i, a in enumerate(ids):
    for b in ids[i + 1:]:
        na, ma, ka = sets[a]
        nb, mb, kb = sets[b]
        md = dist(ma, mb)
        xf = sum(1 for x, y in zip(ka, kb) if x != y) / float(N * N)
        if min_mean[0] is None or md < min_mean[0]:
            min_mean = (md, "%s/%s" % (na, nb))
        if min_xor[0] is None or xf < min_xor[0]:
            min_xor = (xf, "%s/%s" % (na, nb))
        if md <= MEAN_MIN:
            bad("%s and %s have mean-colour distance %.1f <= %.1f" % (na, nb, md, MEAN_MIN))
        if xf <= XOR_MIN:
            bad("%s and %s have silhouette XOR %.3f <= %.3f" % (na, nb, xf, XOR_MIN))

if len(sets) == 12 and min_mean[0] is not None:
    print("  info  min mean-colour distance %.1f (%s), min silhouette XOR %.3f (%s), over %d pairs"
          % (min_mean[0], min_mean[1], min_xor[0], min_xor[1], len(ids) * (len(ids) - 1) // 2))
sys.exit(1 if fails else 0)
PY
if [ $fail -eq 0 ]; then echo "  PASS  profile avatars: 12 valid, pairwise distinct"; fi
exit $fail
