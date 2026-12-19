# The app icons of the in-game menu's choice (MANAGEMENT -> "App icon", 1.3.5), made from the project owner's own pictures
# of 15.12.2026 and 16.12.2026 (sRGB, edge to edge; kept outside the repository, in the owner's
# CubeEvil4\builds\app-icon-choice: owner-icons-2026-12-15 and owner-icons-2026-12-15-favorit; the chainsaw of
# 16.12.2026 in CubeEvil4\builds\update-1.3.5\icons-final\owner-new; since 1.3.7 the app's own icon until 1.3.3,
# icon_cubeevil4.png of 61a21a18^, as CubeEvil4\builds\update-1.3.7\symbol-nr3\icon-cubeevil4-bis-1.3.3.png). Only scaled: nothing drawn into them, nothing cut away. Which picture is which icon of the menu (its order, the default) is not decided here but in
# app/src/iconChoice/res/values/app_icons.xml (by the names below).
# The 1.3.4 cube is made by make_launcher_files.py. Needs numpy and Pillow (with WebP).
# usage: python make_choice_icons.py SRC_DIR OUT_DIR      (SRC_DIR: the owner's app-icon-choice folder)
#   OUT_DIR gets per picture (for app/src/iconChoice/res/drawable-nodpi):
#     icon_choice_<name>_layer.webp  432 x 432 (108 dp at density 4): the adaptive icon's background layer, the
#                                    foreground stays empty (as the cube's). The WHOLE picture fills the middle 72 dp
#                                    (the owner, 16.12.2026: "die icons haben ja alle zusammen mehr rand": no zoom on a
#                                    face); round masks cut its four corners. In the outer 18 dp its rim continues
#                                    outwards, smoothed (seen only when a launcher animation shows the whole 108 dp)
#     icon_choice_<name>.webp        256 x 256: the layer's middle 72 dp, so the whole picture (what a square mask
#                                    shows), the launcher icon of Android 7 and the menu's preview
#   WebP with loss (quality 86), about 25-60 KB a file: the pictures are paintings, as PNG they would be 5-8 times larger
import sys, os
import numpy as np
from PIL import Image, ImageFilter

src, out = sys.argv[1], sys.argv[2]

# name and the owner's file (in SRC_DIR); each picture is square. The 108 dp layer is a square of 1.5 times the
# picture's side around its centre, so the visible 72 dp are exactly the picture.
ICONS = [   # in the menu's order of 16.12.2026 (the order itself is app_icons.xml's)
    # a dark silhouette aiming a pistol at the viewer, red light on hair and jacket, red cubes and sparks (2000 px)
    ("silhouette", "owner-icons-2026-12-15-favorit/4-silhouette-wuerfel-rot.jpg"),
    # a man in a fur-collared jacket in sepia, his back half turned, pistol raised, before the moon, a church tower,
    # figures in the mist (1254 px)
    ("sepiaman", "owner-icons-2026-12-15/E14D2D19-9BC9-4678-A400-DBC51D6E8E40.png"),
    # the app's own icon until 1.3.3 (an own drawing of 18.10.2026): a dark crest, a wire-frame cube with wings and a
    # blade, on a grainy red ground (512 px; 1.3.7, the owner's wish of 19.12.2026, in place of the chainsaw blade of
    # 16.12.2026, which had replaced the man before the red moon of the favourites)
    ("crest", "../update-1.3.7/symbol-nr3/icon-cubeevil4-bis-1.3.3.png"),
    # a dark thorny symbol around a cube on parchment (1254 px)
    ("emblem", "owner-icons-2026-12-15/57AC4EFE-6280-4A89-AA00-749BBDDC3864.png"),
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
for name, file in ICONS:
    pic = Image.open(os.path.join(src, file)).convert("RGB")
    W, H = pic.size
    assert W == H, f"{file}: not square"
    cx, cy, side = W / 2, H / 2, round(1.5 * W)     # 1254 px: 1881, 2000 px: 3000
    big = layer_of(pic, cx, cy, side)
    save(resize(big, (LAYER, LAYER)), f"icon_choice_{name}_layer.webp")
    m = side / 6                                    # 18 of 108 dp on each side
    save(resize(big.crop((int(round(m)), int(round(m)), int(round(side - m)), int(round(side - m)))), (SQUARE, SQUARE)),
         f"icon_choice_{name}.webp")
