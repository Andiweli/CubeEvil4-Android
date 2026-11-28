"""The Cyrillic letters of the Russian language pack (port/docs/sprachpakete.md), drawn into cells of the GameCube's
Western font (font/common_p.fnt: 32x32 cells, 4-bit palette indices 0 transparent, 1..7 a dark edge, 8..15 the letter
dark to white) at the codes the Russian fan translation uses: А..Я 0xE0..0xFF (cells 0x60..0x7F), а..я 0x100..0x11F
(cells 0x80..0x9F), ё 0xDF (cell 0x5F). Drawn from DejaVu Serif Bold (Bitstream Vera licence, DejaVu changes public
domain: see langpack_cyrillic.txt); nothing of a game or of a translation.

  python langpack_cyrillic.py DejaVuSerif-Bold.ttf langpack_cyrillic.bin [sheet.png]

langpack_cyrillic.bin: "C4CY", u16 count, then per letter: u8 cell, u8 left, u8 right (the font's width pair), and
512 bytes (32 rows of 32 indices, two per byte, the left one in the high nibble). tools/langpack_build.cpp puts them
into the player's own font.
"""
import struct, sys
from PIL import Image, ImageDraw, ImageFont, ImageFilter

UPPER = 'АБВГДЕЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ'
LOWER = 'абвгдежзийклмнопрстуфхцчшщъыьэюя'
CELLS = [(0x60 + i, c) for i, c in enumerate(UPPER)] + [(0x80 + i, c) for i, c in enumerate(LOWER)] + [(0x5F, 'ё')]
SIZE, SCALE = 24, 4  # the letter's size in the 32-pixel cell, drawn 4 times larger first


def letter(font, ch):
    big = Image.new('L', (32 * SCALE, 32 * SCALE), 0)
    d = ImageDraw.Draw(big)
    box = d.textbbox((0, 0), ch, font=font)
    d.text(((32 * SCALE - (box[2] - box[0])) // 2 - box[0], 3 * SCALE), ch, fill=255, font=font)
    body = big.resize((32, 32), Image.LANCZOS)
    edge = body.filter(ImageFilter.MaxFilter(3))
    cells = []
    for y in range(32):
        for x in range(32):
            v, e = body.getpixel((x, y)), edge.getpixel((x, y))
            cells.append(8 + min(7, v * 8 // 256) if v > 24 else min(7, 1 + e * 7 // 256) if e > 24 else 0)
    cols = [x for x in range(32) if any(cells[y * 32 + x] >= 8 for y in range(32))]
    left, right = (max(0, cols[0] - 1), min(31, cols[-1] + 2)) if cols else (0, 31)
    return cells, left, right


def main():
    font = ImageFont.truetype(sys.argv[1], SIZE * SCALE)
    out = bytearray(b'C4CY') + struct.pack('>H', len(CELLS))
    sheet = Image.new('RGB', (32 * 33, 32 * 2), (40, 60, 90))
    for n, (cell, ch) in enumerate(CELLS):
        idx, left, right = letter(font, ch)
        out += bytes([cell, left, right])
        out += bytes(idx[i] << 4 | idx[i + 1] for i in range(0, 1024, 2))
        for i, v in enumerate(idx):
            if v:
                g = (v - 8) * 255 // 7 if v >= 8 else 0
                sheet.putpixel((n % 33 * 32 + i % 32, n // 33 * 32 + i // 32), (g, g, g))
    open(sys.argv[2], 'wb').write(bytes(out))
    if len(sys.argv) > 3:
        sheet.save(sys.argv[3])
    print('%d letters, %d bytes' % (len(CELLS), len(out)))


if __name__ == '__main__':
    main()
