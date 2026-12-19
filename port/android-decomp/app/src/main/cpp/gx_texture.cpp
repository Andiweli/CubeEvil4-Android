#include "gx_texture.h"

#include <cstring>

// 1.3.7-OUYA (port/docs/ouya-machbarkeit.md): one 32-bit store per texel instead of four byte
// stores, the 16 or 256 colours of C4 and C8 converted once per level instead of at every texel,
// every visible row of a tile copied out at once, and no clearing of the texels first (every
// one is written). The result is the same byte for byte (port/ouya/tools/gx_texture_check.cpp
// compares it with the decoder of 1.3.6 for every format, many sizes and palettes).

namespace re4gx {
namespace {

struct Tile {
  unsigned w, h, bytes;
};

Tile TileOf(unsigned format) {
  switch (format) {
  case kTexI4:
  case kTexC4:
  case kTexCMPR:
    return {8, 8, 32};
  case kTexI8:
  case kTexIA4:
  case kTexC8:
    return {8, 4, 32};
  case kTexRGBA8:
    return {4, 4, 64};
  default: // IA8, RGB565, RGB5A3, C14X2
    return {4, 4, 32};
  }
}

inline unsigned X3(unsigned v) { return ((v << 5) | (v << 2) | (v >> 1)) & 255; }
inline unsigned X4(unsigned v) { return ((v << 4) | v) & 255; }
inline unsigned X5(unsigned v) { return ((v << 3) | (v >> 2)) & 255; }
inline unsigned X6(unsigned v) { return ((v << 2) | (v >> 4)) & 255; }

// One texel as the word whose bytes lie R, G, B, A in memory.
inline std::uint32_t Texel(unsigned r, unsigned g, unsigned b, unsigned a) {
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
  return static_cast<std::uint32_t>(r << 24 | g << 16 | b << 8 | a);
#else
  return static_cast<std::uint32_t>(r | g << 8 | b << 16 | a << 24);
#endif
}

inline unsigned Be16(const std::uint8_t *s) { return static_cast<unsigned>(s[0] << 8 | s[1]); }

inline std::uint32_t Rgb565(unsigned v) { return Texel(X5(v >> 11), X6((v >> 5) & 63), X5(v & 31), 255); }

inline std::uint32_t Rgb5a3(unsigned v) {
  if (v & 0x8000)
    return Texel(X5((v >> 10) & 31), X5((v >> 5) & 31), X5(v & 31), 255);
  return Texel(X4((v >> 8) & 15), X4((v >> 4) & 15), X4(v & 15), X3((v >> 12) & 7));
}

// IA8: the high byte is alpha, the low byte intensity.
inline std::uint32_t Ia8(unsigned v) { return Texel(v & 255, v & 255, v & 255, v >> 8); }

// Palette entry `index`; entries the TLUT does not have read as 0.
inline std::uint32_t Entry(unsigned index, const std::uint8_t *tlut, unsigned entries, unsigned format) {
  const unsigned v = tlut && index < entries ? Be16(tlut + index * 2) : 0;
  switch (format) {
  case kTlutRGB565:
    return Rgb565(v);
  case kTlutRGB5A3:
    return Rgb5a3(v);
  default:
    return Ia8(v);
  }
}

// 5/8 + 3/8 blend of the CMPR palette (as the hardware rounds it).
inline unsigned Blend(unsigned a, unsigned b) { return (a * 5 + b * 3) >> 3; }

// One 4x4 DXT1 block into `out` (`stride` texels a row).
void CmprBlock(const std::uint8_t *s, std::uint32_t *out, unsigned stride) {
  const unsigned c0 = Be16(s), c1 = Be16(s + 2);
  unsigned r[4], g[4], b[4];
  r[0] = X5(c0 >> 11);
  g[0] = X6((c0 >> 5) & 63);
  b[0] = X5(c0 & 31);
  r[1] = X5(c1 >> 11);
  g[1] = X6((c1 >> 5) & 63);
  b[1] = X5(c1 & 31);
  if (c0 > c1) {
    r[2] = Blend(r[0], r[1]);
    g[2] = Blend(g[0], g[1]);
    b[2] = Blend(b[0], b[1]);
    r[3] = Blend(r[1], r[0]);
    g[3] = Blend(g[1], g[0]);
    b[3] = Blend(b[1], b[0]);
  } else {
    r[2] = r[3] = (r[0] + r[1]) / 2;
    g[2] = g[3] = (g[0] + g[1]) / 2;
    b[2] = b[3] = (b[0] + b[1]) / 2;
  }
  const std::uint32_t colors[4] = {Texel(r[0], g[0], b[0], 255), Texel(r[1], g[1], b[1], 255),
                                   Texel(r[2], g[2], b[2], 255), Texel(r[3], g[3], b[3], c0 > c1 ? 255 : 0)};
  for (unsigned y = 0; y < 4; y++, out += stride) {
    const unsigned bits = s[4 + y];
    out[0] = colors[bits >> 6];
    out[1] = colors[(bits >> 4) & 3];
    out[2] = colors[(bits >> 2) & 3];
    out[3] = colors[bits & 3];
  }
}

} // namespace

bool GxIsPaletted(unsigned format) { return format == kTexC4 || format == kTexC8 || format == kTexC14X2; }

unsigned GxPaletteEntries(unsigned format) {
  return format == kTexC4 ? 16 : format == kTexC8 ? 256 : 16384;
}

std::size_t GxTextureLevelBytes(unsigned format, unsigned width, unsigned height) {
  Tile t = TileOf(format);
  return static_cast<std::size_t>((width + t.w - 1) / t.w) * ((height + t.h - 1) / t.h) * t.bytes;
}

bool GxDecodeTexture(const std::uint8_t *data, std::size_t bytes, unsigned format, unsigned width,
                     unsigned height, const std::uint8_t *tlut, unsigned tlutEntries,
                     unsigned tlutFormat, std::vector<std::uint8_t> &rgba) {
  const Tile t = TileOf(format);
  const unsigned tilesX = (width + t.w - 1) / t.w, tilesY = (height + t.h - 1) / t.h;
  const bool known = format <= kTexRGBA8 || format == kTexC4 || format == kTexC8 || format == kTexC14X2 ||
                     format == kTexCMPR;
  if (!known || !data || bytes < static_cast<std::size_t>(tilesX) * tilesY * t.bytes) {
    rgba.assign(static_cast<std::size_t>(width) * height * 4, 0);
    return false;
  }
  rgba.resize(static_cast<std::size_t>(width) * height * 4); // every texel is written below
  // C4 and C8: their colours once (C14X2's 16384 would mostly go unused: looked up at each texel)
  std::uint32_t palette[256];
  if (format == kTexC4 || format == kTexC8) {
    const unsigned n = GxPaletteEntries(format);
    for (unsigned i = 0; i < n; i++)
      palette[i] = Entry(i, tlut, tlutEntries, tlutFormat);
  }
  std::uint8_t *const out = rgba.data();
  std::uint32_t tile[64]; // the largest tile: 8x8
  const std::uint8_t *s = data;
  const unsigned n = t.w * t.h;
  for (unsigned ty = 0; ty < tilesY; ty++) {
    for (unsigned tx = 0; tx < tilesX; tx++, s += t.bytes) {
      // the tile into w*h texels, then its visible rows out
      std::uint32_t *o = tile;
      switch (format) {
      case kTexI4:
        for (unsigned i = 0; i < n; i += 2) {
          const unsigned hi = X4(s[i / 2] >> 4), lo = X4(s[i / 2] & 15);
          o[i] = Texel(hi, hi, hi, hi);
          o[i + 1] = Texel(lo, lo, lo, lo);
        }
        break;
      case kTexI8:
        for (unsigned i = 0; i < n; i++)
          o[i] = Texel(s[i], s[i], s[i], s[i]);
        break;
      case kTexIA4:
        for (unsigned i = 0; i < n; i++) {
          const unsigned iv = X4(s[i] & 15), a = X4(s[i] >> 4);
          o[i] = Texel(iv, iv, iv, a);
        }
        break;
      case kTexIA8:
        for (unsigned i = 0; i < n; i++)
          o[i] = Ia8(Be16(s + i * 2));
        break;
      case kTexRGB565:
        for (unsigned i = 0; i < n; i++)
          o[i] = Rgb565(Be16(s + i * 2));
        break;
      case kTexRGB5A3:
        for (unsigned i = 0; i < n; i++)
          o[i] = Rgb5a3(Be16(s + i * 2));
        break;
      case kTexRGBA8: // 32 bytes of A R pairs, then 32 bytes of G B pairs
        for (unsigned i = 0; i < n; i++)
          o[i] = Texel(s[i * 2 + 1], s[32 + i * 2], s[32 + i * 2 + 1], s[i * 2]);
        break;
      case kTexC4:
        for (unsigned i = 0; i < n; i += 2) {
          o[i] = palette[s[i / 2] >> 4];
          o[i + 1] = palette[s[i / 2] & 15];
        }
        break;
      case kTexC8:
        for (unsigned i = 0; i < n; i++)
          o[i] = palette[s[i]];
        break;
      case kTexC14X2:
        for (unsigned i = 0; i < n; i++)
          o[i] = Entry(Be16(s + i * 2) & 0x3FFF, tlut, tlutEntries, tlutFormat);
        break;
      case kTexCMPR: // four 4x4 DXT1 blocks: top left, top right, bottom left, bottom right
        for (unsigned b = 0; b < 4; b++)
          CmprBlock(s + b * 8, o + (b >> 1) * 4 * t.w + (b & 1) * 4, t.w);
        break;
      }
      const unsigned x0 = tx * t.w, y0 = ty * t.h;
      const unsigned cw = width - x0 < t.w ? width - x0 : t.w, ch = height - y0 < t.h ? height - y0 : t.h;
      for (unsigned y = 0; y < ch; y++)
        std::memcpy(out + (static_cast<std::size_t>(y0 + y) * width + x0) * 4, o + y * t.w, cw * 4);
    }
  }
  return true;
}

} // namespace re4gx
