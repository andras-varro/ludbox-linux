#!/usr/bin/env python3
"""
Convert an Arca /dev/fb0 framebuffer dump to PNG, at the device's own geometry.

Rows are read at the framebuffer's STRIDE (line length in bytes), which is not
always width*bpp: omapfb on the RW20 (VRFB rotation) reports stride 8192 for an
800-pixel row, the Raspberry Pi 4 reports 3200 (= 800*4). A decoder that
assumes packed rows garbles the first. Nothing is keyed on the board: the
geometry comes from the device (sysfs stride, virtual_size, bits_per_pixel, pan).

Defaults (no options) stay 800x480, 32bpp, packed rows, XRGB8888 little-endian
(bytes B,G,R,X). A one-frame 32bpp packed dump is the SAME size as two 16bpp
RGB565 pages, so file size never tells the bpp: believe the measured
bits_per_pixel (ScummVM and the VNC session run 16bpp, native apps 32bpp).

Usage:
  python3 fb565_to_png.py in.raw out.png [--bpp 32|16] [--page N]
          [--width W] [--height H] [--stride BYTES] [--offset BYTES]
  python3 fb565_to_png.py in.raw out.png --geometry stride,width,height,bpp[,yoffset[,xoffset]]
  python3 fb565_to_png.py in.raw out.png --header      # first line of in.raw is that geometry string

--offset is the byte offset of the shown page (yoffset*stride from sysfs pan);
--page N is shorthand for N*stride*height. A capture too short for the
geometry is refused (exit 2) rather than decoded as garbage.

Typical capture: ./fbshot.sh <ip> out.png   (one ssh: geometry line + /dev/fb0)
"""

import sys
from PIL import Image

WIDTH, HEIGHT = 800, 480


class GeometryError(Exception):
    pass


def row_bytes(data, base, stride, width, height, bytes_per_pixel):
    """Yield each visible row (width*bpp bytes) read at `stride` from `base`."""
    need = base + stride * (height - 1) + width * bytes_per_pixel
    if base < 0 or stride < width * bytes_per_pixel or len(data) < need:
        raise GeometryError(
            "capture is %d bytes but %dx%d @ %d bpp, stride %d, offset %d needs "
            "at least %d (wrong --stride/--bpp, or a truncated capture)"
            % (len(data), width, height, bytes_per_pixel * 8, stride, base, need))
    for y in range(height):
        s = base + y * stride
        yield data[s:s + width * bytes_per_pixel]


def convert_32(rows):
    # XRGB8888 little-endian: bytes are B, G, R, X per pixel.
    out = bytearray()
    for row in rows:
        px = bytearray(len(row) // 4 * 3)
        px[0::3] = row[2::4]
        px[1::3] = row[1::4]
        px[2::3] = row[0::4]
        out += px
    return out


def convert_16(rows):
    # RGB565 little-endian -> RGB888
    out = bytearray()
    for row in rows:
        for i in range(0, len(row), 2):
            v = row[i] | (row[i + 1] << 8)
            r = (v >> 11) & 0x1F
            g = (v >> 5) & 0x3F
            b = v & 0x1F
            out += bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
    return out


def convert(input_file, output_file, bpp=32, page=0, width=WIDTH, height=HEIGHT,
            stride=None, offset=None, header=False):
    """offset (bytes) wins over page; stride defaults to width*bytes_per_pixel."""
    with open(input_file, "rb") as f:
        data = f.read()
    if header:
        nl = data.find(b"\n")
        if nl < 0:
            raise GeometryError("--header: no geometry line in capture")
        geo = data[:nl].decode("ascii", "replace")
        data = data[nl + 1:]
        stride, width, height, bpp, offset = parse_geometry(geo)
        page = 0

    bytes_per_pixel = bpp // 8
    if stride is None:
        stride = width * bytes_per_pixel
    if offset is None:
        offset = page * stride * height

    rows = row_bytes(data, offset, stride, width, height, bytes_per_pixel)
    out = convert_32(rows) if bpp == 32 else convert_16(rows)

    img = Image.frombytes("RGB", (width, height), bytes(out))
    img.save(output_file, "PNG")
    print("Saved %s (%dx%d, %d-bit, stride %d, offset %d)"
          % (output_file, width, height, bpp, stride, offset))


def parse_geometry(s):
    """'stride,width,height,bpp[,yoffset[,xoffset]]' -> (stride, w, h, bpp, byte offset).

    One ssh line makes it (see fbshot.sh): stride and bits_per_pixel are plain
    sysfs files, virtual_size is 'w,h' (but may be the double-buffered virtual
    area; the visible height is yres, so pass height explicitly via
    --height if the panel is smaller), pan is 'x,y'.
    """
    try:
        v = [int(p) for p in s.replace(" ", "").split(",")]
    except ValueError:
        raise GeometryError("bad geometry %r" % s)
    if len(v) not in (4, 5, 6):
        raise GeometryError("geometry wants stride,width,height,bpp[,yoffset[,xoffset]]: %r" % s)
    stride, width, height, bpp = v[:4]
    yoff = v[4] if len(v) > 4 else 0
    xoff = v[5] if len(v) > 5 else 0
    if bpp not in (16, 32) or min(stride, width, height) <= 0:
        raise GeometryError("unsupported geometry %r (bpp must be 16 or 32)" % s)
    return stride, width, height, bpp, yoff * stride + xoff * bpp // 8


def _opt(name, default=None):
    if name in sys.argv:
        return sys.argv[sys.argv.index(name) + 1]
    return default


if __name__ == "__main__":
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(1)
    try:
        bpp = int(_opt("--bpp", 32))
        if bpp not in (16, 32):
            raise GeometryError("--bpp must be 16 or 32")
        width, height = int(_opt("--width", WIDTH)), int(_opt("--height", HEIGHT))
        stride = _opt("--stride")
        stride = int(stride) if stride is not None else None
        offset = _opt("--offset")
        offset = int(offset) if offset is not None else None
        geo = _opt("--geometry")
        if geo is not None:
            stride, width, height, bpp, offset = parse_geometry(geo)
        convert(sys.argv[1], sys.argv[2], bpp=bpp, page=int(_opt("--page", 0)),
                width=width, height=height, stride=stride, offset=offset,
                header="--header" in sys.argv)
    except GeometryError as e:
        print("fb565_to_png: %s" % e, file=sys.stderr)
        sys.exit(2)
