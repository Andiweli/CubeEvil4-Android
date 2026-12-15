# The three other app icons of the in-game menu's choice (MANAGEMENT -> "App icon", 1.3.5), made from the project
# owner's own pictures of 15.12.2026 (each 1254 x 1254, sRGB, edge to edge; kept outside the repository, in the owner's
# CubeEvil4\builds\app-icon-choice\owner-icons-2026-12-15). Icon 1, the default, stays the 1.3.4 picture
# (make_launcher_files.py). Needs numpy and Pillow (with WebP).
# usage: python make_choice_icons.py SRC_DIR OUT_DIR
#   OUT_DIR gets per icon (for app/src/iconChoice/res/drawable-nodpi):
#     icon_choice_<name>_layer.webp  432 x 432 (108 dp at density 4): the adaptive icon's background layer, the
#                                    foreground stays empty (as icon 1). The picture scaled and placed so its main motif
#                                    sits inside the 66 dp safe circle (round, squircle, rounded-square and teardrop
#                                    masks keep it); where the 108 dp reach beyond the picture, its rim continues
#                                    outwards, smoothed (seen only when a launcher animation shows the whole 108 dp)
#     icon_choice_<name>.webp        256 x 256: the layer's middle 72 dp (what a square mask shows), the launcher icon of
#                                    Android 7 and the menu's preview
#   WebP with loss (quality 86), about 25-60 KB a file: the pictures are paintings, as PNG they would be 5-8 times larger
import sys, os
import numpy as np
from PIL import Image, ImageFilter

src, out = sys.argv[1], sys.argv[2]

# name, the owner's file, the 108 dp layer as a square of the picture: centre (x, y) and side, in the picture's pixels
# (a side larger than 1254 makes the picture smaller than the layer; the parts beyond it get the smoothed rim)
ICONS = [
    # icon 2: a man in a fur-collared jacket with a pistol before a red moon, a church tower, figures in the mist;
    # face and pistol (x 520-890, y 190-670) inside the safe circle
    ("moon", "E14D2D19-9BC9-4678-A400-DBC51D6E8E40.png", 690, 470, 1300),
    # icon 3: a bloody chainsaw blade across the picture, a windmill, figures in the mist; the blade's middle and the
    # nearest figures in the middle, the whole blade within the visible 72 dp
    ("chainsaw", "0BD5A3DE-AFED-4F15-AB6C-2BE5EF1D47E5.png", 660, 560, 1420),
    # icon 4: a dark thorny symbol around a cube on parchment; the whole symbol (x 110-1140, y 185-1195) inside the
    # round mask's 72 dp circle
    ("emblem", "57AC4EFE-6280-4A89-AA00-749BBDDC3864.png", 627, 690, 1900),
]
LAYER, SQUARE, QUALITY = 432, 256, 86

def to_lin(a):   # sRGB 0..1 -> linear
    return np.where(a <= 0.04045, a / 12.92, ((a + 0.055) / 1.055) ** 2.4)
def to_srgb(a):
    a = np.clip(a, 0, 1)
    return np.where(a <= 0.0031308, a * 12.92, 1.055 * a ** (1 / 2.4) - 0.055)

def resize(im, size):
    """Lanczos resampling in linear light (thin light lines keep their brightness), as make_launcher_files.py."""
    a = to_lin(np.asarray(im.convert("RGB"), dtype=np.float64) / 255.0)
    chans = [np.asarray(Image.fromarray(a[:, :, c].astype(np.float32), "F").resize(size, Image.LANCZOS)) for c in range(3)]
    b = to_srgb(np.stack(chans, axis=2))
    return Image.fromarray((b * 255 + 0.5).astype(np.uint8), "RGB")

def smooth1d(v, sigma=40):
    k = np.exp(-0.5 * (np.arange(-3 * sigma, 3 * sigma + 1) / sigma) ** 2); k /= k.sum()
    vp = np.pad(v, ((3 * sigma, 3 * sigma), (0, 0)), mode="edge")
    return np.stack([np.convolve(vp[:, c], k, mode="valid") for c in range(v.shape[1])], axis=1)

def layer_of(pic, cx, cy, side):
    """The 108 dp layer, built at the picture's own scale (`side` px), then made LAYER px: the picture at its place,
    around it each side's outermost 8 px averaged, smoothed along the side and carried straight outwards (as
    make_launcher_files.py does for icon 1), the corners merged by a light blur."""
    W, H = pic.size
    ox, oy = int(round(side / 2 - cx)), int(round(side / 2 - cy))   # where the picture's corner lands in the layer
    f = np.asarray(pic, dtype=np.float64).copy()
    top, bottom = smooth1d(f[:8].mean(axis=0)), smooth1d(f[-8:].mean(axis=0))
    left, right = smooth1d(f[:, :8].mean(axis=1)), smooth1d(f[:, -8:].mean(axis=1))
    f[0], f[-1], f[:, 0], f[:, -1] = top, bottom, left, right
    f[0, 0] = (top[0] + left[0]) / 2; f[0, -1] = (top[-1] + right[0]) / 2
    f[-1, 0] = (bottom[0] + left[-1]) / 2; f[-1, -1] = (bottom[-1] + right[-1]) / 2
    pad = max(ox, oy, side - W - ox, side - H - oy, 0) + 8
    ring = np.pad(f, ((pad, pad), (pad, pad), (0, 0)), mode="edge").clip(0, 255).astype(np.uint8)
    ring = Image.fromarray(ring).crop((pad - ox, pad - oy, pad - ox + side, pad - oy + side))
    ring = ring.filter(ImageFilter.GaussianBlur(12))
    ring.paste(pic.crop((max(0, -ox), max(0, -oy), min(W, side - ox), min(H, side - oy))), (max(0, ox), max(0, oy)))
    return ring

def save(im, name):
    p = os.path.join(out, name)
    im.save(p, "WEBP", quality=QUALITY, method=6)
    print(name, im.size, os.path.getsize(p), "bytes")

os.makedirs(out, exist_ok=True)
for name, file, cx, cy, side in ICONS:
    pic = Image.open(os.path.join(src, file)).convert("RGB")
    big = layer_of(pic, cx, cy, side)
    save(resize(big, (LAYER, LAYER)), f"icon_choice_{name}_layer.webp")
    m = side / 6                                    # 18 of 108 dp on each side
    save(resize(big.crop((int(round(m)), int(round(m)), int(round(side - m)), int(round(side - m)))), (SQUARE, SQUARE)),
         f"icon_choice_{name}.webp")
