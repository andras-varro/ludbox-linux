# MIT (see LICENSE.md).
# Set the font header layout metrics (padding, height, ascend) to the upstream atlas' values.
# atlastool derives height/ascend from the ink extents of every glyph; with Noto Sans CJK one tall/deep glyph
# makes them 61.8/33.8 instead of 37.44/27.88, which PPGeDraw uses directly for line height and baseline.
import struct, sys
p = sys.argv[1]; pad, hgt, asc = 2.7, 37.44, 27.88
d = bytearray(open(p, 'rb').read())
magic, ver, nf, ni = struct.unpack_from('<iiii', d, 0)
n, = struct.unpack_from('<i', d, 16); o = 20 + n          # compressed image table, then the font header
old = struct.unpack_from('<fff', d, o)
struct.pack_into('<fff', d, o, pad, hgt, asc)
open(p, 'wb').write(d); print('patched font header', old, '->', (pad, hgt, asc))
