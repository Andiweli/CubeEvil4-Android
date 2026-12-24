// The GX renderer of the core mode (gx_gl.cpp, gx_gl_shader.cpp, gx_texture.cpp)
// on a headless GLES3 context: no disc data, runs in the cloud.
//
//   - the GX texture decoder against the app's checked TPL reader for every
//     format (I4 I8 IA4 IA8 RGB565 RGB5A3 RGBA8 C4 C8 C14X2 CMPR, sizes that
//     are not whole tiles)
//   - chunks as the core's decoder writes them (re4_gx_frame.h), with the
//     register encodings of the SDK: clear by display copy, vertex colours,
//     orientation (GameCube row 0 = EFB row 0), culling, a texture through
//     the TEV with nearest sampling, konstant colours, alpha test, blending,
//     depth test, a directional light, texture coordinates generated from the
//     position, an EFB copy used as a texture, a paletted texture, linear fog
//   - shader generation: random TEV setups (inputs, compare modes, scales,
//     swap tables, konst selections, indirect stages) all compile
//   - merged draw calls (RE4_GX_MERGE): draws that differ only in their
//     matrices and material colours in few calls, the picture unchanged
#include "gx_bench_steps.h"
#include "gx_auto_level.h"
#include "picture_cadence.h"
#include "potato_bits.h"
#include "gx_chunk_builder.h"
#include "gx_core.h"
#include "gx_gl.h"
#include "gx_gl_shader.h"
#include "gx_mips.h"
#include "gx_selfcheck.h"
#include "gx_texture.h"
#include "re4_gx_frame.h"
#include "c4tex.h"
#include "etc2.h"
#include "tex_pack.h"
#include "tex_pack_groups.h"
#include "tex_pack_words.h"
#include "word_sharpen.h"
#include "texture.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <dirent.h>
#include <unistd.h>

#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <set>
#include <string>
#include <array>
#include <iterator>
#include <thread>
#include <tuple>
#include <vector>

namespace {

int gFailures = 0;

void Check(bool ok, const char *what) {
  if (!ok) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    gFailures++;
  }
}

void Require(bool ok, const char *what) {
  if (!ok) {
    std::fprintf(stderr, "FATAL: %s\n", what);
    std::exit(1);
  }
}

EGLDisplay gDisplay = EGL_NO_DISPLAY;
EGLConfig gConfig{};
EGLint gConfigs = 0;

// A GLES3 context of its own (each thread that draws needs one).
EGLContext NewContext() {
  eglBindAPI(EGL_OPENGL_ES_API);
  const EGLint contextAttributes[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
  return eglCreateContext(gDisplay, gConfigs ? gConfig : nullptr, EGL_NO_CONTEXT, contextAttributes);
}

void Context() {
  auto getDisplay = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
  gDisplay = getDisplay ? getDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr)
                        : eglGetDisplay(EGL_DEFAULT_DISPLAY);
  EGLint major{}, minor{};
  Require(eglInitialize(gDisplay, &major, &minor), "EGL initialise");
  const EGLint attributes[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_NONE};
  eglChooseConfig(gDisplay, attributes, &gConfig, 1, &gConfigs);
  EGLContext context = NewContext();
  Require(context != EGL_NO_CONTEXT, "EGL context");
  Require(eglMakeCurrent(gDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, context), "EGL current");
}

// --- texture decoder against the TPL reader ---------------------------------------

void Be16(std::vector<std::uint8_t> &b, std::size_t at, unsigned v) {
  b[at] = static_cast<std::uint8_t>(v >> 8);
  b[at + 1] = static_cast<std::uint8_t>(v);
}
void Be32(std::vector<std::uint8_t> &b, std::size_t at, std::uint32_t v) {
  Be16(b, at, v >> 16);
  Be16(b, at + 2, v & 0xFFFF);
}

void TestDecoder() {
  std::mt19937 rng(7);
  const unsigned formats[] = {0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 14};
  for (unsigned format : formats) {
    const unsigned w = 13, h = 9;
    const std::size_t bytes = re4gx::GxTextureLevelBytes(format, w, h);
    const bool paletted = re4gx::GxIsPaletted(format);
    const unsigned entries = paletted ? (format == 10 ? 64 : re4gx::GxPaletteEntries(format)) : 0;
    // TPL: header (12), descriptor (8), texture header (36), palette header (12), palette, texels
    const std::size_t texHeader = 0x20, palHeader = 0x60, palData = 0x80;
    const std::size_t texData = (palData + entries * 2 + 31) / 32 * 32;
    std::vector<std::uint8_t> tpl(texData + bytes);
    Be32(tpl, 0, 0x0020AF30);
    Be32(tpl, 4, 1);
    Be32(tpl, 8, 12);
    Be32(tpl, 12, static_cast<std::uint32_t>(texHeader));
    Be32(tpl, 16, paletted ? static_cast<std::uint32_t>(palHeader) : 0);
    Be16(tpl, texHeader, h);
    Be16(tpl, texHeader + 2, w);
    Be32(tpl, texHeader + 4, format);
    Be32(tpl, texHeader + 8, static_cast<std::uint32_t>(texData));
    if (paletted) {
      Be16(tpl, palHeader, entries);
      Be32(tpl, palHeader + 4, 2); // RGB5A3
      Be32(tpl, palHeader + 8, static_cast<std::uint32_t>(palData));
      for (unsigned i = 0; i < entries; i++)
        Be16(tpl, palData + i * 2, rng() & 0xFFFF);
    }
    for (std::size_t i = 0; i < bytes; i++)
      tpl[texData + i] = static_cast<std::uint8_t>(rng());
    if (format == 10) // indices inside the 64-entry palette
      for (std::size_t i = 0; i < bytes; i += 2) {
        tpl[texData + i] &= 0xC0;
        tpl[texData + i + 1] &= 63;
      }
    re4::Texture ref = re4::DecodeTpl(tpl, 0, 0);
    std::vector<std::uint8_t> mine;
    const bool ok = re4gx::GxDecodeTexture(tpl.data() + texData, bytes, format, w, h,
                                           paletted ? tpl.data() + palData : nullptr, entries, 2, mine);
    char what[96];
    std::snprintf(what, sizeof(what), "decoder format %u equals the TPL reader", format);
    Check(ok && mine == ref.rgba, what);
  }
}

// --- chunks ------------------------------------------------------------------------

using namespace re4gx::chunk;

GLuint gReadFbo = 0;

// RGBA at EFB pixel (x, y) (GameCube coordinates, scale 1).
std::vector<std::uint8_t> EfbPixel(re4gx::GxRenderer &r, int x, int y) {
  glBindFramebuffer(GL_FRAMEBUFFER, gReadFbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, r.EfbColor(), 0);
  std::vector<std::uint8_t> p(4);
  glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p.data());
  return p;
}

std::vector<std::uint8_t> TexPixel(GLuint tex, int x, int y) {
  glBindFramebuffer(GL_FRAMEBUFFER, gReadFbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
  std::vector<std::uint8_t> p(4);
  glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p.data());
  return p;
}

bool Near(const std::vector<std::uint8_t> &p, int r, int g, int b, int tolerance = 2) {
  return std::abs(p[0] - r) <= tolerance && std::abs(p[1] - g) <= tolerance && std::abs(p[2] - b) <= tolerance;
}

void Print(const char *what, const std::vector<std::uint8_t> &p) {
  std::fprintf(stderr, "  %s: %d %d %d %d\n", what, p[0], p[1], p[2], p[3]);
}

const std::uint8_t kRed[4] = {255, 0, 0, 255};
const std::uint8_t kGreen[4] = {0, 255, 0, 255};
const std::uint8_t kBlue[4] = {0, 0, 255, 255};
const std::uint8_t kBlack[4] = {0, 0, 0, 255};
const std::uint8_t kWhite[4] = {255, 255, 255, 255};

// The console's pixel centre (7/12 of a pixel, Dolphin's correction; the rifle scope's horizontal line
// at 1x, 29.10.2026): a line 0.94 pixels thick on the edge between rows 223 and 224 (and columns 319
// and 320) covers row 223 (column 319) only, as the GameCube draws it; a quad whose left edge is at
// 10.55 covers column 10 (its sample at 10.583), one at 50.65 not column 50.
void TestPixelCentre(re4gx::GxRenderer &r) {
  Builder b;
  Baseline(b);
  b.flags |= RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  Quad(b, 100, 223.53f, 300, 224.47f, 0, kGreen);
  Quad(b, 319.53f, 300, 320.47f, 400, 0, kRed);
  Quad(b, 10.55f, 440, 40, 460, 0, kBlue);
  Quad(b, 50.65f, 440, 80, 460, 0, kWhite);
  DisplayCopy(b, false, kBlack);
  r.Run(b.Chunk());
  const auto row = EfbPixel(r, 200, 223), above = EfbPixel(r, 200, 222), below = EfbPixel(r, 200, 224);
  Check(Near(row, 0, 255, 0) && Near(above, 0, 0, 0) && Near(below, 0, 0, 0),
        "pixel centre: a horizontal line thinner than a pixel on a row edge drawn in one row (the scope)");
  if (!Near(row, 0, 255, 0))
    Print("row 223", row), Print("row 224", below);
  Check(Near(EfbPixel(r, 319, 350), 255, 0, 0) && Near(EfbPixel(r, 320, 350), 0, 0, 0),
        "pixel centre: a vertical line thinner than a pixel on a column edge drawn in one column");
  Check(Near(EfbPixel(r, 10, 450), 0, 0, 255), "pixel centre: an edge at 10.55 covers column 10 (sample at 10.583)");
  Check(Near(EfbPixel(r, 50, 450), 0, 0, 0) && Near(EfbPixel(r, 51, 450), 255, 255, 255),
        "pixel centre: an edge at 50.65 leaves column 50");
}

// "4:3 (exact)" (GxRenderer::SetWiden, 29.10.2026): a flat draw over the whole screen is drawn 15/14
// wider around the screen's centre (columns 200..300 of 640: 191.4..298.6); a flat draw into a part
// of the EFB (a viewport 200 wide, a picture for a texture) stays as sent, and so does everything at 1.
void TestWiden(re4gx::GxRenderer &r) {
  auto run = [&](float widen, bool part) {
    r.SetWiden(widen);
    Builder b;
    Baseline(b);
    b.flags |= RE4_GX_CHUNK_XFB;
    DisplayCopy(b, true, kBlack);
    if (part)
      b.XfF(0x101A, {100.0f, -264.0f, 16777215.0f, 342.0f + 100.0f, 342.0f + 264.0f, 16777215.0f});
    Quad(b, 200, 100, 300, 150, 0, kGreen);
    DisplayCopy(b, false, kBlack);
    r.Run(b.Chunk());
  };
  run(15.0f / 14.0f, false);
  Check(Near(EfbPixel(r, 192, 120), 0, 255, 0) && Near(EfbPixel(r, 190, 120), 0, 0, 0) &&
            Near(EfbPixel(r, 297, 120), 0, 255, 0) && Near(EfbPixel(r, 300, 120), 0, 0, 0),
        "4:3 exact: a flat draw over the whole screen is 15/14 wider around the centre");
  run(1.0f, false);
  Check(Near(EfbPixel(r, 195, 120), 0, 0, 0) && Near(EfbPixel(r, 200, 120), 0, 255, 0) &&
            Near(EfbPixel(r, 299, 120), 0, 255, 0) && Near(EfbPixel(r, 300, 120), 0, 0, 0),
        "4:3 exact off: the flat draw as sent");
  run(1.0f, true);
  std::vector<std::vector<std::uint8_t>> asSent;
  for (int x = 0; x < 640; x += 4)
    asSent.push_back(EfbPixel(r, x, 120));
  run(15.0f / 14.0f, true);
  bool same = true;
  for (int x = 0, i = 0; x < 640; x += 4, i++)
    same = same && EfbPixel(r, x, 120) == asSent[static_cast<std::size_t>(i)];
  Check(same, "4:3 exact: a flat draw into a part of the EFB stays as sent");
  r.SetWiden(1.0f);
}

void TestBasics(re4gx::GxRenderer &r) {
  // frame 1: clear to blue by a display copy, then a green quad top left, a
  // red triangle bottom right, display copy
  {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlue);
    Quad(b, 10, 20, 110, 70, 0, kGreen);
    std::vector<std::uint8_t> v;
    V(v, 500, 400, 0, kRed);
    V(v, 600, 400, 0, kRed);
    V(v, 500, 500, 0, kRed);
    b.Draw(RE4_GX_V_COLOR0, 16, v, 3);
    DisplayCopy(b, false, kBlue);
    r.Run(b.Chunk());
  }
  auto inside = EfbPixel(r, 50, 40), outside = EfbPixel(r, 300, 300), tri = EfbPixel(r, 520, 420);
  Check(Near(inside, 0, 255, 0), "vertex colour: the green quad at GameCube rows 20..70 (EFB rows 20..70)");
  Check(Near(outside, 0, 0, 255), "clear by display copy: blue elsewhere");
  Check(Near(tri, 255, 0, 0), "a triangle with clockwise screen winding is drawn (no culling)");
  if (!Near(inside, 0, 255, 0) || !Near(outside, 0, 0, 255))
    Print("inside", inside), Print("outside", outside);
  unsigned w = 0, h = 0;
  GLuint xfb = r.Xfb(&w, &h);
  Check(xfb != 0 && w == 640 && h == 528, "display copy: an XFB of the copy size");
  Check(xfb && Near(TexPixel(xfb, 50, 40), 0, 255, 0), "display copy: the XFB holds the EFB (row 0 = top)");
  Check(r.Stats().draws == 2 && r.Stats().displayCopies == 2, "two draws, two display copies");

  // a held picture (RE4_GX_CHUNK_HOLD: the VI stays on the XFB before, as
  // with SYS_SCREEN_STOP): drawn and cleared, the XFB keeps the last one
  {
    Builder b;
    Baseline(b);
    b.flags |= RE4_GX_CHUNK_XFB | RE4_GX_CHUNK_HOLD;
    Quad(b, 10, 20, 110, 70, 0, kRed);
    DisplayCopy(b, true, kBlack);
    r.Run(b.Chunk());
  }
  Check(Near(TexPixel(r.Xfb(nullptr, nullptr), 50, 40), 0, 255, 0) && r.Stats().heldCopies == 1,
        "held picture: the XFB keeps the picture before");
  Check(Near(EfbPixel(r, 50, 40), 0, 0, 0), "held picture: the display copy still clears the EFB");

  // VISetBlack (RE4_GX_CHUNK_BLACK): the chunk runs, the screen shows black
  // until a chunk without the flag
  {
    GLuint tex = 0, fbo = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffers(1, &fbo);
    auto shown = [&](re4gx::GxRenderer &rr) {
      glBindFramebuffer(GL_FRAMEBUFFER, fbo);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
      glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT);
      rr.Present(0, 0, 64, 64);
      glBindFramebuffer(GL_FRAMEBUFFER, fbo);
      std::uint8_t px[4] = {0, 0, 0, 0};
      glReadPixels(5, 58, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);  // near the top left: the green quad
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      return std::array<int, 3>{px[0], px[1], px[2]};
    };
    for (int black = 1; black >= 0; black--) {
      Builder b;
      Baseline(b);
      b.flags |= RE4_GX_CHUNK_XFB | (black ? RE4_GX_CHUNK_BLACK : 0);
      Quad(b, 0, 0, 640, 448, 0, kGreen);
      DisplayCopy(b, true, kBlack);
      r.Run(b.Chunk());
      auto px = shown(r);
      if (black) {
        Check(px[0] == 0 && px[1] == 0 && px[2] == 0, "VISetBlack: the screen shows black");
        Check(Near(TexPixel(r.Xfb(nullptr, nullptr), 50, 40), 0, 255, 0), "VISetBlack: the XFB holds the picture");
      } else {
        Check(px[1] > 200 && px[0] < 40, "black lifted: the picture shows again");
      }
      if ((black && (px[0] || px[1] || px[2])) || (!black && px[1] <= 200))
        std::fprintf(stderr, "  shown: %d %d %d\n", px[0], px[1], px[2]);
    }
    // every present counts (the GPU measurement, RE4_GPU_BENCH); with the timer extension its
    // GPU time arrives some presents later
    {
      const unsigned before = r.Stats().presents;
      for (int i = 0; i < 3; i++) {
        shown(r);
        glFinish();
      }
      Check(r.Stats().presents == before + 3, "every present counted");
      const char *ext = reinterpret_cast<const char *>(glGetString(GL_EXTENSIONS));
      if (ext && std::strstr(ext, "GL_EXT_disjoint_timer_query")) {
        Check(r.Stats().presentTimed > 0, "the presents' GPU time measured");
        Check(r.Stats().gpuTimed > 0, "the chunks' GPU time measured");
        std::fprintf(stderr, "  present: %u timed, %.3f ms each\n", r.Stats().presentTimed,
                     r.Stats().presentTimed ? r.Stats().presentMicros / 1000.0 / r.Stats().presentTimed : 0.0);
      } else {
        std::fprintf(stderr, "  present: no timer extension here, GPU time not measured\n");
      }
      // every chunk is checked against the GPU (fences); after glFinish it has caught up
      unsigned counted = 0;
      for (unsigned n : r.Stats().behindCount)
        counted += n;
      Check(r.Stats().behindChecks == r.Stats().chunks && counted == r.Stats().behindChecks,
            "every chunk checked against the GPU");
      Builder b;
      Baseline(b);
      Quad(b, 0, 0, 640, 448, 0, kGreen);
      const unsigned long long sum = r.Stats().behindSum;
      const unsigned zero = r.Stats().behindCount[0];
      r.Run(b.Chunk());
      Check(r.Stats().behindSum == sum && r.Stats().behindCount[0] == zero + 1,
            "after glFinish the GPU is behind by no picture");
    }
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);
  }

  // culling: hardware mode 1 culls back faces; GX front faces are clockwise
  // on screen (y down)
  {
    Builder b;
    Baseline(b);
    b.Bp(0x00, (1u << 4) | 1u << 14);
    DisplayCopy(b, true, kBlack);
    std::vector<std::uint8_t> cw, ccw;
    V(cw, 100, 100, 0, kRed); // clockwise on screen: right, then down
    V(cw, 200, 100, 0, kRed);
    V(cw, 100, 200, 0, kRed);
    V(ccw, 400, 100, 0, kGreen); // counter-clockwise
    V(ccw, 400, 200, 0, kGreen);
    V(ccw, 500, 100, 0, kGreen);
    b.Draw(RE4_GX_V_COLOR0, 16, cw, 3);
    b.Draw(RE4_GX_V_COLOR0, 16, ccw, 3);
    r.Run(b.Chunk());
  }
  Check(Near(EfbPixel(r, 120, 120), 255, 0, 0), "culling back faces keeps a clockwise (front) triangle");
  Check(Near(EfbPixel(r, 420, 120), 0, 0, 0), "culling back faces drops a counter-clockwise triangle");

  // depth: the nearer quad wins in either order (LEQUAL, depth 0 near)
  {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    Quad(b, 0, 0, 100, 100, -0.25f, kRed);  // nearer (depth 0.25)
    Quad(b, 0, 0, 100, 100, -0.75f, kGreen); // farther, drawn later
    Quad(b, 200, 0, 300, 100, -0.75f, kGreen);
    Quad(b, 200, 0, 300, 100, -0.25f, kRed);
    r.Run(b.Chunk());
  }
  Check(Near(EfbPixel(r, 50, 50), 255, 0, 0) && Near(EfbPixel(r, 250, 50), 255, 0, 0),
        "depth test: the nearer quad wins in either order");

  // blending: src alpha over dst; alpha test discards below the reference
  {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    Quad(b, 0, 0, 100, 100, 0, kBlue);
    const std::uint8_t half[4] = {255, 0, 0, 128};
    b.Bp(0x41, 1 | 1 << 3 | 1 << 4 | 5 << 5 | 4 << 8); // SRCALPHA, INVSRCALPHA
    Quad(b, 0, 0, 100, 100, 0, half);
    b.Bp(0x41, 1 << 3 | 1 << 4);
    b.Bp(0xF3, 100 | 6u << 16 | 0u << 19 | 0u << 22); // alpha >= 100 AND never -> discard all
    const std::uint8_t low[4] = {0, 255, 0, 50};
    Quad(b, 200, 0, 300, 100, 0, low);
    b.Bp(0xF3, 40 | 6u << 16 | 7u << 19); // alpha >= 40 AND always
    Quad(b, 400, 0, 500, 100, 0, low);
    r.Run(b.Chunk());
  }
  auto blended = EfbPixel(r, 50, 50);
  Check(Near(blended, 128, 0, 127, 3), "blending: half red over blue");
  if (!Near(blended, 128, 0, 127, 3))
    Print("blended", blended);
  Check(Near(EfbPixel(r, 250, 50), 0, 0, 0), "alpha test: a failing compare discards");
  Check(Near(EfbPixel(r, 450, 50), 0, 255, 0), "alpha test: a passing compare draws");
}

void TestTexture(re4gx::GxRenderer &r) {
  // a 4x4 RGBA8 texture: texel (x, y) = (x * 60, y * 60, 200), sampled nearest
  // over a 64x64 quad at (100, 100); the TEV takes the texture colour
  std::vector<std::uint8_t> tex(64);
  for (int i = 0; i < 16; i++) {
    const int x = i % 4, y = i / 4;
    tex[i * 2] = 255;                                   // A
    tex[i * 2 + 1] = static_cast<std::uint8_t>(x * 60); // R
    tex[32 + i * 2] = static_cast<std::uint8_t>(y * 60); // G
    tex[32 + i * 2 + 1] = 200;                           // B
  }
  Builder b;
  Baseline(b);
  DisplayCopy(b, true, kBlack);
  b.Bp(0x00, 1u | 1u << 4); // one texture coordinate
  b.Xf(0x103F, {1});
  b.Xf(0x1040, {5u << 7}); // texgen 0: regular, from TEX0, ST
  b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
  b.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19); // colour = texture
  b.Bp(0x80, 0);                                           // clamp, nearest
  b.Bp(0x84, 0);
  b.Bp(0x88, 3 | 3 << 10 | 6u << 20);
  b.Bp(0x30, 3);
  b.Bp(0x31, 3);
  b.Texture(0, 0x1234, 0, 0x100000, 4, 4, 6, tex);
  std::vector<std::uint8_t> v;
  VT(v, 100, 100, 0, kWhite, 0, 0);
  VT(v, 164, 100, 0, kWhite, 1, 0);
  VT(v, 164, 164, 0, kWhite, 1, 1);
  VT(v, 100, 164, 0, kWhite, 0, 1);
  b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
  // the same texture again by key, without data, over another quad
  b.Texture(0, 0x1234, 0, 0x100000, 4, 4, 6, {});
  std::vector<std::uint8_t> v2;
  VT(v2, 300, 100, 0, kWhite, 0, 0);
  VT(v2, 364, 100, 0, kWhite, 1, 0);
  VT(v2, 364, 164, 0, kWhite, 1, 1);
  VT(v2, 300, 164, 0, kWhite, 0, 1);
  b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v2, 4, 0x80);
  r.Run(b.Chunk());
  auto t00 = EfbPixel(r, 104, 104), t30 = EfbPixel(r, 160, 104), t03 = EfbPixel(r, 104, 160);
  Check(Near(t00, 0, 0, 200) && Near(t30, 180, 0, 200) && Near(t03, 0, 180, 200),
        "texture: texel (0,0) top left, x to the right, y down");
  if (!Near(t00, 0, 0, 200) || !Near(t30, 180, 0, 200) || !Near(t03, 0, 180, 200))
    Print("t00", t00), Print("t30", t30), Print("t03", t03);
  Check(Near(EfbPixel(r, 360, 160), 180, 180, 200), "texture: bound again by key without data");
  Check(r.Stats().missingTextures == 0, "no missing textures");
}

void TestTev(re4gx::GxRenderer &r) {
  Builder b;
  Baseline(b);
  DisplayCopy(b, true, kBlack);
  // konstant colour K1 = (10, 20, 30, 40), stage 0 colour = KONST (kcsel 0x0D)
  b.Bp(0xE2, 10 | 40u << 12 | 1u << 23);  // K1 RA
  b.Bp(0xE3, 30 | 20u << 12 | 1u << 23);  // K1 BG
  b.Bp(0xF6, (0 | 1 << 2) | 0x0Du << 4);  // stage 0 kcsel K1
  b.Bp(0xC0, 14u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);
  Quad(b, 0, 0, 50, 50, 0, kWhite);
  // lerp: a = red vertex colour, b = C0 (0, 0, 200), c = HALF (128): ~half way
  b.Bp(0xE2, 0 | 255u << 12);       // C0 RA (register, not konst)
  b.Bp(0xE3, 200 | 0u << 12);       // C0 BG
  b.Bp(0xC0, 15u | 13u << 4 | 2u << 8 | 10u << 12 | 1u << 19);
  Quad(b, 100, 0, 150, 50, 0, kRed);
  // compare mode RGB8_GT: d = 0 + (a > b ? c : 0) per component; a = ras (255,0,0), b = HALF, c = ONE
  b.Bp(0xC0, 15u | 12u << 4 | 13u << 8 | 10u << 12 | 3u << 16 | 0u << 18 | 3u << 20 | 1u << 19);
  Quad(b, 200, 0, 250, 50, 0, kRed);
  // scale x2 and subtract: d (ras = 100,100,100) - a(0) ... (d - lerp(0, 0, x)) * 2 = 200
  const std::uint8_t grey[4] = {100, 100, 100, 255};
  b.Bp(0xC0, 10u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 18 | 1u << 20 | 1u << 19);
  Quad(b, 300, 0, 350, 50, 0, grey);
  r.Run(b.Chunk());
  auto konst = EfbPixel(r, 25, 25), lerp = EfbPixel(r, 125, 25), cmp = EfbPixel(r, 225, 25), scaled = EfbPixel(r, 325, 25);
  Check(Near(konst, 10, 20, 30, 0), "TEV: konstant colour K1");
  Check(Near(lerp, 128, 0, 100, 1), "TEV: lerp(a, b, half) with the hardware rounding");
  Check(Near(cmp, 255, 0, 0, 0), "TEV: compare RGB8_GT");
  Check(Near(scaled, 200, 200, 200, 0), "TEV: subtract with scale 2");
  if (!Near(lerp, 128, 0, 100, 1))
    Print("lerp", lerp);
  if (!Near(cmp, 255, 0, 0, 0))
    Print("compare", cmp);
}

void TestLighting(re4gx::GxRenderer &r) {
  // one light at +z far away (directional), white; material from the vertex
  // (white), ambient register dark grey; normals towards / away from the light
  Builder b;
  Baseline(b);
  DisplayCopy(b, true, kBlack);
  b.Xf(0x100A, {0x202020FFu});                                   // ambient 0
  b.Xf(0x100E, {1u | 1u << 1 | 1u << 2 | 2u << 7 | 2u << 9});   // vertex material, lighting, light 0, clamp, dir
  std::vector<std::uint32_t> light(16, 0);
  light[3] = 0xFFFFFFFFu;
  light[4] = Bits(1.0f);
  light[7] = Bits(1.0f);
  light[12] = Bits(100000.0f); // position far along +z
  b.Xf(0x600, light);
  auto quad = [&](float x0, float nz) {
    std::vector<std::uint8_t> v;
    for (int i = 0; i < 4; i++) {
      const float p[3] = {i == 1 || i == 2 ? x0 + 50 : x0, i >= 2 ? 50.0f : 0.0f, 0.0f};
      const float n[3] = {0, 0, nz};
      v.insert(v.end(), reinterpret_cast<const std::uint8_t *>(p), reinterpret_cast<const std::uint8_t *>(p) + 12);
      v.insert(v.end(), reinterpret_cast<const std::uint8_t *>(n), reinterpret_cast<const std::uint8_t *>(n) + 12);
      v.insert(v.end(), kWhite, kWhite + 4);
    }
    b.Draw(RE4_GX_V_NORMAL | RE4_GX_V_COLOR0, 28, v, 4, 0x80);
  };
  quad(0, 1.0f);
  quad(100, -1.0f);
  r.Run(b.Chunk());
  Check(Near(EfbPixel(r, 25, 25), 255, 255, 255), "lighting: a normal towards the light is lit fully");
  Check(Near(EfbPixel(r, 125, 25), 32, 32, 32), "lighting: a normal away from the light gets the ambient only");
}

// viaXfb: read the result from a display copy (a multisampled EFB has the
// picture in its samples until a copy resolves it)
void TestCopyAndPalette(re4gx::GxRenderer &r, bool viaXfb = false) {
  // draw red into the EFB, copy 32x32 at (0, 0) to a texture at 0x200000
  // (RGBA8), then draw a quad with that copy as texture map 0
  Builder b;
  Baseline(b);
  DisplayCopy(b, true, kBlack);
  Quad(b, 0, 0, 32, 32, 0, kRed);
  b.Bp(0x49, 0);
  b.Bp(0x4A, 31 | 31u << 10);
  b.Bp(0x4D, 32);
  b.Bp(0x4B, 0x200000 >> 5);
  b.Bp(0x52, 6u << 4 | 2u << 15); // RGBA8 to a texture
  b.Bp(0x4A, 639 | 527u << 10);
  b.Bp(0x00, 1u | 1u << 4);
  b.Xf(0x103F, {1});
  b.Xf(0x1040, {5u << 7});
  b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
  b.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);
  b.Bp(0x88, 31 | 31 << 10 | 6u << 20);
  b.Bp(0x30, 31);
  b.Bp(0x31, 31);
  b.Texture(0, 0x200000ull | 1ull << 32, RE4_GX_TEX_COPY, 0x200000, 32, 32, 6, {});
  std::vector<std::uint8_t> v;
  VT(v, 300, 300, 0, kWhite, 0, 0);
  VT(v, 340, 300, 0, kWhite, 1, 0);
  VT(v, 340, 340, 0, kWhite, 1, 1);
  VT(v, 300, 340, 0, kWhite, 0, 1);
  b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
  // a C8 texture with an RGB565 palette: index i -> palette entry i
  std::vector<std::uint8_t> palette(512);
  for (int i = 0; i < 256; i++) {
    palette[i * 2] = i == 5 ? 0x07 : 0xF8; // entry 5: green (0x07E0), the rest red (0xF800)
    palette[i * 2 + 1] = i == 5 ? 0xE0 : 0x00;
  }
  const std::uint32_t tlutAt = 0x200 << 9;
  {
    const std::uint32_t at = b.Blob(palette.data(), palette.size());
    const std::uint32_t p[3] = {tlutAt, 512, at};
    b.Op(RE4_GX_OP_TLUT, p, 3);
  }
  std::vector<std::uint8_t> c8(32, 5); // 8x4 texels, all index 5
  b.Bp(0x88, 7 | 3 << 10 | 9u << 20);
  b.Bp(0x98, 0x200 | 1u << 10);
  b.Bp(0x30, 7);
  b.Bp(0x31, 3);
  b.Texture(0, 0x5555, 0, 0x300000, 8, 4, 9, c8, 0x200 | 1u << 10);
  std::vector<std::uint8_t> v2;
  VT(v2, 400, 300, 0, kWhite, 0, 0);
  VT(v2, 440, 300, 0, kWhite, 1, 0);
  VT(v2, 440, 340, 0, kWhite, 1, 1);
  VT(v2, 400, 340, 0, kWhite, 0, 1);
  b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v2, 4, 0x80);
  if (viaXfb) {
    b.Bp(0x49, 0);
    b.Bp(0x4A, 639 | 527u << 10);
    DisplayCopy(b, false, kBlack);
  }
  r.Run(b.Chunk());
  auto pixel = [&](int x, int y) { return viaXfb ? TexPixel(r.Xfb(nullptr, nullptr), x, y) : EfbPixel(r, x, y); };
  Check(r.Stats().textureCopies == 1, "one EFB copy to a texture");
  Check(Near(pixel(320, 320), 255, 0, 0), "EFB copy used as a texture");
  Check(Near(pixel(420, 320), 0, 255, 0), "paletted texture: C8 through an RGB565 palette");
}

// The game draws only the letterbox rows (56..391) and copies rows 56..447 at half size for water and
// heat haze; the rows below the picture must repeat the last drawn row, not read black (dark waves
// at the bottom edge). The copy is read back through a texture quad (bottom of the quad = last copy row).
void TestLetterboxCopy(re4gx::GxRenderer &r, bool viaXfb, bool letterbox) {
  Builder b;
  Baseline(b);
  DisplayCopy(b, true, kBlack);
  if (letterbox) {
    b.Bp(0x20, (342u << 12) | (342 + 56));
    b.Bp(0x21, ((342u + 639) << 12) | (342 + 391));
  }
  Quad(b, 0, letterbox ? 56 : 0, 640, letterbox ? 392 : 528, 0, kRed);
  b.Bp(0x20, 342u << 12 | 342);
  b.Bp(0x21, ((342u + 639) << 12) | (342 + 527));
  const unsigned before = r.Stats().limitedCopies;
  b.Bp(0x49, 0 | 56u << 10);
  b.Bp(0x4A, 511 | 391u << 10);
  b.Bp(0x4D, 32);
  b.Bp(0x4B, 0x400000 >> 5);
  b.Bp(0x52, 6u << 4 | 2u << 15 | 1u << 9); // RGBA8 to a texture, half size: 256 x 196
  b.Bp(0x4A, 639 | 527u << 10);
  b.Bp(0x00, 1u | 1u << 4);
  b.Xf(0x103F, {1});
  b.Xf(0x1040, {5u << 7});
  b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
  b.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);
  b.Bp(0x88, 255 | 195 << 10 | 6u << 20);
  b.Bp(0x30, 255);
  b.Bp(0x31, 195);
  b.Texture(0, 0x400000ull | 1ull << 32, RE4_GX_TEX_COPY, 0x400000, 256, 196, 6, {});
  std::vector<std::uint8_t> v;
  VT(v, 0, 300, 0, kWhite, 0, 0);
  VT(v, 256, 300, 0, kWhite, 1, 0);
  VT(v, 256, 496, 0, kWhite, 1, 1);
  VT(v, 0, 496, 0, kWhite, 0, 1);
  b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
  if (viaXfb) {
    b.Bp(0x49, 0);
    b.Bp(0x4A, 639 | 527u << 10);
    DisplayCopy(b, false, kBlack);
  }
  r.Run(b.Chunk());
  auto pixel = [&](int x, int y) { return viaXfb ? TexPixel(r.Xfb(nullptr, nullptr), x, y) : EfbPixel(r, x, y); };
  const char *how = letterbox ? "letterbox copy" : "full picture copy";
  // copy row 20 (quad row 320): drawn in both; copy row 190 (quad row 490): below the letterbox picture
  Check(Near(pixel(128, 320), 255, 0, 0), (std::string(how) + ": the drawn rows are copied").c_str());
  Check(Near(pixel(128, 490), 255, 0, 0),
        (std::string(how) + ": rows below the drawn picture repeat the last drawn row, not black").c_str());
  Check((r.Stats().limitedCopies - before == 1) == letterbox,
        (std::string(how) + ": the row limit is used only for a letterbox picture").c_str());
}

// The shimmer of the logos at the start (IdShimmerTrans): the whole picture (rows 0..447) copied at
// half size and read whole, while a movie fills only rows 56..391 under a full scissor (no letterbox
// scissor: the rule above does not see the bars). In the 16:9 formats the app shows rows 56..391
// (SetShownRows): the copy repeats the shown edge rows, so a distortion near the edge reads picture,
// not the black bars (black waves at the bottom of the intro, 0.91.0 test of 26.10.2026). All rows
// shown (4:3): as on the GameCube, the bars stay black in the copy.
void TestShownRowsCopy(re4gx::GxRenderer &r, bool viaXfb, bool crop) {
  r.SetShownRows(crop ? 56 : 0, crop ? 392 : 1 << 16);
  Builder b;
  Baseline(b);
  DisplayCopy(b, true, kBlack);
  Quad(b, 0, 56, 640, 392, 0, kRed);
  const unsigned before = r.Stats().limitedCopies;
  b.Bp(0x49, 0);
  b.Bp(0x4A, 511 | 447u << 10);
  b.Bp(0x4D, 32);
  b.Bp(0x4B, 0x480000 >> 5);
  b.Bp(0x52, 6u << 4 | 2u << 15 | 1u << 9); // RGBA8 to a texture, half size: 256 x 224
  b.Bp(0x4A, 639 | 527u << 10);
  b.Bp(0x00, 1u | 1u << 4);
  b.Xf(0x103F, {1});
  b.Xf(0x1040, {5u << 7});
  b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
  b.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);
  b.Bp(0x88, 255 | 223 << 10 | 6u << 20);
  b.Bp(0x30, 255);
  b.Bp(0x31, 223);
  b.Texture(0, 0x480000ull | 2ull << 32, RE4_GX_TEX_COPY, 0x480000, 256, 224, 6, {});
  std::vector<std::uint8_t> v;
  VT(v, 0, 300, 0, kWhite, 0, 0);
  VT(v, 256, 300, 0, kWhite, 1, 0);
  VT(v, 256, 524, 0, kWhite, 1, 1);
  VT(v, 0, 524, 0, kWhite, 0, 1);
  b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
  if (viaXfb) {
    b.Bp(0x49, 0);
    b.Bp(0x4A, 639 | 527u << 10);
    DisplayCopy(b, false, kBlack);
  }
  r.Run(b.Chunk());
  auto EfbPixel = [&](re4gx::GxRenderer &rr, int x, int y) {
    return viaXfb ? TexPixel(rr.Xfb(nullptr, nullptr), x, y) : ::EfbPixel(rr, x, y);
  };
  const char *how = crop ? "16:9 (rows 56..391 shown)" : "4:3 (all rows shown)";
  // quad row 400: copy row 100 (EFB 200, drawn); 310: copy row 10 (EFB 20, above the movie);
  // 500: copy row 200 (EFB 400, below it)
  Check(Near(EfbPixel(r, 128, 400), 255, 0, 0), (std::string("whole copy, ") + how + ": the drawn rows are copied").c_str());
  const bool topRed = Near(EfbPixel(r, 128, 310), 255, 0, 0), bottomRed = Near(EfbPixel(r, 128, 500), 255, 0, 0);
  Check(topRed == crop, (std::string("whole copy, ") + how + (crop ? ": rows above the shown part repeat its top row" : ": rows above the movie stay black")).c_str());
  Check(bottomRed == crop, (std::string("whole copy, ") + how + (crop ? ": rows below the shown part repeat its last row" : ": rows below the movie stay black")).c_str());
  Check((r.Stats().limitedCopies - before == 1) == crop, (std::string("whole copy, ") + how + ": the row limit only while cropped").c_str());
  r.SetShownRows(0, 1 << 16);
}

// New picture options make a new renderer (core_mode.cpp): the EFB copies of the renderer before go
// over to it at its scale (HandOverCopies). A copy the game made once (a room's start) is read on
// without a new copy: before 26.10.2026 it was missing (white) until the next room.
void TestHandOverCopies() {
  std::string error;
  re4gx::GxRenderer a, b;
  Require(a.Init(1, &error), error.c_str());
  {
    Builder c;
    Baseline(c);
    DisplayCopy(c, true, kBlack);
    Quad(c, 0, 0, 640, 528, 0, kRed);
    c.Bp(0x49, 0);
    c.Bp(0x4A, 255 | 255u << 10);
    c.Bp(0x4D, 16);
    c.Bp(0x4B, 0x500000 >> 5);
    c.Bp(0x52, 6u << 4 | 1u << 9); // RGBA8 to a texture, 256 x 256
    DisplayCopy(c, false, kBlack);
    a.Run(c.Chunk());
  }
  Require(b.Init(2, &error), error.c_str());
  a.HandOverCopies(b);
  a.Release();
  Check(b.Stats().handedCopies == 1, "hand over: the copy goes to the new renderer");
  Builder d;
  Baseline(d);
  DisplayCopy(d, true, kBlack);
  d.Bp(0x00, 1u | 1u << 4);
  d.Xf(0x103F, {1});
  d.Xf(0x1040, {5u << 7});
  d.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
  d.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);
  d.Bp(0x88, 255 | 255 << 10 | 6u << 20);
  d.Bp(0x30, 255);
  d.Bp(0x31, 255);
  d.Texture(0, 0x500000ull | 3ull << 32, RE4_GX_TEX_COPY, 0x500000, 256, 256, 6, {});
  std::vector<std::uint8_t> v;
  VT(v, 0, 0, 0, kWhite, 0, 0);
  VT(v, 256, 0, 0, kWhite, 1, 0);
  VT(v, 256, 256, 0, kWhite, 1, 1);
  VT(v, 0, 256, 0, kWhite, 0, 1);
  d.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
  d.Bp(0x49, 0);
  d.Bp(0x4A, 639 | 527u << 10);
  DisplayCopy(d, false, kBlack);
  b.Run(d.Chunk());
  Check(b.Stats().missingTextures == 0, "hand over: the copy is not missing in the new renderer");
  Check(Near(TexPixel(b.Xfb(nullptr, nullptr), 100 * 2, 100 * 2), 255, 0, 0),
        "hand over: the copy drawn at the new scale (red)");
  Check(glGetError() == GL_NO_ERROR, "hand over: no GL error");
  b.Release();
}

#ifdef RE4_GX_VULKAN
// The Vulkan renderer (port/docs/vulkan-bauplan.md E4): the rescale and the copies handed over, read through
// ReadXfb (rows from the top, pixels of the renderer's scale). They run where a Vulkan device starts (lavapipe:
// port/tools/vk_tools_linux.sh, ~/vk-tools/env.sh); elsewhere they are left out.
std::vector<std::uint8_t> XfbPixel(re4gx::GxRenderer &r, int x, int y, unsigned *width = nullptr,
                                   unsigned *height = nullptr) {
  std::vector<std::uint8_t> rgba;
  unsigned w = 0, h = 0;
  const bool read = r.ReadXfb(&rgba, &w, &h);
  if (width)
    *width = w;
  if (height)
    *height = h;
  if (!read || x < 0 || y < 0 || static_cast<unsigned>(x) >= w || static_cast<unsigned>(y) >= h)
    return {0, 0, 0, 0};
  const std::size_t at = (static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 4;
  return {rgba[at], rgba[at + 1], rgba[at + 2], rgba[at + 3]};
}

// The menu's "of N" (1.1.3, a user's report: with Vulkan the texture filter could not go above the level chosen last):
// MaxAnisotropy is the device's strongest filtering whatever level is chosen, Anisotropy the level in use (at most it).
void TestMaxAnisotropy(re4gx::GxApi api, const char *name) {
  float most = 0.0f;
  for (float want : {16.0f, 2.0f, 1.0f, 4.0f}) {
    re4gx::GxRenderer r(api);
    re4gx::GxOptions o;
    o.anisotropy = want;
    r.SetOptions(o);
    std::string error;
    Require(r.Init(1, &error), error.c_str());
    const std::string at = std::string(name) + " anisotropy " + std::to_string(static_cast<int>(want));
    if (most == 0.0f) most = r.MaxAnisotropy();
    Check(r.MaxAnisotropy() == most, (at + ": the device's strongest stays the same").c_str());
    Check(r.Anisotropy() == std::max(1.0f, std::min(want, most)), (at + ": the level in use").c_str());
    if (api == re4gx::GxApi::kGl) {
      int samples = 1;
      float limit = 1.0f;
      re4gx::GxRenderer::Limits(&samples, &limit);
      Check(r.MaxAnisotropy() == std::max(1.0f, limit), (at + ": GL's limit").c_str());
    }
    r.Release();
  }
  std::fprintf(stderr, "%s: strongest anisotropy %.0f\n", name, most);
  Check(most >= 2.0f, (std::string(name) + ": anisotropic filtering there (lavapipe and Mesa: 16)").c_str());
}

bool VulkanStarts() {
  re4gx::GxRenderer probe(re4gx::GxApi::kVulkan);
  std::string error = "not in this build";
  if (probe.Api() != re4gx::GxApi::kVulkan || !probe.Init(1, &error)) {
    std::fprintf(stderr, "Vulkan checks left out: %s\n", error.c_str());
    return false;
  }
  probe.Release();
  return true;
}

void TestVkRescale() {
  re4gx::GxRenderer r(re4gx::GxApi::kVulkan);
  std::string error;
  Require(r.Init(2, &error), error.c_str());
  auto textured = [](Builder &b, bool load) {
    b.Bp(0x00, 1u | 1u << 4);
    b.Xf(0x103F, {1});
    b.Xf(0x1040, {5u << 7});
    b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
    b.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);
    b.Bp(0x88, 31 | 31 << 10 | 6u << 20);
    b.Bp(0x30, 31);
    b.Bp(0x31, 31);
    if (load)
      b.Texture(0, 0x200000ull | 1ull << 32, RE4_GX_TEX_COPY, 0x200000, 32, 32, 6, {});
    std::vector<std::uint8_t> v;
    VT(v, 300, 300, 0, kWhite, 0, 0);
    VT(v, 340, 300, 0, kWhite, 1, 0);
    VT(v, 340, 340, 0, kWhite, 1, 1);
    VT(v, 300, 340, 0, kWhite, 0, 1);
    b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
    b.Bp(0x49, 0);
    b.Bp(0x4A, 639 | 527u << 10);
    DisplayCopy(b, false, kBlack);
  };
  {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    Quad(b, 0, 0, 32, 32, 0, kRed);
    b.Bp(0x49, 0);
    b.Bp(0x4A, 31 | 31u << 10);
    b.Bp(0x4D, 32);
    b.Bp(0x4B, 0x200000 >> 5);
    b.Bp(0x52, 6u << 4 | 2u << 15); // RGBA8 to a texture
    b.Bp(0x4A, 639 | 527u << 10);
    textured(b, true);
    r.Run(b.Chunk());
  }
  Check(Near(XfbPixel(r, 640, 640), 255, 0, 0), "Vulkan rescale: the copy drawn at scale 2");
  // whole levels and the menu's in-between ones (in halves: 2 1x, 3 1.5x, 5 2.5x, 6 3x)
  for (int halves : {2, 6, 3, 5}) {
    r.RescaleHalves(halves);
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlue);
    textured(b, false);
    r.Run(b.Chunk());
    unsigned w = 0, h = 0;
    const auto corner = XfbPixel(r, 640 * halves / 2 - 4, 528 * halves / 2 - 4, &w, &h);
    const std::string at = "Vulkan rescale to " + std::to_string(halves) + " halves";
    Check(r.Halves() == halves, (at + ": the renderer's level").c_str());
    Check(w == static_cast<unsigned>((640 * halves + 1) / 2) && h == static_cast<unsigned>((528 * halves + 1) / 2) &&
              Near(corner, 0, 0, 255),
          (at + ": the display copy has the new size").c_str());
    Check(Near(XfbPixel(r, 320 * halves / 2, 320 * halves / 2), 255, 0, 0),
          (at + ": the copy still bound, scaled along").c_str());
    Check(Near(XfbPixel(r, 100 * halves / 2, 400 * halves / 2), 0, 0, 255), (at + ": the clear colour elsewhere").c_str());
  }
  Check(r.Stats().rescales == 4, "Vulkan rescale: four rescales counted");
  r.Release();
}

// New picture options make a new renderer (core_mode.cpp): on the device both share, the copies go over at the new
// renderer's scale (as TestHandOverCopies for GL)
void TestVkHandOverCopies() {
  std::string error;
  re4gx::GxRenderer a(re4gx::GxApi::kVulkan), b(re4gx::GxApi::kVulkan);
  Require(a.Init(1, &error), error.c_str());
  {
    Builder c;
    Baseline(c);
    DisplayCopy(c, true, kBlack);
    Quad(c, 0, 0, 640, 528, 0, kRed);
    c.Bp(0x49, 0);
    c.Bp(0x4A, 255 | 255u << 10);
    c.Bp(0x4D, 16);
    c.Bp(0x4B, 0x500000 >> 5);
    c.Bp(0x52, 6u << 4 | 1u << 9); // RGBA8 to a texture, 256 x 256
    DisplayCopy(c, false, kBlack);
    a.Run(c.Chunk());
  }
  Require(b.Init(2, &error), error.c_str());
  a.HandOverCopies(b);
  a.Release();
  Check(b.Stats().handedCopies == 1, "Vulkan hand over: the copy goes to the new renderer");
  Builder d;
  Baseline(d);
  DisplayCopy(d, true, kBlack);
  d.Bp(0x00, 1u | 1u << 4);
  d.Xf(0x103F, {1});
  d.Xf(0x1040, {5u << 7});
  d.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
  d.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);
  d.Bp(0x88, 255 | 255 << 10 | 6u << 20);
  d.Bp(0x30, 255);
  d.Bp(0x31, 255);
  d.Texture(0, 0x500000ull | 3ull << 32, RE4_GX_TEX_COPY, 0x500000, 256, 256, 6, {});
  std::vector<std::uint8_t> v;
  VT(v, 0, 0, 0, kWhite, 0, 0);
  VT(v, 256, 0, 0, kWhite, 1, 0);
  VT(v, 256, 256, 0, kWhite, 1, 1);
  VT(v, 0, 256, 0, kWhite, 0, 1);
  d.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
  d.Bp(0x49, 0);
  d.Bp(0x4A, 639 | 527u << 10);
  DisplayCopy(d, false, kBlack);
  b.Run(d.Chunk());
  Check(b.Stats().missingTextures == 0, "Vulkan hand over: the copy is not missing in the new renderer");
  Check(Near(XfbPixel(b, 100 * 2, 100 * 2), 255, 0, 0), "Vulkan hand over: the copy drawn at the new scale (red)");
  Check(Near(XfbPixel(b, 400 * 2, 400 * 2), 0, 0, 0), "Vulkan hand over: black beside it");
  b.Release();
}

// The overlay (GxRenderer::SetOverlay: the app's minimap under Vulkan) over the presented picture: its square at
// (x, y) from the bottom left as GL's viewport, its upper half red (y up in its clip space), the picture around it
void TestVkOverlay() {
  re4gx::GxRenderer r(re4gx::GxApi::kVulkan);
  std::string error;
  Require(r.Init(1, &error), error.c_str());
  Builder b;
  Baseline(b);
  DisplayCopy(b, true, kBlue);
  DisplayCopy(b, false, kBlue);
  r.Run(b.Chunk());
  re4gx::GxOverlay o;
  auto put = [&](float x, float y) { o.verts.insert(o.verts.end(), {x, y, 1.0f, 0.0f, 0.0f, 1.0f}); };
  put(-1, 0), put(1, 0), put(1, 1), put(-1, 0), put(1, 1), put(-1, 1);  // the upper half
  o.parts = {{false, 0, 6}};
  o.x = 10;
  o.y = 20;
  o.size = 50;
  r.SetOverlay(o);
  std::vector<std::uint8_t> rgba;
  const int W = 200, H = 100;
  Require(r.ReadPresented(W, H, 0, 0, W, H, 0, 0, &rgba), "Vulkan overlay: the picture read back");
  auto at = [&](int x, int y) {  // from the top
    const std::size_t i = (static_cast<std::size_t>(y) * W + static_cast<std::size_t>(x)) * 4;
    return std::vector<std::uint8_t>{rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]};
  };
  // the square: columns 10..59, rows 30..79 from the top; its upper half rows 30..54
  Check(Near(at(35, 40), 255, 0, 0), "Vulkan overlay: the upper half of its square red");
  Check(Near(at(35, 70), 0, 0, 255), "Vulkan overlay: its lower half the picture (y up in the square)");
  Check(Near(at(5, 40), 0, 0, 255) && Near(at(65, 40), 0, 0, 255), "Vulkan overlay: the picture beside it");
  Check(Near(at(35, 25), 0, 0, 255), "Vulkan overlay: the picture above it (x, y from the bottom left)");
  r.SetOverlay(re4gx::GxOverlay());
  Require(r.ReadPresented(W, H, 0, 0, W, H, 0, 0, &rgba), "Vulkan overlay: read again");
  Check(Near(at(35, 40), 0, 0, 255), "Vulkan overlay: gone when the app sets none");
  r.Release();
}

// The GPU time a picture with Vulkan (0.99.15, the review of 0.99.14): only a frame with a Run counts as a picture (as
// GL's chunk timer); a refresh without a new chunk (30 FPS: every second vsync) goes to the presents' time. Before,
// every frame counted: at 30 FPS a picture read about half its time, and Dynamic hardly stepped down.
void TestVkGpuTimePictures() {
  re4gx::GxRenderer r(re4gx::GxApi::kVulkan);
  std::string error;
  Require(r.Init(1, &error), error.c_str());
  const unsigned kPictures = 12;
  for (unsigned i = 0; i < kPictures; i++) {
    Builder b;
    Baseline(b);
    b.flags |= RE4_GX_CHUNK_XFB;
    Quad(b, 0, 0, 640, 448, 0, kGreen);
    DisplayCopy(b, true, kBlack);
    r.Run(b.Chunk());
    r.Present(0, 0, 64, 64);
    r.Present(0, 0, 64, 64);  // the refresh without a new chunk
  }
  for (int i = 0; i < 4; i++)
    r.Present(0, 0, 64, 64);  // the last pictures' times read (their frames begun again)
  const re4gx::GxStats &s = r.Stats();
  std::fprintf(stderr, "  Vulkan GPU time: %u pictures and %u refreshes timed of %u chunks\n", s.gpuTimed,
               s.presentTimed, kPictures);
  if (s.gpuTimed == 0 && s.presentTimed == 0) {
    std::fprintf(stderr, "  Vulkan GPU time: no timestamps on this device, not measured\n");
  } else {
    Check(s.gpuTimed == kPictures, "Vulkan GPU time: one timed picture a chunk, the refreshes not");
    Check(s.presentTimed >= kPictures, "Vulkan GPU time: the refreshes counted apart");
  }
  r.Release();
}
#endif

// Merged draw calls (SetMerge, RE4_GX_MERGE, 30.10.2026): 24 squares, each moved by its own position
// matrix (every second one in PNMTX1, another uMtx) and coloured by its own material colour, with a
// blend mode set and back and owner tags between them as the game sends them; after square 11 a
// register stays changed (the dither bit: the picture stays, the run must end). With merging the
// squares go in a few draw calls (once Prewarm made the programs), the picture the same as without.
void TestMerge() {
  const auto build = [](Builder &b) {
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    b.Xf(0x100E, {0});  // colour 0 from the material register, no lighting
    for (unsigned i = 0; i < 24; i++) {
      const float x = static_cast<float>(i % 6) * 40.0f, y = static_cast<float>(i / 6) * 40.0f;
      const unsigned row = (i & 1) ? 3 : 0;
      b.XfF(row * 4, {1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, 0});
      b.Xf(0x100C, {(40u + i * 8) << 24 | (255u - i * 9) << 16 | ((i * 37) & 255) << 8 | 255u});
      b.Bp(0x41, b.bp[0x41] | 1u << 0);  // blending on and off again (the game between two objects)
      b.Bp(0x41, b.bp[0x41] & ~1u);
      if (i % 5 == 0)
        b.Owner(0x80001000u + i, 0x80002000u, 0x80003000u);
      Quad(b, 10, 10, 30, 30, 0, kWhite);
      Re4GxDraw d;
      std::memcpy(&d, &b.ops[b.ops.size() - sizeof(d) / 4], sizeof(d));
      d.matrices[0] = (d.matrices[0] & ~0xFFu) | row;
      std::memcpy(&b.ops[b.ops.size() - sizeof(d) / 4], &d, sizeof(d));
      if (i == 11)
        b.Bp(0x41, b.bp[0x41] | 1u << 2);  // dither on: stays
    }
    b.Bp(0x41, b.bp[0x41] & ~(1u << 2));
    DisplayCopy(b, false, kBlack);
  };
  std::string error;
  re4gx::GxRenderer single, merged;
  Require(single.Init(1, &error), error.c_str());
  Require(merged.Init(1, &error), error.c_str());
  merged.SetMerge(true);
  Builder a, b, c;
  build(a);
  single.Run(a.Chunk());
  build(b);
  merged.Run(b.Chunk());
  const unsigned before = merged.Stats().mergeBatches;
  Check(merged.Prewarm(1e9) == false, "merged draws: Prewarm makes the programs the chunk wanted");
  build(c);
  const re4gx::GxStats was = merged.Stats();
  merged.Run(c.Chunk());
  const re4gx::GxStats &s = merged.Stats();
  const unsigned draws = s.draws - was.draws, taken = s.mergeTaken - was.mergeTaken,
                 calls = s.mergeBatches - was.mergeBatches;
  char what[160];
  std::snprintf(what, sizeof(what), "merged draws: none before the programs are made (%u)", before);
  Check(before == 0, what);
  std::snprintf(what, sizeof(what), "merged draws: 24 squares in %u draw calls (%u merged in %u)",
                draws - taken + calls, taken, calls);
  // runs of up to 10: 0-9, 10-11 (the dither stays after 11), 12-21, 22-23
  Check(draws == 24 && taken == 24 && calls == 4, what);
  bool same = true, right = true;
  for (unsigned i = 0; i < 24; i++) {
    const int x = static_cast<int>(i % 6) * 40 + 20, y = static_cast<int>(i / 6) * 40 + 20;
    const auto p = TexPixel(single.Xfb(nullptr, nullptr), x, y), q = TexPixel(merged.Xfb(nullptr, nullptr), x, y);
    same = same && p == q;
    right = right && Near(q, static_cast<int>(40 + i * 8), static_cast<int>(255 - i * 9), static_cast<int>((i * 37) & 255));
    for (const int dx : {-12, 12})
      same = same && TexPixel(single.Xfb(nullptr, nullptr), x + dx, y) == TexPixel(merged.Xfb(nullptr, nullptr), x + dx, y);
  }
  Check(right, "merged draws: each square at its matrix's place in its material colour");
  Check(same, "merged draws: the picture as with single draw calls");
  // off again: one by one
  merged.SetMerge(false);
  Builder e;
  build(e);
  const unsigned callsBefore = merged.Stats().mergeBatches;
  merged.Run(e.Chunk());
  Check(merged.Stats().mergeBatches == callsBefore, "merged draws: off, every draw on its own");
  Check(glGetError() == GL_NO_ERROR, "merged draws: no GL error");
  single.Release();
  merged.Release();
}

// The vertex ring (GxOptions::vertexRing, V0b of port/docs/vulkan-plan.md, 31.10.2026): 48 chunks of 300
// squares each, their places and colours different in every chunk, so the ring goes round its quarters
// many times; every 12th chunk three large draws more (180 000 vertices, 2.9 MB: more than a quarter of
// 2 MB), so it grows. Every picture as a renderer without the ring draws it (a buffer per chunk).
void TestVertexRing() {
  std::string error;
  re4gx::GxRenderer ring, plain;
  re4gx::GxOptions on, off;
  on.vertexRing = true;  // off by default (the app menu's switch)
  off.vertexRing = false;
  ring.SetOptions(on);
  plain.SetOptions(off);
  Require(ring.Init(1, &error), error.c_str());
  Require(plain.Init(1, &error), error.c_str());
  const auto build = [](Builder &b, unsigned n) {
    if (n == 0)
      Baseline(b);
    else
      b.flags = 0;
    DisplayCopy(b, true, kBlack);
    if (n % 12 == 11) {
      // three draws of 60 000 vertices of triangles without area, drawn below the squares
      std::vector<std::uint8_t> v;
      for (unsigned i = 0; i < 60000; i++)
        V(v, static_cast<float>(i % 600), static_cast<float>(i / 600), 0, kWhite);
      for (int k = 0; k < 3; k++)
        b.Draw(RE4_GX_V_COLOR0, 16, v, 60000, 0x90);
    }
    for (unsigned i = 0; i < 300; i++) {
      const float x = static_cast<float>((i * 7 + n * 13) % 40) * 16.0f, y = static_cast<float>((i + n) % 33) * 16.0f;
      const std::uint8_t c[4] = {static_cast<std::uint8_t>(i * 5 + n), static_cast<std::uint8_t>(255 - i),
                                 static_cast<std::uint8_t>(n * 9), 255};
      Quad(b, x + 2, y + 2, x + 14, y + 14, 0, c);
    }
    DisplayCopy(b, false, kBlack);
  };
  const re4gx::GxStats before = ring.Stats();
  bool same = true;
  unsigned chunks = 0;
  for (unsigned n = 0; n < 48; n++) {
    Builder a, b;
    build(a, n);
    build(b, n);
    ring.Run(a.Chunk());
    plain.Run(b.Chunk());
    chunks++;
    unsigned w = 0, h = 0;
    const GLuint ra = ring.Xfb(&w, &h), pa = plain.Xfb(nullptr, nullptr);
    std::vector<std::uint8_t> p(static_cast<std::size_t>(w) * h * 4), q(p.size());
    glBindFramebuffer(GL_FRAMEBUFFER, gReadFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ra, 0);
    glReadPixels(0, 0, static_cast<GLsizei>(w), static_cast<GLsizei>(h), GL_RGBA, GL_UNSIGNED_BYTE, p.data());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, pa, 0);
    glReadPixels(0, 0, static_cast<GLsizei>(w), static_cast<GLsizei>(h), GL_RGBA, GL_UNSIGNED_BYTE, q.data());
    same = same && w && p == q;
  }
  const re4gx::GxStats &s = ring.Stats();
  char what[160];
  std::snprintf(what, sizeof(what), "vertex ring: %u chunks went into it (%u), it grew for the large ones (%u), "
                "%u waits", chunks, s.ringChunks - before.ringChunks, s.ringGrows - before.ringGrows,
                s.ringWaits - before.ringWaits);
  std::fprintf(stderr, "  %s\n", what);
  // (RE4_GX_VERTEX_RING=0: all of gx_gl_check without the ring; then only the pictures are compared)
  const char *forcedOff = std::getenv("RE4_GX_VERTEX_RING");
  if (!(forcedOff && *forcedOff == '0'))
    Check(s.ringChunks - before.ringChunks == chunks && s.ringGrows - before.ringGrows >= 1, what);
  Check(plain.Stats().ringChunks == 0, "vertex ring: off, a buffer per chunk");
  Check(same, "vertex ring: every picture as with a buffer per chunk");
  Check(glGetError() == GL_NO_ERROR, "vertex ring: no GL error");
  ring.Release();
  plain.Release();
}

// The game's GXPeekZ (a torch's glow hides itself behind a wall by reading the depth around it): the
// core marks the chunk with BP 0x5B; at its display copy the depth goes, half the resolution, to the
// sink once the GPU is through (the next chunk). A quad at depth 0.5 on the left, cleared (far) elsewhere.
void TestDepthMap(re4gx::GxRenderer &r, bool viaDeferred) {
  (void) viaDeferred;
  std::vector<std::uint32_t> got;
  std::uint32_t serial = 0;
  r.SetDepthSink([&](const std::uint32_t *cells, std::uint32_t s) {
    got.assign(cells, cells + re4gx::GxRenderer::kDepthWidth * re4gx::GxRenderer::kDepthHeight);
    serial = s;
  });
  const unsigned before = r.Stats().depthSnapshots;
  {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    Quad(b, 0, 0, 320, 528, -0.5f, kRed);
    b.Bp(0x5B, 4242);  // the marker with the number of the picture
    DisplayCopy(b, false, kBlack);
    r.Run(b.Chunk());
  }
  Check(r.Stats().depthSnapshots == before + 1, "depth map: the marked picture is taken");
  for (int i = 0; i < 5 && got.empty(); i++) { // the next chunks hand it over once the GPU is through
    Builder b;
    Baseline(b);
    DisplayCopy(b, false, kBlack);
    r.Run(b.Chunk());
  }
  Check(!got.empty() && serial == 4242, "depth map: delivered to the sink with the number of the picture that peeked");
  if (!got.empty()) {
    const std::uint32_t half = 8388607, far = 16777215;
    const std::uint32_t left = got[60 * re4gx::GxRenderer::kDepthWidth + 50];
    const std::uint32_t right = got[60 * re4gx::GxRenderer::kDepthWidth + 250];
    Check(left + 64 >= half && left <= half + 64, "depth map: the quad's depth (about 0.5) at the cell");
    Check(right == far, "depth map: cleared depth reads far (0xFFFFFF)");
  }
  // an unmarked picture takes none
  const unsigned snapshots = r.Stats().depthSnapshots;
  {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    Quad(b, 0, 0, 320, 528, -0.5f, kRed);
    DisplayCopy(b, false, kBlack);
    r.Run(b.Chunk());
  }
  Check(r.Stats().depthSnapshots == snapshots, "depth map: a picture without the marker takes none");
  r.SetDepthSink(nullptr);
}

// FXAA (the app menu's switch): the display copy goes through one more pass. A red triangle on blue has
// a hard slanted edge; with FXAA the shown picture has in-between colours along it, flat areas and the
// EFB stay as they are, and switched off the picture is the plain copy again.
void TestFxaa(re4gx::GxRenderer &r) {
  auto scene = [&]() {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlue);
    std::vector<std::uint8_t> v;
    V(v, 200, 100, 0, kRed);
    V(v, 300, 160, 0, kRed);
    V(v, 200, 160, 0, kRed);
    b.Draw(RE4_GX_V_COLOR0, 16, v, 3);
    DisplayCopy(b, false, kBlue);
    r.Run(b.Chunk());
  };
  auto between = [&](GLuint xfb) {
    int n = 0;
    const int f = r.Scale();
    for (int x = 200; x < 300; x++) {
      const int y = 100 + (x - 200) * 60 / 100; // on the edge
      for (int dy = -1; dy <= 1; dy++) {
        auto px = TexPixel(xfb, x * f, (y + dy) * f);
        n += px[0] > 20 && px[0] < 235 && px[2] > 20 && px[2] < 235;
      }
    }
    return n;
  };
  scene();
  GLuint plain = r.Xfb(nullptr, nullptr);
  const int hard = between(plain);
  const unsigned before = r.Stats().fxaaPasses;
  r.SetFxaa(true);
  scene();
  GLuint smooth = r.Xfb(nullptr, nullptr);
  Check(r.Stats().fxaaPasses == before + 2, "FXAA: one pass per display copy (the scene has two)");
  Check(smooth != plain && smooth != 0, "FXAA: the shown picture is the smoothed copy");
  Check(between(smooth) > hard + 20, "FXAA: the slanted edge gets in-between colours");
  Check(Near(TexPixel(smooth, 100 * r.Scale(), 300 * r.Scale()), 0, 0, 255), "FXAA: a flat area stays as it is");
  Check(Near(TexPixel(smooth, 220 * r.Scale(), 155 * r.Scale()), 255, 0, 0), "FXAA: inside the shape stays red");
  r.SetFxaa(false);
  scene();
  Check(r.Xfb(nullptr, nullptr) == plain, "FXAA: off, the plain display copy is shown again");
}

// Original TV filter (the app menu's switch): the display copy takes the copy filter's vertical taps (the
// NTSC deflicker filter 8 8 10 12 10 8 8: the line above 16/64, the line 32/64, the line below 16/64), one
// original line apart at any scale. A red line one original line tall on blue: switched off it stays one
// line, switched on its neighbours get a quarter of its red and it keeps half.
void TestTvFilter(re4gx::GxRenderer &r) {
  auto scene = [&]() {
    Builder b;
    Baseline(b);
    b.Bp(0x53, 8u | 8u << 6 | 10u << 12 | 12u << 18);
    b.Bp(0x54, 10u | 8u << 6 | 8u << 12);
    DisplayCopy(b, true, kBlue);
    std::vector<std::uint8_t> v;
    V(v, 100, 200, 0, kRed);
    V(v, 300, 200, 0, kRed);
    V(v, 100, 201, 0, kRed);
    V(v, 300, 200, 0, kRed);
    V(v, 300, 201, 0, kRed);
    V(v, 100, 201, 0, kRed);
    b.Draw(RE4_GX_V_COLOR0, 16, v, 6);
    DisplayCopy(b, false, kBlue);
    r.Run(b.Chunk());
    return r.Xfb(nullptr, nullptr);
  };
  const int f = r.Scale();
  const auto red = [&](GLuint xfb, int y) { return static_cast<int>(TexPixel(xfb, 200 * f, y * f)[0]); };
  GLuint xfb = scene();
  const int offAbove = red(xfb, 199), offAt = red(xfb, 200), offBelow = red(xfb, 201);
  r.SetTvFilter(true);
  xfb = scene();
  const int onAbove = red(xfb, 199), onAt = red(xfb, 200), onBelow = red(xfb, 201);
  r.SetTvFilter(false);
  std::fprintf(stderr, "  TV filter: red above/at/below off %d %d %d, on %d %d %d\n", offAbove, offAt, offBelow, onAbove,
               onAt, onBelow);
  Check(offAbove < 10 && offAt > 245 && offBelow < 10, "TV filter: off, the line stays one line");
  Check(onAbove > 50 && onAbove < 80 && onAt > 115 && onAt < 140 && onBelow > 50 && onBelow < 80,
        "TV filter: on, a quarter above and below, half on the line (the taps 16 32 16 of 64)");
  xfb = scene();
  Check(red(xfb, 199) < 10, "TV filter: off again, the line is sharp");
}

// The game's depth of field (filter01.cpp) copies the picture at half size with the copy filter 32 0 0 0 0 0 32
// (only the lines above and below) and draws the copy back over the scene. On the GameCube that copy is soft;
// until 0.99.7 it stayed sharp at a higher scale (its 2x2 box was the app's own texels, the filter left out) and
// showed as a second, shifted picture ("ghosting", 0.99.8). A red stripe (columns 200..209) on blue, copied that
// way and drawn back with linear filtering: at scale 1 and 4 the column left of the stripe gets some of its red
// (at 4 within reach of the GameCube's two pixels, not only the app's last texel), columns further out stay blue.
void TestBlurCopy() {
  for (int scale : {1, 4}) {
    re4gx::GxRenderer r;
    std::string error;
    Require(r.Init(scale, &error), error.c_str());
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlue);
    Quad(b, 200, 0, 210, 448, 0, kRed);
    b.Bp(0x53, 32u);          // copy filter: the line above (tap 0)
    b.Bp(0x54, 32u << 12);    // and the line below (tap 6), nothing on the line itself
    b.Bp(0x49, 0);
    b.Bp(0x4A, 511 | 447u << 10);
    b.Bp(0x4D, 32);
    b.Bp(0x4B, 0x400000 >> 5);
    b.Bp(0x52, 6u << 4 | 2u << 15 | 1u << 9);  // RGBA8 to a texture, half size: 256 x 224
    b.Bp(0x53, 0);
    b.Bp(0x54, 0);
    b.Bp(0x4A, 639 | 527u << 10);
    b.Bp(0x00, 1u | 1u << 4);
    b.Xf(0x103F, {1});
    b.Xf(0x1040, {5u << 7});
    b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
    b.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);
    b.Bp(0x80, 1u << 4 | 1u << 5);  // clamp, linear (GXInitTexObjLOD 1, 1 of the game)
    b.Bp(0x84, 0);
    b.Bp(0x88, 255 | 223 << 10 | 6u << 20);
    b.Bp(0x30, 255);
    b.Bp(0x31, 223);
    b.Texture(0, 0x400000ull | 1ull << 32, RE4_GX_TEX_COPY, 0x400000, 256, 224, 6, {});
    std::vector<std::uint8_t> v;
    VT(v, 0, 0, 0, kWhite, 0, 0);
    VT(v, 512, 0, 0, kWhite, 1, 0);
    VT(v, 512, 448, 0, kWhite, 1, 1);
    VT(v, 0, 448, 0, kWhite, 0, 1);
    b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
    r.Run(b.Chunk());
    // the device pixel two texels (at scale 4: half a GameCube pixel) left of the stripe, one inside it, one far out
    const int y = 200 * scale, edge = 200 * scale;
    const int beside = EfbPixel(r, edge - (scale > 1 ? 2 : 1), y)[0], inside = EfbPixel(r, 205 * scale, y)[0];
    const int far = EfbPixel(r, 190 * scale, y)[0];
    std::fprintf(stderr, "  blur copy at scale %d: red beside the stripe %d, inside %d, far out %d\n", scale, beside,
                 inside, far);
    const std::string at = " (scale " + std::to_string(scale) + ")";
    Check(beside > 40 && beside < 200, ("blur copy: the stripe's edge soft as on the GameCube" + at).c_str());
    Check(inside > 150, ("blur copy: inside the stripe red" + at).c_str());
    Check(far < 10, ("blur copy: columns further out stay blue" + at).c_str());
    Check(glGetError() == GL_NO_ERROR, ("blur copy: no GL error" + at).c_str());
    r.Release();
  }
}

// Sharpen (the app menu's filter, 08.11.2026): a grey band (160) on grey (100), softened by the TV filter (its rows
// above and below get in-between greys). Strong: the in-between rows move away from the middle (the edge gets
// steeper), every texel stays within the two greys (no seams), flat parts stay as they are, one pass per display
// copy. A movie's chunk (RE4_GX_CHUNK_MOVIE) and the rows outside the shown ones (SetShownRows) stay as they are.
// Off again: the plain copy.
void TestSharpen(re4gx::GxRenderer &r) {
  const std::uint8_t kDark[4] = {100, 100, 100, 255}, kLight[4] = {160, 160, 160, 255};
  auto scene = [&](std::uint32_t flags) {
    Builder b;
    Baseline(b);
    b.flags |= flags;
    b.Bp(0x53, 8u | 8u << 6 | 10u << 12 | 12u << 18);
    b.Bp(0x54, 10u | 8u << 6 | 8u << 12);
    DisplayCopy(b, true, kDark);
    Quad(b, 100, 200, 300, 260, 0, kLight);
    Quad(b, 100, 20, 300, 40, 0, kLight);  // above the rows shown in the 16:9 formats (56..392)
    DisplayCopy(b, false, kDark);
    r.Run(b.Chunk());
    return r.Xfb(nullptr, nullptr);
  };
  const int f = r.Scale();
  const auto grey = [&](GLuint xfb, int y) { return static_cast<int>(TexPixel(xfb, 200 * f, y)[0]); };
  // how far the texels around an edge (rows from..to of the game) are from the middle grey, and whether all stay
  // within the two greys
  const auto steep = [&](GLuint xfb, int from, int to, bool *inside) {
    int sum = 0;
    for (int y = from * f; y < to * f; y++) {
      const int v = grey(xfb, y);
      sum += std::abs(v - 130);
      if (v < 99 || v > 161)
        *inside = false;
    }
    return sum;
  };
  r.SetTvFilter(true);
  GLuint xfb = scene(0);
  const GLuint plain = xfb;
  bool inside = true;
  const int offEdge = steep(xfb, 196, 204, &inside), offTop = grey(xfb, 19 * f);
  const unsigned before = r.Stats().sharpenPasses;
  r.SetSharpen(2);
  r.SetShownRows(56, 392);
  xfb = scene(0);
  const int onEdge = steep(xfb, 196, 204, &inside), onTop = grey(xfb, 19 * f);
  std::fprintf(stderr, "  sharpen: the band's edge %d -> %d from the middle grey; row 19 (not shown) %d -> %d\n",
               offEdge, onEdge, offTop, onTop);
  Check(r.Stats().sharpenPasses == before + 2, "sharpen: one pass per display copy (the scene has two)");
  Check(xfb != plain && xfb != 0, "sharpen: the shown picture is the sharpened copy");
  Check(onEdge > offEdge + 2, "sharpen: the softened edge gets steeper");
  Check(inside, "sharpen: no texel beyond the two greys (no seams)");
  Check(Near(TexPixel(xfb, 100 * f, 300 * f), 100, 100, 100, 1) && Near(TexPixel(xfb, 200 * f, 230 * f), 160, 160, 160, 1),
        "sharpen: flat parts stay as they are");
  Check(onTop == offTop, "sharpen: the rows outside the shown ones are copied as they are");
  xfb = scene(RE4_GX_CHUNK_MOVIE);
  Check(r.Stats().sharpenPasses == before + 2 && xfb == plain, "sharpen: a movie's pictures stay as they are");
  r.SetSharpen(0);
  r.SetShownRows(0, 1 << 16);
  xfb = scene(0);
  Check(xfb == plain && steep(xfb, 196, 204, &inside) == offEdge, "sharpen: off again, the plain display copy");
  r.SetTvFilter(false);
}

// Colour and CRT (0.99.9): grey around an orange band and a black square. Colour "Warm film, Strong": one pass per
// display copy, the orange warmer (red up, blue down), black stays black; "Survival horror, Strong": the orange
// paler; off again the plain copy. CRT "Strong": the XFB stays as it is, the CRT's pictures once per display copy;
// the screen (three screen pixels a game line) has dark gaps between the lines in the grey, its corner is black
// (rounded); off again the plain screen, byte for byte.
void TestCrtColour(re4gx::GxRenderer &r) {
  const std::uint8_t kGrey[4] = {128, 128, 128, 255}, kOrange[4] = {200, 120, 40, 255}, kBlack[4] = {0, 0, 0, 255};
  auto scene = [&]() {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kGrey);
    Quad(b, 100, 200, 300, 260, 0, kOrange);
    Quad(b, 400, 300, 500, 350, 0, kBlack);
    DisplayCopy(b, false, kGrey);
    r.Run(b.Chunk());
    return r.Xfb(nullptr, nullptr);
  };
  const int f = r.Scale();
  const GLuint plain = scene();
  const std::vector<std::uint8_t> orange = TexPixel(plain, 200 * f, 230 * f);
  const int W = 1792, H = 1344;  // 448 lines: three screen pixels each
  std::vector<std::uint8_t> plainScreen, screen;
  Require(r.ReadPresented(W, H, 0, 0, W, H, 0, 0, &plainScreen), "CRT: the plain screen read back");
  // colour
  unsigned before = r.Stats().colourPasses;
  r.SetColour(1, 2);
  GLuint xfb = scene();
  const std::vector<std::uint8_t> warm = TexPixel(xfb, 200 * f, 230 * f), warmGrey = TexPixel(xfb, 50 * f, 50 * f);
  std::fprintf(stderr, "  colour: orange %d,%d,%d -> warm film %d,%d,%d; grey -> %d,%d,%d\n", orange[0], orange[1],
               orange[2], warm[0], warm[1], warm[2], warmGrey[0], warmGrey[1], warmGrey[2]);
  Check(r.Stats().colourPasses == before + 2 && xfb != plain, "colour: one pass per display copy, shown");
  Check(warm[0] > orange[0] && warm[2] < orange[2], "colour: warm film makes the orange warmer");
  Check(warmGrey[0] > warmGrey[2], "colour: warm film warms the grey");
  Check(Near(TexPixel(xfb, 450 * f, 320 * f), 0, 0, 0, 1), "colour: black stays black");
  r.SetColour(2, 2);
  xfb = scene();
  const std::vector<std::uint8_t> pale = TexPixel(xfb, 200 * f, 230 * f);
  std::fprintf(stderr, "  colour: survival horror %d,%d,%d\n", pale[0], pale[1], pale[2]);
  Check(pale[0] - pale[2] < (orange[0] - orange[2]) / 2, "colour: survival horror makes the orange paler");
  Check(Near(TexPixel(xfb, 450 * f, 320 * f), 0, 0, 0, 1), "colour: black stays black (survival horror)");
  r.SetColour(0, 1);
  xfb = scene();
  Check(xfb == plain, "colour: off again, the plain display copy");
  // CRT
  before = r.Stats().crtPasses;
  r.SetCrt(2);
  xfb = scene();
  Check(r.Stats().crtPasses == before + 2 && xfb == plain, "CRT: its pictures once per display copy, the XFB as it is");
  Require(r.ReadPresented(W, H, 0, 0, W, H, 0, 0, &screen), "CRT: the screen read back");
  // the grey at game x 128, around game line 112: the brightest and darkest of the screen rows of three lines
  int lo = 255, hi = 0;
  for (int y = 112 * 3 - 4; y < 112 * 3 + 5; y++) {
    const int v = screen[(static_cast<std::size_t>(y) * W + W / 5) * 4 + 1];
    lo = std::min(lo, v);
    hi = std::max(hi, v);
  }
  std::fprintf(stderr, "  CRT: the grey between %d and %d across three lines; the corner %d\n", lo, hi, screen[1]);
  Check(hi - lo > 30, "CRT: dark gaps between the game lines");
  Check(screen[0] == 0 && screen[1] == 0 && screen[2] == 0, "CRT: the corner black (rounded, curved)");
  Check(screen != plainScreen, "CRT: the screen differs");
  r.SetCrt(0);
  scene();
  Require(r.ReadPresented(W, H, 0, 0, W, H, 0, 0, &screen), "CRT: the screen read back again");
  Check(screen == plainScreen, "CRT: off again, the plain screen");
}

// PSone demake: a square of an in-between colour from x 101 on. Off: x 100 is the blue around it, x 101 and 102
// the square. On: one colour per cell of two game pixels, the mean of its game pixels: x 100 and 101 share the
// cell of x 100 (half blue, half the square), x 102 and 103 the square's; each channel one of the 32 levels of
// 15-bit colour. Off again, the square from x 101 as before.
void TestPsx(re4gx::GxRenderer &r) {
  const std::uint8_t kMid[4] = {100, 150, 200, 255};
  auto scene = [&]() {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlue);
    Quad(b, 101, 100, 300, 200, 0, kMid);
    DisplayCopy(b, false, kBlue);
    r.Run(b.Chunk());
    return r.Xfb(nullptr, nullptr);
  };
  const int f = r.Scale();
  auto at = [&](GLuint xfb, int x) { return TexPixel(xfb, x * f, 150 * f); };
  auto level = [](int v) { return std::abs(std::lround(v * 31.0 / 255.0) * 255.0 / 31.0 - v) <= 1.0; };
  auto same = [](const std::vector<std::uint8_t> &a, const std::vector<std::uint8_t> &b) {
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
  };
  GLuint xfb = scene();
  const auto off100 = at(xfb, 100), off101 = at(xfb, 101);
  r.SetPsx(true);
  xfb = scene();
  const auto on100 = at(xfb, 100), on101 = at(xfb, 101), on102 = at(xfb, 102), on103 = at(xfb, 103);
  r.SetPsx(false);
  Check(Near(off100, 0, 0, 255) && Near(off101, 100, 150, 200), "PSone demake: off, the square from x 101");
  const bool cells = same(on100, on101) && Near(on100, 50, 75, 228, 12) && same(on102, on103) &&
                     Near(on102, 100, 150, 200, 8);
  Check(cells, "PSone demake: on, cells of two game pixels, the mean of their pixels");
  const bool levels = level(on102[0]) && level(on102[1]) && level(on102[2]);
  Check(levels, "PSone demake: on, 15-bit colour levels");
  if (!cells || !levels)
    Print("100", on100), Print("101", on101), Print("102", on102), Print("103", on103);
  xfb = scene();
  Check(Near(at(xfb, 101), 100, 150, 200), "PSone demake: off again, the picture as before");
}

// Frame skip: a chunk that is not drawn (the renderer is behind and the next chunk is there). The state
// it carries is applied, the EFB cleared as its display copy would, the shown picture stays; the rules
// for when it may be skipped.
void TestFrameSkip(re4gx::GxRenderer &r) {
  // the picture before: red on the EFB, which stays (no clear)
  {
    Builder z;
    Baseline(z);
    Quad(z, 0, 0, 320, 264, 0, kRed);
    DisplayCopy(z, false, kBlack);
    r.Run(z.Chunk());
  }
  GLuint xfb = r.Xfb(nullptr, nullptr);
  Check(Near(TexPixel(xfb, 100, 100), 255, 0, 0), "frame skip: the picture before is red");
  Builder a, b;
  a.flags = RE4_GX_CHUNK_XFB;
  Quad(a, 0, 0, 640, 528, 0, kGreen);
  DisplayCopy(a, true, kBlack);
  b.flags = RE4_GX_CHUNK_XFB;
  Quad(b, 400, 300, 500, 400, 0, kBlue);
  DisplayCopy(b, true, kBlack);
  Check(r.CanSkip(a.Chunk(), b.Chunk()), "frame skip: a plain chunk may be skipped");
  const unsigned skipped = r.Stats().skippedChunks, shown = r.Stats().displayCopies;
  r.Skip(a.Chunk());
  Check(r.Stats().skippedChunks == skipped + 1 && r.Stats().displayCopies == shown, "frame skip: no display copy made");
  Check(Near(TexPixel(r.Xfb(nullptr, nullptr), 100, 100), 255, 0, 0), "frame skip: the picture shown stays");
  r.Run(b.Chunk());
  xfb = r.Xfb(nullptr, nullptr);
  Check(Near(TexPixel(xfb, 450, 350), 0, 0, 255), "frame skip: the next chunk draws as usual");
  Check(Near(TexPixel(xfb, 600, 500), 0, 0, 0), "frame skip: the skipped chunk's draws are left out");
  Check(Near(TexPixel(xfb, 100, 100), 0, 0, 0), "frame skip: the EFB was cleared (the red before is gone)");
  // the rules
  Builder reset;
  Baseline(reset);
  DisplayCopy(reset, true, kBlack);
  Check(!r.CanSkip(reset.Chunk(), b.Chunk()), "frame skip: a chunk that starts over is not skipped");
  Builder held;
  held.flags = RE4_GX_CHUNK_XFB | RE4_GX_CHUNK_HOLD;
  DisplayCopy(held, true, kBlack);
  Check(!r.CanSkip(held.Chunk(), b.Chunk()), "frame skip: a held picture is not skipped");
  Builder noCopy;
  noCopy.flags = 0; // not a chunk that ends with a display copy
  Quad(noCopy, 0, 0, 10, 10, 0, kRed);
  Check(!r.CanSkip(noCopy.Chunk(), b.Chunk()), "frame skip: a chunk without a display copy is not skipped");
  // an EFB copy for a texture in `a`
  auto copyTo = [](Builder &c, unsigned dest) {
    c.Bp(0x49, 0);
    c.Bp(0x4A, 31 | 31u << 10);
    c.Bp(0x4D, 32);
    c.Bp(0x4B, dest >> 5);
    c.Bp(0x52, 6u << 4 | 2u << 15);
    c.Bp(0x4A, 639 | 527u << 10);
  };
  Builder withCopy;
  withCopy.flags = RE4_GX_CHUNK_XFB;
  copyTo(withCopy, 0x300000);
  DisplayCopy(withCopy, true, kBlack);
  Check(!r.CanSkip(withCopy.Chunk(), b.Chunk()), "frame skip: a texture copy the next chunk may read is not skipped");
  Builder overwrites;
  overwrites.flags = RE4_GX_CHUNK_XFB;
  copyTo(overwrites, 0x300000);
  Quad(overwrites, 0, 0, 10, 10, 0, kRed);
  DisplayCopy(overwrites, true, kBlack);
  Check(r.CanSkip(withCopy.Chunk(), overwrites.Chunk()), "frame skip: the next chunk copies there before it draws");
  Builder readsFirst;
  readsFirst.flags = RE4_GX_CHUNK_XFB;
  readsFirst.Texture(0, 0x300000ull | 1ull << 32, RE4_GX_TEX_COPY, 0x300000, 32, 32, 6, {});
  copyTo(readsFirst, 0x300000);
  DisplayCopy(readsFirst, true, kBlack);
  Check(!r.CanSkip(withCopy.Chunk(), readsFirst.Chunk()), "frame skip: the next chunk reads the copy first");
  // as in a room: the next chunk draws its scene (no map holds the copy) and copies afterwards (the
  // shadows, the depth of field): skipped (until 26.10.2026 any draw before the copy refused it)
  Builder drawsThenCopies;
  drawsThenCopies.flags = RE4_GX_CHUNK_XFB;
  Quad(drawsThenCopies, 0, 0, 10, 10, 0, kRed);
  copyTo(drawsThenCopies, 0x300000);
  DisplayCopy(drawsThenCopies, true, kBlack);
  Check(r.CanSkip(withCopy.Chunk(), drawsThenCopies.Chunk()),
        "frame skip: the next chunk draws without the copy, then copies there: skipped");
  // `a` binds its copy to map 0 and draws with it; `b` draws with map 0 sampled (still the copy) first
  Builder usesCopy;
  usesCopy.flags = RE4_GX_CHUNK_XFB;
  copyTo(usesCopy, 0x300000);
  usesCopy.Texture(0, 0x300000ull | 1ull << 32, RE4_GX_TEX_COPY, 0x300000, 32, 32, 6, {});
  DisplayCopy(usesCopy, true, kBlack);
  Builder samplesMap0;
  samplesMap0.flags = RE4_GX_CHUNK_XFB;
  samplesMap0.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);  // stage 0 samples map 0
  Quad(samplesMap0, 0, 0, 10, 10, 0, kRed);
  copyTo(samplesMap0, 0x300000);
  DisplayCopy(samplesMap0, true, kBlack);
  Check(!r.CanSkip(usesCopy.Chunk(), samplesMap0.Chunk()),
        "frame skip: the next chunk samples a map that still holds the copy: not skipped");
  Builder neverCopies;
  neverCopies.flags = RE4_GX_CHUNK_XFB;
  Quad(neverCopies, 0, 0, 10, 10, 0, kRed);
  DisplayCopy(neverCopies, true, kBlack);
  Check(!r.CanSkip(withCopy.Chunk(), neverCopies.Chunk()),
        "frame skip: the next chunk does not copy there again (a later one may read it): not skipped");
}

// Auto in the app menu: the EFB scale changes between two Runs (GxRenderer::Rescale). At scale 2 a
// red EFB copy is made and drawn as a texture; at scale 1 and then 3 a chunk draws with map 0 still
// bound to that copy (no new texture load): the copy came along, scaled, and the display copy has
// the new size.
void TestRescale() {
  re4gx::GxRenderer r;
  std::string error;
  Require(r.Init(2, &error), error.c_str());
  auto textured = [](Builder &b, bool load) {
    b.Bp(0x00, 1u | 1u << 4);
    b.Xf(0x103F, {1});
    b.Xf(0x1040, {5u << 7});
    b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
    b.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);
    b.Bp(0x88, 31 | 31 << 10 | 6u << 20);
    b.Bp(0x30, 31);
    b.Bp(0x31, 31);
    if (load)
      b.Texture(0, 0x200000ull | 1ull << 32, RE4_GX_TEX_COPY, 0x200000, 32, 32, 6, {});
    std::vector<std::uint8_t> v;
    VT(v, 300, 300, 0, kWhite, 0, 0);
    VT(v, 340, 300, 0, kWhite, 1, 0);
    VT(v, 340, 340, 0, kWhite, 1, 1);
    VT(v, 300, 340, 0, kWhite, 0, 1);
    b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
    b.Bp(0x49, 0);
    b.Bp(0x4A, 639 | 527u << 10);
    DisplayCopy(b, false, kBlack);
  };
  {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    Quad(b, 0, 0, 32, 32, 0, kRed);
    b.Bp(0x49, 0);
    b.Bp(0x4A, 31 | 31u << 10);
    b.Bp(0x4D, 32);
    b.Bp(0x4B, 0x200000 >> 5);
    b.Bp(0x52, 6u << 4 | 2u << 15); // RGBA8 to a texture
    b.Bp(0x4A, 639 | 527u << 10);
    textured(b, true);
    r.Run(b.Chunk());
  }
  Check(Near(TexPixel(r.Xfb(nullptr, nullptr), 640, 640), 255, 0, 0), "rescale: the copy drawn at scale 2");
  for (int scale : {1, 3}) {
    r.Rescale(scale);
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlue);
    textured(b, false);
    r.Run(b.Chunk());
    unsigned w = 0, h = 0;
    const GLuint xfb = r.Xfb(&w, &h);
    const std::string at = "rescale to " + std::to_string(scale);
    Check(r.Scale() == scale, (at + ": the renderer's scale").c_str());
    // (outside a smaller texture the read gives no blue)
    Check(w == 640 && h == 528 && Near(TexPixel(xfb, static_cast<int>(w) * scale - 4, static_cast<int>(h) * scale - 4), 0, 0, 255),
          (at + ": the display copy has the new size").c_str());
    Check(Near(TexPixel(xfb, 320 * scale, 320 * scale), 255, 0, 0), (at + ": the copy still bound, scaled along").c_str());
    Check(Near(TexPixel(xfb, 100 * scale, 400 * scale), 0, 0, 255), (at + ": the clear colour elsewhere").c_str());
  }
  // the menu's in-between levels (1.5x, 2.5x: in halves 3, 5): the EFB 960 x 792 and 1600 x 1320
  for (int halves : {3, 5}) {
    r.RescaleHalves(halves);
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlue);
    textured(b, false);
    r.Run(b.Chunk());
    unsigned w = 0, h = 0;
    const GLuint xfb = r.Xfb(&w, &h);
    const std::string at = "rescale to " + std::to_string(halves) + " halves";
    Check(r.Halves() == halves && r.Scale() == halves / 2, (at + ": the renderer's level").c_str());
    Check(w == 640 && h == 528 &&
              Near(TexPixel(xfb, static_cast<int>(w) * halves / 2 - 4, static_cast<int>(h) * halves / 2 - 4), 0, 0, 255),
          (at + ": the display copy has the new size").c_str());
    Check(Near(TexPixel(xfb, 320 * halves / 2, 320 * halves / 2), 255, 0, 0),
          (at + ": the copy still bound, scaled along").c_str());
    Check(Near(TexPixel(xfb, 100 * halves / 2, 400 * halves / 2), 0, 0, 255), (at + ": the clear colour elsewhere").c_str());
  }
  {
    // at 1.5x a copy at an odd place and of an odd size (its texture Hi(w) pixels, the source read exactly)
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    Quad(b, 0, 0, 640, 528, 0, kRed);
    b.Bp(0x49, 33 | 17u << 10);
    b.Bp(0x4A, 30 | 30u << 10);  // 31 x 31 at (33, 17)
    b.Bp(0x4D, 32);
    b.Bp(0x4B, 0x210000 >> 5);
    b.Bp(0x52, 6u << 4 | 2u << 15);
    b.Bp(0x49, 0);
    b.Bp(0x4A, 639 | 527u << 10);
    DisplayCopy(b, false, kBlack);
    r.Run(b.Chunk());
    Check(Near(TexPixel(r.Xfb(nullptr, nullptr), 480, 396), 255, 0, 0), "1.5x: an odd copy, the picture still drawn");
  }
  Check(r.Stats().rescales == 4, "rescale: counted");
  Check(glGetError() == GL_NO_ERROR, "rescale: no GL error");
  r.Release();
}

// The pictures' cadence (picture_cadence.h): 30 pictures a second on 60 Hz, all 2 vsyncs, 0 % off; on 89.4 Hz with
// the game's own clock (59.94 / 2 a second) mostly 3 vsyncs and now and then 2 (the picture early by a vsync);
// 60 FPS on 90 Hz: 1 and 2 vsyncs by turns, half of them off; a pause starts over.
// 0.99.12: the steady rhythm (picture_cadence.h PictureHold). The report's phone at 30 game pictures a second on
// 60.1 Hz: each picture done 1.6 .. 2.4 vsyncs after its frame began (the game's thread at 76 %, the GPU after it),
// so its first vsync is 2 or 3 after the frame's start and the screen shows 1, 2 and 3 vsyncs a picture. The render
// thread draws at every vsync: without the hold the newest picture at once; with it a picture one vsync after the
// last waits one more (and is never held twice). Returns the line of PictureCadence and the pictures held.
// 1.0.0: `period` and `per` (vsyncs a game picture is) for the 90 Hz screen (11098779 ns, 3).
static std::string HoldRun(bool hold, double from, double to, unsigned *held, unsigned *shownOut, double *lagOut,
                           long long period = 16638935 /* 60.1 Hz */, int per = 2) {
  const long long start = 1000000000LL;
  re4gx::PictureCadence cadence;
  re4gx::PictureHold steady;
  unsigned seed = 12345, shown = 0;
  double lag = 0.0;  // vsyncs a picture waited after it was ready, summed
  std::vector<long long> ready;
  for (int k = 0; k < 330; k++) {
    seed = seed * 1103515245u + 12345u;
    const double r = from + (to - from) * ((seed >> 8) & 0xFFFF) / 65535.0;
    ready.push_back(start + static_cast<long long>(per) * k * period + static_cast<long long>(r * period));
  }
  std::size_t next = 0;
  bool pending = false;  // a picture held back, drawn at the next vsync
  std::string line, last;
  for (long long v = start; v < start + (340LL * per + 20) * period && next < ready.size(); v += period) {
    bool draw = false;
    if (pending) {
      draw = true;
      pending = false;
    } else if (ready[next] <= v) {
      if (hold && steady.Wait(v, period))
        pending = true;
      else
        draw = true;
    }
    if (draw) {
      lag += static_cast<double>(v - ready[next]) / period;
      next++;
      shown++;
      steady.Shown(v);
      if (cadence.Note(v, period, 1e9 / static_cast<double>(period), &line)) last = line;
    }
  }
  *held = steady.held;
  *shownOut = shown;
  *lagOut = shown ? lag / shown : 0.0;
  return last;
}

// Frame skip "Auto" (1.1.0, picture_cadence.h AutoSkip): on after about half a second under 30, off after two seconds
// at full pace, nothing at an even 30, a room's load pause keeps the state
void TestAutoSkip() {
  re4gx::AutoSkip a;
  double t = 0.0;
  unsigned seq = 0, changes = 0;
  // 3 s at an even 30 (the Retroid): never on
  for (int i = 0; i < 90; i++, t += 1.0 / 30, seq++)
    changes += a.Note(t, seq);
  Check(!a.on && changes == 0, "auto frame skip: an even 30 a second: never on");
  // a little jitter (32.0 / 34.6 ms in turn; its first picture one late, 67 ms after the last): still never on
  for (int i = 0; i < 90; i++, seq++) {
    t += i % 2 ? 0.0320 : 0.0346;
    changes += a.Note(t, seq);
  }
  Check(!a.on && changes == 0, "auto frame skip: 30 a second with jitter and one late picture: never on");
  // one late picture now and then (every 20th 67 ms): never on
  for (int i = 0; i < 120; i++, seq++) {
    t += i % 20 == 19 ? 2.0 / 30 : 1.0 / 30;  // (the late one: its number the next, no chunk left out)
    changes += a.Note(t, seq);
  }
  Check(!a.on && changes == 0, "auto frame skip: a single late picture now and then: never on");
  // the game at 24 a second (the user's Helio G85 in r105): on within about 0.6 s
  const double slowFrom = t;
  double onAt = -1.0;
  for (int i = 0; i < 48; i++, seq++) {
    t += 1.0 / 24;
    if (a.Note(t, seq) && a.on && onAt < 0)
      onAt = t;
  }
  std::fprintf(stderr, "  auto frame skip: on %.2f s after the game fell to 24 a second\n", onAt - slowFrom);
  Check(a.on && onAt > 0 && onAt - slowFrom <= 0.7, "auto frame skip: 24 a second: on within 0.7 s");
  // back at 30: off after about 2 s, not before
  const double fullFrom = t;
  double offAt = -1.0;
  for (int i = 0; i < 120; i++, seq++) {
    t += 1.0 / 30;
    if (a.Note(t, seq) && !a.on && offAt < 0)
      offAt = t;
  }
  std::fprintf(stderr, "  auto frame skip: off %.2f s after the game was back at 30\n", offAt - fullFrom);
  Check(!a.on && offAt - fullFrom >= 2.0 && offAt - fullFrom <= 3.0, "auto frame skip: back at 30: off after 2-3 s");
  // pictures the game left out count by their numbers: 20 chunks a second, every second number missing (40 game
  // pictures' worth, the skip working): not "slow"
  for (int i = 0; i < 30; i++, seq++)
    a.Note(t += 1.0 / 24, seq);
  Check(a.on, "auto frame skip: on again at 24");
  for (int i = 0; i < 90; i++) {
    t += 1.0 / 15;
    seq += 2;
    a.Note(t, seq);
  }
  Check(!a.on, "auto frame skip: the numbers of pictures left out count: off at full pace");
  // a room's load (2 s without chunks) and one slow chunk after it: no switch
  changes = a.ons + a.offs;
  t += 2.0;
  a.Note(t, seq++);
  for (int i = 0; i < 60; i++, seq++)
    a.Note(t += 1.0 / 30, seq);
  Check(!a.on && a.ons + a.offs == changes, "auto frame skip: a load pause switches nothing");
  // (1.1.0, two steps) the game at 26 a second (a processor a little too slow): the renderer's only, for good
  for (int i = 0; i < 26 * 5; i++, seq++)
    a.Note(t += 1.0 / 26, seq);
  Check(a.on && !a.cpu, "auto frame skip: 26 a second: the renderer's frame skip, not the game's");
  // at 21 a second: the game's own after about two seconds more
  const double deepFrom = t;
  double cpuAt = -1.0;
  for (int i = 0; i < 21 * 4; i++, seq++)
    if (a.Note(t += 1.0 / 21, seq) && a.cpu && cpuAt < 0)
      cpuAt = t;
  std::fprintf(stderr, "  auto frame skip: the game's own %.2f s after the game fell to 21 a second\n", cpuAt - deepFrom);
  Check(a.cpu && cpuAt - deepFrom >= 2.0 && cpuAt - deepFrom <= 3.0, "auto frame skip: 21 a second: the game's own in 2-3 s");
  // it works (the game at 30, one picture in three left out: 20 chunks a second, numbers 30): it stays
  for (int i = 0; i < 20 * 4; i++) {
    seq += i % 2 ? 1 : 2;
    a.Note(t += 1.0 / 20, seq);
  }
  Check(a.on && a.cpu, "auto frame skip: the game's own stays while it leaves out a third");
  // the place gets lighter (29 of 30 pictures shown): the game's own goes after about two seconds, the renderer's later
  double cpuOffAt = -1.0;
  const double lightFrom = t;
  for (int i = 0; i < 30 * 3; i++) {
    seq += i % 30 == 29 ? 2 : 1;
    if (a.Note(t += 1.0 / 30, seq) && !a.cpu && cpuOffAt < 0)
      cpuOffAt = t;
  }
  Check(!a.cpu && cpuOffAt - lightFrom >= 2.0 && cpuOffAt - lightFrom <= 3.0,
        "auto frame skip: few left out: the game's own off after 2-3 s");
  for (int i = 0; i < 30 * 3; i++, seq++)
    a.Note(t += 1.0 / 30, seq);
  Check(!a.on && !a.cpu, "auto frame skip: then at full pace: off");
}

void TestPictureHold() {
  unsigned held = 0, shown = 0;
  double lag = 0.0;
  // the report's spread (1.6 .. 2.4 vsyncs from the frame's start to done): without the hold 1, 2 and 3 in turn
  const std::string before = HoldRun(false, 1.6, 2.4, &held, &shown, &lag);
  std::fprintf(stderr, "  hold off: %s (%u shown, waited %.2f vsyncs on average)\n", before.c_str(), shown, lag);
  Check(before.find("1: 0,") == std::string::npos && before.find("3: 0,") == std::string::npos,
        "picture hold: without it the late and early pictures show 1 and 3 vsyncs (the report's pattern)");
  const unsigned shownBefore = shown;
  const std::string after = HoldRun(true, 1.6, 2.4, &held, &shown, &lag);
  std::fprintf(stderr, "  hold on:  %s (%u shown, %u held one vsync, waited %.2f vsyncs on average)\n", after.c_str(),
               shown, held, lag);
  Check(after.find("1: 0,") != std::string::npos, "picture hold: no picture shows for one vsync only");
  Check(shown == shownBefore, "picture hold: every game picture is shown (30 a second as before)");
  Check(held > 0 && lag < 1.0, "picture hold: some pictures wait one vsync, on average less than a vsync");
  // 2 vsyncs plus a little (a steady device, the Retroid): nothing to hold, the line as before
  const std::string even = HoldRun(true, 1.2, 1.5, &held, &shown, &lag);
  std::fprintf(stderr, "  steady:   %s (%u held)\n", even.c_str(), held);
  Check(held == 0 && even.find("0 % more than 2 ms") != std::string::npos, "picture hold: a steady device: nothing held");
  // not on a 120 Hz screen (the render thread draws every second vsync there) nor without a known period
  re4gx::PictureHold h;
  h.Shown(1000000000LL);
  Check(!h.Wait(1000000000LL + 8333333LL, 8333333LL), "picture hold: not at 120 Hz");
  Check(!h.Wait(1000000000LL + 16666667LL, 0), "picture hold: not without the screen's period");
  Check(!h.Wait(1000000000LL + 2 * 16666667LL, 16666667LL), "picture hold: two vsyncs after the last: drawn");
  Check(h.Wait(1000000000LL + 16666667LL, 16666667LL), "picture hold: one vsync after the last: waits");
  // (1.2.6, third round) Due asks without counting; a picture noted at its drawing's vsync: the next one two vsyncs
  // later is drawn at once (noted after a 12 ms drawing, a vsync late, it was held: 1 and 3 vsyncs by turns)
  {
    re4gx::PictureHold d;
    const long long p = 16683333LL, v0 = 1000000000LL;
    d.Shown(v0);
    const bool due = d.Due(v0 + p, p), twoLater = d.Due(v0 + 2 * p, p);
    d.Shown(v0 + p);  // as until now: the drawing at v0 noted after 12 ms, the vsync after
    Check(due && d.held == 0 && !twoLater && d.Due(v0 + 2 * p, p),
          "picture hold: Due counts nothing; noted a vsync late, the next picture on the grid would wait");
  }
  // 1.0.0: a 90 Hz screen (the user's Samsung SM-A175F, no 60 Hz mode): a game picture is three vsyncs; ready 2.6 ..
  // 3.4 vsyncs after its frame began (the game's thread near its limit), without the hold 2, 3 and 4 in turn
  const long long p90 = 11098779;  // 90.1 Hz
  const std::string before90 = HoldRun(false, 2.6, 3.4, &held, &shown, &lag, p90, 3);
  std::fprintf(stderr, "  90 Hz, hold off: %s (%u shown)\n", before90.c_str(), shown);
  Check(before90.find("2: 0,") == std::string::npos && before90.find("4: 0,") == std::string::npos,
        "picture hold 90 Hz: without it pictures show 2, 3 and 4 vsyncs (the report's pattern)");
  const unsigned shown90 = shown;
  const std::string after90 = HoldRun(true, 2.6, 3.4, &held, &shown, &lag, p90, 3);
  std::fprintf(stderr, "  90 Hz, hold on:  %s (%u shown, %u held one vsync, waited %.2f vsyncs on average)\n",
               after90.c_str(), shown, held, lag);
  Check(after90.find("1: 0, 2: 0,") != std::string::npos, "picture hold 90 Hz: no picture shows for one or two vsyncs");
  Check(shown == shown90, "picture hold 90 Hz: every game picture is shown (30 a second as before)");
  Check(held > 0 && lag < 1.0, "picture hold 90 Hz: some pictures wait one vsync, on average less than a vsync");
  const std::string even90 = HoldRun(true, 2.2, 2.5, &held, &shown, &lag, p90, 3);
  Check(held == 0 && even90.find("0 % more than 2 ms") != std::string::npos,
        "picture hold 90 Hz: a steady device: nothing held");
  re4gx::PictureHold h90;
  h90.Shown(1000000000LL);
  Check(h90.Wait(1000000000LL + p90, p90) && h90.Wait(1000000000LL + 2 * p90, p90),
        "picture hold 90 Hz: one or two vsyncs after the last: waits");
  Check(!h90.Wait(1000000000LL + 3 * p90, p90), "picture hold 90 Hz: three vsyncs after the last: drawn");
  Check(re4gx::PictureHold::Target(8333333LL) == 0 && re4gx::PictureHold::Target(13888889LL) == 0,
        "picture hold: not at 120 or 72 Hz");
}

// 1.2.2: 60 FPS on a screen a game mode holds at 90 Hz (picture_cadence.h SixtyScreen, a user's RedMagic 7S Pro): off
// after the rate held a second there, on again a second after it went back to 60 or 120 Hz; a short blip changes
// nothing, nor does an unknown period
void TestSixtyScreen() {
  const long long p60 = 16611295, p90 = 11074197, p120 = 8305648, p144 = 6944444;  // 60.2, 90.3, 120.4, 144 Hz
  Check(!re4gx::SixtyScreen::Uneven(p60) && re4gx::SixtyScreen::Uneven(p90) && !re4gx::SixtyScreen::Uneven(p120) &&
            !re4gx::SixtyScreen::Uneven(p144),
        "60 FPS screen: uneven only at 85..95 Hz (not 60, 120, 144)");
  re4gx::SixtyScreen s;
  Check(!s.Note(0, 0.0) && !s.uneven, "60 FPS screen: unknown period: nothing");
  Check(!s.Note(p60, 0.0) && !s.uneven, "60 FPS screen: 60 Hz: on");
  Check(!s.Note(p90, 10.0) && !s.Note(p90, 10.5) && !s.uneven, "60 FPS screen: 90 Hz for half a second: still on");
  Check(!s.Note(p60, 10.6) && !s.Note(p90, 10.7) && !s.Note(p90, 11.5) && !s.uneven,
        "60 FPS screen: a blip back to 60 Hz starts the second anew");
  Check(s.Note(p90, 11.8) && s.uneven, "60 FPS screen: 90 Hz held a second: off (an even 30)");
  Check(!s.Note(p90, 20.0) && s.uneven, "60 FPS screen: stays off at 90 Hz");
  Check(!s.Note(p120, 30.0) && s.uneven && s.Note(p120, 31.1) && !s.uneven,
        "60 FPS screen: 120 Hz held a second: on again");
}

// 1.0.0: the display's vsync period (picture_cadence.h VsyncPeriod) from the vsyncs as the user's Xiaomi reported
// them: 120 Hz, now and then one a fraction of a vsync after the one before (2.2 ms), and late callbacks (two vsyncs
// and more). Until 1.0.0 the period fell to 2.2 ms ("448 Hz") and stayed there; the median stays at 120 Hz and
// follows a screen that changes its rate (120 -> 60 -> 90 Hz).
void TestVsyncPeriod() {
  re4gx::VsyncPeriod v;
  const long long p120 = 8333333;
  long long t = 1000000000LL, got = 0;
  for (int i = 0; i < 600; i++) {
    t += p120;
    if (i % 2 == 0 && i % 37 == 0)
      got = v.Note(t - p120 + 2200000LL);  // the off-grid vsync
    if (i % 53 == 0)
      t += 2 * p120;  // a late callback: three vsyncs in one interval
    got = v.Note(t);
  }
  std::fprintf(stderr, "  vsync period: %.3f ms at 120 Hz with off-grid and late vsyncs\n", got / 1e6);
  Check(std::llabs(got - p120) < 100000, "vsync period: 120 Hz with off-grid and late vsyncs (not 448 Hz)");
  // the old rule (a sixteenth, anew at an interval under half): the report's 448 Hz
  {
    long long p = 0, last = 0, tt = 1000000000LL;
    auto old = [&](long long ns) {
      if (last > 0 && ns > last) {
        const long long d = ns - last;
        if (p <= 0 || d < p / 2) p = d;
        else if (d < p * 3 / 2) p = p + (d - p) / 16;
      }
      last = ns;
    };
    for (int i = 0; i < 600; i++) {
      tt += p120;
      if (i % 2 == 0 && i % 37 == 0) old(tt - p120 + 2200000LL);
      old(tt);
    }
    Check(p < 3000000, "vsync period: the rule before 1.0.0 falls to the off-grid interval (the report)");
  }
  // the screen changes its rate: the median follows within 16 intervals
  for (int i = 0; i < 20; i++)
    got = v.Note(t += 16666667);
  Check(std::llabs(got - 16666667) < 100000, "vsync period: follows 120 -> 60 Hz");
  for (int i = 0; i < 20; i++)
    got = v.Note(t += 11111111);
  Check(std::llabs(got - 11111111) < 100000, "vsync period: follows 60 -> 90 Hz");
  // a pause (a second and more) is no interval; the same or an older vsync changes nothing
  got = v.Note(t += 3000000000LL);
  Check(std::llabs(got - 11111111) < 100000, "vsync period: a pause is no interval");
  got = v.Note(t);
  got = v.Note(t - 5000000);
  Check(std::llabs(got - 11111111) < 100000, "vsync period: the same or an older vsync: nothing");
  re4gx::VsyncPeriod first;
  Check(first.Note(1000000000LL) == 0 && first.Note(1000000000LL + p120) == p120,
        "vsync period: known from the first interval on");
}

// 0.99.13: the steady rhythm of 60 pictures a second on a screen that stays at 120 Hz (picture_cadence.h
// PresentPacer). The report's phone (nubia NX709S): the app draws at every second vsync; a picture is done (GPU)
// `from` .. `to` vsyncs after its drawing began, and the screen shows it at the first vsync 2 ms after that and not
// before the time asked for; a picture due at the same vsync as a later one is dropped. Some drawings begin a vsync
// late (the render thread woke late). Returns PictureCadence's line of the pictures as shown, the pictures shown and
// dropped, the average vsyncs from the drawing's vsync to the screen, the pacer's latency at the end, its steps and
// the times it stepped aside.
struct PresentRun {
  std::string line;
  unsigned shown = 0, dropped = 0;
  double delay = 0.0;
  int latency = 0;
  unsigned ups = 0, downs = 0, asides = 0, asked = 0;
  int twoShare = 0;  // % of the intervals of 2 vsyncs
};

// `vulkan` (1.1.0): Android's swapchain with VK_GOOGLE_display_timing instead of EGL: the compositor latches a
// picture `latchLead` ns before the vsync the screen shows it at (2 ms as above, or a whole vsync on a deeper
// pipeline), and the pacer learns when it was ready only from what the swapchain tells (the time shown, the earliest
// possible, the margin; its calculation as in Android's swapchain.cpp TimingInfo::calculate) through VkReadyFor.
// `estimateOff` counts the pictures shown at their vsync whose spare time came out more than 0.1 ms off.
// `thirty` (1.2.6): the steady 30, the game's 30 pictures a second on a 60 Hz screen (59.94 Hz), each new picture asked
// on PresentPacer's grid of two (Target's `thirty`) instead of 60 a second on 120 Hz.
static PresentRun PresentSim(bool pace, double from, double to, int pictures, unsigned seed = 4711, bool vulkan = false,
                             unsigned *estimateOff = nullptr, long long latchLead = 2000000LL, bool thirty = false) {
  const long long period = thirty ? 16683333 : 8302889;  // 59.94 Hz; 120.44 Hz, the report's
  const long long start = 2000000000LL;
  re4gx::PresentPacer pacer;
  struct Shot {
    long long began, target, done, at;
  };
  std::vector<Shot> shots;
  for (int k = 0; k < pictures; k++) {
    seed = seed * 1103515245u + 12345u;
    const double r = from + (to - from) * ((seed >> 8) & 0xFFFF) / 65535.0;
    const long long grid = start + 2LL * k * period;
    // now and then the drawing begins a vsync late: the latest vsync it sees is the one after its own
    const long long began = (seed >> 24) % 23 == 0 ? grid + period : grid;
    const long long done = grid + static_cast<long long>(r * period);
    long long asked = pace ? pacer.Target(began, period, 2, thirty) : 0;
    long long earliest = vulkan ? done + latchLead : done + 2000000LL;
    if (asked > 0)
      earliest = std::max(earliest, asked);
    const long long at = start + ((earliest - start + period - 1) / period) * period;
    shots.push_back({began, asked > 0 ? asked + period / 2 : 0, done, at});
    // what the screen reports some swaps later: here at once
    if (pace && !vulkan)
      pacer.Outcome(shots.back().target, done, at);
    if (pace && vulkan) {
      // Android's swapchain: the margin from ready to the latch, then whole periods off both while it still fits
      const long long latch = at - latchLead;
      long long margin = latch - done, early = at;
      while (margin > period && early - period > latch) {
        early -= period;
        margin -= period;
      }
      const long long target = shots.back().target;
      const long long ready = re4gx::VkReadyFor(target, at, early, margin);
      // the spare time Outcome sees (target - 2 ms - ready) against the real one (latch - done)
      if (estimateOff && target > 0 && at == target && std::llabs((target - 2000000LL - ready) - (latch - done)) > 100000LL)
        ++*estimateOff;
      pacer.Outcome(target, ready, at);
    }
  }
  PresentRun out;
  // the screen: at each vsync the newest picture due; an older one due at the same vsync or later is dropped
  std::vector<long long> shownAt;
  long long lastAt = 0;
  double delay = 0.0;
  for (std::size_t i = 0; i < shots.size(); i++) {
    const Shot &s = shots[i];
    const bool replacedByNext = i + 1 < shots.size() && shots[i + 1].at <= s.at;
    if (replacedByNext || s.at <= lastAt) {
      out.dropped++;
      continue;
    }
    shownAt.push_back(s.at);
    lastAt = s.at;
    delay += static_cast<double>(s.at - (start + 2LL * static_cast<long long>(i) * period)) / period;
  }
  re4gx::PictureCadence cadence;
  unsigned two = 0, intervals = 0;
  for (std::size_t i = 0; i < shownAt.size(); i++) {
    std::string line;
    if (cadence.Note(shownAt[i], period, thirty ? 59.94 : 120.44, &line))
      out.line = line;
    if (i > 0) {
      intervals++;
      two += (shownAt[i] - shownAt[i - 1] + period / 2) / period == 2 ? 1 : 0;
    }
  }
  out.shown = static_cast<unsigned>(shownAt.size());
  out.delay = out.shown ? delay / out.shown : 0.0;
  out.latency = pacer.latency;
  out.ups = pacer.ups;
  out.downs = pacer.downs;
  out.asides = pacer.asides;
  out.asked = pacer.asked;
  out.twoShare = intervals ? static_cast<int>(100 * two / intervals) : 0;
  return out;
}

// 1.1.0 (the project owner, 21.11.2026): mipmaps made for the game's textures without (gx_mips.h). The functions
// alone: the levels' count, the 2x2 average, a cut-out's colour by alpha and its coverage kept.
void TestMipFunctions() {
  Check(re4gx::GxMipCount(256, 256) == 9 && re4gx::GxMipCount(256, 64) == 9 && re4gx::GxMipCount(1, 1) == 1,
        "mipmaps: the levels down to 1 x 1");
  Check(re4gx::GxWantsMips(1, 256, 128) && re4gx::GxWantsMips(1, 64, 8) && !re4gx::GxWantsMips(1, 32, 32) &&
            !re4gx::GxWantsMips(1, 256, 4) && !re4gx::GxWantsMips(9, 256, 256),
        "mipmaps: only for textures of 64 or more without the game's own levels");
  // a 4 x 2 RGBA8: the 2x2 average (rounded), an odd size takes its last texel twice
  std::vector<std::uint8_t> src = {0, 0, 0, 255,  100, 0, 0, 255,  200, 0, 0, 255,  50, 0, 0, 255,
                                   0, 100, 0, 255,  0, 0, 0, 255,  0, 0, 0, 255,  0, 0, 200, 255}, dst;
  re4gx::GxMipDown(src.data(), 4, 2, false, dst);
  Check(dst.size() == 8 && dst[0] == 25 && dst[1] == 25 && dst[2] == 0 && dst[3] == 255 && dst[4] == 63 &&
            dst[6] == 50,
        "mipmaps: each texel the 2x2 average of the level above");
  std::vector<std::uint8_t> odd = {10, 0, 0, 255, 20, 0, 0, 255, 30, 0, 0, 255}, oddDst;  // 3 x 1
  re4gx::GxMipDown(odd.data(), 3, 1, false, oddDst);
  Check(oddDst.size() == 4 && oddDst[0] == 15, "mipmaps: an odd size averages its own texels");
  // a cut-out: hidden texels black, visible ones white; by alpha the colour stays white, not grey
  std::vector<std::uint8_t> cut = {255, 255, 255, 255,  0, 0, 0, 0,  0, 0, 0, 0,  255, 255, 255, 255};
  Check(re4gx::GxCutout(cut.data(), 2, 2) && !re4gx::GxCutout(src.data(), 4, 2), "mipmaps: a cut-out found by its alpha");
  std::vector<std::uint8_t> cutDst;
  re4gx::GxMipDown(cut.data(), 2, 2, true, cutDst);
  Check(cutDst[0] == 255 && cutDst[3] == 128, "mipmaps: a cut-out's colour by alpha (no dark fringe)");
  // coverage: a 64 x 64 leaf pattern (30 % solid, in single texels) keeps about 30 % at 128 or more in its levels
  std::vector<std::uint8_t> leaf(64 * 64 * 4);
  std::mt19937 rnd(7);
  for (std::size_t i = 0; i < 64 * 64; i++) {
    const bool solid = rnd() % 100 < 30;
    leaf[i * 4] = 40, leaf[i * 4 + 1] = 120, leaf[i * 4 + 2] = 30, leaf[i * 4 + 3] = solid ? 255 : 0;
  }
  const float cover = re4gx::GxCoverage(leaf.data(), 64, 64);
  std::vector<std::uint8_t> above = leaf, below;
  unsigned w = 64;
  float plain = 0.0f, kept = 0.0f;
  for (int l = 1; l <= 3; l++) {
    re4gx::GxMipDown(above.data(), w, w, true, below);
    w /= 2;
    std::vector<std::uint8_t> raw = below;
    plain = re4gx::GxCoverage(raw.data(), w, w);
    re4gx::GxKeepCoverage(below.data(), w, w, cover);
    kept = re4gx::GxCoverage(below.data(), w, w);
    above.swap(below);
  }
  std::fprintf(stderr, "  mipmaps: a cut-out's coverage %.0f %%, level 3 plain %.0f %%, kept %.0f %%\n", cover * 100,
               plain * 100, kept * 100);
  Check(std::fabs(kept - cover) < 0.08f && std::fabs(plain - cover) > std::fabs(kept - cover),
        "mipmaps: a cut-out's coverage kept in its levels (trees do not thin out)");
}

// An I8 texture, w x h, value(x, y) per texel, tiled as the GameCube keeps it (8 x 4 tiles).
static std::vector<std::uint8_t> I8Texture(unsigned w, unsigned h, int (*value)(unsigned, unsigned)) {
  std::vector<std::uint8_t> t;
  t.reserve(static_cast<std::size_t>(w) * h);
  for (unsigned ty = 0; ty < h; ty += 4)
    for (unsigned tx = 0; tx < w; tx += 8)
      for (unsigned y = ty; y < ty + 4; y++)
        for (unsigned x = tx; x < tx + 8; x++)
          t.push_back(static_cast<std::uint8_t>(value(x, y)));
  return t;
}

// The renderer: a 256 x 256 checker (texels 0 and 255, no levels of its own) on a 37 x 37 quad, linear: with the made
// levels an even grey (the GameCube's and the old renderer's shimmer is a noise of black and white texels); the same
// texture sampled nearest keeps its look (only level 0). Read back as the display copy (GL and Vulkan).
// 1.1.0 (the project owner's Retroid, 21.11.2026: the attaché case's grid lines faint or gone with an HD pack): lines
// wider than the GPU draws are drawn again, moved by whole pixels across them. The copies and their moves.
void TestWideLines() {
  using re4gx::GxCore;
  Check(GxCore::WideLineCopies(2.5f, 1.0f) == 2, "wide lines: 2.5 px on a 1 px GPU: two copies");
  Check(GxCore::WideLineCopies(4.17f, 1.0f) == 3 && GxCore::WideLineCopies(5.0f, 1.0f) == 4,
        "wide lines: 4.17 and 5 px: three and four");
  Check(GxCore::WideLineCopies(2.5f, 8.0f) == 0 && GxCore::WideLineCopies(1.0f, 1.0f) == 0 &&
            GxCore::WideLineCopies(1.2f, 1.0f) == 0,
        "wide lines: none where the GPU draws them (or a hair wider)");
  Check(GxCore::WideLineMove(1, 1.0f) == 1.0f && GxCore::WideLineMove(2, 1.0f) == -1.0f &&
            GxCore::WideLineMove(3, 1.0f) == 2.0f && GxCore::WideLineMove(4, 1.0f) == -2.0f,
        "wide lines: the copies 1, -1, 2, -2 px across");
}

// (1.2.2, "Leons Schatten hat eine Glatze") the alpha test as the least alpha a figure's cut part keeps in the shadow
// map (GxCore::ShadowAlphaLeast; BP 0xF3: ref0, ref1, comp0 bits 16-18, comp1 bits 19-21, op bits 22-23): Leon's hair
// (alpha > 0 or alpha > 255) keeps from 1; a test that keeps all or a window is not a cut; one that keeps none, 256
void TestShadowAlphaLeast() {
  using re4gx::GxCore;
  auto reg = [](unsigned ref0, unsigned ref1, unsigned c0, unsigned c1, unsigned op) {
    return ref0 | ref1 << 8 | c0 << 16 | c1 << 19 | op << 22;
  };
  Check(GxCore::ShadowAlphaLeast(0x64FF00) == 1, "shadow cuts: Leon's hair (greater 0 or greater 255) keeps from 1");
  Check(GxCore::ShadowAlphaLeast(0x7F0000) == -1, "shadow cuts: always (the solid parts): no cut");
  Check(GxCore::ShadowAlphaLeast(reg(128, 0, 6, 7, 0)) == 128, "shadow cuts: greater or equal 128 and always: 128");
  Check(GxCore::ShadowAlphaLeast(reg(127, 0, 4, 0, 1)) == 128, "shadow cuts: greater 127 or never: 128");
  Check(GxCore::ShadowAlphaLeast(reg(0, 0, 0, 0, 0)) == 256, "shadow cuts: never: keeps none");
  Check(GxCore::ShadowAlphaLeast(reg(128, 0, 1, 7, 0)) == -1, "shadow cuts: less than 128 (a hole above): whole");
  Check(GxCore::ShadowAlphaLeast(reg(10, 200, 4, 1, 0)) == -1, "shadow cuts: a window (10 < a < 200): whole");
}

// (1.2.2) A parallel light's shadow map anchored to the world (GxCore::ShadowFitParallel with the camera's view
// matrix): the same figure, the same light, three cameras (turned by 0, 17 and 41 degrees, moved): a point on the
// ground falls on the same place within its map texel each time (the texels stay on the ground: no shimmer while the
// camera turns); in the view's frame of before (no matrix) they did not.
void TestShadowWorldGrid() {
  using re4gx::GxCore;
  const float Lw[3] = {0.29f, -0.92f, 0.26f};  // the direction the light travels (unit, world)
  std::vector<float> world;
  auto box = [&](float x, float z) {  // a figure: two triangles across, 1.8 m high
    const float c[6][3] = {{x - 40, 0, z}, {x + 40, 0, z}, {x, 1800, z}, {x, 0, z - 40}, {x, 0, z + 40}, {x, 1700, z}};
    for (auto &v : c)
      world.insert(world.end(), v, v + 3);
  };
  box(1000.0f, 2000.0f);
  box(1300.0f, 2600.0f);
  const float ground[4][3] = {{1100, 0, 2100}, {900, 0, 1700}, {1500, 0, 2500}, {1210, 0, 2333}};
  struct Cam {
    float yaw, x, y, z;
  } cams[3] = {{0.0f, 0, 1600, -2000}, {17.0f, 150, 1600, -1900}, {41.0f, -300, 1650, -1700}};
  double texel[2][3][4][2];  // [anchored?][camera][point][u, v] in texels
  float extent[2][3];
  for (int anchored = 0; anchored < 2; anchored++) {
    for (int k = 0; k < 3; k++) {
      const float a = cams[k].yaw * 3.14159265f / 180.0f, ca = std::cos(a), sa = std::sin(a);
      // world to view: turned by `a` about y, then moved to the camera
      const float Rm[3][3] = {{ca, 0.0f, -sa}, {0.0f, 1.0f, 0.0f}, {sa, 0.0f, ca}};
      const float C[3] = {cams[k].x, cams[k].y, cams[k].z};
      float V[12];
      for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++)
          V[r * 4 + c] = Rm[r][c];
        V[r * 4 + 3] = -(Rm[r][0] * C[0] + Rm[r][1] * C[1] + Rm[r][2] * C[2]);
      }
      auto toView = [&](const float *w, float *o) {
        for (int r = 0; r < 3; r++)
          o[r] = V[r * 4] * w[0] + V[r * 4 + 1] * w[1] + V[r * 4 + 2] * w[2] + V[r * 4 + 3];
      };
      std::vector<float> tris(world.size());
      for (std::size_t i = 0; i < world.size(); i += 3)
        toView(&world[i], &tris[i]);
      float D[3];
      for (int r = 0; r < 3; r++)
        D[r] = Rm[r][0] * Lw[0] + Rm[r][1] * Lw[1] + Rm[r][2] * Lw[2];
      GxCore::ShadowMapParams m{};
      Check(GxCore::ShadowFitParallel(tris, tris.size() / 9, D, 2048, anchored ? V : nullptr, &m),
            "shadow grid: the map fits");
      extent[anchored][k] = m.extent;
      for (int j = 0; j < 4; j++) {
        float pv[3];
        toView(ground[j], pv);
        for (int c = 0; c < 2; c++) {
          const double clip = m.row[c][0] * pv[0] + m.row[c][1] * pv[1] + m.row[c][2] * pv[2] + m.row[c][3];
          texel[anchored][k][j][c] = (clip * 0.5 + 0.5) * m.size;
        }
      }
    }
  }
  auto offGrid = [&](int anchored) {  // the most a point's place within its texel differs from camera 0's
    double worst = 0.0;
    for (int k = 1; k < 3; k++)
      for (int j = 0; j < 4; j++)
        for (int c = 0; c < 2; c++) {
          const double d = texel[anchored][k][j][c] - texel[anchored][0][j][c];
          worst = std::max(worst, std::fabs(d - std::floor(d + 0.5)));
        }
    return worst;
  };
  Check(extent[1][0] == extent[1][1] && extent[1][0] == extent[1][2], "shadow grid: the same map size for each camera");
  Check(offGrid(1) < 0.02, "shadow grid: anchored to the world, a ground point keeps its place in its texel");
  Check(offGrid(0) > 0.05, "shadow grid: in the view's frame (no view matrix) it did not (the test sees the shimmer)");
  std::printf("shadow grid: a ground point's place in its texel moves by up to %.3f texels anchored, %.3f in the "
              "view's frame\n", offGrid(1), offGrid(0));
}

void TestMadeMips(re4gx::GxApi api, const char *tag) {
  re4gx::GxRenderer r(api);
  std::string error;
  Require(r.Init(1, &error), error.c_str());
  const auto checker = I8Texture(256, 256, [](unsigned x, unsigned y) { return ((x + y) & 1) ? 255 : 0; });
  auto spread = [&](unsigned mode0, unsigned key, double *mean) {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    b.Bp(0x00, 1u | 1u << 4);
    b.Xf(0x103F, {1});
    b.Xf(0x1040, {5u << 7});
    b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
    b.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);
    b.Bp(0x80, mode0);  // wrap repeat; mag linear; min as given
    b.Bp(0x84, 0);      // the game's level limits 0 .. 0 (no levels of its own)
    b.Bp(0x88, 255 | 255 << 10 | 1u << 20);  // 256 x 256, I8
    b.Bp(0x30, 255);
    b.Bp(0x31, 255);
    b.Texture(0, key, 0, 0x180000 + key, 256, 256, 1, checker);
    std::vector<std::uint8_t> v;
    VT(v, 101, 101, 0, kWhite, 0, 0);
    VT(v, 138, 101, 0, kWhite, 1, 0);
    VT(v, 138, 138, 0, kWhite, 1, 1);
    VT(v, 101, 138, 0, kWhite, 0, 1);
    b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
    DisplayCopy(b, false, kBlack);
    r.Run(b.Chunk());
    std::vector<std::uint8_t> rgba;
    unsigned w = 0, h = 0;
    if (!r.ReadXfb(&rgba, &w, &h) || w < 200 || h < 200)
      return 999.0;
    double sum = 0, sq = 0;
    int n = 0;
    for (unsigned y = 106; y < 133; y++)
      for (unsigned x = 106; x < 133; x++) {
        const double g = rgba[(static_cast<std::size_t>(y) * w + x) * 4];
        sum += g, sq += g * g, n++;
      }
    *mean = sum / n;
    return std::sqrt(std::max(0.0, sq / n - *mean * *mean));
  };
  double meanLinear = 0, meanNearest = 0;
  const double linear = spread(1u << 4 | 4u << 5, 0x7101, &meanLinear);   // min "linear" (the rooms' walls and floors)
  const double nearest = spread(1u << 4 | 0u << 5, 0x7102, &meanNearest);  // min "nearest"
  std::fprintf(stderr, "  mipmaps (%s): a checker at 1/7 size: linear mean %.0f, spread %.1f; nearest spread %.1f; "
               "%u textures given levels, %.2f MB more, %.2f ms\n", tag, meanLinear, linear, nearest,
               r.Stats().mipTextures, r.Stats().mipBytes / 1048576.0, r.Stats().mipUs / 1000.0);
  Check(linear < 12.0 && meanLinear > 100.0 && meanLinear < 155.0,
        (std::string("mipmaps (") + tag + "): a far checker an even grey, no shimmer").c_str());
  // (nearest: black and white texels, the display copy's vertical filter softens them a little)
  Check(nearest > 30.0, (std::string("mipmaps (") + tag + "): a texture sampled nearest keeps its look").c_str());
  Check(r.Stats().mipTextures == 2 && r.Stats().mipBytes > 20000,
        (std::string("mipmaps (") + tag + "): levels made for the game's texture without").c_str());
  r.Release();
}

// 1.1.0: the soft alpha test of MSAA (gx_gl_shader.cpp): a 32 x 32 cut-out (I8, alpha = value) over 256 pixels,
// tested "alpha >= 128": with 4 samples the pixels at the edge get some of their samples (grey after the resolve);
// with 1 sample the shader is the one of before (no sample mask in its text) and the edge stays hard.
void TestSoftAlpha(re4gx::GxApi api, const char *tag) {
  // the programs' text: the sample mask only in MSAA's programs (bit 0 of centroid), for "<", "<=", ">", ">=" with
  // AND / OR (the game's "> ref OR > ref" too), not for "==" or XOR
  re4gx::ShaderKey k{};
  k.numStages = 1;
  k.alphaTest = 6u | 7u << 3;  // >= ref0 AND always
  re4gx::GxSetSoftAlpha(true);  // (the texts as Vulkan's renderer makes them; OpenGL ES's has it off since 1.1.1)
  const std::string one = re4gx::GxFragmentShader(k);
  k.centroid = 1;
  const std::string four = re4gx::GxFragmentShader(k);
  k.alphaTest = 4u | 4u << 3 | 1u << 6;  // > ref0 OR > ref1 (the game's)
  const std::string game = re4gx::GxFragmentShader(k);
  k.alphaTest = 2u | 7u << 3;  // == ref0: the hard one
  const std::string equal = re4gx::GxFragmentShader(k);
  k.alphaTest = 4u | 4u << 3 | 2u << 6;  // XOR: the hard one
  const std::string exclusive = re4gx::GxFragmentShader(k);
  Check(one.find("gl_SampleMask") == std::string::npos && four.find("gl_SampleMask") != std::string::npos &&
            game.find("gl_SampleMask") != std::string::npos && game.find("max(") != std::string::npos &&
            equal.find("gl_SampleMask") == std::string::npos && exclusive.find("gl_SampleMask") == std::string::npos,
        "soft alpha test: only in MSAA's programs, for the ordering compares with AND / OR");
  re4gx::GxSetSoftAlpha(false);
  k.alphaTest = 4u | 4u << 3 | 1u << 6;
  Check(re4gx::GxFragmentShader(k).find("gl_SampleMask") == std::string::npos,
        "soft alpha test: off, the hard test in MSAA's programs too (OpenGL ES since 1.1.1)");
  re4gx::GxSetSoftAlpha(true);
  for (int samples : {1, 4}) {
    re4gx::GxRenderer r(api);
    re4gx::GxOptions o;
    o.samples = samples;
    r.SetOptions(o);
    std::string error;
    Require(r.Init(1, &error), error.c_str());
    // a cut-out: texels 0 .. 15 clear, 16 .. 31 solid; filtered linearly the alpha climbs about 32 a pixel there
    const auto ramp = I8Texture(32, 32, [](unsigned x, unsigned) { return x >= 16 ? 255 : 0; });
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    b.Bp(0x00, 1u | 1u << 4);
    b.Xf(0x103F, {1});
    b.Xf(0x1040, {5u << 7});
    b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
    b.Bp(0xC0, 12u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);   // colour white (ONE)
    b.Bp(0xC1, 4u << 4 | 7u << 7 | 7u << 10 | 7u << 13 | 1u << 19);  // alpha = the texture's
    b.Bp(0x80, 1u << 4 | 4u << 5);
    b.Bp(0x84, 0);
    b.Bp(0x88, 31 | 31 << 10 | 1u << 20);
    b.Bp(0x30, 31);
    b.Bp(0x31, 31);
    b.Texture(0, 0x7201, 0, 0x1A0000, 32, 32, 1, ramp);
    b.Bp(0xF3, 128 | 128u << 8 | 4u << 16 | 4u << 19 | 1u << 22);  // alpha > 128 OR > 128 (as the game sets it)
    // a slanted quad (each row a third of a pixel further right): the edge crosses the pixels at every place
    std::vector<std::uint8_t> v;
    VT(v, 100, 100, 0, kWhite, 0, 0);
    VT(v, 356, 100, 0, kWhite, 1, 0);
    VT(v, 368, 136, 0, kWhite, 1, 1);
    VT(v, 112, 136, 0, kWhite, 0, 1);
    b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
    DisplayCopy(b, false, kBlack);
    r.Run(b.Chunk());
    std::vector<std::uint8_t> rgba;
    unsigned w = 0, h = 0;
    Require(r.ReadXfb(&rgba, &w, &h) && w >= 400, "soft alpha test: the display copy read back");
    // rows 105 .. 130: black where the test fails, white where it passes; with 4 samples a pixel at the edge grey
    // (some of its samples covered); firstLit: the edge in row 105
    int partial = 0, firstLit = -1;
    for (unsigned y = 105; y <= 130; y++)
      for (unsigned x = 200; x < 300; x++) {
        const int g = rgba[(y * w + x) * 4];
        if (y == 105 && firstLit < 0 && g > 0)
          firstLit = static_cast<int>(x);
        if (g > 0 && g < 240)
          partial++;
      }
    // (1.1.1) the soft edges with Vulkan only: OpenGL ES keeps the hard test with MSAA (GxSetSoftAlpha)
    const bool msaa = r.Samples() > 1 && api == re4gx::GxApi::kVulkan;
    std::fprintf(stderr, "  soft alpha test (%s, %d samples): the edge at x %d, %d pixels partly covered\n", tag,
                 r.Samples(), firstLit, partial);
    if (msaa)
      Check(partial >= 5 && firstLit > 220 && firstLit < 240,
            (std::string("soft alpha test (") + tag + "): with MSAA the edge's pixels partly covered, in place").c_str());
    else
      Check(partial == 0 && firstLit > 220 && firstLit < 240,
            (std::string("soft alpha test (") + tag + "): with 1 sample (and OpenGL ES) the hard edge").c_str());
    r.Release();
  }
}

// 1.2.6, the steady 30 (core_mode.cpp thirtyMode; a user's Galaxy S10e at 30 FPS on 60 Hz: 30-43 % of the pictures one
// or three vsyncs long, "feels like 15-25 FPS"): the game's 30 pictures a second on a 60 Hz screen, each asked for its
// vsync on a grid of two, OpenGL ES and Vulkan
void TestPresentPacerThirty() {
  const long long sixty = 16683333LL;
  re4gx::PresentPacer p;
  const long long v = 3000000000LL;
  Check(p.Target(v, sixty, 1) == 0 && p.Target(v, sixty, 2) == 0,
        "steady 30: a 60 Hz screen without it asks for nothing (as until 1.2.5)");
  Check(p.Target(v, sixty, 2, true) == v + 3 * sixty - sixty / 2 && p.latency == 3,
        "steady 30: the first picture asks for 3 vsyncs after its drawing's");
  // a drawing a vsync late keeps its slot of the grid; the targets two vsyncs apart
  const long long t1 = p.Target(v + 2 * sixty, sixty, 2, true), t2 = p.Target(v + 5 * sixty, sixty, 2, true);
  Check(t1 == v + 5 * sixty - sixty / 2 && t2 == t1 + 2 * sixty, "steady 30: a late drawing stays on the grid of two");
  Check(re4gx::PresentPacer().Target(v, 11111111LL, 2, true) == 0 && re4gx::PresentPacer().Target(v, 8333333LL, 2, true) == 0,
        "steady 30: only on a screen near 60 Hz (not 90, not 120)");
  Check(re4gx::PresentPacer::FitsThirty(16666667LL) && re4gx::PresentPacer::FitsThirty(16683333LL) &&
            !re4gx::PresentPacer::FitsThirty(16949153LL) && !re4gx::PresentPacer::FitsThirty(11111111LL),
        "steady 30: 59.94 and 60 Hz fit, 59 and 90 Hz not");
  // (third round) the S10e's screen, 16.70-16.72 ms (59.8-59.9 Hz): within 1 % of 59.94 Hz, as the game's retraces
  // (runtime/vi.cpp re4_vi_locked_field); 60.6 Hz and 59.3 Hz not, nor an unknown period
  Check(re4gx::PresentPacer::FitsThirty(16700000LL) && re4gx::PresentPacer::FitsThirty(16720000LL) &&
            re4gx::PresentPacer::FitsThirty(16529000LL) && !re4gx::PresentPacer::FitsThirty(16501650LL) &&
            !re4gx::PresentPacer::FitsThirty(16863406LL) && !re4gx::PresentPacer::FitsThirty(0),
        "steady 30: 59.8 and 59.88 Hz fit (the S10e), 60.6 and 59.3 Hz not");
  Check(re4gx::PresentPacer().Target(v, 16700000LL, 2, true) > 0, "steady 30: the S10e's 59.88 Hz screen asks times");
  // the report's load: done 1.3 .. 2.3 vsyncs after the game picture's vsync (render thread 9 ms, GPU 15-25 ms)
  const PresentRun before = PresentSim(false, 1.3, 2.3, 1300, 4711, false, nullptr, 2000000LL, true);
  const PresentRun after = PresentSim(true, 1.3, 2.3, 1300, 4711, false, nullptr, 2000000LL, true);
  const PresentRun afterVk = PresentSim(true, 1.3, 2.3, 1300, 4711, true, nullptr, 2000000LL, true);
  std::fprintf(stderr, "  steady 30 off: %s (%d %% at 2 vsyncs)\n  steady 30 on:  %s (%d %% at 2 vsyncs, latency %d, "
               "%.2f vsyncs to the screen), Vulkan %d %%\n", before.line.c_str(), before.twoShare, after.line.c_str(),
               after.twoShare, after.latency, after.delay, afterVk.twoShare);
  Check(before.twoShare < 70, "steady 30: without it the pictures show 1 and 3 vsyncs in turn (the report's pattern)");
  Check(after.twoShare >= 97 && after.dropped == 0 && after.shown == 1300 && afterVk.twoShare >= 97 &&
            afterVk.dropped == 0,
        "steady 30: at least 97 % of the pictures 2 vsyncs, none lost (OpenGL ES and Vulkan)");
  // clocks down (done 2.5 .. 3.4 vsyncs after): one vsync more, the rhythm holds
  const PresentRun slow = PresentSim(true, 2.5, 3.4, 1300, 4711, false, nullptr, 2000000LL, true);
  std::fprintf(stderr, "  steady 30, slower GPU: %s (%d %% at 2 vsyncs, latency %d, %u up)\n", slow.line.c_str(),
               slow.twoShare, slow.latency, slow.ups);
  Check(slow.latency == 4 && slow.twoShare >= 90 && slow.dropped == 0, "steady 30: a slower GPU: one vsync more");
}

// 1.2.6, second and third round (the S10e user with "Even frame pacing" on and Frame skip off: "the game slows down and
// shows between 22 and 26 fps", without it the speed was right; his second report: scale 2.5-3, the render thread 12 ms
// and the GPU 24-30 ms a picture, a present 14-17 ms, the screen measured at 16.70-16.72 ms a vsync): the whole loop at
// 30 game pictures a second. The game: a frame at a retrace (1 ms after a vsync; the retraces follow the screen,
// runtime/vi.cpp) every two, its chunk ready 6-12 ms later, in one of the core's 4 slots (gx_decode.cpp kSlots: a chunk
// begins only when the one 4 before it was given back; else the game waits for the renderer and its frame starts at the
// retrace after). The render loop as core_mode.cpp drawGx: the steady 30 (asks PresentPacer's `thirty` times, presents
// nothing without a new picture and waits for the next chunk) or each picture at the next free vsync, the last one
// again when none is new; with "Even frame pacing" PictureHold; the chunk given back after its drawing (`cpu` ms), the
// GPU after it (`gpu` ms). A present blocks until the picture before it is on the screen (Vulkan on the S10e: "present
// 14-17 ms"); `ownTimed`: one with a time asked until its own is (how 1.2.6 slowed the game in the second round's
// model). The screen: at each vsync the first picture queued that was done 2 ms before and is due. The app gets the
// vsyncs `jitterMs` early or late (the period as measured: VsyncPeriod's median, as core_mode.cpp displayVsyncPeriod).
// `mode`: 0 "Even frame pacing" off; 1 on, as in 1.2.5 (PictureHold, each picture noted after its drawing); 2 1.2.6 as
// built (the steady 30 at 59.9 .. 60.5 Hz, no guard; PictureHold as in 1.2.5 while it is off); 3 now (FitsThirty,
// settled, SteadyThirtyGuard; PictureHold with each picture noted at its drawing's vsync and only while the renderer
// keeps up).
struct ThirtyLoopCase {
  const char *name;
  double gpuFrom, gpuTo;  // ms the GPU takes for a new picture
  bool ownTimed;
  double cpuFrom, cpuTo;  // ms the render thread takes for a new picture
  long long period;       // the screen's vsync period (ns)
  double jitterMs;        // the app's vsync times +- this
};

struct ThirtyLoopRun {
  double gameRate = 0.0;    // chunks the game made a second
  unsigned vsyncs[5] = {};  // new pictures 1, 2, 3, 4+ vsyncs after the last one
  int twoShare = 0;         // % of them two vsyncs
  int thirtyShare = 0;      // % of the new pictures drawn in the steady 30
  unsigned gameWaits = 0;   // frames the game waited for a slot
  unsigned rests = 0;       // the guard's
  unsigned switches = 0;    // the steady 30 on or off
  unsigned held = 0, notHeld = 0;  // PictureHold: held one vsync, not held (the renderer behind)
  int latency = 0;
};

static ThirtyLoopRun ThirtyLoop(int mode, const ThirtyLoopCase &c, double seconds = 120.0, unsigned seed = 4711) {
  const long long P = c.period, MS = 1000000LL, start = 1000000000LL;
  const long long end = start + static_cast<long long>(seconds * 1e9);
  auto uni = [&seed](double lo, double hi) {
    seed = seed * 1103515245u + 12345u;
    return lo + (hi - lo) * ((seed >> 8) & 0xFFFF) / 65535.0;
  };
  unsigned jseed = seed ^ 0x9E3779B9u;
  auto jitter = [&jseed, &c]() {
    jseed = jseed * 1103515245u + 12345u;
    return static_cast<long long>(c.jitterMs * MS * (((jseed >> 8) & 0xFFFF) / 32767.5 - 1.0));
  };
  re4gx::PresentPacer pacer;
  re4gx::SteadyThirtyGuard guard;
  re4gx::PictureHold hold;
  re4gx::VsyncPeriod measure;
  long long measured = 0;
  struct Chunk {
    long long ready, back;  // ready for the renderer; given back (-1: not yet)
  };
  std::vector<Chunk> chunks;
  ThirtyLoopRun out;
  long long frameAt = start + MS;
  // the game makes its chunks up to `until` as its slots let it
  auto make = [&](long long until) {
    while (true) {
      const std::size_t k = chunks.size();
      long long begin = frameAt;
      if (k >= 4) {
        const long long back = chunks[k - 4].back;
        if (back < 0)
          return;
        if (back > begin) {
          out.gameWaits++;
          begin = start + MS + ((back - start - MS + P - 1) / P) * P;
        }
      }
      if (begin > until)
        return;
      chunks.push_back({begin + static_cast<long long>(uni(6.0, 12.0) * MS), -1});
      frameAt = begin + 2 * P;
    }
  };
  struct Picture {
    long long done, asked;
    bool fresh;
  };
  std::vector<Picture> queue;
  std::vector<long long> shown;
  long long vsync = start, lastLatch = 0, t = start, gpuFree = start, lastChunk = 0;
  std::size_t nextTake = 0;
  int skipNext = -1;
  unsigned fresh = 0, steady = 0, pacerAsides = 0;
  bool wasOn = false;
  auto latch = [&](long long until) {
    while (vsync <= until) {
      const long long m = measure.Note(vsync + jitter());
      if (m > 0)
        measured = m;
      make(vsync);
      if (!queue.empty() && queue.front().done <= vsync - 2 * MS &&
          (queue.front().asked <= 0 || vsync >= queue.front().asked)) {
        if (queue.front().fresh)
          shown.push_back(vsync);
        if (queue.front().asked > 0)
          pacer.Outcome(queue.front().asked + P / 2, queue.front().done, vsync);
        lastLatch = vsync;
        queue.erase(queue.begin());
      }
      vsync += P;
    }
    make(until);
  };
  auto take = [&](long long now) {
    make(now);
    return nextTake < chunks.size() && chunks[nextTake].ready <= now ? static_cast<int>(nextTake++) : -1;
  };
  while (t < end) {
    latch(t);
    if (mode == 3 && pacer.asides != pacerAsides) {
      pacerAsides = pacer.asides;
      if (wasOn)
        guard.StepAside(t, true);
    }
    const bool recent = lastChunk > 0 && t - lastChunk < 100 * MS;
    bool thirty = false;
    if (mode == 2)
      thirty = recent && !pacer.Aside() && measured >= 16529000LL && measured <= 16695000LL;
    else if (mode == 3)
      thirty = guard.Settled(recent && !pacer.Aside() && !guard.Aside(t) && re4gx::PresentPacer::FitsThirty(measured),
                             wasOn, t);
    out.switches += thirty != wasOn ? 1 : 0;
    wasOn = thirty;
    const bool taken = skipNext >= 0;  // (a chunk taken ahead or held is never held again)
    int chunk = taken ? skipNext : take(t);
    skipNext = -1;
    if (thirty && chunk < 0) {
      // nothing presented: wait for the next chunk, up to the next vsync (waitForPicture)
      make(t + 2 * P);
      long long until = vsync;
      if (nextTake < chunks.size())
        until = std::min(until, std::max(t + MS, chunks[nextTake].ready));
      t = std::max(t + MS / 2, until);
      continue;
    }
    const long long at = start + ((t - start) / P) * P;  // the latest vsync
    const long long drawn = re4gx::PictureCadence::Snap(t, at, P);
    if (mode >= 1 && !thirty && chunk >= 0 && !taken && hold.Due(drawn, measured)) {
      const int next = mode == 3 ? take(t) : -1;
      if (next >= 0) {
        hold.behind++;  // the renderer behind: this one now, the next at the next refresh
        skipNext = next;
      } else {
        hold.held++;
        skipNext = chunk;
        chunk = -1;
      }
    }
    if (thirty && mode == 3) {
      const int next = take(t);
      if (next >= 0) {
        guard.StepAside(t, false);
        skipNext = next;
        thirty = false;
      }
    }
    if (chunk >= 0) {
      lastChunk = t;
      t += static_cast<long long>(uni(c.cpuFrom, c.cpuTo) * MS);
      chunks[chunk].back = t;
      gpuFree = std::max(gpuFree, t) + static_cast<long long>(uni(c.gpuFrom, c.gpuTo) * MS);
      fresh++;
      steady += thirty ? 1 : 0;
      // NotePicture: until now the time after the drawing, now its drawing's vsync
      hold.Shown(mode == 3 ? drawn : re4gx::PictureCadence::Snap(t, start + ((t - start) / P) * P, P));
    } else {
      t += MS / 2;  // the last picture again
      gpuFree = std::max(gpuFree, t) + 3 * MS / 2;
    }
    const long long asked = mode <= 1 ? 0
                            : thirty  ? pacer.Target(at, measured, 2, true)
                                      : pacer.Target(at, measured, 1);
    if (thirty && mode == 3)
      guard.Running(t);
    while (!queue.empty()) {
      const long long before = lastLatch;
      latch(vsync);
      if (lastLatch != before)
        t = std::max(t, lastLatch);
    }
    latch(t);
    queue.push_back({gpuFree, asked, chunk >= 0});
    if (c.ownTimed && asked > 0) {
      while (!queue.empty())
        latch(vsync);
      t = std::max(t, lastLatch);
    }
  }
  // the last 90 %
  const long long from = start + (end - start) / 10;
  unsigned made = 0, two = 0, n = 0;
  for (const Chunk &k : chunks)
    made += k.ready >= from && k.ready < end ? 1 : 0;
  out.gameRate = made / ((end - from) / 1e9);
  for (std::size_t i = 1; i < shown.size(); i++) {
    if (shown[i] < from)
      continue;
    const long long d = std::min(4LL, std::max(1LL, (shown[i] - shown[i - 1] + P / 2) / P));
    out.vsyncs[d]++;
    n++;
    two += d == 2 ? 1 : 0;
  }
  out.twoShare = n ? static_cast<int>(100 * two / n) : 0;
  out.thirtyShare = fresh ? static_cast<int>(100 * steady / fresh) : 0;
  out.rests = guard.asides;
  out.held = hold.held;
  out.notHeld = hold.behind;
  out.latency = pacer.latency;
  return out;
}

void TestSteadyThirtyGuard() {
  // the guard alone: rests of 30, 60, 120, 240 s, then 240; after 5 minutes of the steady 30 without one 30 s again
  {
    re4gx::SteadyThirtyGuard g;
    const long long s = 1000000000LL, t0 = 5 * s;
    Check(!g.Aside(t0), "steady 30 guard: no rest at first");
    const long long r1 = g.StepAside(t0, false), r2 = g.StepAside(t0 + r1, false), r3 = g.StepAside(t0, true),
                    r4 = g.StepAside(t0, false), r5 = g.StepAside(t0, false);
    Check(r1 == 30 * s && r2 == 60 * s && r3 == 120 * s && r4 == 240 * s && r5 == 240 * s && g.behind == 4 &&
              g.late == 1,
          "steady 30 guard: rests 30, 60, 120, 240 s, then 240");
    Check(g.Aside(t0 + 239 * s) && !g.Aside(t0 + 240 * s), "steady 30 guard: resting until its time");
    g.Running(t0 + 240 * s);
    g.Running(t0 + 539 * s);
    Check(g.StepAside(t0 + 539 * s, false) == 240 * s, "steady 30 guard: under 5 minutes on, the rest stays long");
    g.Running(t0 + 800 * s);
    g.Running(t0 + 1100 * s);
    Check(g.StepAside(t0 + 1100 * s, false) == 30 * s, "steady 30 guard: 5 minutes on without a rest, 30 s again");
  }
  // (third round) on only after its conditions held half a second; off at once; on while they hold
  {
    re4gx::SteadyThirtyGuard g;
    const long long ms = 1000000LL, t0 = 1000 * ms;
    const bool a = g.Settled(true, false, t0), b = g.Settled(true, false, t0 + 499 * ms),
               c = g.Settled(true, false, t0 + 500 * ms), d = g.Settled(true, true, t0 + 600 * ms),
               e = g.Settled(false, true, t0 + 616 * ms), f = g.Settled(true, false, t0 + 633 * ms),
               h = g.Settled(true, false, t0 + 1132 * ms), i = g.Settled(true, false, t0 + 1133 * ms);
    Check(!a && !b && c && d && !e && !f && !h && i,
          "steady 30 guard: on after its conditions held 0.5 s, off at once, on again 0.5 s later");
  }
  // why the guard keeps its own rest: PresentPacer's ends at the next picture shown the usual way on a 60 Hz screen
  {
    re4gx::PresentPacer p;
    const long long sixty = 16683333LL, v = 3000000000LL;
    p.Target(v, sixty, 2, true);
    p.StepAside(v);
    p.Target(v + sixty, sixty, 1);
    Check(!p.Aside(), "steady 30 guard: PresentPacer's rest ends at a picture without the steady 30 (its Reset)");
  }
  // the loop: his timing (first report: render thread 7-11 ms, GPU 15-22 ms in the rain, 20-28 ms with lower clocks;
  // second report: scale 3, render thread 11-13 ms, GPU 24-30 ms, the screen 16.70 ms a vsync, 59.88 Hz)
  const long long p5994 = 16683333LL, p5988 = 16700000LL;
  const ThirtyLoopCase cases[] = {
      {"S10e 2nd report, 59.88 Hz: render thread 11-13 ms, GPU 24-30 ms, timed present waits for its picture", 24, 30,
       true, 11, 13, p5988, 0.05},
      {"S10e 2nd report, 59.88 Hz: render thread 11-13 ms, GPU 24-30 ms, present waits for the one before", 24, 30,
       false, 11, 13, p5988, 0.05},
      {"S10e 1st report: GPU 15-22 ms, timed present waits for its picture", 15, 22, true, 7, 11, p5994, 0.0},
      {"S10e 1st report: GPU 20-28 ms, timed present waits for its picture", 20, 28, true, 7, 11, p5994, 0.0},
      {"present waits for the picture before, GPU 15-22 ms", 15, 22, false, 7, 11, p5994, 0.0},
      {"present waits for the picture before, GPU 20-28 ms", 20, 28, false, 7, 11, p5994, 0.0},
      {"fast device, GPU 8-12 ms", 8, 12, true, 4, 6, p5994, 0.0},
      {"fast device on a 59.88 Hz screen", 8, 12, true, 4, 6, p5988, 0.05},
  };
  constexpr int kCases = sizeof(cases) / sizeof(cases[0]);
  ThirtyLoopRun runs[kCases][4];
  for (int c = 0; c < kCases; c++) {
    std::fprintf(stderr, "  %s\n", cases[c].name);
    for (int m = 0; m < 4; m++) {
      const ThirtyLoopRun &r = runs[c][m] = ThirtyLoop(m, cases[c]);
      std::fprintf(stderr, "    %s game %4.1f a second, new pictures 1: %u, 2: %u, 3: %u, 4+: %u vsyncs (%d %% at 2), "
                   "%d %% in the steady 30 (%u switches, %u rests), held %u, not held %u, the game waited %u times, "
                   "latency %d\n",
                   m == 0 ? "pacing off " : m == 1 ? "1.2.5      " : m == 2 ? "1.2.6 built" : "now        ", r.gameRate,
                   r.vsyncs[1], r.vsyncs[2], r.vsyncs[3], r.vsyncs[4], r.twoShare, r.thirtyShare, r.switches, r.rests,
                   r.held, r.notHeld, r.gameWaits, r.latency);
    }
  }
  Check(runs[2][2].gameRate < 25.0 && runs[3][2].gameRate < 25.0,
        "steady 30 guard: the loop model gives his slower game for 1.2.6 as built (first report)");
  Check(runs[0][2].gameRate < runs[0][0].gameRate - 1.0 && runs[0][2].switches > 100,
        "steady 30 guard: and for the second report (the steady 30 on and off at the screen's 59.88 Hz)");
  bool speed = true, even = true;
  for (int c = 0; c < kCases; c++)
    speed = speed && runs[c][3].gameRate >= runs[c][0].gameRate - 0.05 &&
            runs[c][3].gameWaits <= runs[c][0].gameWaits + 2;
  Check(speed, "steady 30 guard: the game never slower than with Even frame pacing off");
  for (int c = 4; c < kCases; c++)
    even = even && runs[c][3].thirtyShare >= 99 && runs[c][3].twoShare >= 97 && runs[c][3].rests == 0 &&
           runs[c][3].switches <= 1;
  Check(even, "steady 30 guard: where the pictures keep up, the steady 30 stays on (each 2 vsyncs, no rest), on a "
              "59.88 Hz screen too");
  Check(runs[2][3].rests >= 1 && runs[2][3].rests <= 4 && runs[2][3].thirtyShare <= 5,
        "steady 30 guard: where it cannot keep up, it rests (30, 60, 120 s) and the pictures come as soon as possible");
}

// (1.2.8) The S10e's switches (picture_cadence.h PresentStamp; a user's Galaxy S10e with 1.2.7, Vulkan): "Even frame
// pacing" off and 60 FPS on (smooth), "Even frame pacing" on and 60 FPS off (the steady 30, timed pictures), then off
// and on again: 60 FPS stuttered until the app started anew. The window as Android keeps it: its present time stays
// for every later picture until another is set (libgui Surface's mTimestamp; the platform's swapchain sets one only
// for a desiredPresentTime other than 0, EGL_ANDROID_presentation_time when the app calls it, which core_mode.cpp
// does only for a time or, now, the reset); the compositor holds the app to one untimed picture a vsync (back-pressure,
// the render loop waits for a free image of three), a timed one whose time has come may replace the one before it in
// the same vsync (that one dropped, its image free at once). The render loop draws a picture in 9 ms whenever it has
// a free image (60 FPS, fast pacing); in the steady 30 one new game picture every two vsyncs with PresentPacer's time.
struct StampPhaseRun {
  int drawn = 0, shown = 0, dropped = 0, timed = 0;
};

void StampSim(bool fixed, StampPhaseRun out[3], unsigned *resets) {
  const long long p = 16720000LL, drawNs = 9000000LL, step = 250000LL;
  const int kImages = 3, kVsyncs = 600;
  struct Pic {
    bool timed;
    long long time;
  };
  std::vector<Pic> queue;
  bool onScreen = true, drawing = false;
  long long drawEnd = 0, drawVsync = 0, window = re4gx::PresentStamp::kAuto;
  re4gx::PresentStamp stamp;
  re4gx::PresentPacer pacer;
  long long now = 1000000000LL, vsync = now;
  for (int phase = 0; phase < 3; phase++) {
    StampPhaseRun &r = out[phase];
    const bool thirty = phase == 1;
    for (int v = 0; v < kVsyncs; v++) {
      // the compositor at the vsync: an untimed picture at the front, one; timed ones due, the newest (older dropped)
      if (!queue.empty() && (!queue.front().timed || queue.front().time <= vsync)) {
        size_t take = 0;
        if (queue.front().timed)
          while (take + 1 < queue.size() && queue[take + 1].timed && queue[take + 1].time <= vsync)
            take++;
        r.dropped += static_cast<int>(take);
        r.shown++;
        queue.erase(queue.begin(), queue.begin() + static_cast<long>(take) + 1);
        onScreen = true;  // (the one shown before goes back)
      }
      const long long next = vsync + p;
      for (; now < next; now += step) {
        if (drawing && now >= drawEnd) {
          drawing = false;
          // the present: the hook's time (the steady 30's new picture; none at 60 FPS with fast pacing)
          const long long want = thirty ? pacer.Target(drawVsync, p, 2, true) : 0;
          const long long given = fixed ? stamp.Next(want) : want;
          if (given != 0)
            window = given;  // (Vulkan: a desiredPresentTime other than 0; OpenGL ES: the app's call)
          const bool timed = window != re4gx::PresentStamp::kAuto;
          r.timed += timed ? 1 : 0;
          queue.push_back({timed, window});
          r.drawn++;
        }
        const int busy = static_cast<int>(queue.size()) + (onScreen ? 1 : 0) + (drawing ? 1 : 0);
        // the steady 30 draws a new game picture at every second vsync only (the game's 30 a second)
        const bool wanted = !thirty || (v % 2 == 0 && now < vsync + step);
        if (!drawing && busy < kImages && wanted) {
          drawing = true;
          drawEnd = now + drawNs;
          drawVsync = vsync;
        }
      }
      vsync = next;
    }
  }
  *resets = stamp.resets;
}

void TestPresentStamp() {
  re4gx::PresentStamp s;
  Check(s.Next(0) == 0 && s.Next(5) == 5 && s.Next(7) == 7 && s.Next(0) == re4gx::PresentStamp::kAuto &&
            s.Next(0) == 0 && s.Next(0) == 0 && s.resets == 1,
        "present stamp: no time before any time; after timed pictures \"none\" once, then nothing to set");
  Check(s.Next(9) == 9 && s.Next(-1) == re4gx::PresentStamp::kAuto && s.resets == 2 && !s.timed,
        "present stamp: timed again, then \"none\" again");
  // the Vulkan renderer passes kAuto as desiredPresentTime 0x8000000000000000; the swapchain's int64 is AUTO again
  Check(static_cast<long long>(static_cast<unsigned long long>(re4gx::PresentStamp::kAuto)) ==
            re4gx::PresentStamp::kAuto && static_cast<unsigned long long>(re4gx::PresentStamp::kAuto) != 0,
        "present stamp: \"none\" survives the swapchain's unsigned desiredPresentTime");
  StampPhaseRun before[3], after[3];
  unsigned resetsBefore = 0, resetsAfter = 0;
  StampSim(false, before, &resetsBefore);
  StampSim(true, after, &resetsAfter);
  const char *names[3] = {"even off, 60 FPS on", "even on, 60 FPS off (steady 30)", "even off, 60 FPS on again"};
  for (int i = 0; i < 3; i++)
    std::fprintf(stderr, "  %-32s until 1.2.7: %3d drawn, %3d shown, %3d dropped, %3d timed | 1.2.8: %3d drawn, %3d "
                 "shown, %3d dropped, %3d timed (600 vsyncs)\n", names[i], before[i].drawn, before[i].shown,
                 before[i].dropped, before[i].timed, after[i].drawn, after[i].shown, after[i].dropped, after[i].timed);
  Check(before[0].dropped == 0 && before[0].drawn <= 601 && before[0].timed == 0,
        "present stamp: at first 60 FPS one picture a vsync, none dropped (the user: smooth)");
  Check(before[1].timed == before[1].drawn && before[1].drawn >= 290 && before[1].drawn <= 301,
        "present stamp: the steady 30 asks a time for each of its pictures");
  Check(before[2].timed == before[2].drawn && before[2].drawn > 700 && before[2].dropped > 100,
        "present stamp: until 1.2.7 60 FPS after the steady 30: every picture keeps the last time, more pictures drawn "
        "than vsyncs, many dropped (the user's stutter; his log: 68-103 drawings a second)");
  Check(after[2].timed <= 1 && after[2].dropped == 0 && after[2].drawn <= 601 && resetsAfter == 1,
        "present stamp: 1.2.8 sets \"none\" at the first picture without a time: 60 FPS as at first");
  Check(after[0].drawn == before[0].drawn && after[1].drawn == before[1].drawn && after[1].timed == before[1].timed,
        "present stamp: the first 60 FPS and the steady 30 as before");
}

void TestPresentPacer() {
  // the report's phone: done 1.3 .. 2.3 vsyncs after the drawing began (render thread 8-9 ms, the GPU after it)
  const PresentRun before = PresentSim(false, 1.3, 2.3, 1300);
  std::fprintf(stderr, "  present times off: %s (%u shown, %u dropped, %d %% at 2 vsyncs, %.2f vsyncs to the screen)\n",
               before.line.c_str(), before.shown, before.dropped, before.twoShare, before.delay);
  Check(before.line.find("1: 0,") == std::string::npos && before.line.find("3: 0,") == std::string::npos &&
            before.twoShare < 70,
        "present pacer: without it the pictures show 1 and 3 vsyncs in turn (the report's pattern)");
  const PresentRun after = PresentSim(true, 1.3, 2.3, 1300);
  std::fprintf(stderr, "  present times on:  %s (%u shown, %u dropped, %d %% at 2 vsyncs, %.2f vsyncs to the screen, "
               "latency %d)\n", after.line.c_str(), after.shown, after.dropped, after.twoShare, after.delay,
               after.latency);
  Check(after.twoShare >= 97, "present pacer: at least 97 % of the pictures show for 2 vsyncs");
  Check(after.dropped == 0 && after.shown == 1300, "present pacer: every picture is shown (60 a second as before)");
  Check(after.latency == 3 && after.delay < 3.1, "present pacer: 3 vsyncs from the drawing to the screen (8 ms more)");
  // a slower GPU (done 2.5 .. 3.4 vsyncs after): the latency rises to 4, then the rhythm holds again
  const PresentRun slow = PresentSim(true, 2.5, 3.4, 1300);
  std::fprintf(stderr, "  slower GPU:        %s (%d %% at 2 vsyncs, latency %d, %u up)\n", slow.line.c_str(),
               slow.twoShare, slow.latency, slow.ups);
  Check(slow.latency == 4 && slow.ups == 1 && slow.twoShare >= 90 && slow.dropped == 0,
        "present pacer: a slower GPU: one vsync more, the rhythm holds");
  // a fast GPU (done within 1.2 vsyncs): after 5 s without a late picture back to 2 vsyncs
  const PresentRun fast = PresentSim(true, 0.6, 1.2, 1300);
  std::fprintf(stderr, "  fast GPU:          %s (%d %% at 2 vsyncs, latency %d, %u down)\n", fast.line.c_str(),
               fast.twoShare, fast.latency, fast.downs);
  Check(fast.latency == 2 && fast.downs == 1 && fast.twoShare >= 99, "present pacer: a fast GPU: back to 2 vsyncs");
  // a device that cannot keep up (done 3.6 .. 5 vsyncs after): even 4 vsyncs do not help, the times step aside and the
  // pictures come as without them (no latency added, no more lost), for 30 s, then the pacer tries again
  const PresentRun behind = PresentSim(true, 3.6, 5.0, 1300);
  const PresentRun behindOff = PresentSim(false, 3.6, 5.0, 1300);
  std::fprintf(stderr, "  too slow:          %s (%d %% at 2 vsyncs, %u stepped aside, %u asked of 1300, %.2f vsyncs to "
               "the screen, without: %.2f)\n", behind.line.c_str(), behind.twoShare, behind.asides, behind.asked,
               behind.delay, behindOff.delay);
  Check(behind.asides == 1 && behind.asked < 200 && behind.shown + behind.dropped == 1300 &&
            behind.dropped <= behindOff.dropped + 2,
        "present pacer: a device that does not keep up: the times step aside, no more pictures lost than without");
  Check(behind.delay < behindOff.delay + 0.2, "present pacer: stepped aside, no latency added");
  const PresentRun longer = PresentSim(true, 3.6, 5.0, 1800 + 600);
  Check(longer.asides == 2, "present pacer: after 30 s it tries again (and steps aside again)");
  // the render thread behind the game three times within 2 s: aside at once
  {
    re4gx::PresentPacer b;
    const long long per = 8333333LL;
    long long v = 1000000000LL;
    Check(b.Target(v, per, 2) > 0, "present pacer: asks at 120 Hz");
    b.Behind(v);
    b.Behind(v + 20 * per);
    Check(!b.Aside(), "present pacer: twice behind: still asking");
    b.Behind(v + 40 * per);
    Check(b.Aside() && b.Target(v + 42 * per, per, 2) == 0, "present pacer: three times behind within 2 s: aside");
    Check(b.Target(v + 42 * per + 30000000000LL, per, 2) > 0 && b.latency == 3,
          "present pacer: 30 s later: asking again, from 3 vsyncs");
    re4gx::PresentPacer c;
    c.Target(v, per, 2);
    c.Behind(v);
    c.Behind(v + 300 * per);
    c.Behind(v + 600 * per);
    Check(!c.Aside(), "present pacer: behind now and then (2.5 s apart): still asking");
  }
  // Vulkan (1.1.0, VK_GOOGLE_display_timing): the user's 120 Hz Xiaomi showed 41 % of the pictures a vsync early or
  // late without present times; with them and the swapchain's report the same rhythm as OpenGL ES's
  {
    const PresentRun vkOff = PresentSim(false, 1.3, 2.3, 1300, 4711, true);
    unsigned off = 0, offDeep = 0;
    const PresentRun vkOn = PresentSim(true, 1.3, 2.3, 1300, 4711, true, &off);
    // a deeper pipeline: the compositor latches a whole vsync before the screen
    const PresentRun vkDeep = PresentSim(true, 1.3, 2.3, 1300, 4711, true, &offDeep, 8302889 + 500000LL);
    const PresentRun vkFast = PresentSim(true, 0.6, 1.2, 1300, 4711, true);
    std::fprintf(stderr, "  Vulkan without:    %s (%d %% at 2 vsyncs)\n  Vulkan with:       %s (%u shown, %u dropped, "
                 "%d %% at 2 vsyncs, %.2f vsyncs to the screen, latency %d, spare off %u)\n  Vulkan, deeper:    %s "
                 "(%d %% at 2 vsyncs, latency %d, %u up, %u down, spare off %u)\n  Vulkan, fast GPU:  %d %% at 2 "
                 "vsyncs, latency %d, %u down\n",
                 vkOff.line.c_str(), vkOff.twoShare, vkOn.line.c_str(), vkOn.shown, vkOn.dropped, vkOn.twoShare,
                 vkOn.delay, vkOn.latency, off, vkDeep.line.c_str(), vkDeep.twoShare, vkDeep.latency, vkDeep.ups,
                 vkDeep.downs, offDeep, vkFast.twoShare, vkFast.latency, vkFast.downs);
    Check(vkOff.twoShare < 70, "present pacer (Vulkan): without present times 1 and 3 vsyncs in turn");
    Check(vkOn.twoShare >= 97 && vkOn.dropped == 0 && vkOn.shown == 1300 && off == 0 && vkOn.latency == 3,
          "present pacer (Vulkan): with the swapchain's report at least 97 % for 2 vsyncs, none lost, as OpenGL ES");
    Check(vkDeep.twoShare >= 95 && vkDeep.dropped == 0 && offDeep == 0 && vkDeep.downs == 0,
          "present pacer (Vulkan): a deeper pipeline: one vsync more, the rhythm holds, no step down into lateness");
    Check(vkFast.latency == 2 && vkFast.twoShare >= 99, "present pacer (Vulkan): a fast GPU: back to 2 vsyncs");
    const PresentRun vkSlow = PresentSim(true, 3.6, 5.0, 1300, 4711, true);
    Check(vkSlow.asides >= 1 && vkSlow.shown + vkSlow.dropped == 1300,
          "present pacer (Vulkan): a device that does not keep up: the times step aside");
    // the estimate: a time missing or the earliest after the time shown: not known
    Check(re4gx::VkReadyFor(0, 100, 100, 1) == 0 && re4gx::VkReadyFor(100, 0, 100, 1) == 0 &&
              re4gx::VkReadyFor(100, 100, 120, 1) == 0 && re4gx::VkReadyFor(100, 100, 100, -1) == 0,
          "present pacer (Vulkan): the ready time only from complete times");
    Check(re4gx::VkReadyFor(20000000, 20000000, 12000000, 1000000) == 9000000,
          "present pacer (Vulkan): ready = target - 2 ms - the margin as it was (margin + shown - earliest)");
  }
  // only where every n-th vsync is a 60th of a second
  re4gx::PresentPacer p;
  Check(p.Target(1000000000LL, 16666667LL, 1) == 0, "present pacer: not at 60 Hz");
  Check(p.Target(1000000000LL, 11111111LL, 1) == 0, "present pacer: not at 90 Hz");
  Check(p.Target(1000000000LL, 6944444LL, 2) == 0, "present pacer: not at 144 Hz (2 vsyncs are 13.9 ms)");
  Check(p.Target(1000000000LL, 8333333LL, 2) == 1000000000LL + 3 * 8333333LL - 8333333LL / 2,
        "present pacer: 120 Hz: asked for 3 vsyncs after, half a vsync before it");
  Check(p.Target(1000000000LL, 4166667LL, 4) > 0, "present pacer: 240 Hz, every 4th vsync");
  Check(p.Target(1000000000LL, 0, 2) == 0 && p.latency == 0, "present pacer: no period known: off");
  // the grid: a drawing that began a vsync late keeps its place
  re4gx::PresentPacer g;
  const long long t0 = g.Target(1000000000LL, 8333333LL, 2);
  const long long t1 = g.Target(1000000000LL + 3 * 8333333LL, 8333333LL, 2);
  Check(t1 - t0 == 2 * 8333333LL, "present pacer: a drawing a vsync late stays on the grid");
}

void TestPictureCadence() {
  auto run = [](double hz, double fps, int seconds, std::string *line) {
    re4gx::PictureCadence c;
    const long long period = static_cast<long long>(1e9 / hz);
    const long long at = 1000000000LL;
    bool got = false;
    for (int i = 0; i <= static_cast<int>(fps * seconds) && !got; i++) {
      const long long t = at + static_cast<long long>(i * 1e9 / fps) + 300000;  // drawn just after a vsync
      // the vsync the picture waits for: the next one at or after its time
      const long long v = at + ((t - at + period - 1) / period) * period;
      got = c.Note(re4gx::PictureCadence::Snap(v, at, period), period, hz, line);
    }
    return got;
  };
  std::string line;
  Check(run(60.0, 30.0, 11, &line), "cadence: a line after 10 s");
  std::fprintf(stderr, "  %s\n", line.c_str());
  Check(line.find("0 % more than 2 ms") != std::string::npos && line.find("2: 301,") != std::string::npos,
        "cadence: 30 pictures on 60 Hz, all 2 vsyncs");
  Check(run(89.4, 59.94 / 2, 11, &line), "cadence: 89.4 Hz");
  std::fprintf(stderr, "  %s\n", line.c_str());
  Check(line.find("2: 0,") == std::string::npos && line.find("3: ") != std::string::npos,
        "cadence: the game's own clock on 89.4 Hz shows pictures of 2 vsyncs among the 3");
  Check(run(90.0, 60.0, 11, &line), "cadence: 60 FPS on 90 Hz");
  std::fprintf(stderr, "  %s\n", line.c_str());
  Check(line.find("1: 0,") == std::string::npos && line.find("2: 0,") == std::string::npos,
        "cadence: 60 FPS on 90 Hz, 1 and 2 vsyncs by turns");
  re4gx::PictureCadence c;
  std::string none;
  c.Note(1000000000LL, 16666667, 60.0, &none);
  c.Note(1033333333LL, 16666667, 60.0, &none);
  c.Note(5000000000LL, 16666667, 60.0, &none);  // a pause
  Check(c.intervals.empty(), "cadence: a pause starts over");
}

// The rule of Auto (gx_auto_level.h) with made-up measurements: `seconds` of chunks at `rate` a
// second, each fence check finding `behind` chunks unfinished.
struct AutoRun {
  re4gx::AutoLevel a;
  double t = 0.0;
  unsigned long long sum = 0;
  unsigned checks = 0;
  unsigned long long dropped = 0;  // 60 FPS: in-between pictures left out
  double waited = 0.0;             // ms the render thread waited for the GPU in its Runs
  std::vector<std::string> lines;
  // `droppedEvery`: one in-between picture left out each so many chunks (0: none); `wait`: ms the
  // render thread waits in each Run
  void Play(double seconds, double rate, unsigned behind, bool mayChange = true, unsigned droppedEvery = 0,
            double wait = 0.0) {
    const double end = t + seconds;
    while (t < end) {
      t += 1.0 / rate;
      sum += behind;
      checks++;
      waited += wait;
      if (droppedEvery && checks % droppedEvery == 0)
        dropped++;
      std::string why;
      a.Chunk(t, sum, checks, mayChange, &why, dropped, waited);
      if (!why.empty())
        lines.push_back(why);
    }
  }
  // A device whose GPU needs `ms2x` ms a picture at 2x and the pixels' share of that at the other levels (in
  // halves: 1.5x 56 %, 1x 25 %): 30 pictures a second while it fits into 33 ms, else the GPU's pace with the
  // fence behind and the render thread waiting. Returns the times of the level changes.
  void PlayGpu(double seconds, double ms2x, std::vector<double> *downs = nullptr, std::vector<double> *ups = nullptr) {
    const double end = t + seconds;
    while (t < end) {
      const double share = a.Level() / 4.0;
      const double gpu = ms2x * share * share;
      const bool over = gpu > 1000.0 / 30.0 + 0.1;
      t += (over ? gpu : 1000.0 / 30.0) / 1000.0;
      sum += over ? 1 : 0;
      checks++;
      waited += over ? gpu - 1000.0 / 30.0 : 0.0;
      const int was = a.Level();
      std::string why;
      a.Chunk(t, sum, checks, true, &why, dropped, waited);
      if (!why.empty())
        lines.push_back(why);
      if (a.Level() < was && downs)
        downs->push_back(t);
      if (a.Level() > was && ups)
        ups->push_back(t);
    }
  }
};

// The benchmark's steps (gx_bench_steps.h) with simulated devices: `game(level, sixty)` the game pictures a second
// at a level, `shown(level, sixty)` those shown; one call a second. The log lines go to stderr, so the whole
// sequence 4x -> ... -> result is visible.
template <typename Game, typename Shown>
re4gx::BenchSteps RunBench(const char *name, Game game, Shown shown, double tick = 1.0) {
  re4gx::BenchSteps b;
  b.Start(0.0);
  std::fprintf(stderr, "benchmark simulation: %s\n", name);
  double t = 0.0;
  for (int i = 0; i < 400 && !b.Finished(); i++) {
    t += tick;
    const bool sixty = b.Pass() == 1;
    std::string line;
    const re4gx::BenchSteps::Step step = b.Second(t, game(b.Level(), sixty), shown(b.Level(), sixty), 0, &line);
    if (step != re4gx::BenchSteps::kNone) std::fprintf(stderr, "  %5.1f s  %s\n", t, line.c_str());
  }
  std::fprintf(stderr, "  result: %s (%s) with 30, %s (%s) with 60 after %.0f s\n", re4gx::BenchSteps::Name(b.Result(0)).c_str(),
               b.Held(0) ? "stable" : "not stable", re4gx::BenchSteps::Name(b.Result(1)).c_str(),
               b.Held(1) ? "stable" : "not stable", t);
  return b;
}

// The Potato mask the app hands the core (core_mode.cpp CoreBridge_setPotato, re4::PotatoForCore): the Potato
// switches (bits 0..4) and the real-time shadows (bit 5 on, bit 6 also the objects) both reach the core; until
// 16.11.2026 the app kept only bits 0..4 ("& 31") and the shadows never reached a device's core. The GPU bench and the
// log's names take the switches alone (re4::PotatoSwitches).
void TestPotatoBits() {
  Check(re4::PotatoForCore(32) == 32, "potato: the real-time shadows' bit 5 reaches the core");
  Check(re4::PotatoForCore(96) == 96, "potato: bit 6 (also the objects) reaches the core");
  Check(re4::PotatoForCore(16 | 32) == (16 | 32), "potato: a Potato switch and the shadows together");
  Check(re4::PotatoForCore(31) == 31, "potato: the Potato switches as before");
  Check(re4::PotatoForCore(128) == 128, "potato: bit 7 (the Christmas hat) reaches the core");
  Check(re4::PotatoForCore(256 | 512) == 0, "potato: nothing above bit 7");
  Check(re4::PotatoSwitches(128 | 96 | 5) == 5 && re4::PotatoSwitches(32) == 0 && re4::PotatoSwitches(128) == 0,
        "potato: the switches alone (bench, log) without the shadows and the hat");
}

void TestBenchSteps() {
  // a fast device: 4x holds both
  re4gx::BenchSteps fast = RunBench("fast", [](int, bool) { return 30; }, [](int, bool sixty) { return sixty ? 60 : 30; });
  Check(fast.Finished() && fast.Result(0) == 8 && fast.Result(1) == 8 && fast.Held(0) && fast.Held(1),
        "benchmark: a fast device: 4x for 30 and 60");
  // a middle one: 30 pictures from 2x down, 60 shown from 1.5x down
  re4gx::BenchSteps mid = RunBench(
      "middle (30 up to 2x, 60 up to 1.5x)", [](int level, bool) { return level <= 4 ? 30 : 24; },
      [](int level, bool sixty) { return sixty ? (level <= 3 ? 60 : 47) : (level <= 4 ? 30 : 24); });
  Check(mid.Finished() && mid.Result(0) == 4 && mid.Result(1) == 3 && mid.Held(0) && mid.Held(1),
        "benchmark: steps 4x 3.5x 3x 2.5x 2x for 30, the 60 pass from 2x (the 30 result, 0.99.10) down to 1.5x");
  Check(!mid.CpuSign(), "benchmark: the middle device's graphics chip holds it back, not the processor");
  // a slow one: not even 1x
  re4gx::BenchSteps slow = RunBench("slow (not even 1x)", [](int, bool) { return 22; }, [](int, bool) { return 22; });
  Check(slow.Finished() && slow.Result(0) == 2 && slow.Result(1) == 2 && !slow.Held(0) && !slow.Held(1),
        "benchmark: 1x does not hold: 1x, marked not held, and it ends");
  // seconds that come late (a stalling game): the pass's time limit ends it all the same
  re4gx::BenchSteps late = RunBench("seconds 9 s apart", [](int, bool) { return 20; }, [](int, bool) { return 20; }, 9.0);
  Check(late.Finished(), "benchmark: ends with seconds far apart too");
  // one hitch at a level is allowed, two are not
  int calls = 0;
  re4gx::BenchSteps dip = RunBench("one bad second at 4x",
                                   [&calls](int, bool) { return ++calls == 3 ? 25 : 30; },
                                   [](int, bool sixty) { return sixty ? 60 : 30; });
  Check(dip.Result(0) == 8 && dip.Result(1) == 8, "benchmark: one bad second at 4x: still 4x");
  int calls2 = 0;
  re4gx::BenchSteps dip2 = RunBench("two bad seconds at 4x",
                                    [&calls2](int, bool) { ++calls2; return calls2 == 3 || calls2 == 6 ? 25 : 30; },
                                    [](int, bool sixty) { return sixty ? 60 : 30; });
  Check(dip2.Result(0) == 7 && dip2.Result(1) == 7,
        "benchmark: two bad seconds at 4x: 3.5x for 30, the 60 pass from 3.5x (0.99.10) holds it");
  // 0.99.10: a processor that holds the game back: about the same game pictures at every level, not even 1x
  re4gx::BenchSteps cpu = RunBench("processor-bound (22-24 at every level)",
                                   [](int level, bool) { return level <= 3 ? 24 : 22; }, [](int, bool) { return 22; });
  Check(cpu.Result(0) == 2 && !cpu.Held(0) && cpu.CpuSign(), "benchmark: no level helps: the processor sign");
  Check(!slow.CpuSign() || slow.Result(0) == 2, "benchmark: the slow device's sign is only set at 1x");
  // a graphics chip that gets much faster lower down, still not 30 at 1x: no processor sign
  re4gx::BenchSteps gpu = RunBench("graphics-bound (12 at 4x, 27 at 1x)",
                                   [](int level, bool) { return 33 - 3 * level; }, [](int, bool) { return 20; });
  Check(gpu.Result(0) == 2 && !gpu.Held(0) && !gpu.CpuSign(), "benchmark: lower levels help: no processor sign");
  // 0.99.10: the 30 pass from 2.5x (a weak graphics chip) after 15 s that do not count
  {
    re4gx::BenchSteps w;
    w.Start(0.0, 5, 15.0);
    double t = 0.0;
    int firstJudged = -1;
    for (int i = 0; i < 400 && !w.Finished(); i++) {
      t += 1.0;
      const int level = w.Level();
      std::string line;
      // the first 15 s at 2.5x as if the programs were made (8 a second), then 30 at 2x and below
      const int c = t <= 15.0 ? 8 : level <= 4 ? 30 : 24;
      const re4gx::BenchSteps::Step step = w.Second(t, c, w.Pass() ? (level <= 3 ? 60 : 40) : c, 0, &line);
      if (step != re4gx::BenchSteps::kNone && firstJudged < 0) firstJudged = static_cast<int>(t);
    }
    Check(w.Finished() && w.Result(0) == 4 && w.Result(1) == 3 && firstJudged == 25,
          "benchmark: from 2.5x after a 15 s warm-up (the first level judged at 25 s), 2x and 1.5x");
  }
  // fairly steady (the project owner's Retroid at 2x): 29-30 with a hitch now and then holds
  int calls3 = 0;
  re4gx::BenchSteps steady = RunBench(
      "fairly steady at 2x and below", [&calls3](int level, bool) { ++calls3; return level > 4 ? 24 : calls3 % 3 ? 30 : 29; },
      [](int level, bool sixty) { return sixty ? (level > 4 ? 48 : 58) : (level > 4 ? 24 : 30); });
  Check(steady.Result(0) == 4 && steady.Result(1) == 4 && steady.Held(0) && steady.Held(1),
        "benchmark: 29-30 a second at 2x holds 2x for 30 and 60");
  // 0.99.12: the game's thread at the place (report 09912-benchmark-too-good, a Helio G85 phone): 30 pictures a second
  // from 1.5x down (17 at 2.5x, 24.6 at 2x), 25.4 ms of processor time a picture: 76 % at the 30 pass's result; the
  // Retroid 9 ms (27 %); a core without the figure: not known
  auto cpuRun = [](const char *name, double cpuMs) {
    re4gx::BenchSteps b;
    b.Start(0.0, 5);
    std::fprintf(stderr, "benchmark simulation: %s\n", name);
    double t = 0.0;
    for (int i = 0; i < 400 && !b.Finished(); i++) {
      t += 1.0;
      const int level = b.Level();
      const bool sixty = b.Pass() == 1;
      const int c = level >= 5 ? 17 : level == 4 ? 25 : 30;
      std::string line;
      const re4gx::BenchSteps::Step step = b.Second(t, c, sixty ? 36 : c, 0, &line, cpuMs);
      if (step != re4gx::BenchSteps::kNone) std::fprintf(stderr, "  %5.1f s  %s\n", t, line.c_str());
    }
    return b;
  };
  re4gx::BenchSteps g85 = cpuRun("Helio G85 (25.4 ms a picture for the game's thread)", 25.4);
  Check(g85.Result(0) == 3 && g85.Held(0) && g85.CpuLoad() == 76 && !g85.CpuSign(),
        "benchmark: the Helio G85 holds 30 at 1.5x, its game's thread at 76 % (the old sign saw nothing)");
  re4gx::BenchSteps calm = cpuRun("the same levels, 9 ms a picture (Retroid)", 9.0);
  Check(calm.CpuLoad() == 27, "benchmark: 9 ms a picture is 27 %");
  re4gx::BenchSteps unknown = cpuRun("an older core (no processor time)", -1.0);
  Check(unknown.CpuLoad() == -1 && unknown.Result(0) == 3, "benchmark: without the figure the load is not known");
  // 0.99.14, the GPU's reserve (the project owner's Retroid at the dock, report 09914-benchmark-dynres): 30 at 4x with
  // the GPU at 15-22 ms of 33.4; with 60: 4x 38 shown, 3.5x 49, 3x 59.6 shown with one in-between picture left out and
  // the GPU at 15.3 ms of 16.7 (92 %), 2.5x 59.9 at 12.4 ms (74 %)
  auto dock = [](const char *name, bool gpuKnown) {
    re4gx::BenchSteps b;
    b.Start(0.0, 8, 5.0);
    std::fprintf(stderr, "benchmark simulation: %s\n", name);
    double t = 0.0;
    for (int i = 0; i < 400 && !b.Finished(); i++) {
      t += 1.0;
      const int level = b.Level();
      const bool sixty = b.Pass() == 1;
      const int shown = !sixty ? 30 : level >= 8 ? 38 : level == 7 ? 49 : level == 6 ? (i % 10 ? 60 : 58) : 60;
      const double gpu = !gpuKnown ? -1.0 : !sixty ? 18.0 : level >= 8 ? 26.0 : level == 7 ? 21.0 : level == 6 ? 15.3
                                                                                                                 : 12.4;
      std::string line;
      const re4gx::BenchSteps::Step step = b.Second(t, 30, shown, 0, &line, 8.8, gpu);
      if (step != re4gx::BenchSteps::kNone) std::fprintf(stderr, "  %5.1f s  %s\n", t, line.c_str());
    }
    return b;
  };
  re4gx::BenchSteps retroid = dock("the Retroid at the dock, the GPU's time measured", true);
  Check(retroid.Result(0) == 8 && retroid.Result(1) == 5 && retroid.Held(1),
        "benchmark: the Retroid at the dock: 4x for 30, 2.5x for 60 (3x smooth, but the GPU at 92 %: no reserve)");
  Check(retroid.GpuMs(1) > 12.0 && retroid.GpuMs(1) < 12.8, "benchmark: the 60 pass's GPU time at its result kept");
  re4gx::BenchSteps blind = dock("the same without the GPU's time (Mali GL)", false);
  Check(blind.Result(1) == 6 && blind.GpuMs(1) < 0.0, "benchmark: without the GPU's time as before: 3x for 60");
  // the 30 pass needs the reserve too: the GPU at 30 ms of 33.4 (90 %) at 4x, 22 ms at 3.5x
  {
    re4gx::BenchSteps b;
    b.Start(0.0);
    double t = 0.0;
    for (int i = 0; i < 400 && !b.Finished(); i++) {
      t += 1.0;
      std::string line;
      b.Second(t, 30, b.Pass() ? 60 : 30, 0, &line, -1.0, b.Level() >= 8 ? 30.0 : b.Pass() ? 11.0 : 22.0);
    }
    Check(b.Result(0) == 7 && b.Result(1) == 7, "benchmark: 30 at 4x with the GPU at 90 %: 3.5x");
  }
  // the 60 FPS pause does not carry over into the benchmark's next level (SmoothPacer::Restart)
  re4gx::SmoothPacer pacer;
  bool off = false;
  for (int i = 0; i < 200 && !off; i++) off = !pacer.Chunk(i / 30.0, true, nullptr) && pacer.Off();
  Check(off, "60 FPS pacer: behind again and again, the in-between pictures pause");
  pacer.Restart(7.0);
  Check(!pacer.Off() && pacer.Chunk(7.05, false, nullptr), "60 FPS pacer: Restart: in-between pictures at once");
  // a break with 4 s of grace: behind all the while within it, no pause
  re4gx::SmoothPacer loading;
  loading.Restart(0.0, 4.0);
  bool paused = false;
  for (int i = 1; i < 110; i++) paused |= !loading.Chunk(i / 30.0, true, nullptr) && loading.Off();
  Check(!paused, "60 FPS pacer: no pause within the grace after a break (a room loading)");
}

void TestAutoLevel() {
  {
    AutoRun r;
    r.a.Start(2, 0.0);
    r.Play(20.0, 30.0, 0);
    Check(r.a.Level() == 2 && r.lines.empty(), "auto level: 30 pictures/s with the GPU keeping up: stays at the top");
    r.Play(20.0, 25.0, 0);
    Check(r.a.Level() == 2, "auto level: slow with the GPU idle (the processor): stays");
    r.Play(4.1, 20.0, 1, false);
    Check(r.a.Level() == 2, "auto level: no change while it may not (menu, R3 series)");
    r.Play(4.0, 30.0, 0);
    r.Play(1.5, 20.0, 1);
    r.Play(4.0, 30.0, 0);
    Check(r.a.Level() == 2, "auto level: a short hitch (one slow window at most): stays");
    r.Play(6.5, 20.0, 1);
    Check(r.a.Level() == 1 && r.a.Downs() == 1, "auto level: two slow windows in a row, the GPU behind: one level down");
    Check(!r.lines.empty() && r.lines.back().find("level 2 -> 1") != std::string::npos, "auto level: logged");
    const double downAt = r.t;
    r.Play(10.0, 20.0, 1);
    Check(r.a.Level() == 1, "auto level: never below 1");
    while (r.a.Ups() == 0 && r.t < downAt + 100.0)
      r.Play(0.1, 30.0, 0);
    // (0.99.14: 16 s steady and 20 s after the step down; until then 10 s and 10 s)
    Check(r.a.Level() == 2 && r.a.Ups() == 1 && r.t - downAt >= 19.9,
          "auto level: up again 16 s keeping up, not before 20 s after the step down");
    // straight down again: the next wait doubles (40 s)
    r.Play(6.5, 20.0, 2);
    Check(r.a.Level() == 1 && r.a.Hold() == 40.0, "auto level: down again soon: the next wait 40 s");
  }
  {
    // not before 20 s after a step down, even with every window keeping up
    AutoRun r;
    r.a.Start(2, 0.0);
    r.Play(4.1, 20.0, 1);
    Check(r.a.Level() == 1, "auto level: down after two slow windows");
    const double downAt = r.t;
    while (r.a.Ups() == 0 && r.t < 100.0)
      r.Play(0.1, 30.0, 0);
    Check(r.a.Ups() == 1 && r.t - downAt >= 19.9 && r.t - downAt < 21.0, "auto level: up 20 s after the step down");
  }
  {
    // heavy, light, heavy (the project owner, 06.11.2026: 30 s too long when the way goes on into a lighter area): a
    // GPU that needs 40 ms at 2x (22.5 ms at 1.5x) at the heavy spot, 24 ms at 2x in the light stretch
    AutoRun r;
    r.a.Start(4, 0.0, 2, true);
    std::vector<double> downs, ups;
    r.PlayGpu(40.0, 40.0, &downs, &ups);
    Check(!downs.empty() && downs.front() < 5.0, "auto level, heavy spot: half a level down within 5 s");
    const double light = r.t;
    const size_t upsBefore = ups.size(), downsBefore = downs.size();
    r.PlayGpu(180.0, 24.0, &downs, &ups);
    Check(r.a.Level() == 4 && downs.size() == downsBefore, "auto level, light stretch: 2x again, no step down there");
    std::fprintf(stderr, "  auto level, light stretch: back at 2x %.1f s into it\n",
                 ups.size() > upsBefore ? ups.back() - light : 0.0);
    Check(r.a.Level() == 4 && (ups.size() == upsBefore || ups.back() - light <= 35.0),
          "auto level, light stretch: back at 2x at most 35 s into it (until 0.98.4: 59 s; a try at the heavy spot "
          "bounced, so the wait there was 40 s)");
    Check(r.a.Hold() == re4gx::AutoLevel::kFirstHold, "auto level, light stretch: the wait back to 20 s once 2x held 120 s");
    // the next heavy spot starts with the short wait again: down, up after 20 s, down again (a bounce), then 40 s
    downs.clear();
    ups.clear();
    r.PlayGpu(40.0, 40.0, &downs, &ups);
    Check(downs.size() >= 1 && ups.size() >= 1 && ups.front() - downs.front() < 22.0,
          "auto level, the next heavy spot: the first try up after about 20 s");
    // heavy for 10 minutes (no room known here, so no memory): the bounces grow apart (20, 40, 80, 160, 300 s)
    r.PlayGpu(600.0, 40.0, &downs, &ups);
    r.PlayGpu(5.0, 40.0, &downs, &ups);  // a try up in the last seconds is back down after two slow windows
    std::fprintf(stderr, "auto level, heavy for 10 minutes: %zu steps down, %zu up, level %s, wait %.0f s\n",
                 downs.size(), ups.size(), r.a.Name(r.a.Level()).c_str(), r.a.Hold());
    Check(downs.size() <= 7 && r.a.Level() == 3, "auto level, heavy for 10 minutes: few bounces, ends at 1.5x");
    Check(r.a.Hold() >= 160.0, "auto level, heavy for 10 minutes: the wait grown to minutes");
    for (size_t i = 2; i < ups.size(); i++)
      Check(ups[i] - ups[i - 1] > ups[i - 1] - ups[i - 2], "auto level, heavy for 10 minutes: each try later than the last");
  }
  {
    // breaks (06.11.2026): the app menu (no chunks for 20 s), then a room's loading and its programs (3 s slow with
    // the GPU behind): no step down, no hold; slow on after the quiet seconds: down as before
    AutoRun r;
    r.a.Start(4, 0.0, 2, true);
    r.Play(1.5, 30.0, 0);             // a window open when the menu opens
    r.t += 20.0;                      // the menu: no chunks
    r.Play(3.0, 20.0, 1);             // the room loads, the renderer behind
    r.Play(10.0, 30.0, 0);
    Check(r.a.Level() == 4 && r.a.Downs() == 0 && r.lines.empty(), "auto level: menu and room loading: no step down");
    r.a.Restart(r.t);                 // a room starts (core_mode.cpp)
    r.Play(3.5, 20.0, 1);             // its loading within the quiet seconds
    Check(r.a.Level() == 4 && r.a.Downs() == 0, "auto level: the quiet seconds after a room start are not counted");
    r.Play(6.0, 20.0, 1);             // slow on after them: the GPU really behind
    Check(r.a.Level() == 3 && r.a.Downs() == 1, "auto level: slow after the quiet seconds: half a level down");
  }
  {
    // the bounce right after a step up
    AutoRun r;
    r.a.Start(2, 0.0);
    r.Play(6.5, 20.0, 1);
    Check(r.a.Level() == 1, "auto level: down");
    while (r.a.Ups() == 0 && r.t < 200.0)
      r.Play(0.5, 30.0, 0);
    Check(r.a.Ups() == 1, "auto level: up");
    r.Play(6.5, 20.0, 2);
    Check(r.a.Level() == 1 && r.a.Hold() == 40.0, "auto level: down again within 60 s of the step up: the next wait 40 s");
    const double downAt = r.t;
    while (r.a.Ups() == 1 && r.t < 400.0)
      r.Play(0.5, 30.0, 0);
    Check(r.t - downAt >= 35.0, "auto level: the longer wait holds");  // the step down came during the slow part
    r.Play(119.0, 30.0, 0);
    Check(r.a.Hold() == 40.0, "auto level: the longer wait kept while the step up holds less than 120 s");
    r.Play(41.0, 30.0, 0);
    Check(r.a.Level() == 2, "auto level: never above the top");
    Check(r.a.Hold() == re4gx::AutoLevel::kFirstHold, "auto level: a step up that held 120 s: the wait back to 20 s");
  }
  {
    // a renderer that starts below its top (Start's `from`) still goes up to the top where the GPU keeps up
    AutoRun r;
    r.a.Start(7, 0.0, 2, true, 6, 6);
    Check(r.a.Level() == 6 && r.a.Top() == 7, "auto level: starts at the level asked for, below the top");
    while (r.a.Ups() == 0 && r.t < 60.0)
      r.Play(0.5, 30.0, 0);
    Check(r.a.Level() == 7, "auto level: from the start below the top up to the top");
    AutoRun low;
    low.a.Start(4, 0.0, 2, true, 3, 1);
    Check(low.a.Level() == 2, "auto level: a start below the bottom takes the bottom");
    AutoRun high;
    high.a.Start(4, 0.0, 2, true, 3, 9);
    Check(high.a.Level() == 4, "auto level: a start above the top takes the top");
  }
  {
    AutoRun r;
    r.a.Start(3, 0.0);
    r.Play(6.5, 20.0, 1);
    Check(r.a.Level() == 2, "auto level: one level down after two slow windows");
    r.Play(6.5, 20.0, 1);
    Check(r.a.Level() == 1, "auto level: down one level each two windows while the GPU stays behind");
  }
  {
    // 60 FPS: the game keeps 30 pictures a second because the renderer leaves in-between pictures out
    AutoRun r;
    r.a.Start(2, 0.0);
    r.Play(6.5, 30.0, 1, true, 2);
    Check(r.a.Level() == 1 && r.a.Downs() == 1,
          "auto level: 60 FPS, half the in-between pictures left out, the GPU behind: one level down");
    Check(!r.lines.empty() && r.lines.back().find("% without their in-between picture") != std::string::npos,
          "auto level: the share left out logged");
    // a fifth left out with the GPU behind (Retroid 28.10.2026, r226 at 2x with 4x MSAA): one level down
    AutoRun fifth;
    fifth.a.Start(2, 0.0);
    fifth.Play(6.5, 30.0, 1, true, 5);
    Check(fifth.a.Level() == 1 && fifth.a.Downs() == 1,
          "auto level: 60 FPS, a fifth of the in-between pictures left out, the GPU behind: one level down");
    AutoRun idle;
    idle.a.Start(2, 0.0);
    idle.Play(20.0, 30.0, 0, true, 2);
    Check(idle.a.Level() == 2, "auto level: 60 FPS, pictures left out with the GPU idle (the processor): stays");
    AutoRun few;
    few.a.Start(2, 0.0);
    few.Play(6.5, 20.0, 1);
    while (few.a.Ups() == 0 && few.t < 200.0)
      few.Play(0.5, 30.0, 0, true, 5);
    Check(few.a.Ups() == 0, "auto level: 60 FPS, not up again while a fifth of the in-between pictures is left out");
    while (few.a.Ups() == 0 && few.t < 400.0)
      few.Play(0.5, 30.0, 0);
    Check(few.a.Ups() == 1, "auto level: 60 FPS, up again once (almost) none is left out");
  }
  {
    // the render thread waits for the GPU inside the driver: no fence behind, the game still slow
    // (Retroid 27.10.2026: the lake at level 2, 24 pictures a second, 35 ms waiting a chunk)
    AutoRun r;
    r.a.Start(2, 0.0);
    r.Play(20.0, 30.0, 0, true, 0, 8.0);
    Check(r.a.Level() == 2, "auto level: 30 pictures/s with the render thread waiting a little: stays");
    r.Play(20.0, 25.0, 0, true, 0, 3.0);
    Check(r.a.Level() == 2, "auto level: slow without waiting for the GPU (the processor): stays");
    r.Play(6.5, 24.0, 0, true, 0, 30.0);
    Check(r.a.Level() == 1 && r.a.Downs() == 1, "auto level: slow, the render thread waiting for the GPU: one level down");
    Check(!r.lines.empty() && r.lines.back().find("waiting 30.0 ms") != std::string::npos,
          "auto level: the waiting logged");
    while (r.a.Ups() == 0 && r.t < 200.0)
      r.Play(0.5, 30.0, 0, true, 0, 7.0);
    Check(r.a.Ups() == 0, "auto level: not up again while the render thread still waits 7 ms a chunk");
    while (r.a.Ups() == 0 && r.t < 400.0)
      r.Play(0.5, 30.0, 0, true, 0, 2.0);
    Check(r.a.Ups() == 1, "auto level: up again once it hardly waits");
  }
  {
    // up to the benchmark's level (0.99.5, the project owner's Retroid report 08.11.2026: 60 FPS, down to 1x after a
    // hitch, never up again): with every in-between picture shown and the game at 30, a GPU a third behind (the fence of
    // the newest in-between picture still open at every third look) goes up to the benchmark's 1.5x, not above it
    auto play = [](AutoRun &r, double seconds, unsigned behindEvery) {
      const double end = r.t + seconds;
      while (r.t < end) {
        r.t += 1.0 / 30.0;
        r.checks++;
        r.sum += behindEvery && r.checks % behindEvery == 0 ? 1u : 0u;
        std::string why;
        r.a.Chunk(r.t, r.sum, r.checks, true, &why, r.dropped, r.waited);
        if (!why.empty())
          r.lines.push_back(why);
      }
    };
    AutoRun r;
    r.a.Start(4, 0.0, 2, true, 3);  // the benchmark's 1.5x, Dynamic up to 2x (as until 0.99.13: the top above it)
    r.Play(6.5, 20.0, 1);
    r.Play(6.5, 20.0, 1);
    Check(r.a.Level() == 2, "auto level, benchmark 1.5x: down to 1x after a long hitch");
    play(r, 30.0, 3);
    Check(r.a.Level() == 3 && r.a.Ups() == 1, "auto level, benchmark 1.5x: up to 1.5x with the GPU a third behind");
    play(r, 120.0, 3);
    Check(r.a.Level() == 3 && r.a.Ups() == 1, "auto level, benchmark 1.5x: not above it unless the GPU keeps up");
    play(r, 30.0, 0);
    Check(r.a.Level() == 4 && r.a.Ups() == 2, "auto level, benchmark 1.5x: 2x once the GPU keeps up");
    AutoRun half;
    half.a.Start(4, 0.0, 2, true, 3);
    half.Play(13.0, 20.0, 1);
    play(half, 60.0, 2);
    Check(half.a.Level() == 2 && half.a.Ups() == 0, "auto level, benchmark 1.5x: not up with the GPU half behind");
    AutoRun none;
    none.a.Start(4, 0.0, 2, true);  // no benchmark: as before
    none.Play(13.0, 20.0, 1);
    play(none, 60.0, 3);
    Check(none.a.Level() == 2 && none.a.Ups() == 0, "auto level, no benchmark: not up with the GPU a third behind");
  }
  {
    // 60 FPS (0.99.5, the project owner's reports 08.11.2026, GLES and Vulkan): a heavy moment at 2x took it to 1.5x;
    // then he stood still facing a wall, 60 shown a second, no in-between picture left out, the fences 0.7 behind, and
    // it never went back up. Now: up again 20 s later; a level too heavy goes back within 5 s, and each next try
    // waits longer (no pendulum); below the top a status line every 10 s says why it stays.
    // `behindOf10`: of every 10 looks that many find the GPU behind; `droppedEvery`: one in-between picture of so many
    // chunks left out (0: none)
    auto play60 = [](AutoRun &r, double seconds, unsigned behindOf10, unsigned droppedEvery,
                     std::vector<std::string> *status) {
      const double end = r.t + seconds;
      while (r.t < end) {
        r.t += 1.0 / 30.0;
        r.checks++;
        r.sum += r.checks % 10 < behindOf10 ? 1u : 0u;
        if (droppedEvery && r.checks % droppedEvery == 0)
          r.dropped++;
        std::string why, line;
        r.a.Chunk(r.t, r.sum, r.checks, true, &why, r.dropped, r.waited, true, &line);
        if (!why.empty())
          r.lines.push_back(why);
        if (!line.empty() && status)
          status->push_back(line);
      }
    };
    AutoRun r;
    std::vector<std::string> status;
    r.a.Start(4, 0.0, 2, true, 3);  // the benchmark's 1.5x, Dynamic up to 2x (the owner's Retroid until 0.99.13)
    play60(r, 6.5, 10, 4, &status);  // heavy: a quarter left out, the GPU behind
    Check(r.a.Level() == 3, "auto level, 60 FPS: a heavy moment takes 2x to 1.5x");
    const double downAt = r.t;
    while (r.a.Ups() == 0 && r.t < downAt + 120.0)
      play60(r, 0.5, 7, 0, &status);  // standing still: none left out, the fences 0.7 behind (as the owner's GLES log)
    // (the step down came at 4 s, the heavy part went on to 6.5 s: 20 s after the step down is 17.5 s after it)
    Check(r.a.Level() == 4 && r.t - downAt >= 17.4 && r.t - downAt <= 22.5,
          "auto level, 60 FPS: steady at 1.5x (none left out, fences 0.7 behind): back at 2x 20 s after the step down");
    std::fprintf(stderr, "  auto level, 60 FPS: back at 2x %.1f s after the step down\n", r.t - downAt);
    Check(!r.lines.empty() && r.lines.back().find("s steady, room for it") != std::string::npos,
          "auto level, 60 FPS: the step up logged");
    bool told = false;
    for (const std::string &l : status)
      told = told || l.find("dynamic resolution: stays at 1.5x below 2x: ") != std::string::npos;
    Check(told, "auto level, 60 FPS: a status line says why it stays below the top");
    const unsigned downs = r.a.Downs();
    play60(r, 60.0, 9, 0, &status);  // steady at 2x: it stays
    Check(r.a.Level() == 4 && r.a.Downs() == downs, "auto level, 60 FPS: steady at 2x, it stays");
    // in-between pictures left out at 1.5x: no step up, the status says so
    AutoRun lost;
    std::vector<std::string> lostStatus;
    lost.a.Start(4, 0.0, 2, true, 3);
    play60(lost, 6.5, 10, 4, &lostStatus);
    play60(lost, 60.0, 7, 20, &lostStatus);  // a twentieth left out (5 %): not steady
    // (the window across the switch from heavy to light may take it half a level further down: no matter)
    Check(lost.a.Level() <= 3 && lost.a.Ups() == 0, "auto level, 60 FPS: not up while in-between pictures are left out");
    told = false;
    for (const std::string &l : lostStatus)
      told = told || l.find("in-between pictures left out") != std::string::npos;
    Check(told, "auto level, 60 FPS: the status names the in-between pictures left out");
    // too heavy at 2x, fine at 1.5x for 5 minutes (no room known, no GPU time: the waits alone): tries 2x again and
    // again, each try later than the last
    AutoRun swing;
    swing.a.Start(4, 0.0, 2, true, 3);
    std::vector<double> ups;
    while (swing.t < 300.0) {
      const unsigned before = swing.a.Ups();
      if (swing.a.Level() == 4)
        play60(swing, 0.5, 10, 4, nullptr);
      else
        play60(swing, 0.5, 7, 0, nullptr);
      if (swing.a.Ups() != before)
        ups.push_back(swing.t);
    }
    std::fprintf(stderr, "  auto level, 60 FPS, 2x too heavy for 5 minutes: %u steps down, %zu up, the wait %.0f s\n",
                 swing.a.Downs(), ups.size(), swing.a.Hold());
    Check(swing.a.Downs() <= 5 && swing.a.Downs() >= 2, "auto level, 60 FPS: 2x too heavy: few tries in 5 minutes");
    Check(!ups.empty() && ups.front() <= 25.0, "auto level, 60 FPS: the first try within 25 s");
    for (size_t i = 2; i < ups.size(); i++)
      Check(ups[i] - ups[i - 1] > ups[i - 1] - ups[i - 2], "auto level, 60 FPS: each try later than the last");
    Check(swing.a.Hold() >= 80.0, "auto level, 60 FPS: the wait grown after the bounces");
  }
  {
    // in halves (the app): from 2x (4) half a level at a time, never below 1x (2), named "1.5x"
    AutoRun r;
    r.a.Start(4, 0.0, 2, true);
    r.Play(6.5, 20.0, 1);
    Check(r.a.Level() == 3 && !r.lines.empty() && r.lines.back().find("level 2x -> 1.5x") != std::string::npos,
          "auto level in halves: 2x -> 1.5x");
    r.Play(6.5, 20.0, 1);
    Check(r.a.Level() == 2, "auto level in halves: 1.5x -> 1x");
    r.Play(10.0, 20.0, 1);
    Check(r.a.Level() == 2, "auto level in halves: never below 1x");
  }
}

// 0.99.14 (the project owner's Retroid report 09914-benchmark-dynres): "Dynamic" with the GPU's time a picture, the
// rooms remembered, menus, movies and loading. A simulated device at 60 FPS: each game picture (30 a second) and its
// in-between picture take the GPU `ms3x` (its time at 3x) times the level's pixels over 3x's, each picture with up to
// `jitter` more or less; when the two do not fit into a game picture's 33.4 ms, the in-between picture is left out
// (the game keeps its pace), and the 60 FPS pacer (SmoothPacer, as core_mode.cpp) pauses them when that comes again
// and again. The fences stand at 1.0 with 60 FPS whatever the GPU does (the owner's log). Figures of the report: at the
// dock 2.5x 12.4 ms, 3x 15.3, 3.5x 21; in r333 3x 15.7-17.0, 2.5x 15.4-17.7 at its heaviest; r101 3x 11-15.
struct GpuRun {
  re4gx::AutoLevel a;
  re4gx::SmoothPacer pacer;
  re4gx::AutoLevel::Sample s;
  std::mt19937 rng{1234};
  std::vector<std::string> lines, status;
  std::vector<double> downs, ups;
  double jitter = 0.10;
  bool gpuKnown = true;
  double gpuFactor = 1.0;  // a timer that reads this many times the GPU's time (a broken one)
  GpuRun() {
    s.sixty = true;
    s.smooth = true;
  }
  // `ms3x`: the GPU's time a picture at 3x; `room`; `calm`: menu or movie pictures; `loadMs`: loading on the render
  // thread a second, and with it `lateShare` of the in-between pictures left out (the render thread busy, not the
  // GPU); `rate`: game pictures a second (below 30: the processor)
  void Play(double seconds, double ms3x, int room, bool calm = false, double loadMs = 0.0, double lateShare = 0.0,
            double rate = 30.0) {
    std::uniform_real_distribution<double> u(-1.0, 1.0), p(0.0, 1.0);
    const double end = s.t + seconds;
    while (s.t < end) {
      s.t += 1.0 / rate;
      s.room = room;
      s.calm = calm;
      const double pixels = static_cast<double>(a.Level()) * a.Level() / 36.0;
      const double g1 = ms3x * pixels * (1.0 + jitter * u(rng)), g2 = ms3x * pixels * (1.0 + jitter * u(rng));
      // (while the pacer pauses them only the game picture is drawn)
      const bool gpuLate = pacer.Off() ? g1 > 1000.0 / rate : g1 + g2 > 1000.0 / rate;
      const bool threadLate = lateShare > 0.0 && p(rng) < lateShare;
      const bool behind = !calm && (gpuLate || threadLate);
      // (core_mode.cpp: a chunk behind counts as left out, the pacer then says whether to make one: false when behind
      // or paused)
      if (behind)
        s.dropped++;
      const bool between = !calm && pacer.Chunk(s.t, behind, nullptr);
      s.smooth = !pacer.Off();
      s.pauses = pacer.Offs();
      if (gpuKnown) {
        s.gpuUs += static_cast<unsigned long long>(g1 * 1000.0 * gpuFactor);
        s.gpuPictures++;
        if (between) {
          s.gpuUs += static_cast<unsigned long long>(g2 * 1000.0 * gpuFactor);
          s.gpuPictures++;
        }
      }
      s.behindSum += 1;
      s.behindChecks++;
      s.loadUs += static_cast<unsigned long long>(loadMs * 1000.0 / rate);
      const int was = a.Level();
      std::string why, line;
      a.Chunk(s, true, &why, &line);
      if (!why.empty())
        lines.push_back(why);
      if (!line.empty())
        status.push_back(line);
      if (a.Level() < was)
        downs.push_back(s.t);
      if (a.Level() > was)
        ups.push_back(s.t);
    }
  }
  // the lines so far (a failing check's context)
  void Dump(const char *why) const {
    std::fprintf(stderr, "  -- %s: level %s, %zu lines, %zu status lines\n", why, a.Name(a.Level()).c_str(),
                 lines.size(), status.size());
    for (const std::string &l : lines)
      std::fprintf(stderr, "     %s\n", l.c_str());
    for (const std::string &l : status)
      std::fprintf(stderr, "     %s\n", l.c_str());
  }
  bool Told(const char *what) const {
    for (const std::string &l : status)
      if (l.find(what) != std::string::npos)
        return true;
    return false;
  }
  void Room(double t) { a.Restart(t); }  // core_mode.cpp at a room's start
};

void TestAutoLevelGpu() {
  {
    // the owner's case as 0.99.13 had it, now with the top at the benchmark's 3x: r333 at its heaviest (3x 16.5 ms a
    // picture): down to 2.5x within seconds; 12 minutes more at the heaviest: no room for 3x (2.5x takes 11.5 ms, 3x
    // would take about 16.5), never tried
    GpuRun r;
    r.a.Start(6, 0.0, 2, true, 6);
    r.Play(10.0, 16.5, 0x333);
    if (r.a.Level() != 5)
      r.Dump("r333");
    Check(r.a.Level() == 5 && r.downs.size() == 1, "auto level GPU: r333 too heavy for 3x: 2.5x within 10 s");
    Check(!r.lines.empty() && r.lines.back().find("not tried again in r333") != std::string::npos &&
              r.lines.back().find("% of 16.7") != std::string::npos,
          "auto level GPU: the step down names the GPU's share and the room remembered");
    if (!r.lines.empty())
      std::fprintf(stderr, "  %s\n", r.lines.back().c_str());
    r.Play(720.0, 16.5, 0x333);
    Check(r.a.Level() == 5 && r.downs.size() == 1 && r.ups.empty(),
          "auto level GPU: 12 minutes in r333 at 2.5x, no try at 3x (no up and down)");
    Check(r.Told("no room for 3x"), "auto level GPU: the status says why: no room for 3x");
    // a lighter room: up to 3x once the wait is over (20 s after the step down long past: the quiet 4 s and 16 s)
    r.Room(r.s.t);
    const double entered = r.s.t;
    r.Play(60.0, 11.0, 0x101);
    Check(r.a.Level() == 6 && r.ups.size() == 1 && r.ups[0] - entered <= 21.0,
          "auto level GPU: a lighter room (3x 11 ms): 3x within 21 s");
    r.Play(300.0, 11.0, 0x101);
    Check(r.a.Level() == 6 && r.downs.size() == 1, "auto level GPU: 5 minutes at 3x in the lighter room, no step down");
    // back in r333 within 10 minutes of its failure would still be remembered; 13 minutes later it is tried again
    r.Room(r.s.t);
    r.Play(30.0, 16.5, 0x333);
    Check(r.a.Level() == 5 && r.downs.size() == 2, "auto level GPU: back in r333 at its heaviest: 2.5x again");
    std::fprintf(stderr, "  %s\n", r.a.Summary(r.s.t).c_str());
    Check(r.a.Summary(r.s.t).find("r333 below 3x") != std::string::npos, "auto level GPU: the summary names r333");
  }
  {
    // a level just at its limit (the dock at 3x: 15.3 ms, 92 %): it stays there, no step down, no step up
    GpuRun r;
    r.jitter = 0.05;
    r.a.Start(6, 0.0, 2, true, 6);
    r.Play(600.0, 15.3, 0x11b);
    std::fprintf(stderr, "  auto level GPU, 3x at 92 %% for 10 minutes: %zu down, %zu up\n", r.downs.size(), r.ups.size());
    Check(r.downs.size() <= 1 && r.ups.empty(), "auto level GPU: 3x at 92 % for 10 minutes: at most one step, no pendulum");
  }
  {
    // the pendulum of 0.99.13 (top half a level above the benchmark): top 3.5x over a 3x that holds; 3.5x is tried at
    // most once in the room, and with the GPU's time not at all once 3x shows no room
    GpuRun r;
    r.a.Start(7, 0.0, 2, true, 6);
    r.Play(600.0, 12.5, 0x101);  // 3x 12.5 ms: 3.5x about 17 ms, more than 16.7
    std::fprintf(stderr, "  auto level GPU, top 3.5x over a 3x at 12.5 ms, 10 minutes: %zu down, %zu up, level %s\n",
                 r.downs.size(), r.ups.size(), r.a.Name(r.a.Level()).c_str());
    Check(r.a.Level() == 6 && r.downs.size() == 1 && r.ups.empty(),
          "auto level GPU: 3.5x down once to 3x, then never tried again (until 0.99.13: again every 10-40 s)");
  }
  {
    // movies and menus say nothing: below the top, 60 s of a movie (the game's own 60 a second) or a game menu with
    // the GPU idle: no step up (0.99.13: the ending movie took 2x to 3.5x); then play: up
    GpuRun movie;
    movie.a.Start(6, 0.0, 2, true, 6, 4);
    movie.Play(60.0, 3.0, 0x333, true, 0.0, 0.0, 60.0);
    Check(movie.a.Level() == 4 && movie.ups.empty(), "auto level GPU: a movie at 2x for 60 s: no step up");
    Check(movie.Told("a game menu or a movie"), "auto level GPU: the status says the movie is not judged");
    GpuRun menu;
    menu.a.Start(6, 0.0, 2, true, 6, 4);
    menu.Play(60.0, 3.0, 0x333, true);
    Check(menu.a.Level() == 4 && menu.ups.empty(), "auto level GPU: a game menu for 60 s: no step up");
    menu.Play(60.0, 8.0, 0x333);
    Check(menu.a.Level() == 6, "auto level GPU: play after the menu, room to spare: up to 3x");
  }
  {
    // loading (HD textures read on the render thread, shaders made): a fifth of the in-between pictures late while
    // 60 ms a second are spent loading, the GPU at 60 %: no step down; the same with the GPU's time not measured
    // (Mali GL): the loading alone keeps it from counting
    GpuRun r;
    r.a.Start(6, 0.0, 2, true, 6);
    r.Play(60.0, 10.0, 0x330, false, 60.0, 0.2);
    Check(r.a.Level() == 6 && r.downs.empty(), "auto level GPU: loading with a fifth late: no step down");
    GpuRun blind;
    blind.gpuKnown = false;
    blind.a.Start(6, 0.0, 2, true, 6);
    blind.Play(60.0, 10.0, 0x330, false, 60.0, 0.2);
    Check(blind.a.Level() == 6 && blind.downs.empty(),
          "auto level GPU: loading, the GPU's time not measured: no step down either");
    // the same late pictures without the loading figure and without the GPU's time: as until 0.99.13, down
    GpuRun old;
    old.gpuKnown = false;
    old.a.Start(6, 0.0, 2, true, 6);
    old.Play(60.0, 10.0, 0x330, false, 0.0, 0.2);
    Check(old.a.Level() < 6, "auto level GPU: late pictures, nothing measured: down (as before)");
  }
  {
    // the processor: the game at 25 pictures a second, the GPU at half its time: no step down, a line says why
    GpuRun r;
    r.a.Start(6, 0.0, 2, true, 6);
    r.Play(60.0, 8.0, 0x210, false, 0.0, 0.3, 25.0);
    Check(r.a.Level() == 6 && r.downs.empty(), "auto level GPU: the processor slow, the GPU idle: no step down");
    Check(r.Told("not the resolution's doing"), "auto level GPU: the line says the late pictures are not the GPU's");
  }
  {
    // a timer that cannot be trusted (it reads 30 times the GPU's time, as GL's once did with MSAA): not used; the
    // level goes up as without it
    GpuRun r;
    r.gpuFactor = 30.0;
    r.a.Start(6, 0.0, 2, true, 6, 4);
    r.Play(60.0, 8.0, 0x101);
    Check(r.a.Level() == 6, "auto level GPU: an implausible timer is left out, up as without it");
  }
  {
    // the memory over a new renderer: the same top keeps it, another top starts it anew
    GpuRun r;
    r.a.Start(6, 0.0, 2, true, 6);
    r.Play(10.0, 16.5, 0x333);
    Check(r.a.Level() == 5, "auto level GPU: down in r333");
    r.a.Start(6, r.s.t, 2, true, 6, 5);
    Check(r.a.Blocked(6, r.s.t, 0x333) > 0.0 && r.a.Blocked(6, r.s.t, 0x101) == 0.0 && r.a.Blocked(5, r.s.t, 0x333) == 0.0,
          "auto level GPU: a new renderer with the same top remembers 3x in r333 (not 2.5x, not other rooms)");
    // where a new renderer starts (core_mode.cpp): in r333 below 3x, elsewhere at the top
    Check(r.a.StartLevel(6, 6, r.s.t, 0x333, 2) == 5 && r.a.StartLevel(6, 6, r.s.t, 0x101, 2) == 6 &&
              r.a.StartLevel(6, 6, r.s.t + 601.0, 0x333, 2) == 6 && r.a.StartLevel(7, 7, r.s.t, 0x333, 2) == 7,
          "auto level GPU: a new renderer in r333 starts at 2.5x, in other rooms, 10 minutes later or with another top "
          "at the top");
    r.a.Start(5, r.s.t, 2, true, 5);
    r.a.Start(6, r.s.t, 2, true, 6);
    Check(r.a.Blocked(6, r.s.t, 0x333) == 0.0, "auto level GPU: another top in between starts the memory anew");
  }
  {
    // 60 FPS switched off with the same top for 30 and 60 FPS (no new renderer): what did not hold at 16.7 ms says
    // nothing at 33.4 ms, the memory goes (0.99.15, review of 0.99.14)
    GpuRun r;
    r.a.Start(6, 0.0, 2, true, 6);
    r.Play(10.0, 16.5, 0x333);
    Check(r.a.Level() == 5 && r.a.Blocked(6, r.s.t, 0x333) > 0.0, "auto level GPU, 60 -> 30: 3x did not hold in r333");
    r.s.sixty = r.s.smooth = false;
    r.Play(0.1, 16.5, 0x333);
    Check(r.a.Blocked(6, r.s.t, 0x333) == 0.0, "auto level GPU, 60 -> 30: the memory of 60 FPS goes");
    r.s.sixty = r.s.smooth = true;
    r.Play(0.1, 16.5, 0x333);
    Check(r.a.Level() == 5, "auto level GPU, 30 -> 60: the level stays until a window says otherwise");
  }
  {
    // the memory itself: a heavy moment in r333 takes 3x to 2.5x; then r333 light again (3x would take 10 ms: room
    // enough), but 3x is not tried there for 10 minutes; in another room at once (after the wait); after 10 minutes in
    // r333 too
    GpuRun r;
    r.a.Start(6, 0.0, 2, true, 6);
    r.Play(10.0, 16.5, 0x333);
    Check(r.a.Level() == 5, "auto level GPU, memory: a heavy moment in r333: 2.5x");
    const double downAt = r.downs.empty() ? 0.0 : r.downs.back();
    r.Play(500.0, 10.0, 0x333);
    Check(r.a.Level() == 5 && r.ups.empty(), "auto level GPU, memory: r333 light again, 3x not tried there (8 minutes)");
    Check(r.Told("did not hold in r333"), "auto level GPU, memory: the status says 3x did not hold in r333");
    r.Play(120.0, 10.0, 0x333);
    Check(r.a.Level() == 6 && r.ups.size() == 1 && r.ups[0] - downAt >= 599.0 && r.ups[0] - downAt <= 620.0,
          "auto level GPU, memory: r333 tried at 3x again 10 minutes after it did not hold");
    GpuRun other;
    other.a.Start(6, 0.0, 2, true, 6);
    other.Play(10.0, 16.5, 0x333);
    other.Room(other.s.t);
    const double entered = other.s.t;
    other.Play(40.0, 10.0, 0x334);
    Check(other.a.Level() == 6 && !other.ups.empty() && other.ups[0] - entered <= 21.0,
          "auto level GPU, memory: in another room 3x again after the wait (20 s, the quiet 4 s and 16 s steady)");
  }
}

void TestFog(re4gx::GxRenderer &r) {
  // linear fog, orthographic: ze = A * depth - C; A = 1, C = 0 -> factor = depth
  Builder b;
  Baseline(b);
  DisplayCopy(b, true, kBlack);
  const auto fogWord = [](float f) {
    const std::uint32_t v = Bits(f);
    return ((v >> 12) & 0x7FF) | ((v >> 23) & 0xFF) << 11 | (v >> 31) << 19;
  };
  b.Bp(0xEE, fogWord(1.0f));
  b.Bp(0xF1, fogWord(0.0f) | 1u << 20 | 2u << 21); // orthographic, linear
  b.Bp(0xF2, 0xFFFFFF);                              // white fog
  Quad(b, 0, 0, 50, 50, -0.5f, kBlack);              // depth 0.5 -> half fog
  r.Run(b.Chunk());
  auto p = EfbPixel(r, 25, 25);
  Check(Near(p, 128, 128, 128, 2), "fog: linear, half way at depth 0.5");
  if (!Near(p, 128, 128, 128, 2))
    Print("fog", p);
  // (1.3.0) Blood Mist (SetFogTint): off the fog as before; light and strong turn the thick white fog (depth 0.9)
  // blood red (its brightness 255 * 0.75, no brighter than 105: 105, 34, 44 at strong), the thin fog at depth 0.1
  // hardly (smoothstep(0.2, 0.85, fog))
  const auto mist = [&](int level, float depth) {
    r.SetFogTint(level);
    Builder m;
    Baseline(m);
    DisplayCopy(m, true, kBlack);
    m.Bp(0xEE, fogWord(1.0f));
    m.Bp(0xF1, fogWord(0.0f) | 1u << 20 | 2u << 21);
    m.Bp(0xF2, 0xFFFFFF);
    Quad(m, 0, 0, 50, 50, -depth, kBlack);
    r.Run(m.Chunk());
    return EfbPixel(r, 25, 25);
  };
  const auto off = mist(0, 0.9f), light = mist(1, 0.9f), strong = mist(2, 0.9f), thin = mist(2, 0.1f);
  r.SetFogTint(0);
  std::printf("  Blood Mist: thick fog off %d %d %d, light %d %d %d, strong %d %d %d; thin fog strong %d %d %d\n", off[0],
              off[1], off[2], light[0], light[1], light[2], strong[0], strong[1], strong[2], thin[0], thin[1], thin[2]);
  Check(Near(off, 230, 230, 230, 2), "Blood Mist off: the fog as the game sets it");
  Check(Near(strong, 94, 30, 39, 3), "Blood Mist strong: the thick fog blood red");
  Check(light[0] > strong[0] && light[1] > light[0] / 2 && light[1] < off[1] - 60, "Blood Mist light: between");
  Check(Near(thin, 26, 26, 26, 2), "Blood Mist: the thin fog near the camera keeps its colour");
}

// Random TEV setups: every generated shader compiles and links.
void TestShaderVariety(re4gx::GxRenderer &r) {
  std::mt19937 rng(42);
  const unsigned before = r.Stats().shaderErrors;
  for (int round = 0; round < 60; round++) {
    Builder b;
    Baseline(b);
    const unsigned stages = 1 + rng() % 16, ind = rng() % 3;
    b.Bp(0x00, (2u + 0) | 2u << 4 | (stages - 1) << 10 | ind << 16 | (rng() % 3) << 14);
    b.Xf(0x103F, {2});
    b.Xf(0x1040, {static_cast<std::uint32_t>(5u << 7 | (rng() & 2))});
    b.Xf(0x1041, {static_cast<std::uint32_t>(6u << 7 | (rng() & 6))});
    b.Xf(0x1012, {static_cast<std::uint32_t>(rng() & 1)});
    b.Xf(0x1009, {2});
    b.Xf(0x100E, {static_cast<std::uint32_t>(rng() & 0x7FFF)});
    b.Xf(0x100F, {static_cast<std::uint32_t>(rng() & 0x7FFF)});
    b.Xf(0x1010, {static_cast<std::uint32_t>(rng() & 0x7FFF)});
    b.Xf(0x1011, {static_cast<std::uint32_t>(rng() & 0x7FFF)});
    for (unsigned s = 0; s < stages; s++) {
      b.Bp(0xC0 + 2 * s, rng() & 0xFFFFFF);
      b.Bp(0xC1 + 2 * s, rng() & 0xFFFFFF);
      b.Bp(0x10 + s, ind ? (rng() & 0x1FFFFF) : 0);
    }
    for (int i = 0; i < 8; i++) {
      b.Bp(0x28 + i, rng() & 0xFFFFFF);
      b.Bp(0xF6 + i, rng() & 0xFFFFFF);
    }
    b.Bp(0x27, rng() & 0xFFFFFF);
    b.Bp(0xF3, rng() & 0xFFFFFF);
    b.Bp(0xF1, rng() & 0xFFFFFF);
    std::vector<std::uint8_t> v;
    for (int i = 0; i < 3; i++) {
      const float p[3] = {static_cast<float>(i * 10), static_cast<float>(i * 7), 0};
      const float n[3] = {0, 0, 1};
      const float st[4] = {0.1f, 0.2f, 0.3f, 0.4f};
      v.insert(v.end(), reinterpret_cast<const std::uint8_t *>(p), reinterpret_cast<const std::uint8_t *>(p) + 12);
      v.insert(v.end(), reinterpret_cast<const std::uint8_t *>(n), reinterpret_cast<const std::uint8_t *>(n) + 12);
      v.insert(v.end(), kRed, kRed + 4);
      v.insert(v.end(), kGreen, kGreen + 4);
      v.insert(v.end(), reinterpret_cast<const std::uint8_t *>(st), reinterpret_cast<const std::uint8_t *>(st) + 16);
    }
    b.Draw(RE4_GX_V_NORMAL | RE4_GX_V_COLOR0 | RE4_GX_V_COLOR1 | RE4_GX_V_TEX0 | (RE4_GX_V_TEX0 << 1), 48, v, 3);
    r.Run(b.Chunk());
  }
  Check(r.Stats().shaderErrors == before, "random TEV setups: every shader compiles");
  std::fprintf(stderr, "  shaders built: %u\n", r.Stats().programs);
}

} // namespace

// The game's brightness option (main_sub.cpp Bg_brightness_set): the seven
// copy filter taps (BP 0x53/0x54, 1/64 each) of the display copy sum to 64 at
// the normal setting; more brightens, less darkens the copied picture. Since
// 1.2.10 a display copy away from 64 takes it as brightness (kCopyFs), 1 - (1 - c)^g with g = sum / 64, white stays
// white; since 1.3.0 the brighter settings the middle way: half that, half the GameCube's gain c * g, clipped (until
// 1.2.10); the darker ones as in 1.2.10 (the project owner: "Nur Helle Seite."): grey 100 becomes 120 at sum 79, 164
// at 114 (+50), 216 at 160 (1.2.10: 117, 150, 182; until then 123, 178, 250), 81 at 49 and 59 at 34 (the darkest;
// until 1.2.10 77, 53); white stays white at 34 (until 1.2.10 135) and at 114.
void TestCopyFilter(re4gx::GxRenderer &r) {
  const std::uint8_t grey[4] = {100, 100, 100, 255}, white[4] = {255, 255, 255, 255};
  struct {
    unsigned taps[7];
    const std::uint8_t *colour;
    int expect;
    const char *what;
  } cases[] = {{{8, 8, 10, 12, 10, 8, 8}, grey, 100, "copy filter: sum 64 (normal brightness) keeps the colour"},
               {{10, 10, 12, 15, 12, 10, 10}, grey, 120, "copy filter: sum 79 brightens (the middle way, g = 79/64)"},
               {{14, 14, 18, 22, 18, 14, 14}, grey, 164, "copy filter: sum 114 (+50) brightens (the middle way)"},
               {{14, 14, 18, 22, 18, 14, 14}, white, 255, "copy filter: sum 114 (+50) keeps white white"},
               {{6, 6, 8, 9, 8, 6, 6}, grey, 81, "copy filter: sum 49 darkens as 1 - (1 - c)^(49/64) (1.2.10)"},
               {{4, 4, 5, 8, 5, 4, 4}, grey, 59, "copy filter: sum 34 (the darkest) darkens as 1 - (1 - c)^(34/64)"},
               {{4, 4, 5, 8, 5, 4, 4}, white, 255, "copy filter: sum 34 (the darkest) keeps white white"},
               {{20, 20, 25, 30, 25, 20, 20}, grey, 216, "copy filter: sum 160 brightens and stays in range"}};
  for (const auto &c : cases) {
    Builder b;
    Baseline(b);
    b.Bp(0x53, c.taps[0] | c.taps[1] << 6 | c.taps[2] << 12 | c.taps[3] << 18);
    b.Bp(0x54, c.taps[4] | c.taps[5] << 6 | c.taps[6] << 12);
    DisplayCopy(b, true, kBlack);
    Quad(b, 10, 20, 110, 70, 0, c.colour);
    DisplayCopy(b, false, kBlack);
    r.Run(b.Chunk());
    auto px = TexPixel(r.Xfb(nullptr, nullptr), 50, 40);
    Check(Near(px, c.expect, c.expect, c.expect), c.what);
    if (!Near(px, c.expect, c.expect, c.expect))
      Print("xfb", px);
  }
  // back to the normal filter for the tests after
  Builder b;
  Baseline(b);
  b.Bp(0x53, 8 | 8 << 6 | 10 << 12 | 12 << 18);
  b.Bp(0x54, 10 | 8 << 6 | 8 << 12);
  DisplayCopy(b, true, kBlack);
  r.Run(b.Chunk());
}

// The gameplay autofocus (BP 0x5A, the core's marker; runtime/dof.cpp): a
// perspective scene (near 100, far 1,000,000 as the game's): far behind, a
// red / blue edge at x = 160 (20 m away); at the centre a grey card 1 m
// away (the focus); right of it a near green / white edge at 1.5 m. The
// marker softens the far edge, the near one stays sharp; with nothing near at
// the centre (looking into the distance) the picture stays as it is.
void QuadAt(Builder &b, float sx0, float sy0, float sx1, float sy1, float distance, const std::uint8_t c[4]) {
  // screen pixels through the viewport of Baseline (centre 320, 264; half 320 x 264)
  auto x = [&](float sx) { return (sx - 320.0f) / 320.0f * distance; };
  auto y = [&](float sy) { return (264.0f - sy) / 264.0f * distance; };
  std::vector<std::uint8_t> v;
  V(v, x(sx0), y(sy0), -distance, c);
  V(v, x(sx1), y(sy0), -distance, c);
  V(v, x(sx1), y(sy1), -distance, c);
  V(v, x(sx0), y(sy1), -distance, c);
  b.Draw(RE4_GX_V_COLOR0, 16, v, 4, 0x80);
}

// Grim Mist (1.3.9, SetGrimMist): a row of squares in the scene, each another object by its owner tag, all of the same
// brown but the effects; what turns grey and darker, what keeps its colour, and what must not be touched.
struct GrimLook {
  std::vector<std::uint8_t> room, figure, item, weapon, fire, haze, hud, shape, factor, fog, night, back, copy, water;
};

void GrimScene(Builder &b, bool still) {
  const std::uint8_t brown[4] = {180, 120, 60, 255}, fire[4] = {255, 120, 20, 255}, pale[4] = {200, 190, 170, 255},
                     half[4] = {128, 128, 128, 255}, fogged[4] = {100, 95, 80, 255};
  const float n = 100.0f, f = 1000000.0f;
  Baseline(b);
  b.flags |= RE4_GX_CHUNK_XFB | (still ? RE4_GX_CHUNK_STILL : 0);
  DisplayCopy(b, true, kBlack);
  const std::uint32_t blend = b.bp[0x41], depth = b.bp[0x40];
  // the background as bio4_AddBgColor draws it, before any object: the fog's colour added at the far plane, flat
  b.Bp(0x40, 0x1F);
  b.Bp(0x41, (blend & ~0x7E1u) | 1u | 1u << 5 | 1u << 8);
  Quad(b, 0, 300, 640, 340, 0, fogged);
  b.Bp(0x41, blend);
  b.Bp(0x40, depth);
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  const auto at = [&](int i, std::uint32_t table, std::uint32_t life, const std::uint8_t c[4]) {
    b.Owner(0x80001000u + static_cast<std::uint32_t>(i) * 0x100u, 0x80002000u, table, life);
    QuadAt(b, static_cast<float>(i) * 40.0f, 100, static_cast<float>(i) * 40.0f + 30.0f, 130, 2000.0f, c);
  };
  at(0, 0x0B, ~0u, brown);                          // the room
  at(1, 0x0D | RE4_GX_OWNER_FIGURE, ~0u, brown);    // a figure
  at(2, 0x0D | RE4_GX_OWNER_KEEP, ~0u, brown);      // an item
  at(3, 0x0D | RE4_GX_OWNER_PART, ~0u, brown);      // a weapon in a picture with real-time shadows
  at(4, 0x10, 0x00050010u, fire);                   // a flame
  at(5, 0x11, 0x00060010u, pale);                   // mist
  at(6, 0x13, ~0u, brown);                          // the HUD (drawn in perspective too)
  at(7, 0x08, ~0u, brown);                          // a shape for the game's own shadows
  at(8, 0x0B, ~0u, brown);                          // the room with a draw over it that halves it
  b.Bp(0x40, 0x1F);
  b.Bp(0x41, (blend & ~0x7E1u) | 1u | 0u << 5 | 2u << 8);  // colour below * this one
  at(8, 0x0B, ~0u, half);
  b.Bp(0x41, blend);
  b.Bp(0x40, depth);
  // a copy of the first two squares, shown again by an effect (heat haze) and by the room (water)
  b.Bp(0x49, 0 | 100u << 10);
  b.Bp(0x4A, 63 | 31u << 10);
  b.Bp(0x4D, 64);
  b.Bp(0x4B, 0x600000 >> 5);
  b.Bp(0x52, 6u << 4 | 2u << 15);
  b.Bp(0x4A, 639 | 527u << 10);
  b.Bp(0x00, 1u | 1u << 4);
  b.Xf(0x103F, {1});
  b.Xf(0x1040, {5u << 7});
  const std::uint32_t order = b.bp[0x28], combine = b.bp[0xC0];
  b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
  b.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);
  b.Bp(0x88, 63 | 31 << 10 | 6u << 20);
  b.Bp(0x30, 63);
  b.Bp(0x31, 31);
  b.Texture(0, 0x600000ull | 1ull << 32, RE4_GX_TEX_COPY, 0x600000, 64, 32, 6, {});
  for (int i = 0; i < 2; i++) {
    b.Owner(0x80003000u + static_cast<std::uint32_t>(i) * 0x100u, 0x80002000u, 0x10, i == 0 ? 0x00070010u : ~0u);
    const auto x = [](float sx) { return (sx - 320.0f) / 320.0f * 2000.0f; };
    const auto y = [](float sy) { return (264.0f - sy) / 264.0f * 2000.0f; };
    const float left = static_cast<float>(i) * 80.0f;
    std::vector<std::uint8_t> v;
    VT(v, x(left), y(200), -2000.0f, kWhite, 0, 0);
    VT(v, x(left + 64), y(200), -2000.0f, kWhite, 1, 0);
    VT(v, x(left + 64), y(232), -2000.0f, kWhite, 1, 1);
    VT(v, x(left), y(232), -2000.0f, kWhite, 0, 1);
    b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
  }
  b.Bp(0x00, 1u << 4);
  b.Xf(0x103F, {0});
  b.Bp(0x28, order);
  b.Bp(0xC0, combine);
  // full fog on the room: a haze by day, then the night's
  const auto fogWord = [](float value) {
    const std::uint32_t v = Bits(value);
    return ((v >> 12) & 0x7FF) | ((v >> 23) & 0xFF) << 11 | (v >> 31) << 19;
  };
  b.Bp(0xEE, fogWord(1.0f));
  b.Bp(0xEF, 0x800000);
  b.Bp(0xF0, 1);
  b.Bp(0xF1, fogWord(-10.0f) | 2u << 21);
  b.Bp(0xF2, 100u << 16 | 95u << 8 | 80u);
  at(9, 0x0B, ~0u, brown);
  b.Bp(0xF2, 40u << 16 | 30u << 8 | 20u);
  at(10, 0x0B, ~0u, brown);
  b.Bp(0xF1, 0);
  b.Owner(0, 0, 0xFF);
}

GrimLook GrimRun(re4gx::GxRenderer &r, int level, bool still = false) {
  r.SetGrimMist(level);
  Builder b;
  GrimScene(b, still);
  r.Run(b.Chunk());
  const auto at = [&](int i) { return EfbPixel(r, i * 40 + 15, 115); };
  return {at(0), at(1), at(2), at(3), at(4), at(5), at(6), at(7), at(8), at(9), at(10),
          EfbPixel(r, 600, 320), EfbPixel(r, 15, 215), EfbPixel(r, 95, 215)};
}

void TestGrimMist(re4gx::GxRenderer &r) {
  const GrimLook off = GrimRun(r, 0), light = GrimRun(r, 1), strong = GrimRun(r, 2), still = GrimRun(r, 2, true),
                 again = GrimRun(r, 0);
  const auto print = [](const char *what, const GrimLook &l) {
    std::printf("  Grim Mist %s:", what);
    for (const auto *p : {&l.room, &l.figure, &l.item, &l.weapon, &l.fire, &l.haze, &l.hud, &l.shape, &l.factor, &l.fog,
                          &l.night, &l.back, &l.copy, &l.water})
      std::printf(" %d,%d,%d", (*p)[0], (*p)[1], (*p)[2]);
    std::printf("\n");
  };
  print("off", off), print("light", light), print("strong", strong);
  const auto same = [](const GrimLook &a, const GrimLook &b) {
    return a.room == b.room && a.figure == b.figure && a.item == b.item && a.weapon == b.weapon && a.fire == b.fire &&
           a.haze == b.haze && a.hud == b.hud && a.shape == b.shape && a.factor == b.factor && a.fog == b.fog &&
           a.night == b.night && a.back == b.back && a.copy == b.copy && a.water == b.water;
  };
  Check(Near(off.room, 180, 120, 60) && Near(off.fire, 255, 120, 20) && Near(off.factor, 90, 60, 30) &&
            Near(off.fog, 100, 95, 80) && Near(off.back, 100, 95, 80) && Near(off.copy, 180, 120, 60),
        "Grim Mist off: the scene as the game sets it");
  Check(same(off, again), "Grim Mist off again: nothing stays behind");
  Check(same(off, still), "Grim Mist: the game's menu screens (RE4_GX_CHUNK_STILL) stay as they are");
  Check(Near(strong.room, 76, 76, 76), "Grim Mist strong: the room grey and darker");
  Check(Near(strong.figure, 158, 106, 53) && strong.item == strong.figure && strong.weapon == strong.figure,
        "Grim Mist strong: a figure, an item and a weapon keep their colours");
  Check(Near(strong.fire, 230, 108, 18) && Near(strong.haze, 172, 172, 172),
        "Grim Mist strong: fire keeps its colour, pale mist turns grey");
  Check(strong.hud == off.hud && strong.shape == off.shape && light.hud == off.hud,
        "Grim Mist: the HUD and the shapes of the game's shadows untouched");
  Check(Near(strong.factor, 38, 38, 38), "Grim Mist: a draw that multiplies darkens the room only once");
  Check(Near(strong.fog, 199, 199, 199, 3) && Near(strong.night, 32, 32, 32),
        "Grim Mist strong: the day's haze pale grey, the night's fog as dark as it was");
  Check(Near(strong.back, strong.fog[0], strong.fog[1], strong.fog[2], 3),
        "Grim Mist: the empty background in the colour of the fog before it");
  Check(strong.copy == strong.room && Near(strong.water, 76, 76, 76),
        "Grim Mist: heat haze and water that show the scene again do not darken it twice");
  Check(Near(light.room, 86, 69, 53) && light.fog[0] < off.fog[0], "Grim Mist light: half as grey, the fog darker");

  // merged draw calls: a run ends where another kind of object begins, the picture as with single draws
  std::string error;
  re4gx::GxRenderer merged;
  Require(merged.Init(1, &error), error.c_str());
  merged.SetMerge(true);
  GrimRun(merged, 2);
  merged.Prewarm(1e9);
  Check(same(strong, GrimRun(merged, 2)), "Grim Mist, merged draws: every object as with single draw calls");
  Check(same(off, GrimRun(merged, 0)), "Grim Mist off, merged draws: the same");
  const auto roomRow = [](Builder &b, bool mixed) {
    const std::uint8_t brown[4] = {180, 120, 60, 255};
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -100.0f / 999900.0f, -1e8f / 999900.0f});
    b.Xf(0x1026, {0});
    for (std::uint32_t i = 0; i < 8; i++) {
      b.Owner(0x80001000u + i * 0x100u, 0x80002000u, 0x0B | (mixed && i >= 4 ? RE4_GX_OWNER_FIGURE : 0u));
      QuadAt(b, static_cast<float>(i) * 40.0f, 100, static_cast<float>(i) * 40.0f + 30.0f, 130, 2000.0f, brown);
    }
    b.Owner(0, 0, 0xFF);
  };
  const auto calls = [&](bool mixed) {
    for (int run = 0; run < 2; run++) {
      Builder b;
      roomRow(b, mixed);
      const re4gx::GxStats was = merged.Stats();
      merged.SetGrimMist(2);
      merged.Run(b.Chunk());
      if (run == 1)
        return std::array<unsigned, 2>{merged.Stats().mergeBatches - was.mergeBatches,
                                       merged.Stats().mergeTaken - was.mergeTaken};
      merged.Prewarm(1e9);
    }
    return std::array<unsigned, 2>{0, 0};
  };
  const auto one = calls(false), two = calls(true);
  char what[160];
  std::snprintf(what, sizeof(what), "Grim Mist, merged draws: 8 of the room in %u call, 4 + 4 of two kinds in %u", one[0],
                two[0]);
  Check(one[0] == 1 && one[1] == 8 && two[0] == 2 && two[1] == 8, what);
  Check(Near(EfbPixel(merged, 135, 115), 76, 76, 76) && Near(EfbPixel(merged, 175, 115), 158, 106, 53),
        "Grim Mist, merged draws: the fourth square the room's, the fifth the figure's");
  merged.Release();
  r.SetGrimMist(0);
}

void AutofocusScene(Builder &b, bool nearCentre, bool mark) {
  Baseline(b);
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  const std::uint8_t red[4] = {255, 0, 0, 128}, blue[4] = {0, 0, 255, 128}, grey[4] = {128, 128, 128, 255};
  QuadAt(b, 0, 0, 160, 528, 20000.0f, red);
  QuadAt(b, 160, 0, 640, 528, 20000.0f, blue);
  if (nearCentre)
    QuadAt(b, 280, 224, 360, 304, 1000.0f, grey);
  QuadAt(b, 440, 400, 480, 480, 1500.0f, kGreen);
  QuadAt(b, 480, 400, 520, 480, 1500.0f, kWhite);
  if (mark)
    b.Bp(0x5A, 1);
  DisplayCopy(b, false, kBlack);
}

// Bloom (0.99.13; GxCore::BloomPass): a dark grey room (3D, 20 m away), a white lamp (40 x 40 game pixels, 1 m),
// a mid-grey object below the threshold, then the HUD (2D after the scene: a white square). Off: nothing changes.
// Light: the lamp's surroundings brighten, the room away from it, the grey object and the HUD's surroundings stay;
// strong brightens more and farther. With the letterbox (the scene's scissor rows 56..391) the bar above stays black;
// a menu screen of the game (RE4_GX_CHUNK_STILL) gets none. Read through ReadXfb (rows from the top, the renderer's
// pixels): the same check for GL and Vulkan.
std::vector<std::uint8_t> ReadPixel(re4gx::GxRenderer &r, int x, int y) {
  std::vector<std::uint8_t> rgba;
  unsigned w = 0, h = 0;
  if (!r.ReadXfb(&rgba, &w, &h) || x < 0 || y < 0 || static_cast<unsigned>(x) >= w || static_cast<unsigned>(y) >= h)
    return {0, 0, 0, 0};
  const std::size_t at = (static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 4;
  return {rgba[at], rgba[at + 1], rgba[at + 2], rgba[at + 3]};
}

void TestBloom(re4gx::GxRenderer &r, const char *tag) {
  const std::uint8_t kRoom[4] = {40, 40, 40, 255}, kMid[4] = {120, 120, 120, 255};
  auto scene = [&](bool letterbox, bool still) {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    if (letterbox) {
      b.Bp(0x20, (342 + 56) | 342u << 12);
      b.Bp(0x21, (342 + 391) | (342u + 639) << 12);
    }
    const float n = 100.0f, f = 1000000.0f;
    b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
    b.Xf(0x1026, {0});
    QuadAt(b, 0, 0, 640, 528, 20000.0f, kRoom);
    QuadAt(b, 200, letterbox ? 60 : 200, 240, letterbox ? 100 : 240, 1000.0f, kWhite);
    QuadAt(b, 400, 300, 440, 340, 1000.0f, kMid);
    // the HUD: orthographic after the scene
    b.XfF(0x1020, {1.0f / 320.0f, -1.0f, -2.0f / 528.0f, 1.0f, -1.0f, -1.0f});
    b.Xf(0x1026, {1});
    b.Bp(0x40, 0);  // no depth test for the HUD
    Quad(b, 500, 100, 540, 140, 0, kWhite);
    if (still)
      b.flags |= RE4_GX_CHUNK_STILL;
    DisplayCopy(b, false, kBlack);
    r.Run(b.Chunk());
  };
  const int s = r.Scale();
  auto at = [&](int x, int y) { return ReadPixel(r, x * s, y * s); };
  char what[160];
  r.SetBloom(0);
  scene(false, false);
  const auto offBeside = at(250, 220), offFar = at(100, 450), offMid = at(420, 320), offHud = at(550, 120);
  std::snprintf(what, sizeof(what), "bloom (%s): off, the room as drawn", tag);
  Check(Near(offBeside, 40, 40, 40) && Near(offFar, 40, 40, 40) && Near(offMid, 120, 120, 120) &&
            Near(offHud, 40, 40, 40),
        what);
  const unsigned before = r.Stats().bloomPasses;
  r.SetBloom(1);
  scene(false, false);
  const auto light = at(250, 220), lightFar2 = at(262, 220);
  std::fprintf(stderr, "  bloom (%s) light: beside the lamp %d (off %d), 22 pixels away %d; far %d, the grey %d, beside the "
               "HUD %d\n", tag, light[1], offBeside[1], lightFar2[1], at(100, 450)[1], at(420, 320)[1], at(550, 120)[1]);
  std::snprintf(what, sizeof(what), "bloom (%s): light, one pass, the lamp's surroundings brighter", tag);
  Check(r.Stats().bloomPasses == before + 1 && light[1] >= offBeside[1] + 10, what);
  std::snprintf(what, sizeof(what), "bloom (%s): light, the room away from the lamp, the grey object and the HUD's "
                "surroundings stay", tag);
  Check(Near(at(100, 450), 40, 40, 40) && Near(at(420, 320), 120, 120, 120) && Near(at(550, 120), 40, 40, 40) &&
            Near(at(520, 120), 255, 255, 255),
        what);
  r.SetBloom(2);
  scene(false, false);
  const auto strong = at(250, 220), strongFar2 = at(262, 220);
  std::fprintf(stderr, "  bloom (%s) strong: beside the lamp %d, 22 pixels away %d\n", tag, strong[1], strongFar2[1]);
  std::snprintf(what, sizeof(what), "bloom (%s): strong, brighter and farther than light", tag);
  Check(strong[1] > light[1] && strongFar2[1] > lightFar2[1] && Near(at(550, 120), 40, 40, 40), what);
  scene(true, false);
  std::snprintf(what, sizeof(what), "bloom (%s): the letterbox bar above the lamp stays black", tag);
  Check(Near(at(220, 50), 0, 0, 0, 1) && at(250, 80)[1] > 45, what);
  const unsigned beforeStill = r.Stats().bloomPasses;
  scene(false, true);
  std::snprintf(what, sizeof(what), "bloom (%s): none on a menu screen of the game", tag);
  Check(r.Stats().bloomPasses == beforeStill && Near(at(250, 220), 40, 40, 40), what);
  r.SetBloom(0);
  scene(false, false);
  std::snprintf(what, sizeof(what), "bloom (%s): off again, the room as drawn", tag);
  Check(at(250, 220) == offBeside, what);
  // 0.99.14 (the project owner: in the game hardly to be seen): a scene of `room` with white quads (x0, y0, x1, y1)
  auto lit = [&](std::uint8_t grey, std::initializer_list<std::array<int, 4>> lights) {
    const std::uint8_t room[4] = {grey, grey, grey, 255};
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    const float n = 100.0f, f = 1000000.0f;
    b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
    b.Xf(0x1026, {0});
    QuadAt(b, 0, 0, 640, 528, 20000.0f, room);
    for (const auto &q : lights)
      QuadAt(b, q[0], q[1], q[2], q[3], 1000.0f, kWhite);
    DisplayCopy(b, false, kBlack);
    r.Run(b.Chunk());
  };
  // a candle: 2 x 2 game pixels of white in a dark room (until 0.99.13 a quarter of its block reached the bloom, spread
  // over the blur: about +2 at 3 pixels)
  for (int level = 1; level <= 2; level++) {
    r.SetBloom(level);
    lit(30, {{300, 300, 302, 302}});
    const int near = at(305, 301)[1], far = at(320, 301)[1], away = at(100, 100)[1];
    std::fprintf(stderr, "  bloom (%s) level %d, a candle of 2 x 2 pixels in a dark room: 3 pixels away %d, 18 away %d, "
                 "far away %d (the room 30)\n", tag, level, near, far, away);
    std::snprintf(what, sizeof(what), "bloom (%s) level %d: a candle of 2 x 2 pixels glows around it, the room stays",
                  tag, level);
    Check(near >= 30 + 4 && away <= 31, what);  // (0.99.13: about +2 at 3 pixels; now light +5, strong +6)
  }
  // a bright room (grey 180, 0.71): the key raises the threshold over it, only the lamp glows (a fixed 0.62 made
  // all of it glow)
  for (int level = 1; level <= 2; level++) {
    r.SetBloom(level);
    lit(180, {{200, 200, 240, 240}});
    const int away = at(100, 450)[1], beside = at(250, 220)[1];
    std::fprintf(stderr, "  bloom (%s) level %d, a bright room (180): far away %d, beside the lamp %d\n", tag, level,
                 away, beside);
    std::snprintf(what, sizeof(what), "bloom (%s) level %d: a bright room does not glow, the lamp does", tag, level);
    Check(away <= 181 && beside > 182, what);
  }
  // the budget: half of the scene white (a sky, a bright fade): the glow beside it at most about that of the lamp
  for (int level = 1; level <= 2; level++) {
    r.SetBloom(level);
    lit(40, {{200, 200, 240, 240}});
    const int lamp = at(250, 220)[1] - 40;
    lit(40, {{0, 0, 640, 264}});
    const int sky = at(320, 274)[1] - 40;
    std::fprintf(stderr, "  bloom (%s) level %d: 10 pixels beside a lamp +%d, beside half a scene of sky +%d\n", tag,
                 level, lamp, sky);
    std::snprintf(what, sizeof(what), "bloom (%s) level %d: a sky over half the scene glows no more than a lamp", tag,
                  level);
    Check(sky > 0 && sky <= lamp + 4, what);
  }
  r.SetBloom(0);
}

// Stage 6 (16.11.2026; the project owner: a standing figure's shadow "wandered" when Leon walked): a lamp 1.2 m before
// the camera, a grey wall 3 m away, two figures 2 m away, one left of the lamp (x 200 .. 260), one right of it; the
// core's mark of stage 6 (a point light from its place). Each figure's shadow falls away from the lamp from where that
// figure stands: the left one's further left on the wall, the right one's further right. The right figure walks (x 380
// .. 440, then 460 .. 520): the left figure's shadow and everything left of the middle stay byte for byte the same, the
// right one's shadow moves with it.
void TestShadowsStill(re4gx::GxRenderer &r, const char *tag) {
  const std::uint8_t kWall[4] = {160, 160, 160, 255}, kFigure[4] = {200, 60, 60, 255};
  auto scene = [&](int right, bool stage5) {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    const float n = 100.0f, f = 1000000.0f;
    b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
    b.Xf(0x1026, {0});
    b.Owner(0x80001000u, 0x80002000u, 0x0B);  // the room
    QuadAt(b, 0, 0, 640, 528, 3000.0f, kWall);
    b.Owner(0x80001100u, 0x80002000u, 0x0B | RE4_GX_OWNER_FIGURE);  // the one who stands
    QuadAt(b, 200, 200, 260, 330, 2000.0f, kFigure);
    b.Owner(0x80001200u, 0x80002000u, 0x0B | RE4_GX_OWNER_FIGURE);  // the one who walks
    QuadAt(b, right, 200, right + 60, 330, 2000.0f, kFigure);
    b.Owner(0, 0, 0xFF);
    // 0x10 | 1 light, the ambient 0.2, then the lamp: point, at (0, 0, -1200), luminance 1, strength 1, no fall-off,
    // no spot, softness 2
    const float v[16] = {0.2f, 1.0f, 0.0f, 0.0f, -1200.0f, 1.0f, 1.0f, 1e9f, 1e9f, 0.0f, 0.0f, -2.0f,
                         0.0f, 0.0f, 0.0f, 2.0f};
    std::uint32_t p[17];
    p[0] = 0x11;
    std::memcpy(&p[1], v, sizeof(v));
    if (stage5) {
      // stage 5's mark for the pictures: one direction for every figure, from the lamp to the one who walks (as
      // stage 5 took it from the lamp to the player), weight 0.75, softness 2
      float d[3] = {(static_cast<float>(right) + 30.0f - 320.0f) / 320.0f * 2000.0f, 0.0f, -2000.0f + 1200.0f};
      const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
      const float m[5] = {d[0] / len, d[1] / len, d[2] / len, 0.75f, 2.0f};
      p[0] = 1;
      std::memcpy(&p[1], m, sizeof(m));
      b.Op(RE4_GX_OP_SHADOW, p, 6);
    } else {
      b.Op(RE4_GX_OP_SHADOW, p, 17);
    }
    DisplayCopy(b, false, kBlack);
    r.Run(b.Chunk());
    std::vector<std::uint8_t> rgba;
    unsigned w = 0, h = 0;
    Require(r.ReadXfb(&rgba, &w, &h), "shadows (lamp): the display copy read back");
    return rgba;
  };
  const int s = r.Scale();
  auto px = [&](const std::vector<std::uint8_t> &p, int x, int y) {
    const std::size_t at = (static_cast<std::size_t>(y * s) * static_cast<std::size_t>(640 * s) +
                            static_cast<std::size_t>(x * s)) * 4;
    return at + 2 < p.size() ? std::array<int, 3>{p[at], p[at + 1], p[at + 2]} : std::array<int, 3>{-1, -1, -1};
  };
  // the left half of the picture (x 0 .. 319), every row
  auto leftHalf = [&](const std::vector<std::uint8_t> &p) {
    std::vector<std::uint8_t> out;
    const std::size_t row = static_cast<std::size_t>(640 * s) * 4, half = static_cast<std::size_t>(320 * s) * 4;
    for (std::size_t y = 0; y + row <= p.size(); y += row)
      out.insert(out.end(), p.begin() + static_cast<std::ptrdiff_t>(y),
                 p.begin() + static_cast<std::ptrdiff_t>(y + half));
    return out;
  };
  char what[200];
  r.SetShadows(0);
  const auto plain = scene(380, false);
  r.SetShadows(1);
  const unsigned before = r.Stats().shadowPasses;
  const auto a = scene(380, false), b = scene(460, false);
  // the left figure's shadow on the wall: x about 140 .. 230 (behind the figure from 200 on), the right one's about
  // 410 .. 500 when it stands at 380, about 500 .. 590 at 460
  const auto leftShadow = px(a, 170, 264), leftOff = px(plain, 170, 264);
  const auto rightA = px(a, 470, 264), rightB = px(b, 470, 264), farRightB = px(b, 560, 264);
  std::fprintf(stderr, "  shadows (%s, lamp): left shadow %d (off %d), right one at 470: %d, then %d; at 560 then %d\n",
               tag, leftShadow[0], leftOff[0], rightA[0], rightB[0], farRightB[0]);
  std::snprintf(what, sizeof(what), "shadows (%s, lamp): each figure's shadow away from the lamp", tag);
  Check(r.Stats().shadowPasses == before + 2 && leftShadow[0] < leftOff[0] - 20 && rightA[0] < leftOff[0] - 20 &&
            px(a, 320, 264) == px(plain, 320, 264),
        what);
  std::snprintf(what, sizeof(what), "shadows (%s, lamp): the standing figure's half byte for byte the same while the "
                "other walks", tag);
  Check(leftHalf(a) == leftHalf(b), what);
  std::snprintf(what, sizeof(what), "shadows (%s, lamp): the walking figure's shadow goes with it", tag);
  Check(rightB[0] > rightA[0] + 20 && farRightB[0] < leftOff[0] - 20, what);
  // RE4_GX_CHECK_PICTURES=DIR (for a report, no check): these two pictures as PPM, and the same two with stage 5's
  // mark, where the standing figure's shadow turns when the other walks
  if (const char *dir = std::getenv("RE4_GX_CHECK_PICTURES")) {
    auto save = [&](const std::vector<std::uint8_t> &pic, const char *name) {
      std::string file = std::string(dir) + "/lamp-";
      for (const char *t = tag; *t; t++)
        file += std::isalnum(static_cast<unsigned char>(*t)) ? *t : '_';
      file += std::string("-") + name + ".ppm";
      FILE *f = std::fopen(file.c_str(), "wb");
      if (!f)
        return;
      const std::size_t pw = static_cast<std::size_t>(640 * s), ph = pic.size() / 4 / pw;
      std::fprintf(f, "P6\n%zu %zu\n255\n", pw, ph);
      for (std::size_t i = 0; i + 3 < pic.size(); i += 4)
        std::fwrite(&pic[i], 1, 3, f);
      std::fclose(f);
    };
    save(a, "stage6-380");
    save(b, "stage6-460");
    save(scene(380, true), "stage5-380");
    save(scene(460, true), "stage5-460");
  }
  r.SetShadows(0);
}

// Real-time shadows (GxCore::ShadowMark): a grey wall 3 m away, a figure (owner
// tag with RE4_GX_OWNER_FIGURE) and an object (RE4_GX_OWNER_OBJECT: a crate, a barrel) 2 m away in front of it, the
// core's mark after them with a light shining into the picture and a little to the right. Level 1 (Characters): the
// figure's shadow on the wall to its right, the object casts none; the figure, the object and the wall away from them
// as drawn. Level 2 (Characters and objects): the object's shadow too, the figure's as before, the object itself as
// drawn (no self-shadow). Off (every release build) or without the core's mark: the picture byte for byte as without
// the mark, no pass. None on a menu screen of the game (RE4_GX_CHUNK_STILL).
void TestShadows(re4gx::GxRenderer &r, const char *tag) {
  const std::uint8_t kWall[4] = {160, 160, 160, 255}, kFigure[4] = {200, 60, 60, 255}, kObject[4] = {60, 160, 60, 255};
  // (`lights`: stage 5's mark, k lights of direction x, y, z, weight, softness each; else the mark of stages 1 to 4)
  auto scene = [&](bool mark, bool still, const std::vector<float> *lights = nullptr) {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    const float n = 100.0f, f = 1000000.0f;
    b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
    b.Xf(0x1026, {0});
    b.Owner(0x80001000u, 0x80002000u, 0x0B);  // the room
    QuadAt(b, 0, 0, 640, 528, 3000.0f, kWall);
    b.Owner(0x80001100u, 0x80002000u, 0x0B | RE4_GX_OWNER_FIGURE);  // a figure
    QuadAt(b, 280, 200, 360, 330, 2000.0f, kFigure);
    b.Owner(0x80001200u, 0x80002100u, 0x0B | RE4_GX_OWNER_OBJECT);  // an object (its shadow at x 205 .. 245)
    QuadAt(b, 100, 200, 160, 330, 2000.0f, kObject);
    b.Owner(0, 0, 0xFF);
    if (mark && lights) {
      std::vector<std::uint32_t> p(1 + lights->size());
      p[0] = static_cast<std::uint32_t>(lights->size() / 5);
      std::memcpy(&p[1], lights->data(), lights->size() * 4);
      b.Op(RE4_GX_OP_SHADOW, p.data(), static_cast<std::uint32_t>(p.size()));
    } else if (mark) {
      // the light along (0.3, 0, -1) in view space, the strength of a bright foot shadow light (200 of 255)
      const float l = std::sqrt(0.3f * 0.3f + 1.0f);
      const float d[3] = {0.3f / l, 0.0f, -1.0f / l};
      std::uint32_t p[4];
      std::memcpy(&p[0], &d[0], 4);
      std::memcpy(&p[1], &d[1], 4);
      std::memcpy(&p[2], &d[2], 4);
      p[3] = 200;
      b.Op(RE4_GX_OP_SHADOW, p, 4);
    }
    // the HUD after the mark: orthographic, untouched
    b.XfF(0x1020, {1.0f / 320.0f, -1.0f, -2.0f / 528.0f, 1.0f, -1.0f, -1.0f});
    b.Xf(0x1026, {1});
    b.Bp(0x40, 0);
    Quad(b, 560, 40, 600, 80, 0, kWhite);
    if (still)
      b.flags |= RE4_GX_CHUNK_STILL;
    DisplayCopy(b, false, kBlack);
    r.Run(b.Chunk());
    std::vector<std::uint8_t> rgba;
    unsigned w = 0, h = 0;
    Require(r.ReadXfb(&rgba, &w, &h), "shadows: the display copy read back");
    return rgba;
  };
  const int s = r.Scale();
  auto px = [&](const std::vector<std::uint8_t> &p, int x, int y) {
    const std::size_t at = (static_cast<std::size_t>(y * s) * static_cast<std::size_t>(640 * s) +
                            static_cast<std::size_t>(x * s)) * 4;
    return at + 2 < p.size() ? std::array<int, 3>{p[at], p[at + 1], p[at + 2]} : std::array<int, 3>{-1, -1, -1};
  };
  char what[200];
  r.SetShadows(0);
  const auto plain = scene(false, false);
  const unsigned before = r.Stats().shadowPasses;
  const auto offMarked = scene(true, false);
  std::snprintf(what, sizeof(what), "shadows (%s): off (release builds), the core's mark changes no byte, no pass", tag);
  Check(offMarked == plain && r.Stats().shadowPasses == before, what);
  r.SetShadows(1);
  const auto onUnmarked = scene(false, false);
  std::snprintf(what, sizeof(what), "shadows (%s): on without the core's mark (no foot shadow light, not in play): no "
                "byte changed, no pass", tag);
  Check(onUnmarked == plain && r.Stats().shadowPasses == before, what);
  const auto on = scene(true, false);
  // the shadow: the figure's right edge (x 360) seen 2 m away, its shadow on the wall 1 m behind moves 0.3 m right,
  // about 32 game pixels at 3 m
  const auto wallBeside = px(on, 375, 264), wallBesideOff = px(plain, 375, 264);
  const auto wallFar = px(on, 100, 100), figure = px(on, 320, 264), hud = px(on, 580, 60);
  std::fprintf(stderr, "  shadows (%s): wall beside the figure %d (off %d), far wall %d, figure %d, HUD %d\n", tag,
               wallBeside[0], wallBesideOff[0], wallFar[0], figure[0], hud[0]);
  std::snprintf(what, sizeof(what), "shadows (%s): on, one pass, the figure's shadow on the wall beside it", tag);
  Check(r.Stats().shadowPasses == before + 1 && wallBeside[0] < wallBesideOff[0] - 30 &&
            wallBeside[0] > wallBesideOff[0] / 4,
        what);
  std::snprintf(what, sizeof(what), "shadows (%s): on, the wall away from it, the figure itself and the HUD as drawn",
                tag);
  Check(wallFar == px(plain, 100, 100) && figure == px(plain, 320, 264) && hud == px(plain, 580, 60) &&
            px(on, 250, 264) == px(plain, 250, 264),
        what);
  std::snprintf(what, sizeof(what), "shadows (%s): Characters, the object casts none and takes none", tag);
  Check(px(on, 225, 264) == px(plain, 225, 264) && px(on, 130, 264) == px(plain, 130, 264), what);
  // Characters and objects
  r.SetShadows(2);
  const unsigned beforeObjects = r.Stats().shadowPasses;
  const auto objects = scene(true, false);
  const auto objShadow = px(objects, 225, 264), objShadowOff = px(plain, 225, 264);
  std::fprintf(stderr, "  shadows (%s): Characters and objects: wall beside the object %d (off %d), beside the figure "
               "%d, object %d (off %d)\n", tag, objShadow[0], objShadowOff[0], px(objects, 375, 264)[0],
               px(objects, 130, 264)[1], px(plain, 130, 264)[1]);
  std::snprintf(what, sizeof(what), "shadows (%s): Characters and objects, one pass, the object's shadow on the wall", tag);
  Check(r.Stats().shadowPasses == beforeObjects + 1 && objShadow[0] < objShadowOff[0] - 30 &&
            objShadow[0] > objShadowOff[0] / 4,
        what);
  std::snprintf(what, sizeof(what), "shadows (%s): Characters and objects, the figure's shadow as with Characters", tag);
  Check(std::abs(px(objects, 375, 264)[0] - wallBeside[0]) <= 3, what);
  std::snprintf(what, sizeof(what), "shadows (%s): Characters and objects, the object and the figure themselves, the "
                "wall between them and away from them as drawn", tag);
  Check(px(objects, 130, 264) == px(plain, 130, 264) && px(objects, 320, 264) == px(plain, 320, 264) &&
            px(objects, 270, 264) == px(plain, 270, 264) && px(objects, 100, 100) == px(plain, 100, 100) &&
            px(objects, 580, 60) == px(plain, 580, 60),
        what);
  // stage 5: two lights, one from each side (weight 0.4 each): a lighter half shadow on each side of the figure; a
  // light of weight 0 casts nothing (no pass, the picture as without the mark)
  r.SetShadows(1);
  {
    const float l = std::sqrt(0.3f * 0.3f + 1.0f);
    const std::vector<float> two = {0.3f / l, 0.0f, -1.0f / l, 0.4f, 2.0f, -0.3f / l, 0.0f, -1.0f / l, 0.4f, 2.0f};
    const unsigned beforeTwo = r.Stats().shadowPasses;
    const auto both = scene(true, false, &two);
    const auto right = px(both, 375, 264), left = px(both, 270, 264), off = px(plain, 270, 264);
    std::fprintf(stderr, "  shadows (%s): two lights: wall right of the figure %d, left %d (off %d, one light %d)\n",
                 tag, right[0], left[0], off[0], wallBeside[0]);
    std::snprintf(what, sizeof(what), "shadows (%s): two lights, one pass, a half shadow on each side", tag);
    Check(r.Stats().shadowPasses == beforeTwo + 1 && right[0] < wallBesideOff[0] - 20 && right[0] > wallBeside[0] &&
              left[0] < off[0] - 20 && left[0] > wallBeside[0] && std::abs(left[0] - right[0]) <= 6 &&
              px(both, 320, 264) == px(plain, 320, 264),
          what);
    const std::vector<float> none = {0.3f / l, 0.0f, -1.0f / l, 0.0f, 2.0f};
    const unsigned beforeNone = r.Stats().shadowPasses;
    const auto zero = scene(true, false, &none);
    std::snprintf(what, sizeof(what), "shadows (%s): a light of weight 0 casts nothing", tag);
    Check(zero == plain && r.Stats().shadowPasses == beforeNone, what);
  }
  const unsigned beforeStill = r.Stats().shadowPasses;
  const auto still = scene(true, true);
  std::snprintf(what, sizeof(what), "shadows (%s): none on a menu screen of the game", tag);
  Check(r.Stats().shadowPasses == beforeStill && px(still, 375, 264) == wallBesideOff, what);
  r.SetShadows(0);
  const auto offAgain = scene(true, false);
  std::snprintf(what, sizeof(what), "shadows (%s): off again, as drawn", tag);
  Check(offAgain == plain, what);
  TestShadowsStill(r, tag);
}

void TestAutofocus(re4gx::GxRenderer &r, bool multisampled = false) {
  char tag[64];
  std::snprintf(tag, sizeof(tag), "autofocus%s%s", multisampled ? " (multisampled)" : "",
                r.HalfDof() ? "" : " (full resolution)");
  auto run = [&](bool nearCentre, bool mark) {
    Builder b;
    AutofocusScene(b, nearCentre, mark);
    r.Run(b.Chunk());
    return r.Xfb(nullptr, nullptr);
  };
  char what[160];
  const unsigned before = r.Stats().autofocus;
  GLuint xfb = run(true, false);
  auto sharpL = TexPixel(xfb, 159, 100), sharpR = TexPixel(xfb, 160, 100);
  std::snprintf(what, sizeof(what), "%s: without the marker the far edge is sharp", tag);
  Check(Near(sharpL, 255, 0, 0) && Near(sharpR, 0, 0, 255), what);
  xfb = run(true, true);
  std::snprintf(what, sizeof(what), "%s: one blur pass for the marker", tag);
  Check(r.Stats().autofocus == before + 1, what);
  auto l = TexPixel(xfb, 159, 100), rr = TexPixel(xfb, 160, 100);
  std::snprintf(what, sizeof(what), "%s: the far edge behind the focus gets soft", tag);
  Check(l[2] > 20 && l[0] < 240 && rr[0] > 20 && rr[2] < 240, what);
  if (!(l[2] > 20 && l[0] < 240 && rr[0] > 20 && rr[2] < 240)) {
    Print("left of the edge", l);
    Print("right of the edge", rr);
  }
  std::snprintf(what, sizeof(what), "%s: away from the edge the background keeps its colour", tag);
  Check(Near(TexPixel(xfb, 80, 100), 255, 0, 0) && Near(TexPixel(xfb, 600, 100), 0, 0, 255), what);
  std::snprintf(what, sizeof(what), "%s: the focused card stays as it is", tag);
  Check(Near(TexPixel(xfb, 320, 264), 128, 128, 128), what);
  auto g = TexPixel(xfb, 479, 440), w = TexPixel(xfb, 480, 440);
  std::snprintf(what, sizeof(what), "%s: the near edge in front of the focus stays sharp", tag);
  Check(Near(g, 0, 255, 0) && Near(w, 255, 255, 255), what);
  // the blurred background right next to it hardly takes its colour (llvmpipe: 0 at the full
  // resolution, 8 at the half one, 20 when the half one's centre texels in front counted too)
  auto beside = TexPixel(xfb, 520, 440), below = TexPixel(xfb, 500, 480);
  std::snprintf(what, sizeof(what), "%s: the background next to the sharp near edge keeps its colour", tag);
  Check(Near(beside, 0, 0, 255, 12) && Near(below, 0, 0, 255, 12), what);
  if (!(Near(beside, 0, 0, 255, 12) && Near(below, 0, 0, 255, 12))) {
    Print("beside the white card", beside);
    Print("below the white card", below);
  }
  if (!multisampled) {
    std::snprintf(what, sizeof(what), "%s: the EFB alpha stays", tag);
    Check(EfbPixel(r, 159, 100)[3] == 128, what);
  }
  // the focus follows its measurements step by step (the Retroid with MSAA, 19.10.2026: thin
  // branches went soft for one picture): one picture without the card at the centre (measured
  // far) changes nothing, the far edge stays soft; after three the focus is far, the picture sharp
  xfb = run(false, true);
  l = TexPixel(xfb, 159, 100);
  rr = TexPixel(xfb, 160, 100);
  std::snprintf(what, sizeof(what), "%s: one picture measured far leaves the focus (the far edge stays soft)", tag);
  Check(l[2] > 20 && l[0] < 240 && rr[0] > 20 && rr[2] < 240, what);
  run(false, true);
  xfb = run(false, true);
  l = TexPixel(xfb, 159, 100);
  rr = TexPixel(xfb, 160, 100);
  std::snprintf(what, sizeof(what), "%s: looking into the distance for three pictures leaves the picture sharp", tag);
  Check(Near(l, 255, 0, 0) && Near(rr, 0, 0, 255), what);
  if (!(Near(l, 255, 0, 0) && Near(rr, 0, 0, 255))) {
    Print("left of the edge", l);
    Print("right of the edge", rr);
  }
  // a picture without the marker in between: the next autofocus starts anew, at once
  xfb = run(false, true);
  run(true, false);
  xfb = run(true, true);
  l = TexPixel(xfb, 159, 100);
  rr = TexPixel(xfb, 160, 100);
  std::snprintf(what, sizeof(what), "%s: after a picture without the autofocus the focus is measured anew", tag);
  Check(l[2] > 20 && l[0] < 240 && rr[0] > 20 && rr[2] < 240, what);
  // standing (Retroid, 17.10.2026): Leon (a card 1 m away) covers the centre,
  // behind him a green / white wall 3 m away, the far edge at 20 m. Without
  // his depth in the marker he is the focus and the wall goes soft; with it
  // (1.5 m) the focus is the wall around him: the wall stays sharp, the far
  // edge gets soft, Leon stays as he is
  auto standing = [&](std::uint32_t player) {
    run(true, false);  // each case on its own: the autofocus starts anew
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlack);
    const float n = 100.0f, f = 1000000.0f;
    b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
    b.Xf(0x1026, {0});
    const std::uint8_t red[4] = {255, 0, 0, 255}, blue[4] = {0, 0, 255, 255}, grey[4] = {128, 128, 128, 255};
    QuadAt(b, 0, 0, 160, 528, 20000.0f, red);
    QuadAt(b, 160, 0, 640, 528, 20000.0f, blue);
    QuadAt(b, 200, 120, 260, 408, 3000.0f, kGreen);
    QuadAt(b, 260, 120, 440, 408, 3000.0f, kWhite);
    QuadAt(b, 280, 224, 360, 304, 1000.0f, grey);
    b.Bp(0x5A, player);
    DisplayCopy(b, false, kBlack);
    r.Run(b.Chunk());
    return r.Xfb(nullptr, nullptr);
  };
  xfb = standing(1);
  g = TexPixel(xfb, 259, 150);
  w = TexPixel(xfb, 260, 150);
  std::snprintf(what, sizeof(what), "%s: Leon as the focus softens the wall behind him (the problem)", tag);
  Check(!(Near(g, 0, 255, 0) && Near(w, 255, 255, 255)), what);
  xfb = standing(1500);
  g = TexPixel(xfb, 259, 150);
  w = TexPixel(xfb, 260, 150);
  std::snprintf(what, sizeof(what), "%s: with Leon's depth the wall around him is the focus and stays sharp", tag);
  Check(Near(g, 0, 255, 0) && Near(w, 255, 255, 255), what);
  if (!(Near(g, 0, 255, 0) && Near(w, 255, 255, 255))) {
    Print("wall green", g);
    Print("wall white", w);
  }
  l = TexPixel(xfb, 159, 100);
  rr = TexPixel(xfb, 160, 100);
  std::snprintf(what, sizeof(what), "%s: with Leon's depth the far edge behind the wall gets soft", tag);
  Check(l[2] > 20 && l[0] < 240 && rr[0] > 20 && rr[2] < 240, what);
  std::snprintf(what, sizeof(what), "%s: Leon himself stays sharp", tag);
  Check(Near(TexPixel(xfb, 320, 264), 128, 128, 128), what);
  // all the picture is Leon or nearer: no focus, no blur
  xfb = standing(30000);
  l = TexPixel(xfb, 159, 100);
  rr = TexPixel(xfb, 160, 100);
  std::snprintf(what, sizeof(what), "%s: nothing behind Leon: the picture stays sharp", tag);
  Check(Near(l, 255, 0, 0) && Near(rr, 0, 0, 255), what);
  // back to the orthographic projection of the other tests
  Builder b;
  Baseline(b);
  DisplayCopy(b, true, kBlack);
  r.Run(b.Chunk());
}

// The game draws on after an EFB copy (GPU step d2: on the tiles the copy ends the GPU's pass,
// the EFB is drawn back after it): what lies in front before the copy still hides what is drawn
// behind it after, a draw at exactly the same depth with EQUAL still passes, and the colours
// drawn before stay.
void TestPassBreak(re4gx::GxRenderer &r, const char *tag) {
  char what[160];
  Builder b;
  Baseline(b);
  DisplayCopy(b, false, kBlack);
  const unsigned restores = r.Stats().efbRestores;
  Quad(b, 0, 0, 640, 528, -1.0f, kBlue);     // background, depth 1
  Quad(b, 100, 100, 300, 300, -0.5f, kGreen);  // in front, depth 0.5
  // a copy of 32x32 at (0, 0) to a texture: the pass ends
  b.Bp(0x49, 0);
  b.Bp(0x4A, 31 | 31u << 10);
  b.Bp(0x4D, 32);
  b.Bp(0x4B, 0x200000 >> 5);
  b.Bp(0x52, 6u << 4 | 2u << 15);
  b.Bp(0x4A, 639 | 527u << 10);
  Quad(b, 200, 200, 400, 400, -0.75f, kRed);  // behind the green one, depth 0.75
  b.Bp(0x40, 1 | 2 << 1 | 1 << 4);            // EQUAL
  Quad(b, 100, 100, 150, 150, -0.5f, kWhite);  // the green one's depth exactly
  b.Bp(0x40, 1 | 3 << 1 | 1 << 4);
  DisplayCopy(b, false, kBlack);
  r.Run(b.Chunk());
  GLuint xfb = r.Xfb(nullptr, nullptr);
  auto front = TexPixel(xfb, 250, 250), behind = TexPixel(xfb, 350, 350), equal = TexPixel(xfb, 120, 120),
       before = TexPixel(xfb, 50, 450);
  std::snprintf(what, sizeof(what), "%s: after a copy, the depth drawn before still hides what lies behind", tag);
  Check(Near(front, 0, 255, 0), what);
  std::snprintf(what, sizeof(what), "%s: after a copy, what lies in front of the background is drawn", tag);
  Check(Near(behind, 255, 0, 0), what);
  std::snprintf(what, sizeof(what), "%s: after a copy, a draw at exactly the same depth passes EQUAL", tag);
  Check(Near(equal, 255, 255, 255), what);
  std::snprintf(what, sizeof(what), "%s: after a copy, the colour drawn before stays", tag);
  Check(Near(before, 0, 0, 255), what);
  if (!(Near(front, 0, 255, 0) && Near(behind, 255, 0, 0) && Near(equal, 255, 255, 255) && Near(before, 0, 0, 255))) {
    Print("green in front", front);
    Print("red behind", behind);
    Print("white EQUAL", equal);
    Print("blue before", before);
  }
  if (r.TiledMsaa()) {
    // the copy (and the display copy) end passes: drawn back before the draws after them
    std::snprintf(what, sizeof(what), "%s: the EFB drawn back after the copy", tag);
    Check(r.Stats().efbRestores >= restores + 1, what);
  }
}

// The uniform stream moves on to its next quarter only between chunks: a fence set while a
// picture was drawn changed the multisampled pixels around it on the Adreno 650 (thin branches
// paler for one picture, 20.10.2026). Chunks of 700 draws, each with its own position matrix
// (one XF block in the stream per draw, about 2.3 MB a chunk), switch before they start; one of
// 1400 draws (more than a quarter) has to switch inside. Every draw lands where its matrix says.
void TestUniformStream(re4gx::GxRenderer &r, const char *tag) {
  char what[160];
  auto chunk = [&](unsigned draws, bool reset) {
    Builder b;
    if (reset)
      Baseline(b);
    else
      b.flags = 0;
    DisplayCopy(b, true, kBlack);
    for (unsigned i = 0; i < draws; i++) {
      // a 4x4 square on a grid of 40 x 33 places, the matrix moves it there
      const float x = static_cast<float>(i % 40) * 16.0f, y = static_cast<float>(i / 40 % 33) * 16.0f;
      b.XfF(0, {1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, 0});
      Quad(b, 4, 4, 8, 8, 0, (i & 1) ? kGreen : kRed);
    }
    b.XfF(0, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0});
    DisplayCopy(b, false, kBlack);
    const re4gx::GxStats before = r.Stats();
    r.Run(b.Chunk());
    const re4gx::GxStats &s = r.Stats();
    // the first and the last square of the chunk, and the black between
    const GLuint xfb = r.Xfb(nullptr, nullptr);
    const unsigned last = draws - 1;
    const int lx = static_cast<int>(last % 40) * 16 + 6, ly = static_cast<int>(last / 40 % 33) * 16 + 6;
    const bool ok = xfb && Near(TexPixel(xfb, 6, 6), 255, 0, 0) && Near(TexPixel(xfb, 2, 2), 0, 0, 0) &&
                    Near(TexPixel(xfb, lx, ly), (last & 1) ? 0 : 255, (last & 1) ? 255 : 0, 0);
    return std::make_pair(ok, std::make_pair(s.streamSwitches - before.streamSwitches,
                                             s.streamSplits - before.streamSplits));
  };
  unsigned switches = 0, splits = 0;
  bool right = true;
  // a chunk of the size first, not counted: the stream learns it (StreamChunkBegin keeps room for the largest chunk
  // seen); the first one ever may be split, depending on where the tests before left the stream (0.99.14: more bloom
  // scenes before it moved that place, and the first counted chunk split once)
  right = chunk(2400, true).first;
  // a draw moves the square with its position matrix: one part of the XF block (XFM, 1 KB) goes to
  // the stream per draw (until 22.10.2026 the whole block, 3.3 KB; then 700 and 1400 draws)
  for (int i = 0; i < 10; i++) {
    const auto res = chunk(2400, i == 0);
    right = right && res.first;
    switches += res.second.first;
    splits += res.second.second;
  }
  std::snprintf(what, sizeof(what), "%s: uniform stream, chunks of 2400 draws drawn right", tag);
  Check(right, what);
  std::snprintf(what, sizeof(what), "%s: uniform stream switches between chunks (%u), none inside (%u)", tag,
                switches, splits);
  Check(switches >= 8 && splits == 0, what);
  const auto big = chunk(5000, false);
  std::snprintf(what, sizeof(what), "%s: uniform stream, a chunk larger than a quarter drawn right", tag);
  Check(big.first, what);
  std::snprintf(what, sizeof(what), "%s: uniform stream, a chunk larger than a quarter switches inside (%u)", tag,
                big.second.second);
  Check(big.second.second >= 1, what);
  // and back to chunks that fit: from a quarter's start again, none inside
  const auto after = chunk(2400, false);
  std::snprintf(what, sizeof(what), "%s: uniform stream, after the large chunk one of 2400 draws right, none inside",
                tag);
  Check(after.first && after.second.first == 1 && after.second.second == 0, what);
  // the render thread's split (GxStats::splitNs): the kinds add up to the Run's time, the draw calls,
  // uniform blocks and binds of a chunk of 2400 draws each take some of it
  {
    const re4gx::GxStats before = r.Stats();
    const auto from = std::chrono::steady_clock::now();
    const auto res = chunk(2400, false);
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count() * 1e9;
    const re4gx::GxStats &s = r.Stats();
    double sum = 0;
    for (int k = 0; k < re4gx::GxStats::kSplitKinds; k++)
      sum += static_cast<double>(s.splitNs[k] - before.splitNs[k]);
    const auto part = [&](int k) { return s.splitNs[k] - before.splitNs[k]; };
    std::fprintf(stderr, "  %s split of 2400 draws: %.2f of %.2f ms (draw calls %.2f, uniform %.2f, binds %.2f, rest %.2f)\n",
                 tag, sum / 1e6, wall / 1e6, part(re4gx::GxStats::kSplitDraw) / 1e6,
                 part(re4gx::GxStats::kSplitUniform) / 1e6, part(re4gx::GxStats::kSplitBind) / 1e6,
                 part(re4gx::GxStats::kSplitRest) / 1e6);
    std::snprintf(what, sizeof(what), "%s: render thread split adds up to the Run (%.2f of %.2f ms)", tag, sum / 1e6,
                  wall / 1e6);
    Check(res.first && sum > 0 && sum <= wall && part(re4gx::GxStats::kSplitDraw) > 0 &&
              part(re4gx::GxStats::kSplitUniform) > 0 && part(re4gx::GxStats::kSplitBind) > 0,
          what);
  }
}

// The menu's picture options (M11): a multisampled EFB is resolved before
// every copy out of it (display copy, texture copy); a slanted edge comes out
// between the two colours; anisotropic filtering does not change a picture
// without mipmaps.
void TestOptions(bool poison, bool tiled, bool halfDof = true, int lose = 0) {
  int maxSamples = 1;
  float maxAnisotropy = 1.0f;
  re4gx::GxRenderer::Limits(&maxSamples, &maxAnisotropy);
  std::fprintf(stderr, "  options: up to %d samples, anisotropy up to %.0f, MSAA %s%s\n", maxSamples, maxAnisotropy,
               tiled ? "on the tiles where the GPU can" : "in own buffers",
               lose == 2   ? ", everything lost at a pass's end, the depth never stored"
               : lose == 1 ? ", everything lost at a pass's end"
                           : "");
  re4gx::GxRenderer r;
  re4gx::GxOptions o;
  o.samples = 4;
  o.anisotropy = 8.0f;
  o.invalidate = poison;
  o.poison = poison;
  o.tiledMsaa = tiled;
  o.halfDof = halfDof;
  o.loseTiles = lose;
  r.SetOptions(o);
  std::string error;
  Require(r.Init(1, &error), error.c_str());
  // MSAA on the tiles exactly where the GPU has both extensions (GPU step d)
  const char *ext = reinterpret_cast<const char *>(glGetString(GL_EXTENSIONS));
  const bool can = ext && std::strstr(ext, "GL_EXT_multisampled_render_to_texture2") && maxSamples > 1;
  // (d2: not when the device never stores the resolved depth; the self-test at Init finds it)
  Check(r.TiledMsaa() == (tiled && can && lose < 2), "options: MSAA on the tiles where asked for and the GPU can");
  if (tiled && can && lose == 2)
    Check(r.Samples() > 1, "options: the depth never stored on the tiles: own buffers instead");
  Check(r.Samples() == (maxSamples >= 4 ? 4 : 1) || (r.Samples() > 1 && r.Samples() <= maxSamples),
        "options: the samples asked for, as far as the device goes");
  Check(r.Anisotropy() == std::min(8.0f, maxAnisotropy), "options: the anisotropy, as far as the device goes");
  {
    Builder b;
    Baseline(b);
    DisplayCopy(b, true, kBlue);
    Quad(b, 10, 20, 110, 70, 0, kGreen);
    std::vector<std::uint8_t> v;  // a slanted edge from (200, 100) to (300, 160)
    V(v, 200, 100, 0, kRed);
    V(v, 300, 160, 0, kRed);
    V(v, 200, 160, 0, kRed);
    b.Draw(RE4_GX_V_COLOR0, 16, v, 3);
    DisplayCopy(b, false, kBlue);
    r.Run(b.Chunk());
  }
  GLuint xfb = r.Xfb(nullptr, nullptr);
  Check(xfb && Near(TexPixel(xfb, 50, 40), 0, 255, 0), "multisampled: the display copy holds the picture");
  Check(xfb && Near(TexPixel(xfb, 300, 300), 0, 0, 255), "multisampled: the clear colour elsewhere");
  if (r.Samples() > 1 && xfb) {
    int between = 0;
    for (int x = 200; x < 300; x++) {
      const int y = 100 + (x - 200) * 60 / 100;  // on the edge
      auto px = TexPixel(xfb, x, y);
      between += px[0] > 20 && px[0] < 235 && px[2] > 20 && px[2] < 235;
    }
    Check(between > 20, "multisampled: the slanted edge is smoothed");
  }
  TestCopyAndPalette(r, true);  // EFB copy to a texture (resolved first), palette
  TestLetterboxCopy(r, true, true);
  TestShownRowsCopy(r, true, true);
  TestShownRowsCopy(r, true, false);
  TestDepthMap(r, true);
  TestFxaa(r);
  TestTvFilter(r);
  TestSharpen(r);
  TestCrtColour(r);
  TestBloom(r, r.TiledMsaa() ? (lose ? "GL MSAA on the tiles, everything lost" : "GL MSAA on the tiles")
                             : "GL MSAA");
  TestPsx(r);
  TestFrameSkip(r);
  Check(r.HalfDof() == halfDof, "options: the depth of field's resolution as asked for");
  TestAutofocus(r, r.Samples() > 1);
  TestPassBreak(r, r.TiledMsaa() ? (lose ? "on the tiles, everything lost" : "on the tiles") : "multisampled");
  if (!poison && !lose)
    TestUniformStream(r, r.TiledMsaa() ? "on the tiles" : "multisampled");
  Check(glGetError() == GL_NO_ERROR, "options: no GL error");
  r.Release();
}

// 60 FPS (experimental): the in-between picture of two chunks (GxRenderer::Interpolate). A green
// card 1000 units away (80 pixels wide) moved by its position matrix (dx), a red one moved by its
// vertices (as the game skins its figures), both in perspective; between A (dx -50: 16 pixels to
// the left, red at 430..470) and B (dx +50, red at 450..490) the in-between picture shows them
// halfway, Run(B) afterwards draws B as without it (the state put back), t = 1 draws B, and a
// camera that turns 90 degrees is a cut.
void InterpScene(Builder &b, std::uint32_t sequence, float dx, float red0, float turn, Re4GxChunk *out) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  const float c = std::cos(turn), s = std::sin(turn);
  b.XfF(0, {c, 0, s, dx, 0, 1, 0, 0, -s, 0, c, 0});
  QuadAt(b, 280, 224, 360, 304, 1000.0f, kGreen);
  b.XfF(0, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0});
  QuadAt(b, red0, 380, red0 + 40, 420, 1000.0f, kRed);
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

std::vector<std::uint8_t> XfbPixels(re4gx::GxRenderer &r) {
  unsigned w = 0, h = 0;
  const GLuint xfb = r.Xfb(&w, &h);
  std::vector<std::uint8_t> px(static_cast<std::size_t>(w) * h * 4);
  if (!xfb)
    return px;
  glBindFramebuffer(GL_FRAMEBUFFER, gReadFbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, xfb, 0);
  glReadPixels(0, 0, static_cast<GLsizei>(w), static_cast<GLsizei>(h), GL_RGBA, GL_UNSIGNED_BYTE, px.data());
  return px;
}

// A matrix that turns keeps its size (60 FPS, 1.3.6; users' report 18.12.2026: the rifle pulsed
// while it was reloaded): a green card (300 x 300 units, 1000 away) turned by its matrix about the
// view axis, 0 degrees in A and 40 in B, and four small red cards that stay. Blended element by
// element the in-between matrix shrank to cos 20 degrees along both axes (12 % less area); now the
// card is turned by 20 degrees and as large as in A and B. The 90 degree cut of TestInterpolation stays.
void TurnScene(Builder &b, std::uint32_t sequence, float turn, Re4GxChunk *out) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  b.XfF(0, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0});
  QuadAt(b, 20, 20, 60, 60, 1000.0f, kRed);
  QuadAt(b, 580, 20, 620, 60, 1000.0f, kRed);
  QuadAt(b, 20, 460, 60, 500, 1000.0f, kRed);
  QuadAt(b, 580, 460, 620, 500, 1000.0f, kRed);
  const float c = std::cos(turn), s = std::sin(turn);
  b.XfF(0, {c, -s, 0, 0, s, c, 0, 0, 0, 0, 1, -1000.0f});
  std::vector<std::uint8_t> v;
  V(v, -150.0f, -150.0f, 0.0f, kGreen);
  V(v, 150.0f, -150.0f, 0.0f, kGreen);
  V(v, 150.0f, 150.0f, 0.0f, kGreen);
  V(v, -150.0f, 150.0f, 0.0f, kGreen);
  b.Draw(RE4_GX_V_COLOR0, 16, v, 4, 0x80);
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

void TestInterpolationTurn() {
  std::string error;
  re4gx::GxRenderer r;
  Require(r.Init(1, &error), error.c_str());
  r.SetRecording(true);
  Builder ba, bb;
  Re4GxChunk a, b;
  const float degree = 3.14159265f / 180.0f;
  TurnScene(ba, 1, 0.0f, &a);
  TurnScene(bb, 2, 40.0f * degree, &b);
  auto green = [&]() {
    const auto px = XfbPixels(r);
    unsigned count = 0;
    for (std::size_t i = 0; i + 3 < px.size(); i += 4)
      count += px[i] < 64 && px[i + 1] > 192 && px[i + 2] < 64;
    return count;
  };
  r.Run(a);
  const unsigned inA = green();
  const unsigned kept = r.Stats().interpAxisKept;
  const bool shown = r.Interpolate(a, b, 0.5f);
  const unsigned between = green();
  Check(shown, "interpolation of a turn: 40 degrees of one draw of five is no cut");
  Check(r.Stats().interpAxisKept > kept, "interpolation of a turn: the axes of the turned matrix keep their length");
  // the area of the card: A about 96 x 79 pixels; blended element by element 88 % of it
  Check(inA > 5000 && between * 100 >= inA * 98 && between * 100 <= inA * 102,
        "interpolation of a turn: the card turned by 40 degrees keeps its size in the in-between picture");
  // turned by 20 degrees: a corner of A (top right, 96 / 2 and 79 / 2 pixels from the centre 320, 264) is black,
  // the left edge's middle turned up and out of the square of A
  const GLuint xfb = r.Xfb(nullptr, nullptr);
  Check(Near(TexPixel(xfb, 320 + 45, 264 - 37), 0, 0, 0) && Near(TexPixel(xfb, 320, 264), 0, 255, 0),
        "interpolation of a turn: the card is turned in the in-between picture");
  r.Run(b);
  const unsigned inB = green();
  Check(inB * 100 >= inA * 98 && inB * 100 <= inA * 102, "interpolation of a turn: picture B (the card turned by 40 degrees)");
  if (between * 100 < inA * 98 || between * 100 > inA * 102)
    std::fprintf(stderr, "  green pixels: A %u, in between %u, B %u\n", inA, between, inB);
  r.Release();
}

// A turn of the camera stays blended element by element, as in 1.3.5 (60 FPS; the owner's report 19.12.2026: since
// 1.3.6 a jitter while turning). A room part in world coordinates: green and blue stripes (one draw of 80 vertices)
// 2000 units before a camera that stands 93 500 units from the world's origin (r101: about as far), the camera's
// matrix (its shift the camera's place seen from the origin) turned by `degrees` about the vertical between A and B.
// matrix = nullptr: A (0 degrees) and B; else that matrix as the camera's (the in-between matrix blended here)
void CameraTurnScene(Builder &b, std::uint32_t sequence, float degrees, const float *matrix, Re4GxChunk *out) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f, eye = 93500.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  const float a = degrees * 3.14159265f / 180.0f, c = std::cos(a), s = std::sin(a);
  // view = turn * (world - (eye, 0, 0))
  if (matrix)
    b.XfF(0, std::vector<float>(matrix, matrix + 12));
  else
    b.XfF(0, {c, 0, s, -c * eye, 0, 1, 0, 0, -s, 0, c, s * eye});
  std::vector<std::uint8_t> v;
  for (int q = 0; q < 20; q++) {
    const float x0 = eye - 1000.0f + 100.0f * static_cast<float>(q), x1 = x0 + 100.0f;
    const std::uint8_t *col = q % 2 ? kBlue : kGreen;
    V(v, x0, -600.0f, -2000.0f, col);
    V(v, x1, -600.0f, -2000.0f, col);
    V(v, x1, 600.0f, -2000.0f, col);
    V(v, x0, 600.0f, -2000.0f, col);
  }
  b.Draw(RE4_GX_V_COLOR0, 16, v, 80, 0x80);
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

// The camera turned by 2, 4 and 6 degrees between two pictures (a turn on the spot, aiming and panning): the
// in-between picture is the same, bit for bit, as the picture of the matrix blended element by element (1.3.5), no axis
// given its length back, the wall halfway (its left edge within a pixel of the middle of A's and B's). With each axis
// given its length back and the shift not (1.3.6) the wall stood beside its place by 2, 9 and 22 pixels
void TestInterpolationCameraTurn() {
  std::string error;
  re4gx::GxRenderer r;
  Require(r.Init(1, &error), error.c_str());
  r.SetRecording(true);
  // the wall's left edge in the middle row (the first pixel that is not black)
  auto edge = [&](const std::vector<std::uint8_t> &px) {
    unsigned w = 0, h = 0;
    r.Xfb(&w, &h);
    const std::size_t row = static_cast<std::size_t>(h / 2) * w * 4;
    for (unsigned x = 0; x < w; x++)
      if (px.size() >= row + x * 4 + 3 && (px[row + x * 4 + 1] > 64 || px[row + x * 4 + 2] > 64))
        return static_cast<int>(x);
    return -1;
  };
  for (float degrees : {2.0f, 4.0f, 6.0f}) {
    Builder ba, bb, bc;
    Re4GxChunk a, b, mid;
    CameraTurnScene(ba, 1, 0.0f, nullptr, &a);
    CameraTurnScene(bb, 2, degrees, nullptr, &b);
    // the in-between matrix as BlendDraw blends it element by element (s = 0.5)
    const float eye = 93500.0f, t = degrees * 3.14159265f / 180.0f, c = std::cos(t), s = std::sin(t);
    const float ma[12] = {1, 0, 0, -eye, 0, 1, 0, 0, 0, 0, 1, 0};
    const float mb[12] = {c, 0, s, -c * eye, 0, 1, 0, 0, -s, 0, c, s * eye};
    float blended[12];
    for (int i = 0; i < 12; i++)
      blended[i] = ma[i] + (mb[i] - ma[i]) * 0.5f;
    CameraTurnScene(bc, 3, 0.0f, blended, &mid);
    r.Run(a);
    const int inA = edge(XfbPixels(r));
    const unsigned kept = r.Stats().interpAxisKept;
    const bool shown = r.Interpolate(a, b, 0.5f);
    const auto between = XfbPixels(r);
    const int inBetween = edge(between);
    const unsigned keptNow = r.Stats().interpAxisKept;
    r.Run(b);
    const int inB = edge(XfbPixels(r));
    r.Run(mid);
    const auto element = XfbPixels(r);
    char what[160];
    std::snprintf(what, sizeof(what), "interpolation of a camera turn (%.0f degrees, 93 500 from the origin): no cut",
                  static_cast<double>(degrees));
    Check(shown, what);
    std::snprintf(what, sizeof(what), "interpolation of a camera turn (%.0f degrees): no axis given its length back",
                  static_cast<double>(degrees));
    Check(keptNow == kept, what);
    std::snprintf(what, sizeof(what),
                  "interpolation of a camera turn (%.0f degrees): the in-between picture as blended element by element "
                  "(1.3.5), bit for bit",
                  static_cast<double>(degrees));
    Check(!between.empty() && between == element, what);
    std::snprintf(what, sizeof(what), "interpolation of a camera turn (%.0f degrees): the wall halfway",
                  static_cast<double>(degrees));
    Check(inA >= 0 && inB >= 0 && inBetween >= 0 && std::abs(inA - inB) > 8 &&
              std::abs(2 * inBetween - (inA + inB)) <= 2,
          what);
    if (std::abs(2 * inBetween - (inA + inB)) > 2 || between != element)
      std::fprintf(stderr, "  left edge: A %d, in between %d, B %d (element by element: %d)\n", inA, inBetween, inB,
                   edge(element));
  }
  r.Release();
}

// Particles (60 FPS, Retroid report 26.10.2026, r224: the smoke and fire flickered): quads of
// the same look, each with a matrix of its own, 2500 units apart at 20000. From picture A to B the
// camera moves 1500 units (the two room pieces show it, not the flying object before them), every
// particle 500 units of its own; the
// first one dies, a new one starts far to the left. The in-between picture places each particle
// halfway along its own move (before: the second took the first's place; nearest without the
// camera's move: the third's), the new one as in B.
void ParticleScene(Builder &b, std::uint32_t sequence, bool second, Re4GxChunk *out) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f, depth = 20000.0f, camera = second ? 1500.0f : 0.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  // large draws of a look of their own (64 to 76 vertices) in a band at the top: first an object of
  // two parts with one matrix that flies 5000 units (its parts agree with each other, but it is not
  // the camera: the merchant's series, 26.10.2026), then the room, two pieces with matrices of their
  // own that move with the camera
  const std::uint8_t blue[4] = {0, 0, 255, 255}, red[4] = {255, 0, 0, 255};
  auto piece = [&](unsigned quads, float y0, const std::uint8_t *c) {
    std::vector<std::uint8_t> v;
    for (unsigned q = 0; q < quads; q++) {
      const float x0 = -8000.0f + 900.0f * static_cast<float>(q);
      V(v, x0, y0, 0.0f, c);
      V(v, x0 + 700.0f, y0, 0.0f, c);
      V(v, x0 + 700.0f, y0 + 1500.0f, 0.0f, c);
      V(v, x0, y0 + 1500.0f, 0.0f, c);
    }
    b.Draw(RE4_GX_V_COLOR0, 16, v, quads * 4, 0x80);
  };
  b.XfF(0, {1, 0, 0, second ? 5000.0f : 0.0f, 0, 1, 0, 0, 0, 0, 1, -30000.0f});
  piece(16, 17000.0f, red);
  piece(17, 15000.0f, red);
  b.XfF(0, {1, 0, 0, camera - 4000.0f, 0, 1, 0, 0, 0, 0, 1, -30000.0f});
  piece(18, 17000.0f, blue);
  b.XfF(0, {1, 0, 0, camera + 4000.0f, 0, 1, 0, 0, 0, 0, 1, -32000.0f});
  piece(19, 15000.0f, blue);
  // the particles: a small quad each, placed by its matrix
  auto particle = [&](float x) {
    b.XfF(0, {1, 0, 0, x, 0, 1, 0, 0, 0, 0, 1, -depth});
    std::vector<std::uint8_t> v;
    V(v, -250.0f, -250.0f, 0.0f, kGreen);
    V(v, 250.0f, -250.0f, 0.0f, kGreen);
    V(v, 250.0f, 250.0f, 0.0f, kGreen);
    V(v, -250.0f, 250.0f, 0.0f, kGreen);
    b.Draw(RE4_GX_V_COLOR0, 16, v, 4, 0x80);
  };
  for (int i = second ? 2 : 1; i <= 5; i++)
    particle(-5000.0f + 2500.0f * static_cast<float>(i - 1) + (second ? camera + 500.0f : 0.0f));
  if (second)
    particle(-7000.0f);
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

void TestInterpolationParticles() {
  std::string error;
  re4gx::GxRenderer r;
  Require(r.Init(1, &error), error.c_str());
  r.SetRecording(true);
  Builder ba, bb;
  Re4GxChunk a, b;
  ParticleScene(ba, 1, false, &a);
  ParticleScene(bb, 2, true, &b);
  r.Run(a);
  // screen x of a view-space x at 20000 (the viewport of Baseline: 320 + x / 20000 * 320)
  auto px = [](float x) { return static_cast<int>(std::lround(320.0f + x / 20000.0f * 320.0f)); };
  const GLuint xfbA = r.Xfb(nullptr, nullptr);
  Check(Near(TexPixel(xfbA, px(-5000.0f), 264), 0, 255, 0) && Near(TexPixel(xfbA, px(-2500.0f), 264), 0, 255, 0),
        "particles: picture A (the first two particles)");
  Check(r.Interpolate(a, b, 0.5f), "particles: the in-between picture is shown");
  const GLuint xfb = r.Xfb(nullptr, nullptr);
  // the second particle: A -2500, B -500; halfway -1500. Taking the first's place (A -5000) it
  // would sit at -2750, taking the third's (A 0, nearest without the camera's move) at -250
  const auto own = TexPixel(xfb, px(-1500.0f), 264), wrong = TexPixel(xfb, px(-2750.0f), 264),
             third = TexPixel(xfb, px(-250.0f), 264);
  Check(Near(own, 0, 255, 0) && Near(wrong, 0, 0, 0) && Near(third, 0, 0, 0),
        "particles: each halfway along its own move");
  // the new one: where it is in B (-7000) moved back by half the camera's move (1500, the room's pieces agree on
  // it), as it stands still in the world: -7750 (BlendByCamera, 04.11.2026; as in B it stood apart from the
  // room between the two); halfway to the dead first one's place it would be at -6000
  const auto fresh = TexPixel(xfb, px(-7750.0f), 264), between = TexPixel(xfb, px(-6000.0f), 264),
             asInB = TexPixel(xfb, px(-6800.0f), 264);
  Check(Near(fresh, 0, 255, 0) && Near(between, 0, 0, 0) && Near(asInB, 0, 0, 0),
        "particles: one that has just started moves with the camera from where it is in B");
  if (!Near(own, 0, 255, 0) || !Near(wrong, 0, 0, 0) || !Near(third, 0, 0, 0) || !Near(fresh, 0, 255, 0) ||
      !Near(between, 0, 0, 0))
    Print("own", own), Print("wrong", wrong), Print("third", third), Print("fresh", fresh), Print("between", between);
  Check(glGetError() == GL_NO_ERROR, "particles: no GL error");
  r.Release();
}

// Owner tags (60fps-plan.md S1/S2, patch 0137): two alike particles swap their order from A to B, each
// moved 1000 to the left; by look and order they would take each other's places (both halfway at
// -1500), by their objects each goes halfway along its own move (-500, -2500). A third one's slot is
// used anew in B (fewer life frames): it stands where it is in B (+6000), not halfway (+4500). With
// `tags` false the same scene without the tags (the counter-check: the old way).
void OwnerScene(Builder &b, std::uint32_t sequence, bool second, bool tags, Re4GxChunk *out) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  auto particle = [&](std::uint32_t object, std::uint32_t life, float x) {
    if (tags)
      b.Owner(object, 0x81234560u, 0x12, life);
    b.XfF(0, {1, 0, 0, x, 0, 1, 0, 0, 0, 0, 1, -20000.0f});
    std::vector<std::uint8_t> v;
    V(v, -250.0f, -250.0f, 0.0f, kGreen);
    V(v, 250.0f, -250.0f, 0.0f, kGreen);
    V(v, 250.0f, 250.0f, 0.0f, kGreen);
    V(v, -250.0f, 250.0f, 0.0f, kGreen);
    b.Draw(RE4_GX_V_COLOR0, 16, v, 4, 0x80);
  };
  if (!second) {
    particle(0x80100000u, 0x00050010u, -2000.0f);
    particle(0x80100150u, 0x00050011u, 0.0f);
    particle(0x801002A0u, 0x00050028u, 3000.0f);
  } else {
    particle(0x80100150u, 0x00050012u, -1000.0f);
    particle(0x80100000u, 0x00050011u, -3000.0f);
    particle(0x801002A0u, 0x00050002u, 6000.0f);
  }
  if (tags)
    b.Owner(0, 0, 0xFF);
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

void TestInterpolationOwners() {
  auto px = [](float x) { return static_cast<int>(std::lround(320.0f + x / 20000.0f * 320.0f)); };
  for (int tags = 1; tags >= 0; tags--) {
    std::string error;
    re4gx::GxRenderer r;
    Require(r.Init(1, &error), error.c_str());
    r.SetRecording(true);
    Builder ba, bb;
    Re4GxChunk a, b;
    OwnerScene(ba, 1, false, tags != 0, &a);
    OwnerScene(bb, 2, true, tags != 0, &b);
    r.Run(a);
    Check(r.Interpolate(a, b, 0.5f), tags ? "owners: the in-between picture is shown" : "owners: (without tags) shown");
    const GLuint xfb = r.Xfb(nullptr, nullptr);
    const auto own1 = TexPixel(xfb, px(-500.0f), 264), own2 = TexPixel(xfb, px(-2500.0f), 264),
               swapped = TexPixel(xfb, px(-1500.0f), 264), fresh = TexPixel(xfb, px(6000.0f), 264),
               between = TexPixel(xfb, px(4500.0f), 264);
    const bool right = Near(own1, 0, 255, 0) && Near(own2, 0, 255, 0) && Near(swapped, 0, 0, 0) &&
                       Near(fresh, 0, 255, 0) && Near(between, 0, 0, 0);
    if (tags) {
      Check(right, "owners: alike particles keep their own objects, a slot used anew stands where it is in B");
      Check(r.Stats().interpOwned == 2 && r.Stats().interpOwnedNew == 1, "owners: two found by their object, one new");
      if (!right)
        Print("own1", own1), Print("own2", own2), Print("swapped", swapped), Print("fresh", fresh),
            Print("between", between);
    } else {
      // the counter-check: without the tags the old way takes the first alike one (both at -1500)
      Check(!right && Near(swapped, 0, 255, 0), "owners: without tags the alike particles swap (counter-check)");
    }
    Check(glGetError() == GL_NO_ERROR, "owners: no GL error");
    r.Release();
  }
}

// A weather particle that wraps around the camera (esp15.cpp, id 0x15; the project owner's fog in r227, GX series
// 08.11.2026: a sprite 7 m to the side): A +3500, B -3500, the same object and life. Halfway (0) it stood where it is
// in neither picture, a brighter fog bank in each such in-between picture; now it stands where it is in B. A second
// one drifts 1000 to the left (from -6000 to -7000) and still goes halfway (-6500).
void WrapScene(Builder &b, std::uint32_t sequence, bool second, Re4GxChunk *out) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  auto particle = [&](std::uint32_t object, float x) {
    b.Owner(object, 0x81234560u, 0x15, 0x00150ed7u);
    b.XfF(0, {1, 0, 0, x, 0, 1, 0, 0, 0, 0, 1, -20000.0f});
    std::vector<std::uint8_t> v;
    V(v, -250.0f, -250.0f, 0.0f, kGreen);
    V(v, 250.0f, -250.0f, 0.0f, kGreen);
    V(v, 250.0f, 250.0f, 0.0f, kGreen);
    V(v, -250.0f, 250.0f, 0.0f, kGreen);
    b.Draw(RE4_GX_V_COLOR0, 16, v, 4, 0x80);
  };
  particle(0x80100000u, second ? -3500.0f : 3500.0f);
  particle(0x80100150u, second ? -7000.0f : -6000.0f);
  b.Owner(0, 0, 0xFF);
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

void TestInterpolationWrap() {
  auto px = [](float x) { return static_cast<int>(std::lround(320.0f + x / 20000.0f * 320.0f)); };
  std::string error;
  re4gx::GxRenderer r;
  Require(r.Init(1, &error), error.c_str());
  r.SetRecording(true);
  Builder ba, bb;
  Re4GxChunk a, b;
  WrapScene(ba, 1, false, &a);
  WrapScene(bb, 2, true, &b);
  r.Run(a);
  Check(r.Interpolate(a, b, 0.5f), "wrap: the in-between picture is shown");
  const GLuint xfb = r.Xfb(nullptr, nullptr);
  const auto asInB = TexPixel(xfb, px(-3500.0f), 264), halfway = TexPixel(xfb, px(0.0f), 264),
             asInA = TexPixel(xfb, px(3500.0f), 264), drift = TexPixel(xfb, px(-6500.0f), 264);
  const bool right = Near(asInB, 0, 255, 0) && Near(halfway, 0, 0, 0) && Near(asInA, 0, 0, 0) && Near(drift, 0, 255, 0);
  Check(right, "wrap: a particle that wrapped around stands where it is in B, a drifting one halfway");
  Check(r.Stats().interpOwnedJumps == 1 && r.Stats().interpOwned == 1, "wrap: one jumped, one found by its object");
  if (!right)
    Print("asInB", asInB), Print("halfway", halfway), Print("asInA", asInA), Print("drift", drift);
  Check(glGetError() == GL_NO_ERROR, "wrap: no GL error");
  r.Release();
}

// A room part of 24 vertices (not a particle) whose texture matrix index changes from A (identity) to B
// (row 36), as a house door in r101 did (Retroid series 01.11.2026), moved 2000 to the right by the camera:
// by its object it goes halfway (-1000), not where it is in B (0). With `tags` false the counter-check: its
// look differs, it stands where it is in B.
void RoomPartScene(Builder &b, std::uint32_t sequence, bool second, bool tags, Re4GxChunk *out) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  if (tags)
    b.Owner(0x80200000u, 0x81234570u, 0x10);
  b.XfF(0, {1, 0, 0, second ? 0.0f : -2000.0f, 0, 1, 0, 0, 0, 0, 1, -20000.0f});
  std::vector<std::uint8_t> v;
  for (int q = 0; q < 4; q++) {
    V(v, -250.0f, -250.0f, 0.0f, kGreen);
    V(v, 250.0f, -250.0f, 0.0f, kGreen);
    V(v, 250.0f, 250.0f, 0.0f, kGreen);
    V(v, -250.0f, -250.0f, 0.0f, kGreen);
    V(v, 250.0f, 250.0f, 0.0f, kGreen);
    V(v, -250.0f, 250.0f, 0.0f, kGreen);
  }
  b.Draw(RE4_GX_V_COLOR0, 16, v, 24, 0x90, RE4_GX_TRIANGLES, second ? 36 : 60);
  if (tags)
    b.Owner(0, 0, 0xFF);
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

void TestInterpolationRoomPart() {
  auto px = [](float x) { return static_cast<int>(std::lround(320.0f + x / 20000.0f * 320.0f)); };
  for (int tags = 1; tags >= 0; tags--) {
    std::string error;
    re4gx::GxRenderer r;
    Require(r.Init(1, &error), error.c_str());
    r.SetRecording(true);
    Builder ba, bb;
    Re4GxChunk a, b;
    RoomPartScene(ba, 1, false, tags != 0, &a);
    RoomPartScene(bb, 2, true, tags != 0, &b);
    r.Run(a);
    // without the tags nothing is matched: no in-between picture (as a cut), B stays
    const bool shown = r.Interpolate(a, b, 0.5f);
    if (tags)
      Check(shown, "room part: the in-between picture is shown");
    const GLuint xfb = r.Xfb(nullptr, nullptr);
    const auto half = TexPixel(xfb, px(-1000.0f), 264), next = TexPixel(xfb, px(200.0f), 264);
    if (tags) {
      Check(Near(half, 0, 255, 0) && Near(next, 0, 0, 0),
            "room part: another texture matrix index, by its object halfway along its move");
      if (!Near(half, 0, 255, 0) || !Near(next, 0, 0, 0))
        Print("half", half), Print("next", next);
    } else {
      Check(Near(half, 0, 0, 0) && Near(next, 0, 255, 0), "room part: without tags as in B (counter-check)");
    }
    Check(glGetError() == GL_NO_ERROR, "room part: no GL error");
    r.Release();
  }
}

// A new particle in B (a slot that drew nothing in A, the sparkles of a turn of the r307 puzzle) drawn
// before three alike ones that stand still: it stands where it is in B (-2000), and the three keep their
// own places. Guessed, it took the first one's place (halfway at -3000), the first then the second's
// (-2000) and so on down the line: ghosts between the puzzle's fields (30.10.2026).
void SparkleScene(Builder &b, std::uint32_t sequence, bool second, Re4GxChunk *out) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  auto particle = [&](std::uint32_t object, std::uint32_t life, float x) {
    b.Owner(object, 0x81234560u, 0x12, life);
    b.XfF(0, {1, 0, 0, x, 0, 1, 0, 0, 0, 0, 1, -20000.0f});
    std::vector<std::uint8_t> v;
    V(v, -250.0f, -250.0f, 0.0f, kGreen);
    V(v, 250.0f, -250.0f, 0.0f, kGreen);
    V(v, 250.0f, 250.0f, 0.0f, kGreen);
    V(v, -250.0f, 250.0f, 0.0f, kGreen);
    b.Draw(RE4_GX_V_COLOR0, 16, v, 4, 0x80);
  };
  if (second)
    particle(0x80100540u, 0x00070001u, -2000.0f);
  particle(0x80100000u, second ? 0x00050011u : 0x00050010u, -4000.0f);
  particle(0x80100150u, second ? 0x00050011u : 0x00050010u, 0.0f);
  particle(0x801002A0u, second ? 0x00050011u : 0x00050010u, 4000.0f);
  b.Owner(0, 0, 0xFF);
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

void TestInterpolationSparkle() {
  auto px = [](float x) { return static_cast<int>(std::lround(320.0f + x / 20000.0f * 320.0f)); };
  std::string error;
  re4gx::GxRenderer r;
  Require(r.Init(1, &error), error.c_str());
  r.SetRecording(true);
  Builder ba, bb;
  Re4GxChunk a, b;
  SparkleScene(ba, 1, false, &a);
  SparkleScene(bb, 2, true, &b);
  r.Run(a);
  Check(r.Interpolate(a, b, 0.5f), "sparkle: the in-between picture is shown");
  const GLuint xfb = r.Xfb(nullptr, nullptr);
  const auto fresh = TexPixel(xfb, px(-2000.0f), 264), between = TexPixel(xfb, px(-3000.0f), 264),
             p1 = TexPixel(xfb, px(-4000.0f), 264), p2 = TexPixel(xfb, px(0.0f), 264),
             p3 = TexPixel(xfb, px(4000.0f), 264), off = TexPixel(xfb, px(2000.0f), 264);
  const bool right = Near(fresh, 0, 255, 0) && Near(between, 0, 0, 0) && Near(p1, 0, 255, 0) &&
                     Near(p2, 0, 255, 0) && Near(p3, 0, 255, 0) && Near(off, 0, 0, 0);
  Check(right, "sparkle: a new particle stands where it is in B, the others keep their places");
  Check(r.Stats().interpOwned == 3 && r.Stats().interpOwnedNew == 1, "sparkle: three found by their object, one new");
  if (!right)
    Print("fresh", fresh), Print("between", between), Print("p1", p1), Print("p2", p2), Print("p3", p3),
        Print("off", off);
  Check(glGetError() == GL_NO_ERROR, "sparkle: no GL error");
  r.Release();
}

// The laser sight: the game makes its beam (a GX line, effect id 0x19) and dot anew every picture (life 1, another
// object each time), moved by their vertices while the view stays. In the in-between picture each is the one of
// its id before, halfway between the two: the beam (x -4000 -> 0, more than the 1500 units a figure may move) at
// -2000, the dot (a quad, -1000 -> 0) at -500. Taken for new, both stood where they are in B (users 06.11.2026:
// the laser briefly doubled while it moved).
void LaserScene(Builder &b, std::uint32_t sequence, float beamX, float dotX, Re4GxChunk *out) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  b.Owner(0x80400000u + sequence * 0x200u, 0x81234590u, 0x11, 0x00190001u);
  b.XfF(0, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -20000.0f});
  std::vector<std::uint8_t> beam;
  V(beam, beamX, -3000.0f, 0.0f, kGreen);
  V(beam, beamX, 3000.0f, 0.0f, kGreen);
  b.Draw(RE4_GX_V_COLOR0, 16, beam, 2, 0xA8, RE4_GX_LINES);
  b.Owner(0x80400100u + sequence * 0x200u, 0x812345A0u, 0x11, 0x00000001u);
  std::vector<std::uint8_t> dot;
  V(dot, dotX - 250.0f, -250.0f, 0.0f, kGreen);
  V(dot, dotX + 250.0f, -250.0f, 0.0f, kGreen);
  V(dot, dotX + 250.0f, 250.0f, 0.0f, kGreen);
  V(dot, dotX - 250.0f, 250.0f, 0.0f, kGreen);
  b.Draw(RE4_GX_V_COLOR0, 16, dot, 4, 0x80);
  b.Owner(0, 0, 0xFF);
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

void TestInterpolationOneFrame() {
  auto px = [](float x) { return static_cast<int>(std::lround(320.0f + x / 20000.0f * 320.0f)); };
  std::string error;
  re4gx::GxRenderer r;
  Require(r.Init(1, &error), error.c_str());
  r.SetRecording(true);
  Builder ba, bb;
  Re4GxChunk a, b;
  LaserScene(ba, 1, -4000.0f, -1000.0f, &a);
  LaserScene(bb, 2, 0.0f, 0.0f, &b);
  r.Run(a);
  Check(r.Interpolate(a, b, 0.5f), "laser: the in-between picture is shown");
  const GLuint xfb = r.Xfb(nullptr, nullptr);
  // the 1-pixel beam: green within a pixel of its place
  auto beamAt = [&](float x) {
    for (int dx = -1; dx <= 1; dx++)
      if (Near(TexPixel(xfb, px(x) + dx, 264), 0, 255, 0, 60))
        return true;
    return false;
  };
  const auto dotHalf = TexPixel(xfb, px(-500.0f), 264), dotB = TexPixel(xfb, px(200.0f), 264);
  const bool right = beamAt(-2000.0f) && !beamAt(0.0f) && !beamAt(-4000.0f) && Near(dotHalf, 0, 255, 0) &&
                     Near(dotB, 0, 0, 0);
  Check(right, "laser: beam and dot made anew each picture lie halfway between A and B");
  Check(r.Stats().interpOneFrame == 2, "laser: both found as the one-frame effects of their ids");
  if (!right)
    std::printf("  beam at -2000 %d, at 0 %d, at -4000 %d\n", beamAt(-2000.0f), beamAt(0.0f), beamAt(-4000.0f)),
        Print("dot halfway", dotHalf), Print("dot as in B", dotB);
  Check(glGetError() == GL_NO_ERROR, "laser: no GL error");
  r.Release();
}

// An object whose number of quads changes from one picture to the next (a flame's trail of sprites):
// not matched by "n-th draw of the object" (its sprites would take each other's places), the old way
// instead; with the same number as before by its object as usual.
void TrailScene(Builder &b, std::uint32_t sequence, unsigned quads, Re4GxChunk *out) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  b.Owner(0x80300000u, 0x81234580u, 0x12, 0x00070000u | sequence);
  for (unsigned q = 0; q < quads; q++) {
    b.XfF(0, {1, 0, 0, -3000.0f + 2000.0f * static_cast<float>(q), 0, 1, 0, 0, 0, 0, 1, -20000.0f});
    std::vector<std::uint8_t> v;
    V(v, -250.0f, -250.0f, 0.0f, kGreen);
    V(v, 250.0f, -250.0f, 0.0f, kGreen);
    V(v, 250.0f, 250.0f, 0.0f, kGreen);
    V(v, -250.0f, 250.0f, 0.0f, kGreen);
    b.Draw(RE4_GX_V_COLOR0, 16, v, 4, 0x80);
  }
  b.Owner(0, 0, 0xFF);
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

void TestInterpolationTrail() {
  for (unsigned second = 2; second <= 3; second++) {
    std::string error;
    re4gx::GxRenderer r;
    Require(r.Init(1, &error), error.c_str());
    r.SetRecording(true);
    Builder ba, bb;
    Re4GxChunk a, b;
    TrailScene(ba, 1, 2, &a);
    TrailScene(bb, 2, second, &b);
    r.Run(a);
    r.Interpolate(a, b, 0.5f);
    const auto &st = r.Stats();
    if (second == 2)
      Check(st.interpOwned == 2 && st.interpOwnedRecount == 0, "trail: the same number of quads: matched by the object");
    else
      Check(st.interpOwned == 0 && st.interpOwnedRecount == 3,
            "trail: another number of quads: not by \"n-th draw\", the old way");
    Check(glGetError() == GL_NO_ERROR, "trail: no GL error");
    r.Release();
  }
}

// With the object sure (S3): a texture matrix between the two (0.1 -> 0.3: blended once), not over
// the texture's edge (0.9 -> 0.05: left out), and the TEV colours between the two; without the tags
// none of it (counter-check).
void ExtrasScene(Builder &b, std::uint32_t sequence, bool second, bool tags, float shift, Re4GxChunk *out) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  if (tags)
    b.Owner(0x80200000u, 0x81234570u, 3);
  b.XfF(0, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -20000.0f});
  // texture matrix 0 (XF rows 30..32): a shift in s
  b.XfF(30 * 4, {1, 0, 0, shift, 0, 1, 0, 0, 0, 0, 1, 0});
  // TEV colour register c0 (BP 0xE2 RA, 0xE3 BG): red in A, blue in B
  b.Bp(0xE2, second ? 0x000000u : 0x0FF000u);
  b.Bp(0xE3, second ? 0x0FF000u : 0x000000u);
  // indirect matrix 0 (BP 0x06..0x08), the same scale: element 0 from 16 to 48
  b.Bp(0x06, second ? 0x000030u : 0x000010u);
  b.Bp(0x07, 0x000000u);
  b.Bp(0x08, 0x000000u);
  std::vector<std::uint8_t> v;
  V(v, -2000.0f, -2000.0f, 0.0f, kGreen);
  V(v, 2000.0f, -2000.0f, 0.0f, kGreen);
  V(v, 2000.0f, 2000.0f, 0.0f, kGreen);
  V(v, -2000.0f, 2000.0f, 0.0f, kGreen);
  b.Draw(RE4_GX_V_COLOR0, 16, v, 4, 0x80, RE4_GX_TRIANGLES, 30);
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

void TestInterpolationExtras() {
  struct Case {
    bool tags;
    float a, b;
    unsigned blends, wraps;
    const char *what;
  } cases[] = {
      {true, 0.1f, 0.3f, 1, 0, "extras: a texture matrix of the same object between the two"},
      {true, 0.9f, 0.05f, 0, 1, "extras: a texture matrix over its edge left as in B"},
      {false, 0.1f, 0.3f, 0, 0, "extras: without tags no texture matrix blended (counter-check)"},
  };
  for (const Case &c : cases) {
    std::string error;
    re4gx::GxRenderer r;
    Require(r.Init(1, &error), error.c_str());
    r.SetRecording(true);
    Builder ba, bb;
    Re4GxChunk a, b;
    ExtrasScene(ba, 1, false, c.tags, c.a, &a);
    ExtrasScene(bb, 2, true, c.tags, c.b, &b);
    r.Run(a);
    r.Interpolate(a, b, 0.5f);
    const auto &st = r.Stats();
    Check(st.interpTexBlends == c.blends && st.interpTexWraps == c.wraps, c.what);
    Check(st.interpTevBlends == (c.tags ? 1u : 0u),
          c.tags ? "extras: the TEV colours of the same object between the two" : "extras: without tags the TEV colours as in B");
    Check(st.interpIndBlends == (c.tags ? 1u : 0u),
          c.tags ? "extras: the indirect matrix of the same object between the two"
                 : "extras: without tags the indirect matrix as in B");
    if (st.interpTexBlends != c.blends || st.interpTexWraps != c.wraps)
      std::printf("    texture matrices %u blended, %u over the edge\n", st.interpTexBlends, st.interpTexWraps);
    Check(glGetError() == GL_NO_ERROR, "extras: no GL error");
    r.Release();
  }
}

// 60 FPS at an even pace (S4): single left-out pictures and short bursts (the core a picture ahead
// after a pause) leave it on; a quarter of the chunks left out over 4 s stops the in-between pictures
// for 5 s, then they come back, and the first 2 s after it do not count.
// The game's own pace (ChunkRate): 30 chunks a second are not 60 (each noted once), 60 are.
void TestChunkRate() {
  re4gx::ChunkRate r;
  double t = 0.0;
  for (int i = 0; i < 90; i++, t += 1.0 / 30.0)
    r.Note(t);
  Check(!r.Sixty(t), "chunk rate: 30 game pictures a second are not the game's own 60");
  for (int i = 0; i < 90; i++, t += 1.0 / 60.0)
    r.Note(t);
  Check(r.Sixty(t), "chunk rate: 60 chunks a second (a movie, the title) are");
}

void TestSmoothPacer() {
  re4gx::SmoothPacer p;
  std::string why;
  double t = 0.0;
  bool all = true;
  for (int i = 0; i < 600; i++, t += 1.0 / 30.0) {
    const bool behind = i % 90 == 0 || (i % 150) < 3;  // one every 3 s, a burst of 3 every 5 s
    p.Chunk(t, behind, &why);
    all = all && !p.Off();
  }
  Check(all && p.Offs() == 0, "pacer: single ones and short bursts left out: 60 FPS stays on");
  why.clear();
  bool off = false;
  for (int i = 0; i < 150 && !off; i++, t += 1.0 / 30.0) {
    p.Chunk(t, i % 3 == 0, &why);  // a third of the chunks for up to 5 s
    off = p.Off();
  }
  Check(off && p.Offs() == 1 && why.find("no in-between pictures") != std::string::npos,
        "pacer: a third left out over 4 s: off, with a log line");
  Check(!p.Chunk(t + 3.0, false, nullptr), "pacer: still off 3 s later");
  why.clear();
  t += 6.0;
  Check(p.Chunk(t, false, &why) && !p.Off() && why.find("on again") != std::string::npos,
        "pacer: on again after 5 s, with a log line");
  // right after it the core is a picture ahead: those first chunks do not start the next pause
  for (int i = 0; i < 6; i++, t += 1.0 / 30.0)
    p.Chunk(t, true, nullptr);
  Check(!p.Off() && p.Offs() == 1, "pacer: the catch-up right after a pause does not count");

  // (1.0.0, reports/fps-drops-2026-11-18) a phone that slows down when warm: the renderer behind with 45 % of the
  // chunks all the while. Each pause longer when 60 FPS fails again soon after it came back: 5, 15, 30, 60, 60 s.
  struct Run {
    re4gx::SmoothPacer q;
    std::vector<std::string> lines;
    double t = 0.0;
    unsigned n = 0;
    // a chunk at 30 a second, the renderer behind with `share` of them (in twentieths, spread evenly)
    void Step(double share) {
      const bool behind = static_cast<double>(n++ % 20) < share * 20.0 - 0.5;
      // (two pictures a chunk while on: 20 % of them 22 ms, the others 12 ms)
      for (int k = 0; k < 2; k++)
        q.Picture(t + k / 60.0, (n * 2 + k) % 5 == 0 ? 22.0 : 12.0);
      std::string why;
      q.Chunk(t, behind, &why);
      if (!why.empty())
        lines.push_back(why);
      t += 1.0 / 30.0;
    }
    double UntilOff(double share, double most) {
      const double from = t;
      while (!q.Off() && t - from < most)
        Step(share);
      return t - from;
    }
    double UntilOn(double most) {
      const double from = t;
      while (q.Off() && t - from < most)
        Step(0.45);
      return t - from;
    }
    bool Last(const char *text) const { return !lines.empty() && lines.back().find(text) != std::string::npos; }
    bool Any(const char *text) const {
      for (const std::string &l : lines)
        if (l.find(text) != std::string::npos)
          return true;
      return false;
    }
  };
  {
    Run r;
    r.UntilOff(0.45, 10.0);
    Check(r.q.Off() && r.Last("for 5 s (an even 30, step 1 of 4, 1 times so far; 60 FPS ran 2 s since it started"),
          "pacer steps: the first pause 5 s (step 1)");
    Check(r.Last("; pictures 14.0 ms, 90 % within 22.0 ms)"), "pacer steps: the give-up line tells the pictures' times");
    const double first = r.UntilOn(100.0);
    Check(first > 4.9 && first < 5.1 && r.Last("on again (the 5 s are over; behind again within 30 s: 15 s at an even 30, "
                                               "step 2 of 4)"),
          "pacer steps: on again after 5 s, the line tells the next step");
    double pauses[5] = {};
    bool soon = true;
    for (double &pause : pauses) {
      const double on = r.UntilOff(0.45, 60.0);
      soon = soon && on > 3.5 && on < 4.5;  // (2 s of grace, 2 s to count 60 chunks)
      pause = r.UntilOn(100.0);
    }
    Check(soon, "pacer steps: behind again 4 s after each pause");
    const bool steps = pauses[0] > 14.9 && pauses[0] < 15.1 && pauses[1] > 29.9 && pauses[1] < 30.1 &&
                       pauses[2] > 59.9 && pauses[2] < 60.1 && pauses[3] > 59.9 && pauses[3] < 60.1;
    Check(steps && r.Any("for 15 s (an even 30, step 2 of 4") && r.Any("for 30 s (an even 30, step 3 of 4") &&
              r.Any("for 60 s (an even 30, step 4 of 4") && r.Any("since it came back"),
          "pacer steps: 15, 30, 60 s, then 60 s again");
    // 60 FPS without a pause for 30 s after it came back: the first step again
    r.lines.clear();
    for (int i = 0; i < 31 * 30; i++)
      r.Step(0.0);
    Check(r.q.Step() == 1 && r.Any("30 s without a pause since it came back: the next pause is 5 s again"),
          "pacer steps: 30 s of 60 FPS end the steps, with a line");
    r.UntilOff(0.45, 10.0);
    Check(r.Last("for 5 s (an even 30, step 1 of 4"), "pacer steps: the pause after that 5 s again");
  }
  {
    // a strong phone: behind only now and then, minutes apart: every pause 5 s, as before 1.0.0
    Run r;
    bool five = true;
    for (int k = 0; k < 4; k++) {
      for (int i = 0; i < 120 * 30; i++)
        r.Step(0.0);
      r.UntilOff(0.35, 10.0);
      five = five && r.Last("for 5 s (an even 30, step 1 of 4");
      r.UntilOn(10.0);
    }
    Check(five && r.q.Offs() == 4, "pacer steps: give-ups minutes apart stay at 5 s");
  }
  {
    // breaks while a pause of step 2 runs: the app menu closing and a stall leave it, a new room ends it (the step
    // stays: behind again soon, step 3)
    Run r;
    r.UntilOff(0.45, 10.0);
    r.UntilOn(10.0);
    r.UntilOff(0.45, 10.0);
    Check(r.q.Off() && r.q.Step() == 2, "pacer breaks: a pause of 15 s (step 2)");
    for (int i = 0; i < 90; i++)
      r.Step(0.45);
    std::string why;
    r.q.Break(r.t, re4gx::AutoLevel::kQuiet, re4gx::SmoothPacer::BreakKind::kMenu, &why);
    Check(r.q.Off() && why.empty(), "pacer breaks: the app menu closed: a pause of step 2 goes on");
    r.q.Break(r.t, re4gx::AutoLevel::kQuiet, re4gx::SmoothPacer::BreakKind::kStall, &why);
    Check(r.q.Off() && why.empty(), "pacer breaks: a stall: a pause of step 2 goes on");
    r.q.Break(r.t, re4gx::AutoLevel::kQuiet, re4gx::SmoothPacer::BreakKind::kRoom, &why);
    Check(!r.q.Off() && why.find("on again (a new room, 12 s early;") != std::string::npos && r.q.Step() == 2,
          "pacer breaks: a new room: on again at once, the step stays");
    const double on = r.UntilOff(0.45, 20.0);
    Check(on > 5.5 && on < 6.5 && r.Last("for 30 s (an even 30, step 3 of 4"),
          "pacer breaks: behind again after the room's 4 s of grace: step 3");
    // the benchmark's new start: the first step again
    r.q.Restart(r.t);
    Check(!r.q.Off() && r.q.Step() == 1, "pacer breaks: Restart (the benchmark): on, step 1");
    r.UntilOff(0.45, 10.0);
    Check(r.Last("for 5 s (an even 30, step 1 of 4"), "pacer breaks: after Restart the pause is 5 s");
    // the app menu closing in a pause of the first step ends it, as before 1.0.0
    why.clear();
    r.q.Break(r.t + 1.0, re4gx::AutoLevel::kQuiet, re4gx::SmoothPacer::BreakKind::kMenu, &why);
    Check(!r.q.Off() && why.find("on again (the app menu closed;") != std::string::npos,
          "pacer breaks: the app menu closed in a pause of 5 s: on again");
  }
  {
    // the tester's 10 minutes (behind with 45 % all the while): before 1.0.0 66 pauses, 5 of every 9 s at 30 and the
    // other 4 s uneven; now about 12, more than 85 % of the time an even 30
    Run r;
    r.q.TakeMinute();
    for (int i = 0; i < 600 * 30; i++)
      r.Step(0.45);
    const re4gx::SmoothPacer::Minute m = r.q.TakeMinute();
    const double even = m.even / (m.sixty + m.even);
    Check(m.switches >= 10 && m.switches <= 14 && m.switches == r.q.Offs() && even > 0.85 &&
              m.sixty + m.even > 599.0 && m.sixty + m.even < 601.0,
          "pacer steps: 10 minutes behind with 45 %: about 12 switches to 30, an even 30 most of the time");
    const re4gx::SmoothPacer::Minute none = r.q.TakeMinute();
    Check(none.sixty == 0.0 && none.even == 0.0 && none.switches == 0, "pacer: TakeMinute starts from 0 again");
  }
}

// Larger draws of the same look keep the game's order (Retroid report 26.10.2026: with fast turns
// a long bar at the bottom of the picture; two alike parts of Leon had swapped places). Two draws of
// 20 vertices at 3000 units: X moves from 0 to 300, Y from 400 to 700. X lies nearer to Y's place
// before than to its own, but stays X: halfway at 150 and 550, not both at 350. And a particle's
// material colour (its fade) goes halfway too: red in A, blue in B, purple between.
void LooksScene(Builder &b, std::uint32_t sequence, bool second, Re4GxChunk *out) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  auto part = [&](float x) {
    b.XfF(0, {1, 0, 0, x, 0, 1, 0, 0, 0, 0, 1, -3000.0f});
    std::vector<std::uint8_t> v;
    for (int q = 0; q < 5; q++) {
      const float y0 = -150.0f + 60.0f * static_cast<float>(q);
      V(v, -60.0f, y0, 0.0f, kGreen);
      V(v, 60.0f, y0, 0.0f, kGreen);
      V(v, 60.0f, y0 + 60.0f, 0.0f, kGreen);
      V(v, -60.0f, y0 + 60.0f, 0.0f, kGreen);
    }
    b.Draw(RE4_GX_V_COLOR0, 16, v, 20, 0x80);
  };
  part(second ? 300.0f : 0.0f);
  part(second ? 700.0f : 400.0f);
  // the particle: colour from the material register (XF 0x100C), not from its vertices
  b.Xf(0x100E, {0});
  b.Xf(0x1010, {0});
  b.Xf(0x100C, {second ? 0x0000C8FFu : 0xC80000FFu});
  b.XfF(0, {1, 0, 0, -1200.0f, 0, 1, 0, 0, 0, 0, 1, -3000.0f});
  std::vector<std::uint8_t> v;
  V(v, -100.0f, -100.0f, 0.0f, kWhite);
  V(v, 100.0f, -100.0f, 0.0f, kWhite);
  V(v, 100.0f, 100.0f, 0.0f, kWhite);
  V(v, -100.0f, 100.0f, 0.0f, kWhite);
  b.Draw(RE4_GX_V_COLOR0, 16, v, 4, 0x80);
  b.Xf(0x100E, {1});
  b.Xf(0x1010, {1});
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

void TestInterpolationLooks() {
  std::string error;
  re4gx::GxRenderer r;
  Require(r.Init(1, &error), error.c_str());
  r.SetRecording(true);
  Builder ba, bb;
  Re4GxChunk a, b;
  LooksScene(ba, 1, false, &a);
  LooksScene(bb, 2, true, &b);
  r.Run(a);
  auto px = [](float x) { return static_cast<int>(std::lround(320.0f + x / 3000.0f * 320.0f)); };
  const GLuint xfbA = r.Xfb(nullptr, nullptr);
  Check(Near(TexPixel(xfbA, px(-1200.0f), 264), 200, 0, 0, 3), "looks: picture A (the particle red)");
  Check(r.Interpolate(a, b, 0.5f), "looks: the in-between picture is shown");
  const GLuint xfb = r.Xfb(nullptr, nullptr);
  const auto x = TexPixel(xfb, px(150.0f), 264), y = TexPixel(xfb, px(550.0f), 264), swapped = TexPixel(xfb, px(350.0f), 264);
  Check(Near(x, 0, 255, 0) && Near(y, 0, 255, 0) && Near(swapped, 0, 0, 0),
        "looks: larger draws of the same look keep the game's order");
  const auto colour = TexPixel(xfb, px(-1200.0f), 264);
  Check(Near(colour, 100, 0, 100, 3), "looks: a particle's material colour goes halfway");
  if (!Near(x, 0, 255, 0) || !Near(y, 0, 255, 0) || !Near(swapped, 0, 0, 0) || !Near(colour, 100, 0, 100, 3))
    Print("x", x), Print("y", y), Print("swapped", swapped), Print("colour", colour);
  // the real picture after it: B's colour (blue), the material register put back
  r.Run(b);
  Check(Near(TexPixel(r.Xfb(nullptr, nullptr), px(-1200.0f), 264), 0, 0, 200, 3), "looks: picture B after it (blue)");
  Check(glGetError() == GL_NO_ERROR, "looks: no GL error");
  r.Release();
}

// Effects in the in-between picture (Retroid series 26.10.2026 at the merchant's brazier): a flame
// shows a new picture of its animation every game picture (another texture), and its glow is a 2D
// square the game lays over it in screen units. The flame moves 600 units at 3000 (texture red in
// A, blue in B): halfway, blue. The glow moves 60 screen units: halfway. A 2D square that jumps
// 220 units (more than a quarter of the picture), and one that grows from 60 to 100 units wide
// (turned or resized: r224's copy of the picture laid over itself), stand where they are in B.
std::vector<std::uint8_t> SolidRgba8(int r, int g, int b) {
  std::vector<std::uint8_t> tex(64);
  for (int i = 0; i < 16; i++) {
    tex[i * 2] = 255;
    tex[i * 2 + 1] = static_cast<std::uint8_t>(r);
    tex[32 + i * 2] = static_cast<std::uint8_t>(g);
    tex[32 + i * 2 + 1] = static_cast<std::uint8_t>(b);
  }
  return tex;
}

// reuse (with `second`): 1 = the core forgot A's flame texture (0x1111) and sends it again in this chunk,
// 2 = binds it by key alone (the renderer should still have it)
void EffectsScene(Builder &b, std::uint32_t sequence, bool second, Re4GxChunk *out, int reuse = 0) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  // 2D (the orthographic projection of Baseline): the glow, unit square scaled by its matrix
  auto square = [&](float x, float w, unsigned layers) {
    b.XfF(0, {w, 0, 0, x, 0, 40.0f, 0, 244.0f, 0, 0, 1, 0});
    std::vector<std::uint8_t> v;
    for (unsigned l = 0; l < layers; l++) {
      V(v, 0, 0, -0.5f, kGreen);
      V(v, 1, 0, -0.5f, kGreen);
      V(v, 1, 1, -0.5f, kGreen);
      V(v, 0, 1, -0.5f, kGreen);
    }
    b.Draw(RE4_GX_V_COLOR0, 16, v, layers * 4, 0x80);
  };
  square(second ? 160.0f : 100.0f, 60.0f, 1);
  square(second ? 520.0f : 300.0f, 60.0f, 2);
  square(20.0f, second ? 100.0f : 60.0f, 3);
  // 3D: the flame, a textured square with a matrix of its own
  const float n = 100.0f, f = 1000000.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  b.Bp(0x00, 1u | 1u << 4);
  b.Xf(0x103F, {1});
  b.Xf(0x1040, {5u << 7});
  b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
  b.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);
  b.Bp(0x80, 0);
  b.Bp(0x84, 0);
  b.Bp(0x88, 3 | 3 << 10 | 6u << 20);
  b.Bp(0x30, 3);
  b.Bp(0x31, 3);
  if (second && reuse == 1) {
    const std::uint32_t forget[2] = {0x1111, 0};
    b.Op(RE4_GX_OP_FORGET, forget, 2);
    b.Texture(0, 0x1111, 0, 0x110000, 4, 4, 6, SolidRgba8(200, 0, 0));
  } else if (second && reuse == 2)
    b.Texture(0, 0x1111, 0, 0x110000, 4, 4, 6, {});
  else if (second)
    b.Texture(0, 0x2222, 0, 0x120000, 4, 4, 6, SolidRgba8(0, 0, 200));
  else
    b.Texture(0, 0x1111, 0, 0x110000, 4, 4, 6, SolidRgba8(200, 0, 0));
  // (on screen row 400, below the 2D squares of row 264)
  b.XfF(0, {1, 0, 0, second ? 600.0f : 0.0f, 0, 1, 0, (264.0f - 400.0f) / 264.0f * 3000.0f, 0, 0, 1, -3000.0f});
  std::vector<std::uint8_t> v;
  VT(v, -100.0f, -100.0f, 0.0f, kWhite, 0, 0);
  VT(v, 100.0f, -100.0f, 0.0f, kWhite, 1, 0);
  VT(v, 100.0f, 100.0f, 0.0f, kWhite, 1, 1);
  VT(v, -100.0f, 100.0f, 0.0f, kWhite, 0, 1);
  b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

void TestInterpolationEffects() {
  std::string error;
  re4gx::GxRenderer r;
  Require(r.Init(1, &error), error.c_str());
  r.SetRecording(true);
  Builder ba, bb;
  Re4GxChunk a, b;
  EffectsScene(ba, 1, false, &a);
  EffectsScene(bb, 2, true, &b);
  r.Run(a);
  auto px = [](float x) { return static_cast<int>(std::lround(320.0f + x / 3000.0f * 320.0f)); };
  const GLuint xfbA = r.Xfb(nullptr, nullptr);
  const auto flameA = TexPixel(xfbA, px(0.0f), 400), glowA = TexPixel(xfbA, 105, 264);
  Check(Near(flameA, 200, 0, 0, 3) && Near(glowA, 0, 255, 0), "effects: picture A (the flame red, the glow at 100)");
  if (!Near(flameA, 200, 0, 0, 3) || !Near(glowA, 0, 255, 0))
    Print("flameA", flameA), Print("glowA", glowA);
  Check(r.Interpolate(a, b, 0.5f), "effects: the in-between picture is shown");
  const GLuint xfb = r.Xfb(nullptr, nullptr);
  // the flame: halfway (300), with B's picture of the animation; not where it is in B (600)
  const auto flame = TexPixel(xfb, px(300.0f), 400), flameB = TexPixel(xfb, px(600.0f), 400);
  Check(Near(flame, 0, 0, 200, 3) && Near(flameB, 0, 0, 0), "effects: a flame with a new texture goes halfway");
  // the glow: 130..190 between 100..160 and 160..220
  const auto glow = TexPixel(xfb, 135, 264), glowB = TexPixel(xfb, 215, 264);
  Check(Near(glow, 0, 255, 0) && Near(glowB, 0, 0, 0), "effects: a 2D glow that moved a little goes halfway");
  // the jump of 220: where it is in B (520..580), not halfway (410..470)
  const auto jump = TexPixel(xfb, 550, 264), jumpMid = TexPixel(xfb, 440, 264);
  Check(Near(jump, 0, 255, 0) && Near(jumpMid, 0, 0, 0), "effects: a 2D square that jumped stands where it is in B");
  // the one that grew: 20..120 as in B, not 20..100
  const auto grown = TexPixel(xfb, 110, 264);
  Check(Near(grown, 0, 255, 0), "effects: a 2D square that changed its size stands as in B");
  if (!Near(grown, 0, 255, 0))
    Print("grown", grown);
  if (!Near(flame, 0, 0, 200, 3) || !Near(flameB, 0, 0, 0) || !Near(glow, 0, 255, 0) || !Near(glowB, 0, 0, 0) ||
      !Near(jump, 0, 255, 0) || !Near(jumpMid, 0, 0, 0))
    Print("flame", flame), Print("flameB", flameB), Print("glow", glow), Print("glowB", glowB), Print("jump", jump),
        Print("jumpMid", jumpMid);
  Check(glGetError() == GL_NO_ERROR, "effects: no GL error");
  r.Release();
}

// The core forgets a texture at the start of a chunk and sends it again in the same chunk (its budget,
// gx_decode.cpp). The in-between pass uploads it ahead and leaves the forget to the real Run; that Run
// must upload it again after the forget, else the texture is gone for good and draws white (itel P661N,
// 28.10.2026: Ganados with white weapons after some 20 minutes with 60 FPS).
void TestInterpolationForget() {
  std::string error;
  re4gx::GxRenderer r;
  Require(r.Init(1, &error), error.c_str());
  r.SetRecording(true);
  Builder ba, bb, bc;
  Re4GxChunk a, b, c;
  EffectsScene(ba, 1, false, &a);
  EffectsScene(bb, 2, true, &b, 1);
  EffectsScene(bc, 3, true, &c, 2);
  auto px = [](float x) { return static_cast<int>(std::lround(320.0f + x / 3000.0f * 320.0f)); };
  r.Run(a);
  r.Interpolate(a, b, 0.5f);
  r.Run(b);
  const auto flameB = TexPixel(r.Xfb(nullptr, nullptr), px(600.0f), 400);
  r.Interpolate(b, c, 0.5f);
  r.Run(c);
  const auto flameC = TexPixel(r.Xfb(nullptr, nullptr), px(600.0f), 400);
  Check(Near(flameB, 200, 0, 0, 3) && Near(flameC, 200, 0, 0, 3) && r.Stats().missingTextures == 0,
        "forget: a texture forgotten and sent again in one chunk stays after the in-between picture");
  if (!Near(flameB, 200, 0, 0, 3) || !Near(flameC, 200, 0, 0, 3) || r.Stats().missingTextures)
    Print("flameB", flameB), Print("flameC", flameC),
        std::printf("  missing textures: %u\n", r.Stats().missingTextures);
  Check(glGetError() == GL_NO_ERROR, "forget: no GL error");
  r.Release();
}

void TestInterpolation() {
  std::string error;
  re4gx::GxRenderer r, plain;
  Require(r.Init(1, &error), error.c_str());
  Require(plain.Init(1, &error), error.c_str());
  r.SetRecording(true);
  Builder ba, bb, bc;
  Re4GxChunk a, b, c;
  InterpScene(ba, 1, -50.0f, 430.0f, 0.0f, &a);
  InterpScene(bb, 2, 50.0f, 450.0f, 0.0f, &b);
  InterpScene(bc, 3, 50.0f, 450.0f, 3.14159265f / 2, &c);
  r.Run(a);
  const GLuint xfbA = r.Xfb(nullptr, nullptr);
  Check(Near(TexPixel(xfbA, 272, 264), 0, 255, 0) && Near(TexPixel(xfbA, 435, 400), 255, 0, 0),
        "interpolation: picture A (green card at 264..344, red card at 430..470)");
  const bool shown = r.Interpolate(a, b, 0.5f);
  Check(shown, "interpolation: the in-between picture of A and B is shown");
  const GLuint xfb = r.Xfb(nullptr, nullptr);
  // A covers 264..344, B 296..376, the in-between picture 280..360
  auto mid = TexPixel(xfb, 320, 264), left = TexPixel(xfb, 272, 264), right = TexPixel(xfb, 368, 264);
  Check(Near(mid, 0, 255, 0) && Near(left, 0, 0, 0) && Near(right, 0, 0, 0),
        "interpolation: the card moved by its matrix halfway (280..360)");
  // red: A 430..470, B 450..490, in between 440..480
  auto red = TexPixel(xfb, 460, 400), redA = TexPixel(xfb, 435, 400), redB = TexPixel(xfb, 485, 400);
  Check(Near(red, 255, 0, 0) && Near(redA, 0, 0, 0) && Near(redB, 0, 0, 0),
        "interpolation: the card moved by its vertices halfway (440..480)");
  if (!Near(mid, 0, 255, 0) || !Near(red, 255, 0, 0))
    Print("middle", mid), Print("left", left), Print("right", right), Print("red", red);
  const auto &st = r.Stats();
  Check(st.interpPictures == 1 && st.interpMatched == 2 && st.interpVertexBlends == 1,
        "interpolation: both draws matched, one with blended vertices");
  if (st.interpMatched != 2 || st.interpVertexBlends != 1)
    std::fprintf(stderr, "  in-between: %u pictures, %u draws, %u matched, %u vertex blends\n", st.interpPictures,
                 st.interpDraws, st.interpMatched, st.interpVertexBlends);
  // Run(B) after it: the same picture as without the in-between one
  r.Run(b);
  plain.Run(a);
  plain.Run(b);
  const auto withPx = XfbPixels(r), withoutPx = XfbPixels(plain);
  Check(withPx == withoutPx && !withPx.empty(), "interpolation: Run(B) afterwards draws B as without it");
  Check(Near(TexPixel(r.Xfb(nullptr, nullptr), 368, 264), 0, 255, 0), "interpolation: picture B (green card at 296..376)");
  // a camera that turns by 90 degrees: a cut, no in-between picture
  Check(!r.Interpolate(b, c, 0.5f) && r.Stats().interpCuts == 1, "interpolation: a turn of 90 degrees is a cut");
  r.Run(c);
  // t = 1: the in-between picture is B (within rounding)
  re4gx::GxRenderer one;
  Require(one.Init(1, &error), error.c_str());
  one.SetRecording(true);
  one.Run(a);
  Check(one.Interpolate(a, b, 1.0f), "interpolation at t = 1: shown");
  const auto onePx = XfbPixels(one);
  unsigned differ = 0;
  for (std::size_t i = 0; i < onePx.size() && i < withoutPx.size(); i++)
    differ += std::abs(static_cast<int>(onePx[i]) - static_cast<int>(withoutPx[i])) > 2;
  Check(onePx.size() == withoutPx.size() && differ == 0, "interpolation at t = 1: the picture of B");
  // Frame skip with 60 FPS (26.10.2026): a chunk may be left out while the draws are noted; the
  // chunk after it gets no in-between picture
  {
    re4gx::GxRenderer sk;
    Require(sk.Init(1, &error), error.c_str());
    sk.SetRecording(true);
    Builder bd;
    Re4GxChunk d;
    InterpScene(bd, 3, 50.0f, 450.0f, 0.0f, &d);
    sk.Run(a);
    Check(sk.CanSkip(b, d), "frame skip with 60 FPS: a chunk may be left out while the draws are noted");
    sk.Skip(b);
    Check(!sk.Interpolate(b, d, 0.5f), "frame skip with 60 FPS: no in-between picture after a chunk left out");
    sk.Run(d);
    Check(sk.Interpolate(d, d, 0.5f) == false && glGetError() == GL_NO_ERROR, "frame skip with 60 FPS: no GL error");
    sk.Release();
  }
  // A menu screen of the game (RE4_GX_CHUNK_STILL, 26.10.2026: the load screen at the typewriter
  // flickered while its list scrolled): no in-between picture into it, within it or out of it
  {
    re4gx::GxRenderer st;
    Require(st.Init(1, &error), error.c_str());
    st.SetRecording(true);
    Re4GxChunk menuB = b, menuC = b, out = b;
    menuB.flags |= RE4_GX_CHUNK_STILL;
    menuC.flags |= RE4_GX_CHUNK_STILL;
    menuC.sequence = 3;
    out.sequence = 4;
    st.Run(a);
    Check(!st.Interpolate(a, menuB, 0.5f), "menu screen: no in-between picture into it");
    st.Run(menuB);
    Check(!st.Interpolate(menuB, menuC, 0.5f), "menu screen: no in-between picture within it");
    st.Run(menuC);
    Check(!st.Interpolate(menuC, out, 0.5f), "menu screen: no in-between picture out of it");
    st.Run(out);
    Builder be;
    Re4GxChunk e;
    InterpScene(be, 5, 50.0f, 450.0f, 0.0f, &e);
    Check(st.Interpolate(out, e, 0.5f) && st.Stats().interpPictures == 1,
          "menu screen: in-between pictures again after it");
    Check(glGetError() == GL_NO_ERROR, "menu screen: no GL error");
    st.Release();
  }
  // not recorded, or not the next chunk: nothing drawn
  Check(!plain.Interpolate(a, b, 0.5f), "interpolation: nothing without notes of the picture before");
  Check(!one.Interpolate(a, c, 0.5f), "interpolation: nothing between chunks that do not follow each other");
  Check(glGetError() == GL_NO_ERROR, "interpolation: no GL error");
  r.Release();
  plain.Release();
  one.Release();
}

// 60 FPS: the lights in the in-between picture move with the camera (tester's report 24.10.2026,
// light pools that swam). A white card 1000 units away with its normal to the camera, lit by one
// light 100 units in front of it and 100 to the right (diffuse, no attenuation: cos 45 degrees at
// the card's centre). The camera moves by dx -50 (A) and +50 (B); the game loads the light in view
// space, so it moves by dx too. In between (dx 0) the card's centre is lit as in A and B, not with
// B's light 50 units further right (cos 56 degrees: about a fifth darker).
void LitScene(Builder &b, std::uint32_t sequence, float dx, Re4GxChunk *out) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  b.Xf(0x100A, {0x000000FFu});                                 // ambient 0: black
  b.Xf(0x100E, {1u | 1u << 1 | 1u << 2 | 2u << 7 | 2u << 9}); // vertex material, lighting, light 0, clamp
  std::vector<std::uint32_t> light(16, 0);
  light[3] = 0xFFFFFFFFu;
  light[4] = Bits(1.0f);
  light[7] = Bits(1.0f);
  light[10] = Bits(100.0f + dx);
  light[12] = Bits(-900.0f);
  b.Xf(0x600, light);
  b.XfF(0, {1, 0, 0, dx, 0, 1, 0, 0, 0, 0, 1, 0});
  std::vector<std::uint8_t> v;
  for (int i = 0; i < 4; i++) {
    const float p[3] = {i == 1 || i == 2 ? 125.0f : -125.0f, i >= 2 ? -125.0f : 125.0f, -1000.0f};
    const float nrm[3] = {0, 0, 1};
    v.insert(v.end(), reinterpret_cast<const std::uint8_t *>(p), reinterpret_cast<const std::uint8_t *>(p) + 12);
    v.insert(v.end(), reinterpret_cast<const std::uint8_t *>(nrm), reinterpret_cast<const std::uint8_t *>(nrm) + 12);
    v.insert(v.end(), kWhite, kWhite + 4);
  }
  b.Draw(RE4_GX_V_NORMAL | RE4_GX_V_COLOR0, 28, v, 4, 0x80);
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

void TestInterpolatedLights() {
  std::string error;
  re4gx::GxRenderer r;
  Require(r.Init(1, &error), error.c_str());
  r.SetRecording(true);
  Builder ba, bb;
  Re4GxChunk a, b;
  LitScene(ba, 1, -50.0f, &a);
  LitScene(bb, 2, 50.0f, &b);
  r.Run(a);
  // dx -50: 16 pixels left of the centre
  const auto litA = TexPixel(r.Xfb(nullptr, nullptr), 304, 264);
  const int g = litA.empty() ? 0 : litA[1];
  Check(g > 60 && g < 220, "interpolated lights: picture A half lit at the card's centre");
  Check(r.Interpolate(a, b, 0.5f), "interpolated lights: the in-between picture is shown");
  const auto litMid = TexPixel(r.Xfb(nullptr, nullptr), 320, 264);
  Check(Near(litMid, g, g, g, 3), "interpolated lights: the light moved with the camera (lit as in A)");
  if (!Near(litMid, g, g, g, 3))
    Print("A", litA), Print("in between", litMid);
  // the next picture keeps its own lights
  r.Run(b);
  Check(Near(TexPixel(r.Xfb(nullptr, nullptr), 336, 264), g, g, g, 3),
        "interpolated lights: picture B afterwards with its own light");
  Check(glGetError() == GL_NO_ERROR, "interpolated lights: no GL error");
  r.Release();
}

// 60 FPS: an object's lights in the in-between picture (owner's report 23.12.2026, a flicker at explosions). A white
// card straight in front of its lights. A torch (the same light, a little brighter) is halfway between the two, also
// when the game swapped its slot with another light's; a flash that fades (the same light, 40 % weaker) and another
// light in the same slot are as in B.
struct TestLight {
  int slot;
  std::uint32_t color;  // RGBA
  float a0, x;          // its constant attenuation, its place to the right
};

void FlashScene(Builder &b, std::uint32_t sequence, const std::vector<TestLight> &lights, Re4GxChunk *out) {
  Baseline(b);
  b.flags = sequence == 1 ? RE4_GX_CHUNK_RESET | RE4_GX_CHUNK_XFB : RE4_GX_CHUNK_XFB;
  DisplayCopy(b, true, kBlack);
  const float n = 100.0f, f = 1000000.0f;
  b.XfF(0x1020, {1.0f, 0.0f, 1.0f, 0.0f, -n / (f - n), -f * n / (f - n)});
  b.Xf(0x1026, {0});
  b.Xf(0x100A, {0x000000FFu});  // ambient 0: black
  // vertex material, lighting, the lights' bits, no diffuse term, attenuation as a spot
  std::uint32_t ctrl = 1u | 1u << 1 | 3u << 9;
  for (const TestLight &l : lights) {
    ctrl |= 1u << (2 + l.slot);
    std::vector<std::uint32_t> light(16, 0);
    light[3] = l.color;
    light[4] = Bits(l.a0);
    light[7] = Bits(1.0f);
    light[10] = Bits(l.x);
    light[12] = Bits(-900.0f);
    light[15] = Bits(1.0f);
    b.Xf(0x600 + 16 * static_cast<std::uint32_t>(l.slot), light);
  }
  b.Xf(0x100E, {ctrl});
  b.Owner(0x80200000u, 0x81234570u, 3);
  b.XfF(0, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0});
  std::vector<std::uint8_t> v;
  for (int i = 0; i < 4; i++) {
    const float p[3] = {i == 1 || i == 2 ? 125.0f : -125.0f, i >= 2 ? -125.0f : 125.0f, -1000.0f};
    const float nrm[3] = {0, 0, 1};
    v.insert(v.end(), reinterpret_cast<const std::uint8_t *>(p), reinterpret_cast<const std::uint8_t *>(p) + 12);
    v.insert(v.end(), reinterpret_cast<const std::uint8_t *>(nrm), reinterpret_cast<const std::uint8_t *>(nrm) + 12);
    v.insert(v.end(), kWhite, kWhite + 4);
  }
  b.Draw(RE4_GX_V_NORMAL | RE4_GX_V_COLOR0, 28, v, 4, 0x80);
  DisplayCopy(b, false, kBlack);
  *out = b.Chunk();
  out->sequence = sequence;
}

void TestInterpolationFlash() {
  struct Case {
    std::vector<TestLight> a, b;
    int mid[3], after[3];
    unsigned blends, next;
    const char *what;
  } cases[] = {
      {{{0, 0xC8C8C8FFu, 1.0f, 0.0f}}, {{0, 0xDCDCDCFFu, 1.0f, 0.0f}}, {210, 210, 210}, {220, 220, 220}, 1, 0,
       "flash: a torch a little brighter is halfway between the two"},
      {{{0, 0x646464FFu, 2.0f, 0.0f}}, {{0, 0x646464FFu, 1.8f, 0.0f}}, {190, 190, 190}, {180, 180, 180}, 1, 0,
       "flash: a torch a little weaker by its attenuation is halfway between the two"},
      {{{0, 0xC80000FFu, 1.0f, 0.0f}, {1, 0x0000C8FFu, 0.5f, 800.0f}},
       {{1, 0xDC0000FFu, 1.0f, 0.0f}, {0, 0x0000C8FFu, 0.5f, 800.0f}}, {210, 0, 100}, {220, 0, 100}, 1, 0,
       "flash: two lights that swapped their slots are each halfway between the two"},
      {{{0, 0x646464FFu, 2.0f, 0.0f}}, {{0, 0x646464FFu, 1.2f, 0.0f}}, {120, 120, 120}, {120, 120, 120}, 0, 1,
       "flash: an explosion's light 40 % weaker is as in B"},
      {{{0, 0xC80000FFu, 1.0f, 0.0f}}, {{0, 0x0000C8FFu, 1.0f, 800.0f}}, {0, 0, 200}, {0, 0, 200}, 0, 1,
       "flash: another light in the same slot is as in B"},
  };
  for (const Case &c : cases) {
    std::string error;
    re4gx::GxRenderer r;
    Require(r.Init(1, &error), error.c_str());
    r.SetRecording(true);
    Builder ba, bb;
    Re4GxChunk a, b;
    FlashScene(ba, 1, c.a, &a);
    FlashScene(bb, 2, c.b, &b);
    r.Run(a);
    Check(r.Interpolate(a, b, 0.5f), "flash: the in-between picture is shown");
    const auto mid = TexPixel(r.Xfb(nullptr, nullptr), 320, 264);
    const auto &st = r.Stats();
    const bool ok = Near(mid, c.mid[0], c.mid[1], c.mid[2], 2) && st.interpLightBlends == c.blends &&
                    st.interpLightsNext == c.next;
    Check(ok, c.what);
    if (!ok) {
      Print("in between", mid);
      std::printf("    lights %u blended, %u as in B\n", st.interpLightBlends, st.interpLightsNext);
    }
    r.Run(b);
    Check(Near(TexPixel(r.Xfb(nullptr, nullptr), 320, 264), c.after[0], c.after[1], c.after[2], 2),
          "flash: picture B afterwards with its own lights");
    Check(glGetError() == GL_NO_ERROR, "flash: no GL error");
    r.Release();
  }
}

// The whole EFB (scale 1) as RGBA bytes.
std::vector<std::uint8_t> Efb(re4gx::GxRenderer &r) {
  glBindFramebuffer(GL_FRAMEBUFFER, gReadFbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, r.EfbColor(), 0);
  std::vector<std::uint8_t> p(640 * 528 * 4);
  glReadPixels(0, 0, 640, 528, GL_RGBA, GL_UNSIGNED_BYTE, p.data());
  return p;
}

// 60 quads, each with a random TEV setup of one to four stages on registers, konstant and
// rasterized colours (no textures): inputs above 127, every bias, scale, subtraction, clamping
// and compare mode; every other row with linear fog.
// (api Vulkan: read through a display copy of the whole EFB, rows as GL's EFB)
std::vector<std::uint8_t> TevMathScene(std::uint32_t seed, unsigned *shaderErrors,
                                       re4gx::GxApi api = re4gx::GxApi::kGl) {
  re4gx::GxRenderer r(api);
  Require(r.Api() == api, "TEV math scene: the renderer asked for");
  std::string error;
  Require(r.Init(1, &error), error.c_str());
  std::mt19937 rng(seed);
  const auto reg = [](int lo, int hi, bool konst) {
    return (static_cast<std::uint32_t>(lo) & 0x7FF) | (static_cast<std::uint32_t>(hi) & 0x7FF) << 12 |
           (konst ? 1u << 23 : 0u);
  };
  const auto fogWord = [](float f) {
    const std::uint32_t v = Bits(f);
    return ((v >> 12) & 0x7FF) | ((v >> 23) & 0xFF) << 11 | (v >> 31) << 19;
  };
  static const unsigned colorIn[14] = {0, 1, 2, 3, 4, 5, 6, 7, 10, 11, 12, 13, 14, 15};
  static const unsigned alphaIn[7] = {0, 1, 2, 3, 5, 6, 7};
  static const unsigned konstSel[20] = {0, 1, 2, 3, 4, 5, 6, 7, 0x0C, 0x0D, 0x0E, 0x0F,
                                        0x10, 0x11, 0x12, 0x13, 0x14, 0x19, 0x1E, 0x1F};
  Builder b;
  Baseline(b);
  DisplayCopy(b, true, kBlack);
  for (int q = 0; q < 60; q++) {
    const unsigned stages = 1 + rng() % 4;
    b.Bp(0x00, 1u << 4 | (stages - 1) << 10);
    for (unsigned st = 0; st < stages; st++) {
      const auto ci = [&] { return colorIn[rng() % 14]; };
      const auto ai = [&] { return alphaIn[rng() % 7]; };
      const unsigned common = (rng() % 4) << 16 | (rng() % 2) << 18 | (rng() % 2) << 19 | (rng() % 4) << 20 |
                              (st + 1 == stages ? 0u : (rng() % 4) << 22);
      b.Bp(0xC0 + 2 * st, ci() | ci() << 4 | ci() << 8 | ci() << 12 | common);
      const unsigned commonA = (rng() % 4) << 16 | (rng() % 2) << 18 | (rng() % 2) << 19 | (rng() % 4) << 20 |
                               (st + 1 == stages ? 0u : (rng() % 4) << 22);
      b.Bp(0xC1 + 2 * st, ai() << 4 | ai() << 7 | ai() << 10 | ai() << 13 | commonA);
    }
    for (unsigned i = 0; i < 4; i++) {
      b.Bp(0x28 + i, 0); // no textures, colour channel 0
      const unsigned k0 = konstSel[rng() % 20], k0a = konstSel[rng() % 20], k1 = konstSel[rng() % 20],
                     k1a = konstSel[rng() % 20];
      b.Bp(0xF6 + 2 * i, (0 | 1 << 2) | k0 << 4 | k0a << 9 | k1 << 14 | k1a << 19);
      b.Bp(0xF7 + 2 * i, (2 | 3 << 2) | (konstSel[rng() % 20]) << 4 | (konstSel[rng() % 20]) << 9 |
                             (konstSel[rng() % 20]) << 14 | (konstSel[rng() % 20]) << 19);
    }
    for (int k = 0; k < 4; k++) {
      // registers PREV, C0-C2 signed (-1024..1023), konstant colours bytes
      b.Bp(0xE0 + 2 * k, reg(static_cast<int>(rng() % 2048) - 1024, static_cast<int>(rng() % 2048) - 1024, false));
      b.Bp(0xE1 + 2 * k, reg(static_cast<int>(rng() % 2048) - 1024, static_cast<int>(rng() % 2048) - 1024, false));
      b.Bp(0xE0 + 2 * k, reg(rng() % 256, rng() % 256, true));
      b.Bp(0xE1 + 2 * k, reg(rng() % 256, rng() % 256, true));
    }
    if ((q / 10) % 2) {
      b.Bp(0xEE, fogWord(1.0f));
      b.Bp(0xF1, fogWord(0.0f) | 1u << 20 | 2u << 21); // orthographic, linear
      b.Bp(0xF2, rng() & 0xFFFFFF);
    } else {
      b.Bp(0xF1, 0);
    }
    const std::uint8_t c[4] = {static_cast<std::uint8_t>(rng()), static_cast<std::uint8_t>(rng()),
                               static_cast<std::uint8_t>(rng()), static_cast<std::uint8_t>(rng())};
    const float x = static_cast<float>((q % 10) * 64), y = static_cast<float>((q / 10) * 64);
    Quad(b, x, y, x + 60, y + 60, -0.1f - 0.013f * static_cast<float>(q), c);
  }
  std::vector<std::uint8_t> p;
  if (api == re4gx::GxApi::kGl) {
    r.Run(b.Chunk());
    p = Efb(r);
  } else {
    DisplayCopy(b, false, kBlack);
    r.Run(b.Chunk());
    unsigned w = 0, h = 0;
    Require(r.ReadXfb(&p, &w, &h) && w == 640 && h == 528, "TEV math scene: the display copy read back");
  }
  *shaderErrors += r.Stats().shaderErrors;
  r.Release();
  return p;
}

// the Galaxy A36's wrong movie pixels (report 22.10.2026 19:30), as the check writes them
const char *const kA36Pixels[6] = {
    "4 stages, Y 128 U 128 V 128: 0 131 0 0, want 131 131 132 0",
    "4 stages, Y 200 U 128 V 128: 0 215 0 0, want 215 215 216 0",
    "4 stages, Y 235 U 128 V 128: 0 255 0 0, want 255 255 255 0",
    "4 stages, Y 180 U 90 V 200: 0 148 116 0, want 255 148 116 0",
    "4 stages, Y 100 U 200 V 60: 0 125 0 0, want 0 125 244 0",
    "4 stages, Y 235 U 240 V 240: 0 121 0 0, want 255 121 255 0"};

// The ways of writing the TEV's lerp (gx_gl_shader.h SetTevMath). The Galaxy A36 (Adreno 710)
// computed a << 8 in 16 bits: written so on purpose, the movie check gives exactly that phone's six
// wrong pixels (report 22.10.2026 19:30), and the check then picks the way without the shift. The
// three real ways give the same pictures for random TEV setups.
void TestTevMath() {
  std::string detail, error;
  re4gx::SetTevMath(re4gx::kTevMathBroken16);
  const int bad = re4gx::MovieColourPixels(&detail, &error);
  Check(bad == 6, "TEV math: a << 8 in 16 bits gives six wrong movie pixels, as on the Galaxy A36");
  bool same = true;
  for (const char *w : kA36Pixels)
    same = same && detail.find(w) != std::string::npos;
  Check(same, "TEV math: the same values as the Galaxy A36's report");
  if (!same)
    std::fprintf(stderr, "  emulated: %s\n", detail.c_str());
  int wrong = -1;
  const std::string line = re4gx::MovieColourCheck(&wrong);
  std::fprintf(stderr, "  emulated A36: %s\n", line.c_str());
  Check(wrong == 0 && re4gx::GetTevMath() == re4gx::kTevMathNoShift &&
            line.find("in use: the lerp without the shift by 8 (the movies right)") != std::string::npos,
        "TEV math: the check picks the lerp without the shift");
  for (int mode : {re4gx::kTevMathShift, re4gx::kTevMathNoShift, re4gx::kTevMathFloat}) {
    re4gx::SetTevMath(mode);
    Check(re4gx::MovieColourPixels(nullptr, &error) == 0, "TEV math: the movie colours right in each way");
  }
  for (std::uint32_t seed : {1u, 2u, 3u, 4u}) {
    unsigned errors = 0;
    std::vector<std::uint8_t> picture[4];
    for (int mode = re4gx::kTevMathShift; mode <= re4gx::kTevMathBroken16; mode++) {
      re4gx::SetTevMath(mode);
      picture[mode] = TevMathScene(seed, &errors);
    }
    Check(errors == 0, "TEV math: every shader compiles in each way");
    // the scene draws, and the comparison would see the A36's way
    int lit = 0, broken = 0;
    for (std::size_t i = 0; i < picture[0].size(); i += 4) {
      lit += picture[0][i] | picture[0][i + 1] | picture[0][i + 2] ? 1 : 0;
      broken += std::memcmp(&picture[0][i], &picture[re4gx::kTevMathBroken16][i], 4) ? 1 : 0;
    }
    Check(lit > 60 * 60 * 20 && broken > 0, "TEV math: the random scene draws, the 16-bit way differs");
    if (seed == 1)
      std::fprintf(stderr, "  TEV math scene: %d lit pixels, %d differ with the A36's way\n", lit, broken);
    for (int mode = re4gx::kTevMathNoShift; mode <= re4gx::kTevMathFloat; mode++) {
      int differ = 0;
      for (std::size_t i = 0; i < picture[0].size(); i++)
        differ += picture[mode][i] != picture[0][i];
      if (differ)
        std::fprintf(stderr, "  seed %u, %s: %d bytes differ\n", seed, re4gx::TevMathName(mode), differ);
      Check(differ == 0, "TEV math: random TEV setups, the same picture in each way");
    }
  }
  re4gx::SetTevMath(re4gx::kTevMathShift);
}

// The programs ahead of their first draw (GxRenderer::Prewarm, Retroid report 22.10.2026 23:42):
// a renderer keeps each program's key next to its binary and the keys a room drew with in the room's
// list (01.11.2026: before, every program of the cache; a Mi 11 ran out of mappings with 10242); a new
// renderer in that room makes them before any draw, and the same draws then make none. A key under an
// old name (the sources changed) is linked anew and its old files go.
namespace {

std::vector<std::string> CacheFiles(const std::string &dir, const char *ending) {
  std::vector<std::string> names;
  if (DIR *d = opendir(dir.c_str())) {
    while (const dirent *e = readdir(d)) {
      const std::string name = e->d_name;
      if (name.size() > 4 && name.compare(name.size() - 4, 4, ending) == 0)
        names.push_back(name);
    }
    closedir(d);
  }
  return names;
}

} // namespace

// The shader programs made ahead (decision of the project owner, 23.10.2026): the render thread's
// Prewarm only loads binaries; WarmProgramCache, on a thread with a context of its own, links what
// the cache's keys and the app's list (a key list file) still lack and removes old files.
// CanonicalShaderKey (0.99.5): what the shaders do not use set to 0, what they use kept
void TestCanonicalKey() {
  re4gx::ShaderKey a{};
  a.numStages = 2;
  a.colorEnv[0] = 0x0008FA;  // inputs a 0, b 8, c 15, d 10: none KONST (14)
  a.alphaEnv[0] = (1u << 13) | (2u << 10) | (3u << 7) | (4u << 4) | 0u;  // inputs 1..4 (KONST is 6), swap tables 0, 0
  a.colorEnv[1] = 14u << 12;  // input a: KONST colour
  a.alphaEnv[1] = (6u << 4) | 1u | (2u << 2);  // input d: KONST alpha, swap tables 1 and 2
  a.konst[0] = 0x1D0D;
  a.konst[1] = 0x1C0C;
  a.swap[0] = 0x11, a.swap[1] = 0x22, a.swap[2] = 0x33, a.swap[3] = 0x44;
  a.fog = 1;  // projection without fog
  const re4gx::ShaderKey c = re4gx::CanonicalShaderKey(a);
  Check(c.konst[0] == 0 && c.konst[1] == 0x1C0C, "canonical key: KONST kept only where an input takes it");
  Check(c.swap[0] == 0x11 && c.swap[1] == 0x22 && c.swap[2] == 0x33 && c.swap[3] == 0,
        "canonical key: the swap tables the stages select kept, the others 0");
  Check(c.fog == 0, "canonical key: no fog, no projection bit");
  re4gx::ShaderKey b = a;
  b.konst[0] = 0x0606;  // another unused selection: the same canonical key
  b.swap[3] = 0x55;
  const re4gx::ShaderKey cb = re4gx::CanonicalShaderKey(b);
  Check(std::memcmp(&c, &cb, sizeof(c)) == 0, "canonical key: keys that differ in unused fields alike");
  b.konst[1] = 0x1C0D;  // the KONST colour stage 1 takes: a different shader
  const re4gx::ShaderKey cd = re4gx::CanonicalShaderKey(b);
  Check(std::memcmp(&c, &cd, sizeof(c)) != 0, "canonical key: a used selection still tells keys apart");
  a.fog = 0xE;
  Check(re4gx::CanonicalShaderKey(a).fog == 0xE, "canonical key: fog kept");
}

#ifdef RE4_GX_VULKAN
// The app's pipeline list made ahead (0.99.5, gx_vk.cpp AheadThread): a Vulkan renderer draws the random TEV setups in
// room 0x227 and leaves its room list (room-227.vkpipes); that list as the app's list (RE4VKL01, as
// port/tools/gx_vkpipe_list.py writes it) goes through the thread of a second renderer on an empty cache folder while it
// draws: every pipeline made, the list marked; a third renderer on that folder leaves it out (the mark), one with merged
// The movie check under Vulkan (an Adreno 840, Xiaomi, report 13.11.2026: the movies green under Vulkan only, as on
// the Galaxy A36 under GLES; the check ran only under GLES). Through Vulkan's read-back: right with the hardware's
// way; the A36's 16-bit way gives the same six pixels and the check then picks the lerp without the shift; GL and
// Vulkan draw the random TEV setups byte for byte the same in each of the three real ways (and both see the 16-bit
// way).
void TestVkTevMath() {
  re4gx::SetTevMath(re4gx::kTevMathShift);
  int wrong = -1;
  std::string line = re4gx::MovieColourCheck(&wrong, re4gx::GxApi::kVulkan);
  std::fprintf(stderr, "%s\n", line.c_str());
  Check(wrong == 0 && re4gx::GetTevMath() == re4gx::kTevMathShift &&
            line == "GPU check (movie colours, Vulkan): ok, 32 of 32 pixels as the GameCube computes them",
        "Vulkan TEV math: the movie colours as the GameCube computes them");
  std::string detail, error;
  re4gx::SetTevMath(re4gx::kTevMathBroken16);
  const int bad = re4gx::MovieColourPixels(&detail, &error, re4gx::GxApi::kVulkan);
  bool same = bad == 6;
  for (const char *w : kA36Pixels)
    same = same && detail.find(w) != std::string::npos;
  Check(same, "Vulkan TEV math: a << 8 in 16 bits gives the Galaxy A36's six pixels");
  if (!same)
    std::fprintf(stderr, "  emulated (%d, %s): %s\n", bad, error.c_str(), detail.c_str());
  line = re4gx::MovieColourCheck(&wrong, re4gx::GxApi::kVulkan);
  std::fprintf(stderr, "  emulated A36 under Vulkan: %s\n", line.c_str());
  Check(wrong == 0 && re4gx::GetTevMath() == re4gx::kTevMathNoShift &&
            line.find("GPU check (movie colours, Vulkan): 6 of 32 pixels wrong") == 0 &&
            line.find("in use: the lerp without the shift by 8 (the movies right)") != std::string::npos,
        "Vulkan TEV math: the check picks the lerp without the shift");
  // a second check with the way the first one chose (GL after Vulkan, or the other way round)
  line = re4gx::MovieColourCheck(&wrong, re4gx::GxApi::kVulkan);
  Check(wrong == 0 && re4gx::GetTevMath() == re4gx::kTevMathNoShift &&
            line.find(": ok, 32 of 32 pixels as the GameCube computes them; in use: the lerp without the shift") !=
                std::string::npos,
        "Vulkan TEV math: a second check keeps the way chosen");
  for (int mode : {re4gx::kTevMathShift, re4gx::kTevMathNoShift, re4gx::kTevMathFloat}) {
    re4gx::SetTevMath(mode);
    Check(re4gx::MovieColourPixels(nullptr, &error, re4gx::GxApi::kVulkan) == 0,
          "Vulkan TEV math: the movie colours right in each way");
  }
  for (std::uint32_t seed : {1u, 2u}) {
    unsigned errors = 0;
    for (int mode = re4gx::kTevMathShift; mode <= re4gx::kTevMathBroken16; mode++) {
      re4gx::SetTevMath(mode);
      const std::vector<std::uint8_t> gl = TevMathScene(seed, &errors);
      const std::vector<std::uint8_t> vk = TevMathScene(seed, &errors, re4gx::GxApi::kVulkan);
      int differ = 0, lit = 0;
      for (std::size_t i = 0; i < gl.size() && i < vk.size(); i += 4) {
        differ += std::memcmp(&gl[i], &vk[i], 4) ? 1 : 0;
        lit += vk[i] | vk[i + 1] | vk[i + 2] ? 1 : 0;
      }
      if (differ || seed == 1)
        std::fprintf(stderr, "  TEV math scene %u, %s: GL and Vulkan %d pixels differ (%d lit)\n", seed,
                     re4gx::TevMathName(mode), differ, lit);
      Check(gl.size() == vk.size() && differ == 0 && lit > 60 * 60 * 20,
            "Vulkan TEV math: random TEV setups, GL and Vulkan the same picture");
    }
    Check(errors == 0, "Vulkan TEV math: every shader compiles in each way");
  }
  re4gx::SetTevMath(re4gx::kTevMathShift);
}

// draws on goes through it again (the mark names the setting).
void TestVkAhead() {
  char a[] = "/tmp/re4-vkahead-a-XXXXXX", b[] = "/tmp/re4-vkahead-b-XXXXXX";
  Require(mkdtemp(a) != nullptr && mkdtemp(b) != nullptr, "vk ahead: folders for the caches");
  const std::string dirA = a, dirB = b, list = dirB + ".keys";
  std::string error;
  {
    re4gx::GxRenderer r(re4gx::GxApi::kVulkan);
    Require(r.Init(1, &error), error.c_str());
    Check(r.SetProgramCache(dirA), "vk ahead: the cache folder");
    r.SetRoom(0x227);
    TestShaderVariety(r);
    r.Release();
  }
  std::vector<char> room;
  if (FILE *f = std::fopen((dirA + "/room-227.vkpipes").c_str(), "rb")) {
    char buffer[65536];
    for (std::size_t n; (n = std::fread(buffer, 1, sizeof(buffer), f)) > 0;)
      room.insert(room.end(), buffer, buffer + n);
    std::fclose(f);
  }
  std::uint32_t head[2] = {};
  if (room.size() >= 16)
    std::memcpy(head, room.data() + 8, sizeof(head));
  const std::uint32_t count = head[1];
  Check(room.size() >= 16 && std::memcmp(room.data(), "RE4VKP01", 8) == 0 && count >= 10 &&
            room.size() == 16 + static_cast<std::size_t>(count) * (head[0] + 24),
        "vk ahead: the room's pipeline list written");
  {
    FILE *f = std::fopen(list.c_str(), "wb");
    Require(f != nullptr, "vk ahead: the app's list");
    const std::uint32_t h[3] = {head[0], count, 1};
    std::fwrite("RE4VKL01", 8, 1, f);
    std::fwrite(h, sizeof(h), 1, f);
    std::fwrite(room.data() + 16, 1, room.size() - 16, f);
    const std::uint32_t r[2] = {0x227, count};
    std::fwrite(r, sizeof(r), 1, f);
    for (std::uint32_t i = 0; i < count; i++)
      std::fwrite(&i, 4, 1, f);
    std::fclose(f);
  }
  setenv("RE4_GX_VK_PIPE_LIST", list.c_str(), 1);
  auto run = [&](bool merge, const char *what, bool psx = false) {
    re4gx::GxRenderer r(re4gx::GxApi::kVulkan);
    Require(r.Init(1, &error), error.c_str());
    Check(r.SetProgramCache(dirB), "vk ahead: the second cache folder");
    // (as core_mode: the menu's settings after SetProgramCache, before the first Run, where the thread starts)
    r.SetMerge(merge);
    r.SetPsx(psx);
    r.SetRoom(0x227);
    // drawing on meanwhile (the thread made its pipelines beside the render thread)
    const auto start = std::chrono::steady_clock::now();
    unsigned made = 0;
    while (std::chrono::steady_clock::now() - start < std::chrono::seconds(60)) {
      Builder bl;
      Baseline(bl);
      DisplayCopy(bl, true, kBlack);
      Quad(bl, 0, 0, 32, 32, 0, kRed);
      DisplayCopy(bl, false, kBlack);
      r.Run(bl.Chunk());
      made = r.Stats().pipelinesAhead;
      if (made >= count || (std::string(what) == "again" && std::chrono::steady_clock::now() - start >
                                                                 std::chrono::seconds(2)))
        break;
    }
    r.Release();
    std::fprintf(stderr, "  vk ahead (%s): %u of %u made ahead\n", what, made, count);
    return made;
  };
  Check(run(false, "first") == count, "vk ahead: every pipeline of the list made ahead");
  Check(re4gx::ShaderPrep().state.load() == 2 && re4gx::ShaderPrep().total.load() == count &&
            re4gx::ShaderPrep().done.load() == count,
        "vk ahead: the preparation's progress through, every pipeline counted");
  FILE *mark = std::fopen((dirB + "/vk-ahead.done").c_str(), "rb");
  Check(mark != nullptr, "vk ahead: the list marked as made");
  if (mark)
    std::fclose(mark);
  re4gx::ShaderPrep().state = 0;
  Check(run(false, "again") == 0, "vk ahead: a list made on this driver before is left out");
  Check(re4gx::ShaderPrep().state.load() == 2 && re4gx::ShaderPrep().done.load() == count,
        "vk ahead: made before: the preparation's progress through at once");
  Check(run(true, "merged draws on") == count, "vk ahead: another setting (merged draws) goes through it again");
  Check(run(true, "PSone demake on", true) == count, "vk ahead: the PSone demake's keys made too (another mark)");
  unsetenv("RE4_GX_VK_PIPE_LIST");
}
#endif

void TestPrewarm() {
  char folder[] = "/tmp/re4-prewarm-XXXXXX";
  Require(mkdtemp(folder) != nullptr, "prewarm: a folder for the program cache");
  const std::string dir = folder;
  std::string error;
  unsigned made = 0;
  {
    re4gx::GxRenderer r;
    Require(r.Init(1, &error), error.c_str());
    Check(r.SetProgramCache(dir), "prewarm: the driver keeps program binaries");
    r.SetRoom(0x101);
    Check(!r.Prewarm(100.0), "prewarm: an empty cache, nothing to make");
    TestShaderVariety(r);
    made = r.Stats().programs;
    r.Release();
  }
  const auto bins = CacheFiles(dir, ".bin"), keys = CacheFiles(dir, ".key");
  Check(made > 10 && bins.size() == made && keys.size() == made, "prewarm: a binary and a key per program");
  std::fprintf(stderr, "  prewarm: %u programs, %zu binaries, %zu keys\n", made, bins.size(), keys.size());
  // a key under a name its sources no longer have (one of them, its alpha test changed), and the
  // app's list with a key this device never made (MSAA's centroid in it: the list's keys are for
  // every MSAA setting)
  re4gx::ShaderKey old{}, fresh{};
  {
    FILE *f = nullptr;
    char head[8];
    const auto sources = [](const re4gx::ShaderKey &k) { return re4gx::GxVertexShader(k) + re4gx::GxFragmentShader(k); };
    std::vector<re4gx::ShaderKey> all;
    std::set<std::string> known;
    for (const std::string &name : keys) {
      re4gx::ShaderKey k{};
      f = std::fopen((dir + "/" + name).c_str(), "rb");
      Require(f && std::fread(head, 8, 1, f) == 1 && std::fread(&k, sizeof(k), 1, f) == 1, "prewarm: a key file");
      std::fclose(f);
      all.push_back(k);
      known.insert(sources(k));
    }
    // (1.3.9) one whose sources the two changes below really change: the folder's order follows the sources' hashes, and
    // an alpha test that always passes stays the same shader
    bool found = false;
    for (std::size_t i = 0; i < all.size() && !found; i++) {
      old = fresh = all[i];
      old.alphaTest ^= 0x40;  // the logic of the two comparisons
      fresh.alphaTest ^= 0x80;
      fresh.centroid = 1;
      found = !known.count(sources(old)) && !known.count(sources(fresh)) && sources(old) != sources(fresh);
    }
    Require(found, "prewarm: a key the two changes make a new program of");
    f = std::fopen((dir + "/0123456789abcdef.key").c_str(), "wb");
    Require(f && std::fwrite(head, 8, 1, f) == 1 && std::fwrite(&old, sizeof(old), 1, f) == 1, "prewarm: a key file");
    std::fclose(f);
    f = std::fopen((dir + "/0123456789abcdef.bin").c_str(), "wb");
    Require(f && std::fwrite("RE4P", 4, 1, f) == 1, "prewarm: a binary");
    std::fclose(f);
    f = std::fopen((dir + ".keys").c_str(), "wb");
    const std::uint32_t listHead[3] = {0x4C344552u, static_cast<std::uint32_t>(sizeof(fresh)), 1};  // "RE4L"
    Require(f && std::fwrite(listHead, sizeof(listHead), 1, f) == 1 && std::fwrite(&fresh, sizeof(fresh), 1, f) == 1,
            "prewarm: a key list");
    std::fclose(f);
  }
  const std::string list = dir + ".keys";
  {
    // without WarmProgramCache: the cached ones only, nothing linked on the render thread
    re4gx::GxRenderer r;
    Require(r.Init(1, &error), error.c_str());
    r.SetProgramCache(dir);
    r.SetProgramList(list);
    r.SetRoom(0x101);
    int calls = 0;
    while (r.Prewarm(0.0) && calls < 10000)
      calls++;
    const re4gx::GxStats s = r.Stats();
    Check(s.programsAhead == made && s.programsLoaded == made && s.programs == made,
          "prewarm: the cached programs before the first draw, nothing linked on the render thread");
    Check(calls + 1 >= static_cast<int>(made), "prewarm: one program per call with no time to spend");
    r.Release();
  }
  {
    re4gx::GxWarmResult w;
    bool warmingSeen = true;
    std::thread([&] {
      EGLContext own = NewContext();
      if (own == EGL_NO_CONTEXT || !eglMakeCurrent(gDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, own))
        return;
      w = re4gx::WarmProgramCache(dir, list, 0, nullptr);
      warmingSeen = re4gx::ProgramCacheWarming();
      eglMakeCurrent(gDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
      eglDestroyContext(gDisplay, own);
    }).join();
    std::fprintf(stderr, "  warm: %u keys (%u from the list), %u linked, %u had a binary, %u failed, %u old removed\n",
                 w.keys, w.listed, w.linked, w.had, w.failed, w.stale);
    Check(w.keys == made + 2 && w.listed == 1 && w.linked == 2 && w.had == made && w.failed == 0 && w.stale == 1,
          "warm: the old key and the list's key linked on a thread of its own, the rest had binaries");
    Check(!warmingSeen, "warm: not warming once it returned");
    // "Prepare shaders at start" (1.1.0): the progress went through every entry looked at (core_mode.cpp marks it
    // through, state 2, when its thread ends)
    Check(re4gx::ShaderPrep().state.load() == 1 && re4gx::ShaderPrep().total.load() >= w.keys &&
              re4gx::ShaderPrep().done.load() == re4gx::ShaderPrep().total.load(),
          "warm: the preparation's progress counted every entry");
  }
  Check(access((dir + "/0123456789abcdef.key").c_str(), F_OK) != 0 &&
            access((dir + "/0123456789abcdef.bin").c_str(), F_OK) != 0,
        "warm: the old name's files removed");
  Check(CacheFiles(dir, ".bin").size() == made + 2 && CacheFiles(dir, ".key").size() == made + 2,
        "warm: the programs linked anew kept under their names");
  {
    re4gx::GxRenderer r;
    Require(r.Init(1, &error), error.c_str());
    r.SetProgramCache(dir);
    r.SetProgramList(list);
    r.SetRoom(0x101);
    while (r.Prewarm(1000.0)) {
    }
    const re4gx::GxStats s = r.Stats();
    Check(s.programsAhead == made && s.programsLoaded == made && s.programs == made,
          "prewarm: after the warm the room's programs from the cache (the list's one is no room's)");
    TestShaderVariety(r);
    Check(r.Stats().programs == made, "prewarm: the same draws make no program");
    // another room: its list is empty, nothing ahead
    r.SetRoom(0x102);
    const unsigned ahead = r.Stats().programsAhead;
    while (r.Prewarm(1000.0)) {
    }
    Check(r.Stats().programsAhead == ahead, "prewarm: a room without a list takes no program ahead");
    r.Release();
  }
  {
    // at most RE4_GX_MAX_PROGRAMS programs kept: those that went longest unused are deleted, a draw
    // takes its program again from the cache and draws the same
    setenv("RE4_GX_MAX_PROGRAMS", "8", 1);
    re4gx::GxRenderer r;
    unsetenv("RE4_GX_MAX_PROGRAMS");
    Require(r.Init(1, &error), error.c_str());
    r.SetProgramCache(dir);
    r.SetRoom(0x103);
    TestShaderVariety(r);
    const re4gx::GxStats s = r.Stats();
    std::fprintf(stderr, "  limit 8: %u programs made, %u kept, %u deleted\n", s.programs, s.programsLive,
                 s.programsDeleted);
    Check(s.programsLive <= 8 && s.programsDeleted > 0 && s.programs == s.programsLoaded,
          "limit: at most 8 programs kept, the others deleted and taken from the cache again");
    r.Release();
  }
  {
    // MSAA: the shaders sample at a covered spot (centroid), the single-sampled keys stay as they are
    re4gx::GxRenderer r;
    re4gx::GxOptions o;
    o.samples = 4;
    r.SetOptions(o);
    Require(r.Init(1, &error), error.c_str());
    r.SetProgramCache(dir);
    r.SetProgramList(list);
    while (r.Prewarm(1000.0)) {
    }
    Check(r.Samples() == 1 || r.Stats().programsAhead == 0, "prewarm: no single-sampled program for MSAA");
    r.Release();
  }
  // the error report's list: every key of the cache once
  Check(access((dir + "/room-101.keys").c_str(), F_OK) == 0 && access((dir + "/room-103.keys").c_str(), F_OK) == 0,
        "prewarm: the rooms' lists written");
  std::remove((dir + "/room-101.keys").c_str());
  std::remove((dir + "/room-103.keys").c_str());
  Check(re4gx::WriteProgramKeyList(dir, dir + "-report.keys") == made + 2, "key list: the cache's keys");
  {
    FILE *f = std::fopen((dir + "-report.keys").c_str(), "rb");
    std::uint32_t head[3] = {};
    Check(f && std::fread(head, sizeof(head), 1, f) == 1 && head[0] == 0x4C344552u && head[1] == sizeof(fresh) &&
              head[2] == made + 2,
          "key list: RE4L, the key's size, the count");
    if (f)
      std::fclose(f);
  }
  std::remove(list.c_str());
  std::remove((dir + "-report.keys").c_str());
  for (const char *ending : {".bin", ".key"})
    for (const std::string &name : CacheFiles(dir, ending))
      std::remove((dir + "/" + name).c_str());
  rmdir(folder);
}

// T4 (0.99.18): HD replacements read in the background (GxCore::UploadHd, re4gx::TexLoader, GxCore::ApplyHd). A pack
// made here holds one replacement, 8x8 ETC2 red, for a 4x4 RGBA8 game texture that is blue. The first picture shows
// the game's own texture and asks for the read, a later one the replacement; a reset while a read waits drops it and
// the next picture asks again; the loader keeps at most its limit read and not taken, and Cancel empties it. GL looks
// at the pixels, Vulkan (lavapipe takes no ETC2: the decoded levels) at the counts.
// keyGiven: the entry takes *key as it is (a texture known by its Dolphin name only), `game` is not used
std::string MakeHdPack(const std::vector<std::uint8_t> &game, unsigned format, unsigned w, unsigned h,
                       std::uint8_t red, std::uint8_t green, std::uint8_t blue, re4gx::TexKey *key,
                       bool keyGiven = false) {
  if (!keyGiven)
    *key = re4gx::DolphinKey(format, w, h, false, game.data(), re4gx::GxTextureLevelBytes(format, w, h), nullptr, 0);
  std::vector<std::uint8_t> rgba(8 * 8 * 4);
  for (int i = 0; i < 64; i++) {
    rgba[i * 4] = red;
    rgba[i * 4 + 1] = green;
    rgba[i * 4 + 2] = blue;
    rgba[i * 4 + 3] = 255;
  }
  std::vector<std::uint8_t> data;
  etc2::EncodeLevel(etc2::kRgb, rgba.data(), 8, 8, 0, data);
  const std::string info = "name=gx_gl_check\n";
  c4tex::Header head{};
  std::memcpy(head.magic, c4tex::kMagic, 8);
  head.version = c4tex::kVersion;
  head.headerBytes = c4tex::kHeaderBytes;
  head.entryCount = 1;
  head.entryBytes = c4tex::kEntryBytes;
  head.infoOffset = c4tex::kHeaderBytes;
  head.infoBytes = static_cast<std::uint32_t>(info.size());
  head.dataOffset = (c4tex::kHeaderBytes + info.size() + 15) / 16 * 16;
  head.indexOffset = (head.dataOffset + data.size() + 15) / 16 * 16;
  head.fileBytes = head.indexOffset + c4tex::kEntryBytes;
  head.maxSide = 512;
  c4tex::Entry e{};
  e.texHash = key->tex;
  if (key->hasTlut) {
    e.tlutHash = key->tlut;
    e.flags |= c4tex::kFlagTlut;
  }
  e.origWidth = static_cast<std::uint16_t>(w);
  e.origHeight = static_cast<std::uint16_t>(h);
  e.gxFormat = static_cast<std::uint8_t>(format);
  e.encoding = c4tex::kEtc2Rgb;
  e.levels = 1;
  e.width = 8;
  e.height = 8;
  e.dataCrc = c4tex::Crc32(data.data(), data.size());
  e.dataOffset = head.dataOffset;
  e.dataBytes = static_cast<std::uint32_t>(data.size());
  head.indexCrc = c4tex::Crc32(&e, sizeof(e));
  head.headerCrc = c4tex::HeaderCrc(head);
  std::vector<std::uint8_t> file(head.fileBytes, 0);
  std::memcpy(file.data(), &head, sizeof(head));
  std::memcpy(file.data() + head.infoOffset, info.data(), info.size());
  std::memcpy(file.data() + head.dataOffset, data.data(), data.size());
  std::memcpy(file.data() + head.indexOffset, &e, sizeof(e));
  const std::string path = "/tmp/re4-gx-hd-check-" + std::to_string(getpid()) + ".c4tex";
  FILE *f = std::fopen(path.c_str(), "wb");
  Require(f && std::fwrite(file.data(), 1, file.size(), f) == file.size(), "HD background: the test pack written");
  std::fclose(f);
  return path;
}

// The menus' words keep the game's picture (re4gx::KeepsGameTexture, tex_pack_words.h, 16.11.2026): a pack with START
// (US, as the HD Project names it) or another menu word does not replace it; the same texels at another size or in
// another format, another 66x14 4-bit texture and the menus' signs, bars and icons still get replaced. Every word of
// the list is kept, whatever its palette; the list is sorted (the lookup needs it) and has no word twice.
void TestHdKeptWords() {
  struct Case {
    unsigned format, w, h;
    std::uint64_t tex;
    bool kept;
    const char *what;
    bool word = true;  // a menu word all the same (IsMenuWord: "Sharper menu text" sharpens it)
  };
  const Case cases[] = {
      {8, 66, 14, 0xe45b61626fb865f4ull, true, "START (tex1_66x14_e45b61626fb865f4_a2f12b9001ef7ea9_8) is kept"},
      {8, 67, 14, 0xe45b61626fb865f4ull, false, "the same hash at another size is replaced", false},
      {8, 66, 14, 0x0123456789abcdefull, false, "another 66x14 4-bit texture is replaced", false},
      {9, 66, 14, 0xe45b61626fb865f4ull, false, "the same hash in another format is replaced", false},
      {8, 61, 20, 0x03fd2573f41831b9ull, true, "the Spanish FACIL (61x20) is kept"},
      {2, 92, 25, 0xd45601f463f2cb85ull, true, "RUMBLE of the options menu is kept"},
      {2, 21, 20, 0xfa3a3d795c91ba85ull, false, "the options menu's plus sign is replaced", false},
      // the English words with a button symbol (kButtonWords, 29.11.2026): a pack's buttons replace them, still menu
      // words; the other languages' ones stay kept
      {8, 187, 30, 0x9d55c627235f5640ull, false, "Move selection with its X button (attache case): the pack's buttons"},
      {14, 450, 24, 0x4b51cfe7e550ddffull, false, "the map's help line with its buttons: the pack's buttons"},
      {14, 472, 32, 0x075fc624a0771462ull, true, "the German map help line keeps the game's picture"},
      {8, 399, 24, 0xc99dc329ca3c457aull, false, "the attache case's bar is replaced", false},
      {8, 152, 20, 0x2252bc20c2d67696ull, true, "Enemise Killed (chapter end) is kept"},
      {8, 64, 64, 0x8a87a69f00898f87ull, true, "EMPTY on the HUD is kept"},
  };
  bool sorted = true;
  for (std::size_t i = 1; i < std::size(re4gx::kMenuWords); i++) {
    const re4gx::KeptTexture &a = re4gx::kMenuWords[i - 1], &b = re4gx::kMenuWords[i];
    sorted &= std::tie(a.tex, a.width, a.height, a.format) < std::tie(b.tex, b.width, b.height, b.format);
  }
  Check(sorted, "HD kept words: the list is sorted, no word twice");
  bool buttons = true;
  for (std::size_t i = 0; i < std::size(re4gx::kButtonWords); i++) {
    const re4gx::KeptTexture &b = re4gx::kButtonWords[i];
    buttons &= i == 0 || std::tie(re4gx::kButtonWords[i - 1].tex, re4gx::kButtonWords[i - 1].width) <
                             std::tie(b.tex, b.width);
    re4gx::TexKey k;
    k.tex = b.tex;
    k.width = b.width;
    k.height = b.height;
    k.format = b.format;
    buttons &= re4gx::IsMenuWord(k) && !re4gx::KeepsGameTexture(k);
  }
  Check(buttons, "HD kept words: the button words are sorted menu words a pack may replace");
  for (const Case &c : cases) {
    re4gx::TexKey key;
    key.format = c.format;
    key.width = c.w;
    key.height = c.h;
    key.tex = c.tex;
    key.tlut = 0xa2f12b9001ef7ea9ull;
    key.hasTlut = c.format == 8 || c.format == 9 || c.format == 10;
    const std::string path = MakeHdPack({}, c.format, c.w, c.h, 255, 0, 0, &key, true);
    re4gx::TexPack pack;
    std::string error;
    Require(pack.Open(path, &error), ("HD kept words: the test pack opens: " + error).c_str());
    Check((pack.Find(key) == nullptr) == c.kept, (std::string("HD kept words: ") + c.what).c_str());
    key.tlut ^= 1;
    key.hasTlut = !key.hasTlut;
    Check(re4gx::KeepsGameTexture(key) == c.kept, (std::string("HD kept words, any palette: ") + c.what).c_str());
    Check(re4gx::IsMenuWord(key) == c.word, (std::string("HD kept words, a menu word: ") + c.what).c_str());
    pack.Close();
    std::remove(path.c_str());
  }
}

// "Sharper menu text" (1.0.0, word_sharpen.h), the pieces without a GPU: the enlargement by the scale and the word's
// size, the size test, and the contour snap on a white bar: inside opaque, outside clear, its edges at most two pixels
// wide (the smooth enlargement alone spreads them over four), the smaller levels down to the game's size.
void TestWordSharpenParts() {
  Check(re4gx::WordSharpenFactor(66, 14, 2) == 0 && re4gx::WordSharpenFactor(66, 14, 3) == 2 &&
            re4gx::WordSharpenFactor(66, 14, 5) == 2 && re4gx::WordSharpenFactor(66, 14, 6) == 4 &&
            re4gx::WordSharpenFactor(640, 336, 8) == 2 && re4gx::WordSharpenFactor(600, 101, 6) == 2,
        "sharper words: none below 1.5x, 2x, 4x for small words from 3x, large pages 2x");
  Check(re4gx::MaybeMenuWord(8, 66, 14) && !re4gx::MaybeMenuWord(8, 67, 14) && !re4gx::MaybeMenuWord(9, 66, 14),
        "sharper words: the size test knows START's size and format only");
  std::vector<std::uint8_t> src(16 * 8 * 4, 0);
  for (unsigned y = 2; y < 6; y++)
    for (unsigned x = 4; x < 12; x++)
      for (int c = 0; c < 4; c++) src[(y * 16 + x) * 4 + c] = 255;
  std::vector<std::uint8_t> levels;
  unsigned count = 0;
  re4gx::SharpenWord(src.data(), 16, 8, 2, levels, &count);
  Check(count == 2 && levels.size() == (32 * 16 + 16 * 8) * 4u, "sharper words: 2x gives two levels");
  auto alpha = [&](unsigned x, unsigned y) { return levels[(y * 32 + x) * 4 + 3]; };
  unsigned soft = 0;
  for (unsigned y = 0; y < 16; y++) soft += alpha(16, y) > 8 && alpha(16, y) < 247;
  Check(alpha(16, 8) == 255 && alpha(0, 0) == 0 && alpha(16, 1) == 0 && soft <= 4,
        "sharper words: inside opaque, outside clear, two sharp edges");
  const std::uint8_t *mid = &levels[(8 * 32 + 16) * 4];
  Check(mid[0] == 255 && mid[1] == 255 && mid[2] == 255,
        "sharper words: the bar stays white");
  re4gx::SharpenWord(src.data(), 16, 8, 4, levels, &count);
  Check(count == 3 && levels.size() == (64 * 32 + 32 * 16 + 16 * 8) * 4u, "sharper words: 4x gives three levels");
  const std::size_t last = (64 * 32 + 32 * 16) * 4;
  int worst = 0;
  for (std::size_t i = 0; i < 16 * 8; i++)
    worst = std::max(worst, std::abs(static_cast<int>(levels[last + i * 4 + 3]) - static_cast<int>(src[i * 4 + 3])));
  Check(worst <= 64, "sharper words: the smallest level is the game's picture again");
}

// "Sharper menu text" in the renderer (GxCore::AskWord / ApplyWords): a 4x4 RGBA8 texture, blue, registered as a word
// (AddTestMenuWord), drawn at 2x. The first picture shows the game's own texture and asks for the sharper one, a later
// one shows it (8x8 and 4x4 levels: 320 bytes); a reset while one waits drops it and the next picture asks again.
// At 1x, off, or in the PSone demake no word is asked for. GL looks at the pixels, Vulkan at the counts.
void TestWordSharpen(re4gx::GxApi api, const char *name) {
  std::vector<std::uint8_t> game(64);
  for (int i = 0; i < 16; i++) {
    game[i * 2] = 255, game[i * 2 + 1] = 0;          // A, R
    game[32 + i * 2] = 255, game[32 + i * 2 + 1] = 0;  // G, B: green (not the HD test's blue)
  }
  const re4gx::TexKey key =
      re4gx::DolphinKey(6, 4, 4, false, game.data(), re4gx::GxTextureLevelBytes(6, 4, 4), nullptr, 0);
  re4gx::AddTestMenuWord(key.tex, 4, 4, 6);
  const std::string what = std::string("sharper words (") + name + "): ";
  const bool gl = api == re4gx::GxApi::kGl;
  std::string error;
  for (int scale : {1, 2}) {
    re4gx::GxRenderer r(api);
    Require(r.Init(scale, &error), error.c_str());
    r.SetWordSharpen(true);
    auto run = [&](bool reset, bool withData) {
      Builder b;
      Baseline(b);
      if (!reset)
        b.flags = 0;
      DisplayCopy(b, true, kBlack);
      b.Bp(0x00, 1u | 1u << 4);
      b.Xf(0x103F, {1});
      b.Xf(0x1040, {5u << 7});
      b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
      b.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);  // colour = texture
      b.Bp(0x80, 0);
      b.Bp(0x84, 0);
      b.Bp(0x88, 3 | 3 << 10 | 6u << 20);
      b.Bp(0x30, 3);
      b.Bp(0x31, 3);
      b.Texture(0, 0x5678, 0, 0x100000, 4, 4, 6, withData ? game : std::vector<std::uint8_t>{});
      std::vector<std::uint8_t> v;
      VT(v, 100, 100, 0, kWhite, 0, 0);
      VT(v, 164, 100, 0, kWhite, 1, 0);
      VT(v, 164, 164, 0, kWhite, 1, 1);
      VT(v, 100, 164, 0, kWhite, 0, 1);
      b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
      r.Run(b.Chunk());
    };
    auto settle = [] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); };
    run(true, true);
    if (scale == 1) {
      Check(r.Stats().wordsQueued == 0, (what + "at 1x no word is asked for").c_str());
      r.Release();
      continue;
    }
    Check(r.Stats().wordsQueued == 1 && r.Stats().wordsWaitingNow == 1 && r.Stats().wordsSharpened == 0,
          (what + "the first picture asks for the word and does not wait for it").c_str());
    if (gl)
      Check(Near(EfbPixel(r, 260, 260), 0, 255, 0), (what + "meanwhile the game's own picture (green)").c_str());
    settle();
    run(false, false);
    Check(r.Stats().wordsSharpened == 1 && r.Stats().wordsWaitingNow == 0 && r.Stats().wordBytesNow == 320,
          (what + "a later picture shows the sharper word (8x8 and 4x4 levels)").c_str());
    if (gl)
      Check(Near(EfbPixel(r, 260, 260), 0, 255, 0, 8), (what + "still green").c_str());
    Check(r.Stats().missingTextures == 0, (what + "nothing missing").c_str());
    run(true, true);
    run(true, true);
    Check(r.Stats().wordsQueued == 3 && r.Stats().wordsWaitingNow == 1 && r.Stats().wordBytesNow == 0,
          (what + "a reset drops the waiting word and its bytes").c_str());
    settle();
    run(false, false);
    Check(r.Stats().wordsSharpened == 2 && r.Stats().wordsWaitingNow == 0, (what + "then the word again").c_str());
    r.SetWordSharpen(false);
    run(true, true);
    settle();
    run(false, false);
    Check(r.Stats().wordsQueued == 3 && r.Stats().wordsSharpened == 2 && r.Stats().wordBytesNow == 0,
          (what + "off: the game's own picture, nothing asked for").c_str());
    r.SetPsx(true);
    r.SetWordSharpen(true);
    run(true, true);
    Check(r.Stats().wordsQueued == 3, (what + "the PSone demake keeps the game's own words").c_str());
    r.Release();
  }
}

void TestHdBackground(re4gx::GxApi api, const char *name) {
  // the game's texture: 4x4 RGBA8 (format 6), blue (one tile: AR AR ... then GB GB ...)
  std::vector<std::uint8_t> game(64);
  for (int i = 0; i < 16; i++) {
    game[i * 2] = 255, game[i * 2 + 1] = 0;          // A, R
    game[32 + i * 2] = 0, game[32 + i * 2 + 1] = 255;  // G, B
  }
  re4gx::TexKey key;
  const std::string path = MakeHdPack(game, 6, 4, 4, 255, 0, 0, &key);
  auto pack = std::make_shared<re4gx::TexPack>();
  std::string error;
  Require(pack->Open(path, &error), ("HD background: the test pack opens: " + error).c_str());
  const c4tex::Entry *entry = pack->Find(key);
  Require(entry != nullptr, "HD background: the test pack has the game texture's replacement");
  const std::string what = std::string("HD background (") + name + "): ";
  const bool gl = api == re4gx::GxApi::kGl;
  {
    re4gx::GxRenderer r(api);
    Require(r.Init(1, &error), error.c_str());
    r.SetTexturePack(pack, 0, 64u << 20);
    auto run = [&](bool reset, bool withData) {
      Builder b;
      Baseline(b);
      if (!reset)
        b.flags = 0;
      DisplayCopy(b, true, kBlack);
      b.Bp(0x00, 1u | 1u << 4);
      b.Xf(0x103F, {1});
      b.Xf(0x1040, {5u << 7});
      b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
      b.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);  // colour = texture
      b.Bp(0x80, 0);
      b.Bp(0x84, 0);
      b.Bp(0x88, 3 | 3 << 10 | 6u << 20);
      b.Bp(0x30, 3);
      b.Bp(0x31, 3);
      b.Texture(0, 0x5678, 0, 0x100000, 4, 4, 6, withData ? game : std::vector<std::uint8_t>{});
      std::vector<std::uint8_t> v;
      VT(v, 100, 100, 0, kWhite, 0, 0);
      VT(v, 164, 100, 0, kWhite, 1, 0);
      VT(v, 164, 164, 0, kWhite, 1, 1);
      VT(v, 100, 164, 0, kWhite, 0, 1);
      b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
      r.Run(b.Chunk());
    };
    auto settle = [] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); };
    run(true, true);
    Check(r.Stats().hdQueued == 1 && r.Stats().hdWaitingNow == 1 && r.Stats().hdTextures == 0,
          (what + "the first picture asks for the read and does not wait for it").c_str());
    if (gl)
      Check(Near(EfbPixel(r, 130, 130), 0, 0, 255), (what + "meanwhile the game's own texture (blue)").c_str());
    settle();
    run(false, false);
    Check(r.Stats().hdSwapped == 1 && r.Stats().hdTextures == 1 && r.Stats().hdWaitingNow == 0,
          (what + "a later picture puts the replacement in place").c_str());
    if (gl)
      Check(Near(EfbPixel(r, 130, 130), 255, 0, 0, 8), (what + "then the replacement shows (red)").c_str());
    Check(r.Stats().missingTextures == 0 && r.Stats().hdReadErrors == 0, (what + "nothing missing, read").c_str());
    // a reset while a read waits: dropped, the next picture asks again, the one after shows it
    run(true, true);
    run(true, true);
    Check(r.Stats().hdQueued == 3 && r.Stats().hdWaitingNow == 1, (what + "a reset drops the waiting read").c_str());
    settle();
    run(false, false);
    Check(r.Stats().hdSwapped == 2 && r.Stats().hdWaitingNow == 0, (what + "after the reset the replacement again").c_str());
    if (gl)
      Check(Near(EfbPixel(r, 130, 130), 255, 0, 0, 8), (what + "red again after the reset").c_str());
    r.Release();
  }
  if (gl) {
    // the loader alone: at most its limit read and not taken (here 1 byte: one read, then it waits), Cancel empties it
    re4gx::TexLoader loader(pack, 1);
    for (int i = 0; i < 3; i++) {
      re4gx::TexLoader::Job job;
      job.key = static_cast<std::uint64_t>(i);
      job.ticket = static_cast<std::uint64_t>(i + 1);
      job.entry = *entry;
      loader.Add(job);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Check(loader.ReadyBytes() == entry->dataBytes && loader.Waiting() == 3,
          "HD background: the loader reads one and waits while it is not taken");
    re4gx::TexLoader::Done d;
    Check(loader.Take(d) && d.ok && d.data.size() == entry->dataBytes && d.job.ticket == 1,
          "HD background: the first read taken, its bytes");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Check(loader.ReadyBytes() == entry->dataBytes && loader.Waiting() == 2, "HD background: then the next one");
    loader.Cancel();
    Check(loader.Waiting() == 0 && loader.ReadyBytes() == 0 && !loader.Take(d), "HD background: Cancel empties it");
  }
  std::remove(path.c_str());
}

// A menu word with buttons that a pack replaces (kButtonWords, 29.11.2026) with "Sharper menu text" on, both read in
// the background as on the device: the pack's picture stays. A 4x4 RGBA8 game texture, cyan, registered as such a word
// (AddTestMenuWord with button), has a red 8x8 replacement in the pack; drawn at 2x. In 1.2.0 the first picture asked
// for the sharper word as well, and the sharper game word took the pack's place when it came after it (a player's own
// buttons in the map and the case did not show on the device). Without the pack the word is sharpened as before. GL
// looks at the pixels, Vulkan at the counts.
void TestHdButtonWord(re4gx::GxApi api, const char *name) {
  std::vector<std::uint8_t> game(64);
  for (int i = 0; i < 16; i++) {
    game[i * 2] = 255, game[i * 2 + 1] = 0;              // A, R
    game[32 + i * 2] = 255, game[32 + i * 2 + 1] = 255;  // G, B: cyan (not the other tests' colours)
  }
  re4gx::TexKey key;
  const std::string path = MakeHdPack(game, 6, 4, 4, 255, 0, 0, &key);
  re4gx::AddTestMenuWord(key.tex, 4, 4, 6, true);
  auto pack = std::make_shared<re4gx::TexPack>();
  std::string error;
  Require(pack->Open(path, &error), ("HD button word: the test pack opens: " + error).c_str());
  Require(pack->Find(key) != nullptr, "HD button word: the pack has the word's replacement (a word with buttons)");
  const std::string what = std::string("HD button word (") + name + "): ";
  const bool gl = api == re4gx::GxApi::kGl;
  {
    re4gx::GxRenderer r(api);
    Require(r.Init(2, &error), error.c_str());
    r.SetTexturePack(pack, 0, 64u << 20);
    r.SetWordSharpen(true);
    auto run = [&](bool reset, bool withData) {
      Builder b;
      Baseline(b);
      if (!reset)
        b.flags = 0;
      DisplayCopy(b, true, kBlack);
      b.Bp(0x00, 1u | 1u << 4);
      b.Xf(0x103F, {1});
      b.Xf(0x1040, {5u << 7});
      b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
      b.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);  // colour = texture
      b.Bp(0x80, 0);
      b.Bp(0x84, 0);
      b.Bp(0x88, 3 | 3 << 10 | 6u << 20);
      b.Bp(0x30, 3);
      b.Bp(0x31, 3);
      b.Texture(0, 0x5678, 0, 0x100000, 4, 4, 6, withData ? game : std::vector<std::uint8_t>{});
      std::vector<std::uint8_t> v;
      VT(v, 100, 100, 0, kWhite, 0, 0);
      VT(v, 164, 100, 0, kWhite, 1, 0);
      VT(v, 164, 164, 0, kWhite, 1, 1);
      VT(v, 100, 164, 0, kWhite, 0, 1);
      b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
      r.Run(b.Chunk());
    };
    auto settle = [] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); };
    run(true, true);
    Check(r.Stats().hdQueued == 1 && r.Stats().hdWaitingNow == 1 && r.Stats().wordsQueued == 0,
          (what + "the first picture asks the pack for it, not for a sharper word").c_str());
    settle();
    run(false, false);
    settle();
    run(false, false);
    Check(r.Stats().hdSwapped == 1 && r.Stats().wordsSharpened == 0 && r.Stats().wordBytesNow == 0,
          (what + "the pack's replacement in place, no sharper game word over it").c_str());
    if (gl)
      Check(Near(EfbPixel(r, 260, 260), 255, 0, 0, 8), (what + "the pack's picture shows (red)").c_str());
    // without the pack: the same word sharpened, as any menu word
    r.SetTexturePack(nullptr, 0, 0);
    const auto queued = r.Stats().wordsQueued, sharpened = r.Stats().wordsSharpened;
    run(true, true);
    settle();
    run(false, false);
    Check(r.Stats().wordsQueued == queued + 1 && r.Stats().wordsSharpened == sharpened + 1,
          (what + "without a pack it is sharpened as any menu word").c_str());
    if (gl)
      Check(Near(EfbPixel(r, 260, 260), 0, 255, 255, 8), (what + "then the game's own picture, sharper (cyan)").c_str());
    r.Release();
  }
  std::remove(path.c_str());
}

// The Mods page's "Costumes" and "Weapons" (1.0.0, GxRenderer::SetTexturePackKeep, tex_pack_groups.h): the list's own
// entries say their groups; a 4x4 RGBA8 game texture, magenta, registered as a costume (AddTestGroupTexture), has a red
// replacement in the pack. With nothing kept the replacement shows; "Costumes · Original" drops the textures (the game
// core sends them again) and the game's own picture stays, nothing asked of the pack; "Weapons · Original" alone does
// not touch it. GL looks at the pixels, Vulkan at the counts.
void TestHdGroups(re4gx::GxApi api, const char *name) {
  const std::string what = std::string("HD groups (") + name + "): ";
  const bool gl = api == re4gx::GxApi::kGl;
  if (gl) {
    re4gx::TexKey k;
    k.tex = re4gx::kGroupTextures[0].tex;
    k.width = re4gx::kGroupTextures[0].width;
    k.height = re4gx::kGroupTextures[0].height;
    k.format = re4gx::kGroupTextures[0].format;
    Check(re4gx::TextureGroups(k) == re4gx::kGroupTextures[0].groups, "HD groups: an entry of the list has its group");
    k.format ^= 1;
    Check(re4gx::TextureGroups(k) == 0, "HD groups: the same texels in another format belong to none");
    bool sorted = true;
    for (std::size_t i = 1; i < std::size(re4gx::kGroupTextures); i++) {
      const re4gx::GroupTexture &a = re4gx::kGroupTextures[i - 1], &b = re4gx::kGroupTextures[i];
      sorted &= std::tie(a.tex, a.width, a.height, a.format) < std::tie(b.tex, b.width, b.height, b.format);
    }
    Check(sorted, "HD groups: the list is sorted, no texture twice");
  }
  std::vector<std::uint8_t> game(64);
  for (int i = 0; i < 16; i++) {
    game[i * 2] = 255, game[i * 2 + 1] = 255;       // A, R
    game[32 + i * 2] = 0, game[32 + i * 2 + 1] = 255;  // G, B: magenta
  }
  re4gx::TexKey key;
  const std::string path = MakeHdPack(game, 6, 4, 4, 255, 0, 0, &key);
  re4gx::AddTestGroupTexture(key.tex, 4, 4, 6, re4gx::kGroupCostumes);
  auto pack = std::make_shared<re4gx::TexPack>();
  std::string error;
  Require(pack->Open(path, &error), ("HD groups: the test pack opens: " + error).c_str());
  {
    re4gx::GxRenderer r(api);
    Require(r.Init(1, &error), error.c_str());
    r.SetTexturePack(pack, 0, 64u << 20);
    r.TakeTexturesDropped();
    auto run = [&](bool reset, bool withData) {
      Builder b;
      Baseline(b);
      if (!reset)
        b.flags = 0;
      DisplayCopy(b, true, kBlack);
      b.Bp(0x00, 1u | 1u << 4);
      b.Xf(0x103F, {1});
      b.Xf(0x1040, {5u << 7});
      b.Bp(0x28, 0 | 0 << 3 | 1 << 6 | 0 << 7 | 0x3F7u << 12);
      b.Bp(0xC0, 8u | 15u << 4 | 15u << 8 | 15u << 12 | 1u << 19);  // colour = texture
      b.Bp(0x80, 0);
      b.Bp(0x84, 0);
      b.Bp(0x88, 3 | 3 << 10 | 6u << 20);
      b.Bp(0x30, 3);
      b.Bp(0x31, 3);
      b.Texture(0, 0x6789, 0, 0x100000, 4, 4, 6, withData ? game : std::vector<std::uint8_t>{});
      std::vector<std::uint8_t> v;
      VT(v, 100, 100, 0, kWhite, 0, 0);
      VT(v, 164, 100, 0, kWhite, 1, 0);
      VT(v, 164, 164, 0, kWhite, 1, 1);
      VT(v, 100, 164, 0, kWhite, 0, 1);
      b.Draw(RE4_GX_V_COLOR0 | RE4_GX_V_TEX0, 24, v, 4, 0x80);
      r.Run(b.Chunk());
    };
    auto settle = [] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); };
    auto show = [&] {
      run(true, true);
      settle();
      run(false, false);
    };
    show();
    Check(r.Stats().hdSwapped == 1, (what + "nothing kept: the pack's replacement").c_str());
    if (gl)
      Check(Near(EfbPixel(r, 130, 130), 255, 0, 0, 8), (what + "red from the pack").c_str());
    r.SetTexturePackKeep(re4gx::kGroupCostumes);
    Check(r.TakeTexturesDropped(), (what + "Costumes Original drops the textures: the game core sends them again").c_str());
    show();
    Check(r.Stats().hdQueued == 1 && r.Stats().hdSwapped == 1,
          (what + "Costumes Original: nothing asked of the pack").c_str());
    if (gl)
      Check(Near(EfbPixel(r, 130, 130), 255, 0, 255, 8), (what + "the game's own picture (magenta)").c_str());
    r.SetTexturePackKeep(re4gx::kGroupWeapons);
    Check(r.TakeTexturesDropped(), (what + "Weapons Original drops the textures too").c_str());
    show();
    Check(r.Stats().hdQueued == 2 && r.Stats().hdSwapped == 2,
          (what + "Weapons Original alone: the costume replaced again").c_str());
    if (gl)
      Check(Near(EfbPixel(r, 130, 130), 255, 0, 0, 8), (what + "red again").c_str());
    r.SetTexturePackKeep(re4gx::kGroupWeapons);
    Check(!r.TakeTexturesDropped(), (what + "the same setting again drops nothing").c_str());
    r.Release();
  }
  std::remove(path.c_str());
}

int main() {
  // (1.2.2) the render thread's split timed in every chunk (GxCore times it in one chunk of kSplitEvery otherwise): the
  // checks compare one chunk's split with its Run
  setenv("RE4_GX_SPLIT", "1", 1);
  // the rules alone, without a GPU (RE4_CHECK_RULES=1: Dynamic and the benchmark's steps, quick to run)
  if (const char *rules = std::getenv("RE4_CHECK_RULES")) {
    if (*rules == '1') {
      TestAutoLevel();
      TestAutoLevelGpu();
      TestBenchSteps();
      TestPotatoBits();
      TestHdKeptWords();
      TestWordSharpenParts();
      TestPictureCadence();  // (1.0.0: the pictures' pacing, no GPU either)
      TestVsyncPeriod();
      TestPictureHold();
      TestSixtyScreen();  // (1.2.2)
      TestPresentStamp();  // (1.2.8: the window's present time after timed pictures)
      TestSmoothPacer();  // (1.0.0: the pauses' steps of 60 FPS, no GPU either)
      std::fprintf(stderr, "gx_gl_check (rules): %d failed\n", gFailures);
      return gFailures ? 1 : 0;
    }
  }
  Context();
  glGenFramebuffers(1, &gReadFbo);
  TestDecoder();
  // the GPU check of the movie colours as the app runs it at the start (gx_selfcheck.cpp)
  {
    int wrong = -1;
    const std::string line = re4gx::MovieColourCheck(&wrong);
    std::fprintf(stderr, "%s\n", line.c_str());
    Check(wrong == 0, "GPU check: the movie colours as the GameCube computes them");
  }
  TestTevMath();
  TestCanonicalKey();
  TestPrewarm();
  TestRescale();
  TestBlurCopy();
  {
    // bloom with GL at 2x (the loop below runs it at 1x): a bloom texel stays 4 x 4 game pixels
    re4gx::GxRenderer gr;
    std::string error;
    Require(gr.Init(2, &error), error.c_str());
    TestBloom(gr, "GL 2x");
    TestShadows(gr, "GL 2x");
    gr.Release();
  }
  TestMipFunctions();
  TestWideLines();
  TestShadowWorldGrid();
  TestShadowAlphaLeast();  // (1.2.2)
  TestMadeMips(re4gx::GxApi::kGl, "GL");
  TestMaxAnisotropy(re4gx::GxApi::kGl, "GL");
  TestSoftAlpha(re4gx::GxApi::kGl, "GL");
#ifdef RE4_GX_VULKAN
  if (VulkanStarts()) {
    TestMadeMips(re4gx::GxApi::kVulkan, "Vulkan");
    TestMaxAnisotropy(re4gx::GxApi::kVulkan, "Vulkan");
    TestSoftAlpha(re4gx::GxApi::kVulkan, "Vulkan");
  }
#endif
  TestAutoLevel();
  TestAutoLevelGpu();
  TestBenchSteps();
  TestPotatoBits();
  TestHandOverCopies();
  TestHdKeptWords();
  TestWordSharpenParts();
  TestHdBackground(re4gx::GxApi::kGl, "GL");
  TestHdGroups(re4gx::GxApi::kGl, "GL");
  TestWordSharpen(re4gx::GxApi::kGl, "GL");
  TestHdButtonWord(re4gx::GxApi::kGl, "GL");
#ifdef RE4_GX_VULKAN
  if (VulkanStarts()) {
    TestHdBackground(re4gx::GxApi::kVulkan, "Vulkan");
    TestHdGroups(re4gx::GxApi::kVulkan, "Vulkan");
    TestWordSharpen(re4gx::GxApi::kVulkan, "Vulkan");
    TestHdButtonWord(re4gx::GxApi::kVulkan, "Vulkan");
    TestVkRescale();
    TestVkHandOverCopies();
    TestVkOverlay();
    TestVkGpuTimePictures();
    TestVkAhead();
    TestVkTevMath();
    {
      // bloom with Vulkan at 2x: the same as GL (TestBloom)
      re4gx::GxRenderer vr(re4gx::GxApi::kVulkan);
      std::string error;
      Require(vr.Init(2, &error), error.c_str());
      TestBloom(vr, "Vulkan 2x");
      TestShadows(vr, "Vulkan 2x");
      vr.Release();
    }
  }
#endif
  TestMerge();
  TestVertexRing();
  // twice: as the app runs it, and with the copy targets, the blur and the focus painted magenta
  // where the GPU may forget them (GPU step b): every picture must stay the same
  for (int poison = 0; poison < 2; poison++) {
    if (poison)
      std::fprintf(stderr, "again with forgotten contents painted magenta:\n");
    re4gx::GxRenderer renderer;
    re4gx::GxOptions o;
    o.invalidate = poison != 0;
    o.poison = poison != 0;
    renderer.SetOptions(o);
    std::string error;
    Require(renderer.Init(1, &error), error.c_str());
    TestBasics(renderer);
    TestPixelCentre(renderer);
    TestWiden(renderer);
    TestTexture(renderer);
    TestTev(renderer);
    TestLighting(renderer);
    TestCopyAndPalette(renderer);
    TestLetterboxCopy(renderer, false, true);
    TestLetterboxCopy(renderer, false, false);
    TestShownRowsCopy(renderer, false, true);
    TestShownRowsCopy(renderer, false, false);
    TestDepthMap(renderer, false);
    TestFxaa(renderer);
    TestSharpen(renderer);
    TestCrtColour(renderer);
    TestBloom(renderer, poison ? "GL, forgotten contents magenta" : "GL");
    TestShadows(renderer, poison ? "GL, forgotten contents magenta" : "GL");
    TestPictureCadence();
    TestVsyncPeriod();
    TestPictureHold();
    TestSixtyScreen();
    if (!poison) {
      TestPresentPacer();
      TestPresentPacerThirty();
      TestSteadyThirtyGuard();
      TestPresentStamp();
      TestAutoSkip();
    }
    TestFrameSkip(renderer);
    TestFog(renderer);
    TestGrimMist(renderer);
    TestShaderVariety(renderer);
    TestCopyFilter(renderer);
    TestAutofocus(renderer);
    TestPassBreak(renderer, "single-sampled");
    if (!poison)
      TestUniformStream(renderer, "single-sampled");
    Check(glGetError() == GL_NO_ERROR, "no GL error");
    renderer.Release();
    {
      // the depth of field as before GPU step e: the blur at the full resolution
      re4gx::GxRenderer full;
      o.halfDof = false;
      full.SetOptions(o);
      Require(full.Init(1, &error), error.c_str());
      TestAutofocus(full);
      Check(glGetError() == GL_NO_ERROR, "full-resolution depth of field: no GL error");
      full.Release();
    }
    TestOptions(poison != 0, true);
  }
  TestInterpolation();
  TestInterpolationTurn();
  TestInterpolationCameraTurn();
  TestInterpolationParticles();
  TestInterpolationLooks();
  TestInterpolationEffects();
  TestInterpolationForget();
  TestInterpolationOwners();
  TestInterpolationWrap();
  TestInterpolationRoomPart();
  TestInterpolationSparkle();
  TestInterpolationOneFrame();
  TestInterpolationTrail();
  TestInterpolationExtras();
  TestSmoothPacer();
  TestChunkRate();
  TestInterpolatedLights();
  TestInterpolationFlash();
  // MSAA in its own buffers (the devices without the extensions, RE4_GX_MSAA_TILES=0)
  TestOptions(false, false);
  // the depth of field's blur at the full resolution as before GPU step e (GxOptions::halfDof)
  TestOptions(false, false, false);
  // MSAA on the tiles on a GPU that loses colour and depth at every pass's end (the Adreno 650
  // lost the depth): the EFB drawn back (GPU step d2) keeps every picture; both resolutions of
  // the depth of field (its full one draws back into the EFB on the tiles)
  TestOptions(false, true, true, 1);
  TestOptions(true, true, false, 1);
  // ... and one that never stores the resolved depth either (the Adreno 650, it seems): the
  // self-test at Init takes own buffers, every picture right
  TestOptions(false, true, true, 2);
  std::fprintf(stderr, "gx_gl_check: %d failed\n", gFailures);
  return gFailures ? 1 : 0;
}
