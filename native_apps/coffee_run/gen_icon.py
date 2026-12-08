#!/usr/bin/env python3
"""Generate coffee_run.ppm: a 96x96 P6 icon (coffee cup on a maze floor).

Drawn colours stay at 254 or below: pure white is the colour key.
"""
import os

W = H = 96
FLOOR = (22, 20, 30)
WALL = (72, 88, 118)
WALL_HI = (120, 140, 175)
CUP = (240, 240, 235)
COFFEE = (120, 70, 30)
BEAN = (150, 100, 60)
ENV = (160, 90, 230)

px = [FLOOR] * (W * H)


def rect(x0, y0, x1, y1, c):
    for y in range(max(0, y0), min(H, y1)):
        for x in range(max(0, x0), min(W, x1)):
            px[y * W + x] = c


def disc(cx, cy, r, c):
    for y in range(cy - r, cy + r + 1):
        for x in range(cx - r, cx + r + 1):
            if 0 <= x < W and 0 <= y < H and (x - cx) ** 2 + (y - cy) ** 2 <= r * r:
                px[y * W + x] = c


# border and two cubicle walls
rect(0, 0, W, 6, WALL); rect(0, H - 6, W, H, WALL)
rect(0, 0, 6, H, WALL); rect(W - 6, 0, W, H, WALL)
rect(6, 6, W - 6, 8, WALL_HI); rect(6, 6, 8, H - 6, WALL_HI)
rect(20, 20, 50, 28, WALL); rect(60, 66, 84, 74, WALL)
# beans
for x, y in ((14, 48), (14, 62), (30, 14), (46, 14), (80, 40), (80, 52)):
    disc(x, y, 3, BEAN)
# envelope chaser
rect(58, 18, 82, 34, ENV)
for i in range(12):
    px[(18 + i) * W + 58 + i] = (250, 250, 245)
    px[(18 + i) * W + 81 - i] = (250, 250, 245)
disc(66, 28, 2, (250, 250, 245)); disc(74, 28, 2, (250, 250, 245))
# cup
rect(32, 44, 62, 74, CUP)
rect(32, 44, 62, 50, COFFEE)
rect(62, 52, 70, 56, CUP); rect(66, 52, 70, 68, CUP); rect(62, 64, 70, 68, CUP)
rect(28, 74, 66, 78, (200, 200, 195))

out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "coffee_run.ppm")
with open(out, "wb") as f:
    f.write(b"P6\n96 96\n255\n")
    f.write(bytes(v for p in px for v in p))
