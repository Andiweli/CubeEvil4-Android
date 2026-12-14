# CubeEvil4's app icon, its adaptive-icon layer, the Android TV banner and the Google Play upload files, made from the
# project owner's two pictures (1.3.4, 14.12.2026): andere-ki-entwurf.webp (1254 x 1254) and banner-andere-ki.webp
# (1672 x 941), both sRGB. Needs numpy and Pillow.
# usage: python make_launcher_files.py SRC_DIR OUT_DIR
#   OUT_DIR gets icon_cubeevil4.png, icon_cubeevil4_layer.png, tv_banner.png (for app/src/main/res/drawable-nodpi) and
#   play-hi-res-icon-512.png, play-tv-banner-1280x720.png (uploaded to Google Play by hand)
import sys, os
import numpy as np
from PIL import Image, ImageFilter
src, out = sys.argv[1], sys.argv[2]

def to_lin(a):   # sRGB 0..1 -> linear
    return np.where(a <= 0.04045, a / 12.92, ((a + 0.055) / 1.055) ** 2.4)
def to_srgb(a):
    a = np.clip(a, 0, 1)
    return np.where(a <= 0.0031308, a * 12.92, 1.055 * a ** (1 / 2.4) - 0.055)

def resize(im, size):
    """Lanczos resampling in linear light (thin light lines and the parchment grain keep their brightness)."""
    a = to_lin(np.asarray(im.convert("RGB"), dtype=np.float64) / 255.0)
    chans = [np.asarray(Image.fromarray(a[:, :, c].astype(np.float32), "F").resize(size, Image.LANCZOS)) for c in range(3)]
    b = to_srgb(np.stack(chans, axis=2))
    return Image.fromarray((b * 255 + 0.5).astype(np.uint8), "RGB")

def save(im, name, rgba=False):
    p = os.path.join(out, name)
    (im.convert("RGBA") if rgba else im.convert("RGB")).save(p, optimize=True)
    print(name, im.size, "RGBA" if rgba else "RGB", os.path.getsize(p), "bytes")

icon = Image.open(os.path.join(src, "andere-ki-entwurf.webp")).convert("RGB")   # 1254 x 1254, sRGB
W = icon.size[0]

# 1. the icon as it is (in-game menu title, Android 7 launcher icon): 512 x 512
save(resize(icon, (512, 512)), "icon_cubeevil4.png")

# 2. the adaptive icon's 108 dp layer: the picture at 84 % with cube and puddle centred (31 px of the 1254 up), so
#    their farthest point stays inside the 66 dp safe circle; beyond the picture's edge its darkened rim continues
#    outwards, smoothed (no mirrored frame; only seen when a launcher animation shows the whole 108 dp)
SCALE, SHIFT = 0.84, 31
L = 1536                                    # build size, about the source's resolution; 512 at the end
pic = int(round(L * SCALE)); ox = (L - pic) // 2; oy = ox - int(round(SHIFT * pic / W))
small = resize(icon, (pic, pic))
pad = max(ox, oy, L - pic - ox, L - pic - oy) + 8
# the ring beyond the picture: each side's outermost 8 px averaged and smoothed along the side, carried straight
# outwards (as dark as the picture's own rim, without its grain or stripes), the corners merged by a light blur
def smooth1d(v, sigma=40):
    k = np.exp(-0.5 * (np.arange(-3 * sigma, 3 * sigma + 1) / sigma) ** 2); k /= k.sum()
    vp = np.pad(v, ((3 * sigma, 3 * sigma), (0, 0)), mode="edge")
    return np.stack([np.convolve(vp[:, c], k, mode="valid") for c in range(v.shape[1])], axis=1)
f = np.asarray(small, dtype=np.float64).copy()
top, bottom = smooth1d(f[:8].mean(axis=0)), smooth1d(f[-8:].mean(axis=0))
left, right = smooth1d(f[:, :8].mean(axis=1)), smooth1d(f[:, -8:].mean(axis=1))
f[0], f[-1], f[:, 0], f[:, -1] = top, bottom, left, right
f[0, 0] = (top[0] + left[0]) / 2; f[0, -1] = (top[-1] + right[0]) / 2
f[-1, 0] = (bottom[0] + left[-1]) / 2; f[-1, -1] = (bottom[-1] + right[-1]) / 2
ring = np.pad(f, ((pad, pad), (pad, pad), (0, 0)), mode="edge").clip(0, 255).astype(np.uint8)
ring = Image.fromarray(ring).crop((pad - ox, pad - oy, pad - ox + L, pad - oy + L)).filter(ImageFilter.GaussianBlur(12))
layer = ring; layer.paste(small, (ox, oy))        # the picture itself exact
save(resize(layer, (512, 512)), "icon_cubeevil4_layer.png")

# 3. the Android TV banner: 640 x 360 (160 x 90 dp at density 4), from the 16:9 picture (941 rows -> 940)
banner = Image.open(os.path.join(src, "banner-andere-ki.webp")).convert("RGB")
bw, bh = banner.size
b169 = banner.crop((0, 0, bw, int(round(bw * 9 / 16))))
print("banner crop", b169.size)
save(resize(b169, (640, 360)), "tv_banner.png")

# 4. Google Play: hi-res icon 512 x 512 (32-bit PNG, opaque, no own rounded corners) and TV banner 1280 x 720
save(resize(icon, (512, 512)), "play-hi-res-icon-512.png", rgba=True)
# (24-bit PNG as Play asks; with the full 8 bits a channel the picture's grain makes 1.26 MB, so the values are kept in
#  steps of 4, at most 2 of 255 off, below the grain: 0.94 MB, under 1 MB)
tv = np.asarray(resize(b169, (1280, 720))).astype(np.int32)
save(Image.fromarray((np.round(tv / 4) * 4).clip(0, 255).astype(np.uint8), "RGB"), "play-tv-banner-1280x720.png")
