"""The Arabic letters of the Arabic language pack (port/docs/sprachpakete.md), drawn into new cells below the
GameCube's Western font (font/common_p.fnt: 32x32 cells, 4-bit palette indices 0 transparent, 1..7 a dark edge,
8..15 the letter dark to white): the presentation forms U+FE80..U+FEFC (every letter in its isolated, final, initial
and medial form, the lam-alef ligatures) in cells 0xC0..0x13C, then the Arabic comma, semicolon and question mark
(0x13D..0x13F). Drawn from DejaVu Sans Bold (Bitstream Vera licence, DejaVu changes public domain: see
langpack_cyrillic.txt); nothing of a game or of a translation.

  python langpack_arabic.py DejaVuSans-Bold.ttf langpack_arabic.bin [sheet.png]

langpack_arabic.bin: "C4AR", u16 count, then per letter: u16 cell, u8 left, u8 right (the font's width pair), and
512 bytes (32 rows of 32 indices, two per byte, the left one in the high nibble). tools/langpack_build.cpp adds the
rows to the player's own font (the game reserves the font's memory at the size of common_j.fnt, so the taller sheet
fits). A joining side's width ends exactly where the letter's stroke meets the next one (one column more of the
stroke); the game draws letters 0 or 1 pixel apart in the Western layouts, so joined letters show no seams.
"""
import struct, sys
from PIL import Image, ImageDraw, ImageFont, ImageFilter

FIRST = 0xC0
GLYPHS = [chr(c) for c in range(0xFE80, 0xFEFD)] + ['،', '؛', '؟']
SIZE, BASE, SCALE = 24, 24, 4  # the letter size in the 32-pixel cell, the baseline row, drawn 4 times larger first

# letters U+0621..U+063A, U+0641..U+064A and their number of forms (their forms follow each other from U+FE80)
COUNTS = [1, 2, 2, 2, 2, 4, 2, 4, 2, 4, 4, 4, 4, 4, 2, 2, 2, 2, 4, 4, 4, 4, 4, 4, 4, 4] + [4, 4, 4, 4, 4, 4, 4, 2, 2, 4]


def joining(g):
    """the sides a form joins: (left = to the next letter, right = to the one before)"""
    o = ord(g)
    if 0xFEF5 <= o <= 0xFEFC:
        return False, o % 2 == 0
    cp = 0xFE80
    for n in COUNTS:
        if cp <= o < cp + n:
            k = o - cp
            return k in (2, 3), k in (1, 3)
        cp += n
    return False, False


def letter(font, g):
    big = Image.new('L', (32 * SCALE, 32 * SCALE), 0)
    d = ImageDraw.Draw(big)
    adv = font.getlength(g)
    ox = (32 * SCALE - adv) / 2
    asc, _ = font.getmetrics()
    d.text((ox, BASE * SCALE - asc), g, fill=255, font=font)
    body = big.resize((32, 32), Image.LANCZOS)
    edge = body.filter(ImageFilter.MaxFilter(3))
    idx = [[0] * 32 for _ in range(32)]
    for y in range(32):
        for x in range(32):
            v, e = body.getpixel((x, y)), edge.getpixel((x, y))
            idx[y][x] = 8 + min(7, v * 8 // 256) if v > 24 else min(7, 1 + e * 7 // 256) if e > 24 else 0
    cols = [x for x in range(32) if any(idx[y][x] >= 8 for y in range(32))] or [0, 31]
    jl, jr = joining(g)
    left = int(round(ox / SCALE)) if jl else max(0, cols[0] - 1)
    right = int(round((ox + adv) / SCALE)) if jr else min(32, cols[-1] + 2)
    if jl:  # one column more of the stroke at the joining side
        for y in range(32):
            if left > 0 and idx[y][left] >= 8:
                idx[y][left - 1] = max(idx[y][left - 1], idx[y][left])
        left = max(0, left - 1)
    return idx, left, right


def main():
    font = ImageFont.truetype(sys.argv[1], SIZE * SCALE)
    out = bytearray(b'C4AR') + struct.pack('>H', len(GLYPHS))
    sheet = Image.new('RGB', (32 * 32, 32 * 4), (40, 60, 90))
    for n, g in enumerate(GLYPHS):
        idx, left, right = letter(font, g)
        out += struct.pack('>HBB', FIRST + n, left, right)
        flat = [v for row in idx for v in row]
        out += bytes(flat[i] << 4 | flat[i + 1] for i in range(0, 1024, 2))
        for i, v in enumerate(flat):
            if v:
                c = (v - 8) * 255 // 7 if v >= 8 else 0
                sheet.putpixel((n % 32 * 32 + i % 32, n // 32 * 32 + i // 32), (c, c, c))
    open(sys.argv[2], 'wb').write(bytes(out))
    if len(sys.argv) > 3:
        sheet.save(sys.argv[3])
    print('%d letters, %d bytes' % (len(GLYPHS), len(out)))


if __name__ == '__main__':
    main()
