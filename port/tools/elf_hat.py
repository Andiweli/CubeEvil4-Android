#!/usr/bin/env python3
"""The Christmas elf hat of runtime/elf_hat.cpp (22.12.2026): its model and its texture, made here from formulas and fixed
random seeds with the parts of santa_hat.py. Nothing of the game and no foreign model or picture.

  elf_hat.py OUT.inc [--obj OUT.obj] [--png PREFIX]

The model stands on its brim (y = 0) with a half width of 100 to the side (x) and to the front (z); elf_hat.cpp stretches
it over each head. The parts of a small pointed hat: a green cloth cone whose tip leans back and to the side, a red cuff
with points and a golden ball at the tip. One texture, no alpha: a hat is one cheap draw, a room can have dozens.
"""
import math
import random
import sys

import numpy as np

import santa_hat as base

# height, centre x, centre z, radius (100 = the head at the brim); the first four rows go around the head's dome
SPINE = [
    (-6.0, 0.0, 0.0, 103.0),
    (20.0, 0.0, 0.0, 105.0),
    (42.0, 0.0, -1.0, 101.0),
    (60.0, 1.0, -3.0, 87.0),
    (79.0, 3.0, -7.0, 66.0),
    (100.0, 7.0, -13.0, 47.0),
    (122.0, 13.0, -23.0, 32.0),
    (143.0, 22.0, -37.0, 20.0),
    (158.0, 33.0, -53.0, 10.0),
]
BALL = (37.0, 160.0, -61.0, 15.0)
TILT = 0.15   # the brim's front higher than its back
AROUND = 16
SQUARE = 2.5   # heads are squarer than an ellipse (2)
TEETH = 8


def ring(y, cx, cz, r, a, wave=0.0):
    ca, sa = math.cos(a), math.sin(a)
    k = max(0.0, 1.0 - y / 90.0)
    q = r * (1.0 + wave) * (abs(ca) ** SQUARE + abs(sa) ** SQUARE) ** (-1.0 / SQUARE)
    z = cz + sa * q
    return np.array([cx + ca * q, y + k * TILT * z, z])


def build_cloth(m):
    pts, uv = [], []
    n = len(SPINE)
    for i, (y, cx, cz, r) in enumerate(SPINE):
        t = i / (n - 1)
        fold = 0.05 * max(0.0, t - 0.35) * 2
        pts.append([ring(y, cx, cz, r, 2 * math.pi * (c % AROUND) / AROUND,
                         fold * math.sin(3 * 2 * math.pi * (c % AROUND) / AROUND + 7 * t)) for c in range(AROUND + 1)])
        uv.append([(0.02 + 0.44 * abs(((c / AROUND * 2.0) % 2.0) - 1.0), 0.02 + 0.96 * t) for c in range(AROUND + 1)])
    m.grid(pts, base.smooth_normals(pts), uv)


def build_cuff(m):
    """From the hair over the lower edge and the outside to the points, then back in to the cloth."""
    def radius(y):
        return float(np.interp(y, [s[0] for s in SPINE], [s[3] for s in SPINE]))
    pts, uv = [], []
    cols = 2 * TEETH
    for r in range(5):
        row, t = [], []
        for c in range(cols + 1):
            a = 2 * math.pi * (c % cols) / cols
            top = 41.0 if c % 2 == 0 else 18.0
            y, q = [(-9.0, 97.0), (-11.0, 107.0), (8.0, 111.0), (top, radius(top) + 8.0), (top - 5.0, radius(top) - 3.0)][r]
            row.append(ring(y, 0.0, 0.0, q, a))
            t.append((0.54 + 0.42 * abs(((c / cols * 4.0) % 2.0) - 1.0), [0.03, 0.08, 0.22, 0.44, 0.06][r]))
        pts.append(row)
        uv.append(t)
    m.grid(pts, base.smooth_normals(pts), uv)


def build_ball(m):
    x, y, z, rad = BALL
    rows, cols = 5, 8
    pts, uv, nrm = [], [], []
    for r in range(rows + 1):
        th = math.pi * r / rows - math.pi / 2
        v = [np.array([math.cos(th) * math.cos(2 * math.pi * (c % cols) / cols), math.sin(th),
                       math.cos(th) * math.sin(2 * math.pi * (c % cols) / cols)]) for c in range(cols + 1)]
        pts.append([np.array([x, y, z]) + q * rad for q in v])
        nrm.append(v)
        uv.append([(0.54 + 0.42 * abs(((c / cols * 2.0) % 2.0) - 1.0), 0.95 - 0.40 * r / rows) for c in range(cols + 1)])
    m.grid(pts, nrm, uv)


def texture():
    """64x64: the left half the green felt (its foot at the top), the right half the red felt above the gold."""
    h = 64
    img = np.zeros((h, 64, 3))
    y, x = np.mgrid[0:h, 0:32]
    n = 0.5 * base.noise(32, h, 8, 8, 21) + 0.3 * base.noise(32, h, 4, 4, 22) + 0.2 * np.random.RandomState(23).rand(h, 32)
    t = y / (h - 1.0)
    v = 0.74 + 0.36 * (n - 0.5)
    v *= 0.60 + 0.40 * np.clip((t - 0.10) / 0.20, 0, 1)     # the shade above the cuff
    v *= 1.0 - 0.18 * np.exp(-((t - 0.62) / 0.05) ** 2) - 0.14 * np.exp(-((t - 0.78) / 0.04) ** 2)
    img[:, :32] = np.dstack([30 * v, 132 * v, 44 * v])
    n2 = 0.6 * base.noise(32, 32, 8, 8, 31) + 0.4 * np.random.RandomState(33).rand(32, 32)
    r = 0.80 + 0.30 * (n2 - 0.5)
    r *= 0.62 + 0.38 * np.clip(np.mgrid[0:32, 0:32][0] / 5.0, 0, 1)
    img[:32, 32:] = np.dstack([186 * r, 26 * r, 28 * r])
    k = np.mgrid[0:32, 0:32][0] / 31.0
    g = 0.62 + 0.42 * np.exp(-((k - 0.30) / 0.20) ** 2) + 0.05 * (base.noise(32, 32, 4, 4, 41) - 0.5)
    img[32:, 32:] = np.dstack([232 * g, 176 * g, 58 * g])
    return np.clip(img, 0, 255)


def main():
    args = sys.argv[1:]
    m = base.Mesh()
    build_cloth(m)
    build_cuff(m)
    build_ball(m)
    dl = base.display_list(m.strips)
    tris = sum(len(s) - 2 for s in m.strips)
    tex = texture()
    with open(args[0], "w", newline="\n") as f:
        f.write("// made by port/tools/elf_hat.py: do not edit\n")
        f.write("const int kElfShift = %d;\nconst int kElfVtx = %d;\n" % (base.SHIFT, len(m.pos)))
        f.write("const float kElfTilt = %.2ff, kElfSquare = %.1ff;\n" % (TILT, SQUARE))
        base.carray(f, "s16", "kElfPos", [int(round(v * (1 << base.SHIFT))) if k < 3 else 0 for p in m.pos for k, v in enumerate((*p, 0))], 24)
        base.carray(f, "s16", "kElfNrm", [int(round(v * (base.NRM_ONE - 1))) if k < 3 else 0 for p in m.nrm for k, v in enumerate((*p, 0))], 24)
        base.carray(f, "u16", "kElfTex", [int(round(v * 32768)) for p in m.tex for v in p], 24)
        f.write("const HatPart kElfPart[] = {{0, -1, 0u, %du, %du}};\n" % (len(dl), tris))
        base.carray(f, "unsigned char", "kElfDl", list(dl), 40)
        f.write("const int kElfTexW = 64, kElfTexH = 64;\n")
        base.carray(f, "unsigned char", "kElfTexA", list(base.cmpr(tex)), 40)
        # the cloth's inner radius over the brim, for the fit: rows of height and radius
        f.write("const float kElfRadius[][2] = {%s};\n" % ", ".join("{%.1ff, %.1ff}" % (s[0], s[3]) for s in SPINE[:6]))
    print("%d vertices, %d triangles, %d bytes of lists" % (len(m.pos), tris, len(dl)))
    if "--png" in args:
        from PIL import Image
        Image.fromarray(tex.astype("uint8")).resize((512, 512), 0).save(args[args.index("--png") + 1] + "elf.png")
    if "--obj" in args:
        with open(args[args.index("--obj") + 1], "w") as f:
            for p in m.pos:
                f.write("v %.3f %.3f %.3f\n" % tuple(p))
            for s in m.strips:
                for i in range(len(s) - 2):
                    a, b, c = (s[i], s[i + 1], s[i + 2]) if i % 2 == 0 else (s[i + 1], s[i], s[i + 2])
                    if a != b and b != c and a != c:
                        f.write("f %d %d %d\n" % (a + 1, b + 1, c + 1))


if __name__ == "__main__":
    main()
