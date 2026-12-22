#!/usr/bin/env python3
"""The Christmas hat of runtime/santa_hat.cpp (22.12.2026, patch 0285): its model and its two textures, all made here from
formulas and a fixed random seed. Nothing of the game and no foreign model or picture.

  santa_hat.py OUT.inc [--obj OUT.obj] [--png PREFIX]

The model is in millimetres in the space of the player's head joint (x to his left, y up, z forward): a red cloth cone
whose tip bends to his left and hangs down, a white fur band around the head, a pompom at the tip and a thin fringe of
fur on the band's and the pompom's outline (cut out by an alpha texture).

OUT.inc: kHatPos/kHatNrm (s16 x, y, z, 0; host order), kHatTex (u16 s, t; 15 fraction bits), kHatPart[] (texture id,
alpha texture or -1, offset and size of the triangle strips in kHatDl), kHatDl (GX display lists, big-endian, padded to 32
bytes), kHatTexA (128x128 CMPR: red cloth left, fur right) and kHatTexB (64x32 RGB5A3: the fringe).
"""
import math
import random
import struct
import sys

import numpy as np

SHIFT = 4  # 1/16 mm
NRM_ONE = 16384

# the cloth's middle line: centre x, y, z, half width to the side, half width front to back
SPINE = [
    (0.0, 106.0, 27.0, 95.0, 113.0),
    (0.0, 128.0, 26.0, 95.0, 112.0),
    (1.0, 152.0, 24.0, 92.0, 106.0),
    (4.0, 176.0, 21.0, 84.0, 95.0),
    (11.0, 199.0, 17.0, 72.0, 80.0),
    (24.0, 219.0, 12.0, 59.0, 65.0),
    (43.0, 233.0, 6.0, 48.0, 52.0),
    (67.0, 239.0, 0.0, 39.0, 41.0),
    (91.0, 234.0, -6.0, 32.0, 33.0),
    (111.0, 219.0, -11.0, 26.0, 26.0),
    (125.0, 198.0, -15.0, 20.0, 20.0),
    (133.0, 175.0, -18.0, 15.0, 15.0),
    (137.0, 156.0, -20.0, 10.0, 10.0),
]
POMPOM = (138.5, 139.0, -21.0, 25.0)
BRIM_TILT = 0.16  # the band's front higher than its back (rise per mm forward)
AROUND = 20
# the pompom's fans stand askew: no cross from straight ahead, behind or the side
TURN = np.array([[0.7071, -0.5, 0.5], [0.0, 0.7071, 0.7071], [-0.7071, -0.5, 0.5]])
ALONG = 17


def catmull(pts, t):
    """The spine at t (0..1), a Catmull-Rom curve through its points."""
    n = len(pts) - 1
    f = min(max(t, 0.0), 1.0) * n
    i = min(int(f), n - 1)
    f -= i
    p = [np.array(pts[min(max(k, 0), n)], float) for k in (i - 1, i, i + 1, i + 2)]
    return 0.5 * (2 * p[1] + (p[2] - p[0]) * f + (2 * p[0] - 5 * p[1] + 4 * p[2] - p[3]) * f * f
                  + (3 * p[1] - p[0] - 3 * p[2] + p[3]) * f ** 3)


def frame(t):
    c = catmull(SPINE, t)
    d = catmull(SPINE, t + 0.01)[:3] - catmull(SPINE, t - 0.01)[:3]
    d /= np.linalg.norm(d)
    front = np.array([0.0, 0.0, 1.0])
    front -= d * front.dot(d)
    front /= np.linalg.norm(front)
    side = np.cross(d, front)
    # the band sits level with the forehead and the nape, the cloth turns to its own direction above it
    k = max(0.0, 1.0 - t * 3.0)
    return c, side, front, d, k


def cloth_point(t, a):
    """The cloth's surface: a the angle (0 = his left, 90 degrees = forward)."""
    c, side, front, d, k = frame(t)
    ca, sa = math.cos(a), math.sin(a)
    # squarer than an ellipse where it goes over the hair, round towards the tip
    e = 2.0 + 0.5 * max(0.0, 1.0 - t * 2.2)
    r = (abs(ca) ** e + abs(sa) ** e) ** (-1.0 / e)
    # folds: where the cloth bends (t 0.35..0.7) and long soft ones above the band
    bend = math.exp(-((t - 0.52) / 0.16) ** 2)
    r += 0.055 * bend * math.sin(3 * a + 9.0 * t) + 0.035 * bend * math.sin(38.0 * t + 2.0 * math.cos(a))
    r += 0.022 * math.sin(5 * a + 1.3) * math.exp(-((t - 0.2) / 0.14) ** 2)
    p = c[:3] + side * (ca * c[3] * r) + front * (sa * c[4] * r)
    p[1] += k * BRIM_TILT * (sa * c[4])
    return p


class Mesh:
    def __init__(self):
        self.pos, self.nrm, self.tex, self.strips = [], [], [], []

    def grid(self, pts, nrm, uv, closed_v=False):
        """rows x cols points -> strips; the first and last column are the same place (a seam of the texture)."""
        rows, cols = len(pts), len(pts[0])
        base = len(self.pos)
        for r in range(rows):
            for c in range(cols):
                self.pos.append(pts[r][c])
                self.nrm.append(nrm[r][c])
                self.tex.append(uv[r][c])
        for r in range(rows - 1):
            s = []
            for c in range(cols):
                s.append(base + r * cols + c)
                s.append(base + (r + 1) * cols + c)
            self.strips.append(s)


def smooth_normals(pts, seam_cols=True, wrap_rows=False):
    """Normals of a grid from its own shape, equal across the seam (and across the rows of a ring)."""
    p = np.array(pts, float)
    rows, cols = p.shape[:2]
    n = np.zeros_like(p)
    for r in range(rows):
        for c in range(cols):
            if seam_cols:
                cp, cn = (c + 1) if c < cols - 1 else 1, (c - 1) if c > 0 else cols - 2
            else:
                cp, cn = min(c + 1, cols - 1), max(c - 1, 0)
            if wrap_rows:
                rp, rn = (r + 1) if r < rows - 1 else 1, (r - 1) if r > 0 else rows - 2
            else:
                rp, rn = min(r + 1, rows - 1), max(r - 1, 0)
            v = np.cross(p[rp][c] - p[rn][c], p[r][cp] - p[r][cn])
            q = np.linalg.norm(v)
            n[r][c] = v / q if q > 1e-6 else (0, 1, 0)
    # outward: away from the middle of the grid's rows
    mid = p[:, :-1].mean(1, keepdims=True) if not wrap_rows else p[:-1].mean(0, keepdims=True)
    return n if ((p - mid) * n).sum() > 0 else -n


def build_cloth(m):
    pts, uv = [], []
    for r in range(ALONG):
        t = r / (ALONG - 1)
        pts.append([cloth_point(t, 2 * math.pi * (c % AROUND) / AROUND) for c in range(AROUND + 1)])
        uv.append([(0.01 + 0.48 * abs(((c / AROUND * 2.0) % 2.0) - 1.0), 0.02 + 0.96 * t) for c in range(AROUND + 1)])
    m.grid(pts, smooth_normals(pts), uv)


def band_point(a, b, grow=0.0, seed=0.0):
    """The fur band: a around the head, b around its own roll (0 = outward, 90 degrees = up)."""
    t0 = 0.045
    q = cloth_point(t0, a)
    c = np.array([SPINE[0][0], q[1], SPINE[0][2]])
    out = q - c
    out[1] = 0
    out /= np.linalg.norm(out)
    lump = 1.0 + 0.10 * math.sin(7 * a + 0.7) * math.cos(b) + 0.07 * math.sin(11 * a + 2 * b)
    w, h = 13.0 * lump + grow, 21.0 * lump + grow
    return q + out * (1.0 + w * math.cos(b)) + np.array([0, 1.0, 0]) * (h * math.sin(b) - 2.0)


def build_band(m):
    around, roll = 24, 8
    pts, uv = [], []
    for r in range(roll + 1):
        b = 2 * math.pi * (r % roll) / roll - math.pi / 2
        pts.append([band_point(2 * math.pi * (c % around) / around, b) for c in range(around + 1)])
        uv.append([(0.51 + 0.48 * abs(((c / around * 6.0) % 2.0) - 1.0), 0.02 + 0.96 * r / roll) for c in range(around + 1)])
    # rows go from below over the outside to the top and back inside: turned so the outside faces outward
    m.grid(pts, smooth_normals(pts, wrap_rows=True), uv)


def build_pompom(m):
    x, y, z, rad = POMPOM
    rows, cols = 7, 10
    rnd = random.Random(5)
    lump = [[1.0 + rnd.uniform(-0.07, 0.07) for _ in range(cols)] for _ in range(rows + 1)]
    pts, uv = [], []
    for r in range(rows + 1):
        th = math.pi * r / rows - math.pi / 2
        row, tr = [], []
        for c in range(cols + 1):
            a = 2 * math.pi * (c % cols) / cols
            q = rad * (1.0 if r in (0, rows) else lump[r][c % cols])
            row.append(np.array([x + q * math.cos(th) * math.cos(a), y + q * math.sin(th), z + q * math.cos(th) * math.sin(a)]))
            tr.append((0.51 + 0.48 * abs(((c / cols * 2.0) % 2.0) - 1.0), 0.14 + 0.46 * r / rows))  # the fur without the band's shade
        pts.append(row)
        uv.append(tr)
    nrm = []
    for row in pts:
        nrm.append([(p - np.array([x, y, z])) / np.linalg.norm(p - np.array([x, y, z])) for p in row])
    m.grid(pts, nrm, uv)


def build_fringe(m):
    """Thin fur on the outlines: fans standing off the band's upper and lower edge and three crossed ones off the pompom."""
    around = 24
    for b0, b1 in ((68, 60), (-62, -56)):
        inner, outer, uv0, uv1, nrm = [], [], [], [], []
        for c in range(around + 1):
            a = 2 * math.pi * (c % around) / around
            p = band_point(a, math.radians(b0), -3.0)
            q = band_point(a, math.radians(b1), 10.0)
            inner.append(p)
            outer.append(q)
            u = 0.99 * abs(((c / around * 10.0) % 2.0) - 1.0)
            uv0.append((u, 0.98))
            uv1.append((u, 0.04))
            d = q - p
            nrm.append(d / np.linalg.norm(d))
        for flip in (0, 1):
            rows = [inner, outer] if not flip else [outer, inner]
            t = [uv0, uv1] if not flip else [uv1, uv0]
            m.grid(rows, [nrm, nrm], t)
    x, y, z, rad = POMPOM
    c0 = np.array([x, y, z])
    cols = 12
    for ax in range(3):
        inner, outer, uv0, uv1, nrm = [], [], [], [], []
        for c in range(cols + 1):
            a = 2 * math.pi * (c % cols) / cols
            v = [(math.cos(a), math.sin(a), 0.0), (0.0, math.cos(a), math.sin(a)), (math.cos(a), 0.0, math.sin(a))][ax]
            v = TURN @ np.array(v)
            inner.append(c0 + v * (rad - 3))
            outer.append(c0 + v * (rad + 8))
            u = 0.99 * abs(((c / cols * 4.0) % 2.0) - 1.0)
            uv0.append((u, 0.98))
            uv1.append((u, 0.04))
            nrm.append(v)
        for flip in (0, 1):
            rows = [inner, outer] if not flip else [outer, inner]
            t = [uv0, uv1] if not flip else [uv1, uv0]
            m.grid(rows, [nrm, nrm], t)


# ---- the textures -------------------------------------------------------------------------------------------------

def noise(w, h, cell_x, cell_y, seed):
    """Smooth value noise that repeats at the edges."""
    g = np.random.RandomState(seed).rand(h // cell_y, w // cell_x)
    y, x = np.mgrid[0:h, 0:w]
    fy, fx = y / cell_y, x / cell_x
    iy, ix = fy.astype(int), fx.astype(int)
    ty, tx = fy - iy, fx - ix
    ty, tx = ty * ty * (3 - 2 * ty), tx * tx * (3 - 2 * tx)
    H, W = g.shape
    a = g[iy % H, ix % W] * (1 - tx) + g[iy % H, (ix + 1) % W] * tx
    b = g[(iy + 1) % H, ix % W] * (1 - tx) + g[(iy + 1) % H, (ix + 1) % W] * tx
    return a * (1 - ty) + b * ty


def fur(w, h):
    """Short hairs over each other, darker at the root, lighter at the tip, in tufts that turn slowly."""
    rnd = random.Random(11)
    tufts, turn = noise(w, h, 16, 16, 12), noise(w, h, 16, 32, 13)
    f = 0.50 + 0.10 * noise(w, h, 4, 4, 14)
    for _ in range(2600):
        x, y = rnd.uniform(0, w), rnd.uniform(0, h)
        a = (turn[int(y) % h][int(x) % w] - 0.5) * 5.0 + rnd.uniform(-0.5, 0.5) + math.pi / 2
        n = rnd.uniform(4, 9)
        tone = 0.60 + 0.20 * tufts[int(y) % h][int(x) % w] + rnd.uniform(-0.07, 0.10)
        bow = rnd.uniform(-0.12, 0.12)
        for i in range(int(n * 2)):
            k = i / (n * 2)
            px, py = int(x) % w, int(y) % h
            f[py][px] = f[py][px] * 0.35 + 0.65 * (tone - 0.16 * (1 - k) + 0.10 * k)
            x += math.cos(a) * 0.5
            y -= math.sin(a) * 0.5
            a += bow
    # a little of its own neighbourhood, so single texels do not flicker in the distance
    return 1.12 * (0.5 * f + 0.125 * (np.roll(f, 1, 0) + np.roll(f, -1, 0) + np.roll(f, 1, 1) + np.roll(f, -1, 1)))


# the shade over the band's roll, in its eighths from below over the outside (2), the top (4) and the inside (6) back
SHADE_AT = [0.0, 0.8, 5.0, 5.8, 6.4, 7.3, 8.0]
SHADE = [0.66, 1.0, 1.0, 0.50, 0.30, 0.32, 0.60]


def texture_a():
    """128x128: the left half the red cloth (its foot at the top row), the right half the fur."""
    h = 128
    img = np.zeros((h, 128, 3))
    y, x = np.mgrid[0:h, 0:64]
    n = 0.5 * noise(64, h, 16, 16, 1) + 0.3 * noise(64, h, 8, 8, 2) + 0.2 * noise(64, h, 2, 2, 3)
    weave = 0.5 + 0.25 * np.sin(x * math.pi / 1.5) + 0.25 * np.sin(y * math.pi / 1.5)
    v = 0.70 + 0.34 * (n - 0.5) + 0.07 * (weave - 0.5)
    t = y / (h - 1.0)
    v *= 0.62 + 0.38 * np.clip((t - 0.10) / 0.16, 0, 1)  # the shade above the fur band
    v *= 1.0 - 0.22 * np.exp(-((t - 0.55) / 0.05) ** 2) - 0.16 * np.exp(-((t - 0.43) / 0.035) ** 2)  # the bend's creases
    v *= 1.0 - 0.25 * np.clip((t - 0.93) / 0.07, 0, 1)
    img[:, :64, 0] = 164 * v
    img[:, :64, 1] = 24 * v
    img[:, :64, 2] = 25 * v
    f = fur(64, h)
    # the band's roll runs down the texture (build_band): its underside and the side at the hair lie in the shade
    # (close-ups in the cutscenes look up into it)
    f = f * np.interp((np.arange(h) / (h - 1.0) - 0.02) / 0.96 * 8.0, SHADE_AT, SHADE)[:, None]
    img[:, 64:, 0] = 236 * f
    img[:, 64:, 1] = 232 * f
    img[:, 64:, 2] = 222 * f
    return np.clip(img, 0, 255)


def texture_b():
    """64x32 with alpha: hairs of fur standing up from the bottom row."""
    w, h = 64, 32
    rnd = random.Random(9)
    a = np.zeros((h, w))
    shade = np.full((h, w), 0.66)
    for _ in range(150):
        x = rnd.uniform(0, w)
        top = rnd.uniform(3, 22)
        lean = rnd.uniform(-5, 5)
        g = rnd.uniform(0.55, 0.80)
        for y in range(int(top), h):
            k = (h - 1 - y) / max(1.0, h - 1 - top)
            wide = 1.5 * (1 - k) + 0.45
            cx = x + lean * k * k
            for dx in range(-3, 4):
                px = int(math.floor(cx)) + dx
                cover = max(0.0, min(1.0, wide + 0.5 - abs(px + 0.5 - cx)))
                if cover > 0:
                    a[y][px % w] = max(a[y][px % w], cover)
                    shade[y][px % w] = shade[y][px % w] * (1 - cover) + g * cover
    a[h - 5:] = 1.0
    img = np.dstack([236 * shade, 232 * shade, 222 * shade, 255 * a])
    return np.clip(img, 0, 255)


def rgb565(c):
    return (int(c[0] * 31 / 255 + 0.5) << 11) | (int(c[1] * 63 / 255 + 0.5) << 5) | int(c[2] * 31 / 255 + 0.5)


def un565(v):
    return np.array([(v >> 11) * 255 / 31, ((v >> 5) & 63) * 255 / 63, (v & 31) * 255 / 31])


def cmpr(img):
    """GX CMPR: 8x8 tiles of four 4x4 DXT1 blocks, big-endian, always four colours (first colour the larger)."""
    out = bytearray()
    H, W = img.shape[:2]
    for ty in range(0, H, 8):
        for tx in range(0, W, 8):
            for by, bx in ((0, 0), (0, 4), (4, 0), (4, 4)):
                px = img[ty + by:ty + by + 4, tx + bx:tx + bx + 4].reshape(16, 3)
                mean = px.mean(0)
                _, _, vt = np.linalg.svd(px - mean)
                pr = (px - mean) @ vt[0]
                a, b = rgb565(np.clip(mean + vt[0] * pr.max(), 0, 255)), rgb565(np.clip(mean + vt[0] * pr.min(), 0, 255))
                if a < b:
                    a, b = b, a
                if a == b:
                    if b:
                        b -= 1
                    else:
                        a += 1
                ca, cb = un565(a), un565(b)
                pal = np.array([ca, cb, (2 * ca + cb) / 3, (ca + 2 * cb) / 3])
                idx = ((px[:, None] - pal[None]) ** 2).sum(2).argmin(1)
                bits = 0
                for i in idx:
                    bits = bits << 2 | int(i)
                out += struct.pack(">HHI", a, b, bits)
    return bytes(out)


def rgb5a3(img):
    out = bytearray()
    H, W = img.shape[:2]
    for ty in range(0, H, 4):
        for tx in range(0, W, 4):
            for y in range(ty, ty + 4):
                for x in range(tx, tx + 4):
                    r, g, b, a = img[y][x]
                    if a >= 240:
                        v = 0x8000 | int(r * 31 / 255 + 0.5) << 10 | int(g * 31 / 255 + 0.5) << 5 | int(b * 31 / 255 + 0.5)
                    else:
                        v = int(a * 7 / 255 + 0.5) << 12 | int(r * 15 / 255 + 0.5) << 8 | int(g * 15 / 255 + 0.5) << 4 | int(b * 15 / 255 + 0.5)
                    out += struct.pack(">H", v)
    return bytes(out)


# ---- the output ---------------------------------------------------------------------------------------------------

def display_list(strips):
    dl = bytearray()
    for s in strips:
        dl += struct.pack(">BH", 0x98, len(s))
        for i in s:
            dl += struct.pack(">HHH", i, i, i)
    while len(dl) % 32:
        dl.append(0)
    return bytes(dl)


def carray(f, typ, name, vals, per):
    f.write("const %s %s[] = {\n" % (typ, name))
    for i in range(0, len(vals), per):
        f.write("    " + ",".join(str(v) for v in vals[i:i + per]) + ",\n")
    f.write("};\n")


def main():
    args = sys.argv[1:]
    out = args[0]
    m = Mesh()
    build_cloth(m)
    build_band(m)
    build_pompom(m)
    solid = len(m.strips)
    build_fringe(m)
    parts = [(0, -1, display_list(m.strips[:solid]), sum(len(s) - 2 for s in m.strips[:solid])),
             (1, 1, display_list(m.strips[solid:]), sum(len(s) - 2 for s in m.strips[solid:]))]
    ta, tb = texture_a(), texture_b()
    with open(out, "w", newline="\n") as f:
        f.write("// made by port/tools/santa_hat.py: do not edit\n")
        f.write("const int kHatShift = %d;\nconst int kHatVtx = %d;\n" % (SHIFT, len(m.pos)))
        carray(f, "s16", "kHatPos", [int(round(v * (1 << SHIFT))) if k < 3 else 0 for p in m.pos for k, v in enumerate((*p, 0))], 24)
        carray(f, "s16", "kHatNrm", [int(round(v * (NRM_ONE - 1))) if k < 3 else 0 for p in m.nrm for k, v in enumerate((*p, 0))], 24)
        carray(f, "u16", "kHatTex", [int(round(v * 32768)) for p in m.tex for v in p], 24)
        ofs = 0
        f.write("struct HatPart { int tex, alpha; unsigned ofs, bytes, tris; };\nconst HatPart kHatPart[] = {\n")
        for t, a, dl, tris in parts:
            f.write("    {%d, %d, %du, %du, %du},\n" % (t, a, ofs, len(dl), tris))
            ofs += len(dl)
        f.write("};\n")
        carray(f, "unsigned char", "kHatDl", [b for p in parts for b in p[2]], 40)
        f.write("const int kHatTexAW = 128, kHatTexAH = 128, kHatTexBW = 64, kHatTexBH = 32;\n")
        carray(f, "unsigned char", "kHatTexA", list(cmpr(ta)), 40)
        carray(f, "unsigned char", "kHatTexB", list(rgb5a3(tb)), 40)
    print("%d vertices, %d + %d triangles, %d bytes of lists" % (len(m.pos), parts[0][3], parts[1][3], ofs))
    if "--png" in args:
        from PIL import Image
        p = args[args.index("--png") + 1]
        Image.fromarray(ta.astype("uint8")).resize((512, 512), 0).save(p + "a.png")
        Image.fromarray(tb.astype("uint8"), "RGBA").resize((512, 256), 0).save(p + "b.png")
    if "--obj" in args:
        with open(args[args.index("--obj") + 1], "w") as f:
            for p in m.pos:
                f.write("v %.3f %.3f %.3f\n" % tuple(p))
            for s in m.strips[:solid]:
                for i in range(len(s) - 2):
                    a, b, c = (s[i], s[i + 1], s[i + 2]) if i % 2 == 0 else (s[i + 1], s[i], s[i + 2])
                    if a != b and b != c and a != c:
                        f.write("f %d %d %d\n" % (a + 1, b + 1, c + 1))


if __name__ == "__main__":
    main()
