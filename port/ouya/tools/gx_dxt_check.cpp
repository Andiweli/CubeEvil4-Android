// "Compressed textures" (test version 1.3.9-OUYA-tex1, gx_gl2_dxt.h) on the PC, without a GPU:
//   1. CMPR repacked to DXT1 and read back with the GameCube's rule (5/8 and 3/8, see-through texels the average) gives
//      every texel the app's decoder gives (gx_texture.cpp), for many sizes, also levels smaller than a tile and sizes
//      that end inside a tile: the tiles, the byte order and the index order are right;
//   2. CmprSeeThrough finds a used fourth index of a three-colour block, and only inside the level;
//   3. EncodeDxt1 (the levels made below a GX chain): close to its texels, one colour exactly as RGB565 keeps it;
//   4. the time of repacking against unpacking.
//
//   gx_dxt_check [ROUNDS]
#include "gx_gl2_dxt.h"
#include "gx_texture.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace re4gx2;

namespace {

int gFailures = 0;

void Check(bool ok, const char *what, unsigned a = 0, unsigned b = 0) {
  if (!ok) {
    gFailures++;
    if (gFailures < 20)
      std::printf("FAILED: %s (%u, %u)\n", what, a, b);
  }
}

unsigned gSeed = 12345;
unsigned Next() {
  gSeed = gSeed * 1103515245u + 12345u;
  return gSeed >> 8;
}

void Colour(unsigned c, unsigned out[3]) {
  out[0] = (c >> 11 & 31) << 3 | (c >> 13 & 7);
  out[1] = (c >> 5 & 63) << 2 | (c >> 9 & 3);
  out[2] = (c & 31) << 3 | (c >> 2 & 7);
}

// DXT1 blocks in rows, read with the GameCube's rule (what gx_texture.cpp does for CMPR), into RGBA8
void ReadDxt1AsGameCube(const std::uint8_t *blocks, unsigned w, unsigned h, std::vector<std::uint8_t> &rgba) {
  rgba.assign(static_cast<std::size_t>(w) * h * 4, 0);
  const unsigned blocksX = (w + 3) / 4;
  for (unsigned y = 0; y < h; y++)
    for (unsigned x = 0; x < w; x++) {
      const std::uint8_t *b = blocks + (static_cast<std::size_t>(y / 4) * blocksX + x / 4) * 8;
      const unsigned c0 = b[0] | b[1] << 8, c1 = b[2] | b[3] << 8;
      const unsigned index = (b[4 + y % 4] >> (2 * (x % 4))) & 3;
      unsigned p0[3], p1[3], out[3];
      Colour(c0, p0);
      Colour(c1, p1);
      unsigned alpha = 255;
      for (int c = 0; c < 3; c++) {
        if (index == 0)
          out[c] = p0[c];
        else if (index == 1)
          out[c] = p1[c];
        else if (c0 > c1)
          out[c] = index == 2 ? (p0[c] * 5 + p1[c] * 3) >> 3 : (p1[c] * 5 + p0[c] * 3) >> 3;
        else
          out[c] = (p0[c] + p1[c]) / 2;
      }
      if (c0 <= c1 && index == 3)
        alpha = 0;
      std::uint8_t *t = &rgba[(static_cast<std::size_t>(y) * w + x) * 4];
      t[0] = static_cast<std::uint8_t>(out[0]);
      t[1] = static_cast<std::uint8_t>(out[1]);
      t[2] = static_cast<std::uint8_t>(out[2]);
      t[3] = static_cast<std::uint8_t>(alpha);
    }
}

// DXT1 blocks read as a GPU does (2/3 and 1/3), opaque blocks only
void ReadDxt1AsGpu(const std::uint8_t *blocks, unsigned w, unsigned h, std::vector<std::uint8_t> &rgb) {
  rgb.assign(static_cast<std::size_t>(w) * h * 3, 0);
  const unsigned blocksX = (w + 3) / 4;
  for (unsigned y = 0; y < h; y++)
    for (unsigned x = 0; x < w; x++) {
      const std::uint8_t *b = blocks + (static_cast<std::size_t>(y / 4) * blocksX + x / 4) * 8;
      const unsigned c0 = b[0] | b[1] << 8, c1 = b[2] | b[3] << 8;
      const unsigned index = (b[4 + y % 4] >> (2 * (x % 4))) & 3;
      unsigned p0[3], p1[3];
      Colour(c0, p0);
      Colour(c1, p1);
      for (int c = 0; c < 3; c++) {
        unsigned v = index == 0 ? p0[c] : index == 1 ? p1[c]
                     : c0 > c1 ? (index == 2 ? (2 * p0[c] + p1[c]) / 3 : (p0[c] + 2 * p1[c]) / 3)
                               : (index == 2 ? (p0[c] + p1[c]) / 2 : 0);
        rgb[(static_cast<std::size_t>(y) * w + x) * 3 + c] = static_cast<std::uint8_t>(v);
      }
    }
}

void RepackSameTexels() {
  const unsigned sizes[][2] = {{1, 1},   {2, 2},   {4, 4},    {8, 8},   {4, 8},    {8, 4},   {12, 8},  {16, 16},
                               {20, 12}, {24, 40}, {64, 32},  {128, 128}, {256, 64}, {36, 28}, {2, 1},   {1, 4}};
  unsigned cases = 0;
  for (const auto &s : sizes)
    for (int round = 0; round < 40; round++) {
      const unsigned w = s[0], h = s[1];
      std::vector<std::uint8_t> cmpr(dxt::CmprBytes(w, h));
      for (auto &b : cmpr)
        b = static_cast<std::uint8_t>(Next());
      // every third round: colours ordered for the four-colour mode in every block, one in two the three-colour one
      if (round % 3 != 0)
        for (std::size_t at = 0; at + 8 <= cmpr.size(); at += 8) {
          unsigned c0 = cmpr[at] << 8 | cmpr[at + 1], c1 = cmpr[at + 2] << 8 | cmpr[at + 3];
          if ((round % 3 == 1) != (c0 > c1)) {
            std::swap(cmpr[at], cmpr[at + 2]);
            std::swap(cmpr[at + 1], cmpr[at + 3]);
          }
        }
      std::vector<std::uint8_t> blocks(dxt::Dxt1Bytes(w, h), 0xEE), viaDxt, gamecube;
      dxt::CmprToDxt1(cmpr.data(), w, h, blocks.data());
      ReadDxt1AsGameCube(blocks.data(), w, h, viaDxt);
      Check(re4gx::GxDecodeTexture(cmpr.data(), cmpr.size(), re4gx::kTexCMPR, w, h, nullptr, 0, 0, gamecube),
            "the app decodes it", w, h);
      Check(viaDxt == gamecube, "the same texels through DXT1", w, h);
      cases++;
    }
  std::printf("1. CMPR -> DXT1 read back with the GameCube's rule: %u textures, the texels as the app's decoder\n", cases);
}

void SeeThrough() {
  // one tile (8x8), block 0 in the three-colour mode (c0 <= c1)
  std::uint8_t tile[32] = {};
  for (int sub = 0; sub < 4; sub++) {
    tile[sub * 8 + 0] = 0x80;  // c0 0x8000 > c1 0x0000: four colours, index 3 opaque
    tile[sub * 8 + 4] = 0xFF;  // first row all index 3
  }
  Check(!dxt::CmprSeeThrough(tile, 8, 8), "four colours: no see-through texel");
  tile[0] = 0x00;
  tile[2] = 0x80;  // block 0: c0 0x0000 <= c1 0x8000
  tile[4] = 0x00;
  Check(!dxt::CmprSeeThrough(tile, 8, 8), "three colours, index 3 unused");
  tile[5] = 0x03;  // row 1, texel 3: index 3
  Check(dxt::CmprSeeThrough(tile, 8, 8), "three colours, index 3 at texel (3, 1)");
  Check(!dxt::CmprSeeThrough(tile, 2, 2), "the same texel outside a 2x2 level");
  Check(dxt::CmprSeeThrough(tile, 4, 2), "inside a 4x2 level");
  tile[5] = 0xC0;  // row 1, texel 0
  Check(dxt::CmprSeeThrough(tile, 1, 2), "texel (0, 1) inside a 1x2 level");
  Check(!dxt::CmprSeeThrough(tile, 1, 1), "outside a 1x1 level");
  // block 3 (bottom right) only counts where the level reaches it
  std::memset(tile, 0, sizeof(tile));
  for (int sub = 0; sub < 4; sub++)
    tile[sub * 8 + 0] = 0x80;
  tile[24] = 0x00;
  tile[26] = 0x80;  // block 3: three colours
  tile[28] = 0xC0;  // its row 0, texel 0: index 3
  Check(dxt::CmprSeeThrough(tile, 8, 8), "block 3 inside an 8x8 level");
  Check(!dxt::CmprSeeThrough(tile, 4, 8), "block 3 outside a 4x8 level");
  std::printf("2. see-through texels found where they are: %s\n", gFailures ? "no" : "yes");
}

void Encode() {
  unsigned maxError = 0, flatError = 0;
  for (int round = 0; round < 200; round++) {
    const unsigned w = 1u << (round % 6), h = 1u << ((round / 6) % 6);
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(w) * h * 4);
    const int r0 = static_cast<int>(Next() & 255), g0 = static_cast<int>(Next() & 255), b0 = static_cast<int>(Next() & 255);
    const bool flat = round % 4 == 0;
    for (unsigned y = 0; y < h; y++)
      for (unsigned x = 0; x < w; x++) {
        std::uint8_t *t = &rgba[(static_cast<std::size_t>(y) * w + x) * 4];
        // a smooth gradient (as a texture's far levels are), or one colour
        t[0] = static_cast<std::uint8_t>(flat ? r0 : (r0 + static_cast<int>(x * 3)) & 255);
        t[1] = static_cast<std::uint8_t>(flat ? g0 : std::min(255, g0 / 2 + static_cast<int>(y * 2)));
        t[2] = static_cast<std::uint8_t>(flat ? b0 : b0 / 2 + static_cast<int>((x + y) & 7));
        t[3] = 255;
      }
    std::vector<std::uint8_t> blocks(dxt::Dxt1Bytes(w, h)), rgb;
    dxt::EncodeDxt1(rgba.data(), w, h, blocks.data());
    for (std::size_t at = 0; at < blocks.size(); at += 8) {
      const unsigned c0 = blocks[at] | blocks[at + 1] << 8, c1 = blocks[at + 2] | blocks[at + 3] << 8;
      Check(c0 >= c1, "c0 >= c1", c0, c1);
      if (c0 == c1)
        for (int row = 0; row < 4; row++)
          Check(blocks[at + 4 + row] == 0, "one colour: index 0 only (no see-through index)");
    }
    ReadDxt1AsGpu(blocks.data(), w, h, rgb);
    for (unsigned i = 0; i < w * h; i++)
      for (int c = 0; c < 3; c++) {
        const unsigned d = static_cast<unsigned>(std::abs(rgb[i * 3 + c] - rgba[i * 4 + c]));
        maxError = std::max(maxError, d);
        if (flat)
          flatError = std::max(flatError, d);
      }
  }
  Check(flatError <= 4, "one colour: as RGB565 keeps it", flatError);
  Check(maxError <= 24, "a smooth gradient: close", maxError);
  std::printf("3. levels made below a chain, encoded: largest difference %u of 255 (one colour %u)\n", maxError,
              flatError);
}

void Timing(int rounds) {
  // the sizes of the game's CMPR textures in r100/r101 (most 128 and 256, some 512)
  const unsigned sizes[][2] = {{64, 64}, {128, 128}, {128, 128}, {256, 256}, {256, 128}, {512, 256}};
  std::vector<std::vector<std::uint8_t>> textures;
  for (const auto &s : sizes) {
    std::vector<std::uint8_t> cmpr(dxt::CmprBytes(s[0], s[1]));
    for (auto &b : cmpr)
      b = static_cast<std::uint8_t>(Next());
    textures.push_back(cmpr);
  }
  double unpack = 1e30, repack = 1e30;
  std::size_t rgbaBytes = 0, dxtBytes = 0;
  for (const auto &s : sizes) {
    rgbaBytes += static_cast<std::size_t>(s[0]) * s[1] * 4;
    dxtBytes += dxt::Dxt1Bytes(s[0], s[1]);
  }
  std::vector<std::uint8_t> rgba, blocks;
  unsigned seeThrough = 0;
  for (int r = 0; r < rounds; r++) {
    auto t0 = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < textures.size(); i++)
      re4gx::GxDecodeTexture(textures[i].data(), textures[i].size(), re4gx::kTexCMPR, sizes[i][0], sizes[i][1], nullptr,
                             0, 0, rgba);
    auto t1 = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < textures.size(); i++) {
      blocks.resize(dxt::Dxt1Bytes(sizes[i][0], sizes[i][1]));
      seeThrough += dxt::CmprSeeThrough(textures[i].data(), sizes[i][0], sizes[i][1]) ? 1 : 0;  // timed with it
      dxt::CmprToDxt1(textures[i].data(), sizes[i][0], sizes[i][1], blocks.data());
    }
    auto t2 = std::chrono::steady_clock::now();
    unpack = std::min(unpack, std::chrono::duration<double, std::milli>(t1 - t0).count());
    repack = std::min(repack, std::chrono::duration<double, std::milli>(t2 - t1).count());
  }
  std::printf("4. six CMPR textures (64..512): unpacked to RGBA8 %.3f ms, checked and repacked to DXT1 %.3f ms (%.1fx), "
              "the GPU gets %zu instead of %zu KB (%u of the random ones see-through)\n",
              unpack, repack, unpack / repack, dxtBytes / 1024, rgbaBytes / 1024, seeThrough / rounds);
}

}  // namespace

int main(int argc, char **argv) {
  const int rounds = argc > 1 ? std::max(1, std::atoi(argv[1])) : 30;
  RepackSameTexels();
  SeeThrough();
  Encode();
  Timing(rounds);
  if (gFailures) {
    std::printf("%d failures\n", gFailures);
    return 1;
  }
  std::printf("all right\n");
  return 0;
}
