// "Compressed textures" (test version 1.3.9-OUYA-tex1, the project owner, 27.12.2026, after the study
// reports/spieldaten-konvertierung-2026-12-27.md): the GameCube's CMPR textures handed to the GPU as DXT1 (S3TC, which
// the OUYA's Tegra 3 reads as it is) instead of unpacked to RGBA8 (GxOptions::dxt). CMPR is DXT1 in another order:
// 8x8 tiles of four 4x4 blocks (top left, top right, bottom left, bottom right), the two colours big-endian, the 2-bit
// indices with the first texel in the high bits. Repacked here into rows of blocks, little-endian colours, the first
// texel in the low bits: a texel's colours are the same, only the GPU mixes the two in between by 2/3 and 1/3 where
// the GameCube mixes 5/8 and 3/8 (on the PC, r100, r101 and r10a: 1 of 255 steps on average, at most 11). A block in
// the three-colour mode whose fourth index is used (a see-through texel) would read black there under DXT1, the average
// colour on the GameCube (bilinear filtering would darken the edges): such textures stay unpacked (CmprSeeThrough).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace re4gx2 {
namespace dxt {

// Bytes of one level as DXT1 (8 per 4x4 block, partial blocks whole)
inline std::size_t Dxt1Bytes(unsigned w, unsigned h) {
  return static_cast<std::size_t>((w + 3) / 4) * ((h + 3) / 4) * 8;
}

// Bytes of one level as CMPR (whole 8x8 tiles of 32 bytes; re4gx::GxTextureLevelBytes agrees)
inline std::size_t CmprBytes(unsigned w, unsigned h) {
  return static_cast<std::size_t>((w + 7) / 8) * ((h + 7) / 8) * 32;
}

// A level (`w` x `h`, CMPR at `src`, CmprBytes of it) has a block in the three-colour mode that uses its fourth,
// see-through index. Blocks outside the level (a tile's part beyond its edge) do not count.
inline bool CmprSeeThrough(const std::uint8_t *src, unsigned w, unsigned h) {
  const unsigned tilesX = (w + 7) / 8, tilesY = (h + 7) / 8;
  for (unsigned ty = 0; ty < tilesY; ty++)
    for (unsigned tx = 0; tx < tilesX; tx++)
      for (unsigned sub = 0; sub < 4; sub++, src += 8) {
        const unsigned bx = tx * 2 + (sub & 1), by = ty * 2 + (sub >> 1);
        if (bx * 4 >= w || by * 4 >= h)
          continue;
        const unsigned c0 = static_cast<unsigned>(src[0]) << 8 | src[1], c1 = static_cast<unsigned>(src[2]) << 8 | src[3];
        if (c0 > c1)
          continue;
        // rows of the block inside the level, texels of a row inside it (index 3: both bits set)
        const unsigned rows = std::min(4u, h - by * 4), cols = std::min(4u, w - bx * 4);
        for (unsigned y = 0; y < rows; y++) {
          const unsigned bits = src[4 + y];
          for (unsigned x = 0; x < cols; x++)
            if (((bits >> (6 - 2 * x)) & 3) == 3)
              return true;
        }
      }
  return false;
}

// One level of CMPR (`w` x `h` at `src`) as DXT1 blocks in rows at `dst` (Dxt1Bytes of it)
inline void CmprToDxt1(const std::uint8_t *src, unsigned w, unsigned h, std::uint8_t *dst) {
  const unsigned blocksX = (w + 3) / 4, tilesX = (w + 7) / 8, tilesY = (h + 7) / 8;
  for (unsigned ty = 0; ty < tilesY; ty++)
    for (unsigned tx = 0; tx < tilesX; tx++)
      for (unsigned sub = 0; sub < 4; sub++, src += 8) {
        const unsigned bx = tx * 2 + (sub & 1), by = ty * 2 + (sub >> 1);
        if (bx * 4 >= w || by * 4 >= h)
          continue;
        std::uint8_t *d = dst + (static_cast<std::size_t>(by) * blocksX + bx) * 8;
        d[0] = src[1];
        d[1] = src[0];
        d[2] = src[3];
        d[3] = src[2];
        for (int i = 0; i < 4; i++) {
          const unsigned b = src[4 + i];
          d[4 + i] = static_cast<std::uint8_t>((b >> 6) | ((b >> 2) & 0x0C) | ((b << 2) & 0x30) | ((b << 6) & 0xC0));
        }
      }
}

// RGBA8 texels (`w` x `h`, opaque) as DXT1 at `dst` (Dxt1Bytes): the levels made where a GX chain stops early
// (GLES 2 needs every level down to 1x1, the Tegra 3 has no APPLE_texture_max_level). Each block from its colours'
// box: the brightest and darkest corner as the two colours, each texel the nearest of the four. Plain, for the small
// far levels only.
inline void EncodeDxt1(const std::uint8_t *rgba, unsigned w, unsigned h, std::uint8_t *dst) {
  const unsigned blocksX = (w + 3) / 4, blocksY = (h + 3) / 4;
  for (unsigned by = 0; by < blocksY; by++)
    for (unsigned bx = 0; bx < blocksX; bx++) {
      int texel[16][3];
      int lo[3] = {255, 255, 255}, hi[3] = {0, 0, 0};
      for (unsigned i = 0; i < 16; i++) {
        const unsigned x = std::min(w - 1, bx * 4 + i % 4), y = std::min(h - 1, by * 4 + i / 4);
        const std::uint8_t *p = rgba + (static_cast<std::size_t>(y) * w + x) * 4;
        for (int c = 0; c < 3; c++) {
          texel[i][c] = p[c];
          lo[c] = std::min(lo[c], texel[i][c]);
          hi[c] = std::max(hi[c], texel[i][c]);
        }
      }
      auto pack = [](const int *c) {
        return static_cast<unsigned>((c[0] * 31 + 127) / 255 << 11 | (c[1] * 63 + 127) / 255 << 5 |
                                     (c[2] * 31 + 127) / 255);
      };
      const unsigned c0 = pack(hi), c1 = pack(lo);  // c0 >= c1: every channel of hi is at least lo's
      auto unpack = [](unsigned c, int *out) {
        out[0] = static_cast<int>((c >> 11 & 31) * 255 / 31);
        out[1] = static_cast<int>((c >> 5 & 63) * 255 / 63);
        out[2] = static_cast<int>((c & 31) * 255 / 31);
      };
      int pal[4][3];
      unpack(c0, pal[0]);
      unpack(c1, pal[1]);
      for (int c = 0; c < 3; c++) {
        pal[2][c] = (2 * pal[0][c] + pal[1][c]) / 3;
        pal[3][c] = (pal[0][c] + 2 * pal[1][c]) / 3;
      }
      std::uint8_t *d = dst + (static_cast<std::size_t>(by) * blocksX + bx) * 8;
      d[0] = static_cast<std::uint8_t>(c0 & 0xFF);
      d[1] = static_cast<std::uint8_t>(c0 >> 8);
      d[2] = static_cast<std::uint8_t>(c1 & 0xFF);
      d[3] = static_cast<std::uint8_t>(c1 >> 8);
      for (unsigned row = 0; row < 4; row++) {
        unsigned bits = 0;
        for (unsigned col = 0; col < 4; col++) {
          const int *t = texel[row * 4 + col];
          unsigned best = 0;
          int bestDistance = 1 << 30;
          // c0 == c1 (one colour): the three-colour mode, only index 0 (index 3 would be see-through)
          for (unsigned k = 0; k < (c0 > c1 ? 4u : 1u); k++) {
            const int dr = t[0] - pal[k][0], dg = t[1] - pal[k][1], db = t[2] - pal[k][2];
            const int distance = dr * dr + dg * dg + db * db;
            if (distance < bestDistance) {
              bestDistance = distance;
              best = k;
            }
          }
          bits |= best << (2 * col);
        }
        d[4 + row] = static_cast<std::uint8_t>(bits);
      }
    }
}

}  // namespace dxt
}  // namespace re4gx2
