#!/usr/bin/env python3
"""Generate the 96x96 PPM (P6) built-in profile avatars for the launcher's profiles.

Outputs profile_01.ppm ... profile_12.ppm, written to icons/ next to this script
unless --out DIR is given. Each is one bold silhouette on a flat rounded tile in
its own colour (our own geometry, no fonts, no third-party art). Output is
deterministic. native_apps/build-and-deploy.sh collects icons/*.ppm with the other
icon sources and copies them to /opt/arca/icons/.

Run (WSL, needs PIL):  python3 gen_profile_icons.py [--out DIR]
"""
import math
import os
import sys
from PIL import Image, ImageDraw

N = 96
SS = 4                      # supersampling factor
S = N * SS
WHITE = (255, 255, 255)
BORDER = (45, 45, 60)      # = icon_grid.c TILE_BG, so the corners vanish into the tile


def P(v):
    return int(round(v * SS))


def base(tile):
    im = Image.new("RGB", (S, S), BORDER)
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([P(3), P(3), P(92), P(92)], radius=P(16), fill=tile)
    return im, d


def line(d, pts, w, fill=WHITE):
    pts = [(P(x), P(y)) for x, y in pts]
    d.line(pts, fill=fill, width=P(w), joint="curve")
    for x, y in (pts[0], pts[-1]):
        r = P(w) / 2
        d.ellipse([x - r, y - r, x + r, y + r], fill=fill)


def circ(d, cx, cy, r, fill=WHITE):
    d.ellipse([P(cx - r), P(cy - r), P(cx + r), P(cy + r)], fill=fill)


def poly(d, pts, fill=WHITE):
    d.polygon([(P(x), P(y)) for x, y in pts], fill=fill)


def rrect(d, x0, y0, x1, y1, r, fill=WHITE):
    d.rounded_rectangle([P(x0), P(y0), P(x1), P(y1)], radius=P(r), fill=fill)


def ellipse_pts(cx, cy, a, b, rot_deg=0.0, n=72):
    rot = math.radians(rot_deg)
    pts = []
    for i in range(n):
        t = 2 * math.pi * i / n
        x, y = a * math.cos(t), b * math.sin(t)
        pts.append((cx + x * math.cos(rot) - y * math.sin(rot),
                    cy + x * math.sin(rot) + y * math.cos(rot)))
    return pts


def heart(tile):
    im, d = base(tile)
    circ(d, 35.5, 40, 13)
    circ(d, 60.5, 40, 13)
    poly(d, [(23.5, 44), (72.5, 44), (48, 80)])
    return im


def sun(tile):
    im, d = base(tile)
    fg = (255, 235, 90)
    circ(d, 48, 48, 16, fill=fg)
    for i in range(8):
        a = math.radians(i * 45)
        line(d, [(48 + 22 * math.cos(a), 48 + 22 * math.sin(a)),
                 (48 + 32 * math.cos(a), 48 + 32 * math.sin(a))], 5, fg)
    return im


def star(tile):
    im, d = base(tile)
    pts = []
    for i in range(10):
        r = 34 if i % 2 == 0 else 14
        a = math.radians(-90 + i * 36)
        pts.append((48 + r * math.cos(a), 50 + r * math.sin(a)))
    poly(d, pts, fill=(70, 40, 0))
    return im


def leaf(tile):
    im, d = base(tile)
    fg = (20, 90, 30)
    poly(d, ellipse_pts(48, 48, 36, 18, -45), fill=fg)
    line(d, [(22, 74), (70, 26)], 3, tile)
    return im


def tree(tile):
    im, d = base(tile)
    poly(d, [(48, 12), (22, 48), (74, 48)])
    poly(d, [(48, 34), (18, 68), (78, 68)])
    rrect(d, 40, 66, 56, 84, 2)
    return im


def moon(tile):
    im, d = base(tile)
    circ(d, 48, 48, 30, fill=(200, 205, 215))
    circ(d, 60, 40, 26, fill=tile)
    return im


def cloud(tile):
    im, d = base(tile)
    circ(d, 34, 56, 14)
    circ(d, 50, 46, 18)
    circ(d, 66, 56, 13)
    rrect(d, 22, 56, 74, 70, 7)
    return im


def rocket(tile):
    im, d = base(tile)
    poly(d, [(48, 12), (61, 38), (35, 38)])
    rrect(d, 36, 30, 60, 68, 10)
    poly(d, [(36, 52), (24, 72), (36, 66)])
    poly(d, [(60, 52), (72, 72), (60, 66)])
    poly(d, [(42, 70), (54, 70), (48, 90)], fill=(255, 160, 40))
    circ(d, 48, 44, 5, fill=tile)
    return im


def fish(tile):
    im, d = base(tile)
    fg = (15, 50, 90)
    poly(d, ellipse_pts(42, 48, 26, 16), fill=fg)
    poly(d, [(60, 48), (84, 30), (84, 66)], fill=fg)
    circ(d, 30, 44, 4, fill=tile)
    return im


def flower(tile):
    im, d = base(tile)
    cx, cy = 48, 44
    for i in range(5):
        a = math.radians(-90 + i * 72)
        circ(d, cx + 16 * math.cos(a), cy + 16 * math.sin(a), 11)
    circ(d, cx, cy, 9, fill=(255, 220, 60))
    line(d, [(48, 62), (48, 88)], 4)
    return im


def diamond(tile):
    im, d = base(tile)
    poly(d, [(48, 16), (80, 40), (48, 84), (16, 40)])
    line(d, [(16, 40), (80, 40)], 2, tile)
    line(d, [(48, 16), (36, 40), (48, 84), (60, 40), (48, 16)], 2, tile)
    return im


def house(tile):
    im, d = base(tile)
    poly(d, [(48, 14), (16, 46), (80, 46)])
    rrect(d, 24, 44, 72, 82, 2)
    rrect(d, 42, 60, 54, 82, 2, fill=tile)
    return im


ICONS = [("profile_01", heart, (200, 40, 50)),
         ("profile_02", sun, (240, 130, 30)),
         ("profile_03", star, (245, 200, 40)),
         ("profile_04", leaf, (150, 210, 60)),
         ("profile_05", tree, (40, 140, 60)),
         ("profile_06", moon, (20, 30, 70)),
         ("profile_07", cloud, (75, 70, 170)),
         ("profile_08", rocket, (25, 45, 120)),
         ("profile_09", fish, (60, 200, 220)),
         ("profile_10", flower, (240, 120, 180)),
         ("profile_11", diamond, (130, 70, 190)),
         ("profile_12", house, (140, 90, 50))]


def clip(im, tile):
    m = Image.new("L", (S, S), 0)
    ImageDraw.Draw(m).rounded_rectangle([P(3), P(3), P(92), P(92)], radius=P(16), fill=255)
    bg = Image.new("RGB", (S, S), BORDER)
    bg.paste(im, (0, 0), m)
    return bg


def render(name, fn, tile):
    return clip(fn(tile), tile).resize((N, N), Image.LANCZOS)


def main():
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "icons")
    if len(sys.argv) == 3 and sys.argv[1] == "--out":
        out = sys.argv[2]
    elif len(sys.argv) != 1:
        sys.exit("usage: gen_profile_icons.py [--out DIR]")
    os.makedirs(out, exist_ok=True)
    for name, fn, tile in ICONS:
        im = render(name, fn, tile)
        with open(os.path.join(out, name + ".ppm"), "wb") as f:
            f.write(b"P6\n%d %d\n255\n" % (N, N))
            f.write(im.tobytes())
    print("wrote %d icons to %s" % (len(ICONS), out))


if __name__ == "__main__":
    main()
