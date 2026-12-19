// The GX texture decoder (port/android-decomp/app/src/main/cpp/gx_texture.cpp, faster since
// 1.3.7-OUYA: one word per texel, the palettes of C4 and C8 converted once) against the decoder of
// 1.3.6-OUYA, kept here as it was: every format (and unknown ones), many sizes (also ones that end
// inside a tile), every TLUT format, palettes with fewer entries than the format indexes, no TLUT,
// short data and no data. The texels must be the same byte for byte, the answer the same, also
// when the output vector held other texels before (the new decoder no longer clears it first).
// Then the time of both for textures as the game has them.
//
//   gx_texture_check [ROUNDS]        (the PC; also built for the OUYA, ROUNDS of the timing)
#include "gx_texture.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

namespace old136 {
using namespace re4gx;

// --- the decoder of 1.3.6-OUYA, unchanged ---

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

inline std::uint8_t X3(unsigned v) { return static_cast<std::uint8_t>((v << 5) | (v << 2) | (v >> 1)); }
inline std::uint8_t X4(unsigned v) { return static_cast<std::uint8_t>((v << 4) | v); }
inline std::uint8_t X5(unsigned v) { return static_cast<std::uint8_t>((v << 3) | (v >> 2)); }
inline std::uint8_t X6(unsigned v) { return static_cast<std::uint8_t>((v << 2) | (v >> 4)); }

inline void Put(std::uint8_t *p, unsigned r, unsigned g, unsigned b, unsigned a) {
  p[0] = static_cast<std::uint8_t>(r);
  p[1] = static_cast<std::uint8_t>(g);
  p[2] = static_cast<std::uint8_t>(b);
  p[3] = static_cast<std::uint8_t>(a);
}

void Rgb565(std::uint8_t *p, unsigned v) { Put(p, X5(v >> 11), X6((v >> 5) & 63), X5(v & 31), 255); }

void Rgb5a3(std::uint8_t *p, unsigned v) {
  if (v & 0x8000)
    Put(p, X5((v >> 10) & 31), X5((v >> 5) & 31), X5(v & 31), 255);
  else
    Put(p, X4((v >> 8) & 15), X4((v >> 4) & 15), X4(v & 15), X3((v >> 12) & 7));
}

void Ia8(std::uint8_t *p, unsigned v) { Put(p, v & 255, v & 255, v & 255, v >> 8); }

void Palette(std::uint8_t *p, unsigned index, const std::uint8_t *tlut, unsigned entries, unsigned format) {
  unsigned v = 0;
  if (tlut && index < entries)
    v = static_cast<unsigned>(tlut[index * 2] << 8 | tlut[index * 2 + 1]);
  switch (format) {
  case kTlutRGB565:
    Rgb565(p, v);
    break;
  case kTlutRGB5A3:
    Rgb5a3(p, v);
    break;
  default:
    Ia8(p, v);
    break;
  }
}

inline unsigned Blend(unsigned a, unsigned b) { return (a * 5 + b * 3) >> 3; }

void CmprBlock(const std::uint8_t *s, std::uint8_t *out, unsigned stride) {
  unsigned c0 = static_cast<unsigned>(s[0] << 8 | s[1]);
  unsigned c1 = static_cast<unsigned>(s[2] << 8 | s[3]);
  std::uint8_t colors[4][4];
  Rgb565(colors[0], c0);
  Rgb565(colors[1], c1);
  for (int k = 0; k < 3; k++) {
    if (c0 > c1) {
      colors[2][k] = static_cast<std::uint8_t>(Blend(colors[0][k], colors[1][k]));
      colors[3][k] = static_cast<std::uint8_t>(Blend(colors[1][k], colors[0][k]));
    } else {
      colors[2][k] = static_cast<std::uint8_t>((colors[0][k] + colors[1][k]) / 2);
      colors[3][k] = colors[2][k];
    }
  }
  colors[2][3] = 255;
  colors[3][3] = c0 > c1 ? 255 : 0;
  for (unsigned y = 0; y < 4; y++) {
    unsigned bits = s[4 + y];
    for (unsigned x = 0; x < 4; x++) {
      unsigned i = (bits >> (6 - 2 * x)) & 3;
      std::uint8_t *p = out + y * stride + x * 4;
      for (int k = 0; k < 4; k++)
        p[k] = colors[i][k];
    }
  }
}

bool GxDecodeTexture(const std::uint8_t *data, std::size_t bytes, unsigned format, unsigned width,
                     unsigned height, const std::uint8_t *tlut, unsigned tlutEntries,
                     unsigned tlutFormat, std::vector<std::uint8_t> &rgba) {
  rgba.assign(static_cast<std::size_t>(width) * height * 4, 0);
  const Tile t = TileOf(format);
  const unsigned tilesX = (width + t.w - 1) / t.w, tilesY = (height + t.h - 1) / t.h;
  const bool known = format <= kTexRGBA8 || format == kTexC4 || format == kTexC8 || format == kTexC14X2 ||
                     format == kTexCMPR;
  if (!known || !data || bytes < static_cast<std::size_t>(tilesX) * tilesY * t.bytes)
    return false;
  const unsigned stride = width * 4;
  std::vector<std::uint8_t> tile(static_cast<std::size_t>(t.w) * t.h * 4);
  const std::uint8_t *s = data;
  for (unsigned ty = 0; ty < tilesY; ty++) {
    for (unsigned tx = 0; tx < tilesX; tx++, s += t.bytes) {
      std::uint8_t *o = tile.data();
      const unsigned n = t.w * t.h;
      switch (format) {
      case kTexI4:
        for (unsigned i = 0; i < n; i++) {
          unsigned v = (s[i / 2] >> ((i & 1) ? 0 : 4)) & 15;
          Put(o + i * 4, X4(v), X4(v), X4(v), X4(v));
        }
        break;
      case kTexI8:
        for (unsigned i = 0; i < n; i++)
          Put(o + i * 4, s[i], s[i], s[i], s[i]);
        break;
      case kTexIA4:
        for (unsigned i = 0; i < n; i++) {
          unsigned iv = X4(s[i] & 15), a = X4(s[i] >> 4);
          Put(o + i * 4, iv, iv, iv, a);
        }
        break;
      case kTexIA8:
        for (unsigned i = 0; i < n; i++)
          Ia8(o + i * 4, static_cast<unsigned>(s[i * 2] << 8 | s[i * 2 + 1]));
        break;
      case kTexRGB565:
        for (unsigned i = 0; i < n; i++)
          Rgb565(o + i * 4, static_cast<unsigned>(s[i * 2] << 8 | s[i * 2 + 1]));
        break;
      case kTexRGB5A3:
        for (unsigned i = 0; i < n; i++)
          Rgb5a3(o + i * 4, static_cast<unsigned>(s[i * 2] << 8 | s[i * 2 + 1]));
        break;
      case kTexRGBA8:
        for (unsigned i = 0; i < n; i++)
          Put(o + i * 4, s[i * 2 + 1], s[32 + i * 2], s[32 + i * 2 + 1], s[i * 2]);
        break;
      case kTexC4:
        for (unsigned i = 0; i < n; i++)
          Palette(o + i * 4, (s[i / 2] >> ((i & 1) ? 0 : 4)) & 15, tlut, tlutEntries, tlutFormat);
        break;
      case kTexC8:
        for (unsigned i = 0; i < n; i++)
          Palette(o + i * 4, s[i], tlut, tlutEntries, tlutFormat);
        break;
      case kTexC14X2:
        for (unsigned i = 0; i < n; i++)
          Palette(o + i * 4, static_cast<unsigned>(s[i * 2] << 8 | s[i * 2 + 1]) & 0x3FFF, tlut, tlutEntries,
                  tlutFormat);
        break;
      case kTexCMPR:
        for (unsigned b = 0; b < 4; b++)
          CmprBlock(s + b * 8, o + ((b >> 1) * 4 * t.w + (b & 1) * 4) * 4, t.w * 4);
        break;
      }
      for (unsigned y = 0; y < t.h; y++) {
        unsigned py = ty * t.h + y;
        if (py >= height)
          break;
        for (unsigned x = 0; x < t.w; x++) {
          unsigned px = tx * t.w + x;
          if (px >= width)
            break;
          std::uint8_t *d = rgba.data() + static_cast<std::size_t>(py) * stride + px * 4;
          const std::uint8_t *q = o + (y * t.w + x) * 4;
          d[0] = q[0];
          d[1] = q[1];
          d[2] = q[2];
          d[3] = q[3];
        }
      }
    }
  }
  return true;
}

} // namespace old136

namespace {

const unsigned kFormats[] = {re4gx::kTexI4,     re4gx::kTexI8,   re4gx::kTexIA4,  re4gx::kTexIA8,
                             re4gx::kTexRGB565, re4gx::kTexRGB5A3, re4gx::kTexRGBA8, re4gx::kTexC4,
                             re4gx::kTexC8,     re4gx::kTexC14X2, re4gx::kTexCMPR, 7, 11, 15};
const char *Name(unsigned f) {
  static const char *names[] = {"I4", "I8", "IA4", "IA8", "RGB565", "RGB5A3", "RGBA8", "7",
                                "C4", "C8", "C14X2", "11", "12", "13", "CMPR", "15"};
  return f < 16 ? names[f] : "?";
}

unsigned gCases, gFailed;

void Compare(const std::vector<std::uint8_t> &data, std::size_t bytes, bool noData, unsigned format, unsigned w,
             unsigned h, const std::vector<std::uint8_t> *tlut, unsigned entries, unsigned tlutFormat, std::mt19937 &rng) {
  std::vector<std::uint8_t> want, got(rng() % 4096);
  for (auto &b : got)
    b = static_cast<std::uint8_t>(rng()); // other texels before (the new decoder writes over them)
  const std::uint8_t *d = noData ? nullptr : data.data();
  const std::uint8_t *t = tlut ? tlut->data() : nullptr;
  const bool okWant = old136::GxDecodeTexture(d, bytes, format, w, h, t, entries, tlutFormat, want);
  const bool okGot = re4gx::GxDecodeTexture(d, bytes, format, w, h, t, entries, tlutFormat, got);
  gCases++;
  if (okWant != okGot || want != got) {
    if (gFailed++ < 20)
      std::printf("DIFFERENT: %s %ux%u, %zu bytes%s, TLUT %s %u entries form %u: answer %d/%d, %zu/%zu bytes\n",
                  Name(format), w, h, bytes, noData ? " (no data)" : "", t ? "yes" : "no", entries, tlutFormat,
                  okWant, okGot, want.size(), got.size());
  }
}

double Seconds(std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b) {
  return std::chrono::duration<double>(b - a).count();
}

} // namespace

int main(int argc, char **argv) {
  const unsigned rounds = argc > 1 ? static_cast<unsigned>(std::strtoul(argv[1], nullptr, 10)) : 20;
  std::mt19937 rng(1370);
  const unsigned sizes[][2] = {{0, 0},  {0, 5},   {5, 0},   {1, 1},    {1, 7},   {2, 2},   {3, 5},
                               {4, 4},  {7, 3},   {8, 4},   {8, 8},    {9, 9},   {13, 7},  {16, 16},
                               {17, 3}, {31, 33}, {64, 32}, {100, 60}, {128, 128}, {256, 4}, {640, 8},
                               {3, 200}};
  const unsigned entryCounts[] = {0, 1, 7, 16, 100, 255, 256, 1000, 16384};
  std::vector<std::uint8_t> tlut(16384 * 2);
  for (auto &b : tlut)
    b = static_cast<std::uint8_t>(rng());
  for (unsigned format : kFormats) {
    for (const auto &size : sizes) {
      const unsigned w = size[0], h = size[1];
      const std::size_t need = re4gx::GxTextureLevelBytes(format, w, h);
      std::vector<std::uint8_t> data(need + 64);
      for (int pass = 0; pass < 3; pass++) {
        for (auto &b : data)
          b = static_cast<std::uint8_t>(rng());
        if (pass == 1) // CMPR: blocks with c0 <= c1 too (the other palette), equal colours
          for (std::size_t i = 0; i + 4 <= data.size(); i += 8)
            if (rng() & 1)
              data[i + 2] = data[i], data[i + 3] = data[i + 1];
        for (unsigned tlutFormat = 0; tlutFormat < 4; tlutFormat++) {
          if (!re4gx::GxIsPaletted(format) && tlutFormat > 0)
            break; // the TLUT only matters to the paletted formats
          for (unsigned entries : entryCounts) {
            Compare(data, need, false, format, w, h, &tlut, entries, tlutFormat, rng);
            if (!re4gx::GxIsPaletted(format))
              break;
          }
          Compare(data, need, false, format, w, h, nullptr, 256, tlutFormat, rng);
        }
        Compare(data, need + 64, false, format, w, h, &tlut, 256, 2, rng); // more data than the level
        if (need)
          Compare(data, need - 1, false, format, w, h, &tlut, 256, 2, rng); // one byte short
        Compare(data, need, true, format, w, h, &tlut, 256, 2, rng);        // no data
      }
    }
  }
  // every byte value at every place of an 8x8 tile of each format, no TLUT entry missing
  for (unsigned format : kFormats) {
    const std::size_t need = re4gx::GxTextureLevelBytes(format, 8, 8);
    std::vector<std::uint8_t> data(need);
    for (unsigned v = 0; v < 256; v++) {
      for (std::size_t i = 0; i < need; i++)
        data[i] = static_cast<std::uint8_t>(v + i * 37);
      for (unsigned tlutFormat = 0; tlutFormat < 3; tlutFormat++)
        Compare(data, need, false, format, 8, 8, &tlut, 16384, tlutFormat, rng);
    }
  }
  std::printf("gx texture decoder: %u cases, %u different from 1.3.6\n", gCases, gFailed);

  // the time of both: textures as the rooms have them (sizes, formats), each level once a round
  struct Sample {
    unsigned format, w, h;
  };
  const Sample samples[] = {{re4gx::kTexCMPR, 256, 256}, {re4gx::kTexCMPR, 128, 128}, {re4gx::kTexC8, 128, 128},
                            {re4gx::kTexC4, 128, 64},    {re4gx::kTexRGB5A3, 64, 64}, {re4gx::kTexI8, 128, 128},
                            {re4gx::kTexIA8, 64, 64},    {re4gx::kTexRGBA8, 64, 64}, {re4gx::kTexI4, 256, 128},
                            {re4gx::kTexRGB565, 128, 64}};
  double oldAll = 0, newAll = 0;
  std::vector<std::uint8_t> out;
  for (const Sample &sample : samples) {
    std::vector<std::uint8_t> data(re4gx::GxTextureLevelBytes(sample.format, sample.w, sample.h));
    for (auto &b : data)
      b = static_cast<std::uint8_t>(rng());
    double best[2] = {1e9, 1e9};
    for (int which = 0; which < 2; which++) {
      for (unsigned r = 0; r < rounds; r++) {
        const auto a = std::chrono::steady_clock::now();
        for (int k = 0; k < 4; k++) {
          if (which == 0)
            old136::GxDecodeTexture(data.data(), data.size(), sample.format, sample.w, sample.h, tlut.data(), 256, 2,
                                    out);
          else
            re4gx::GxDecodeTexture(data.data(), data.size(), sample.format, sample.w, sample.h, tlut.data(), 256, 2,
                                   out);
        }
        const double s = Seconds(a, std::chrono::steady_clock::now()) / 4;
        best[which] = s < best[which] ? s : best[which];
      }
    }
    oldAll += best[0];
    newAll += best[1];
    std::printf("  %-6s %3ux%-3u  1.3.6 %7.3f ms, now %7.3f ms (%.1fx)\n", Name(sample.format), sample.w, sample.h,
                best[0] * 1000, best[1] * 1000, best[0] / best[1]);
  }
  std::printf("gx texture decoder time (best of %u rounds): 1.3.6 %.2f ms, now %.2f ms for the %zu textures (%.1fx)\n",
              rounds, oldAll * 1000, newAll * 1000, sizeof(samples) / sizeof(samples[0]), oldAll / newAll);
  return gFailed ? 1 : 0;
}
