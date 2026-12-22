// The minimap's view (wish of the project owner, 04.11.2026): the current room's outline (the core's
// re4_core_room_outline, world units) around the player, turned so that the way he faces points up, as segments
// in the map's own square (-1..1, the circle of radius 1 is the map). Shared by the app (core_mode.cpp draws it)
// and the PC check (tools/minimap_check.cpp), so the check sees the same picture.
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace re4mm {

// The player: position and the way he faces (the player model's matrix: its z axis, the game's forward).
struct Pose {
  float x = 0, y = 0, z = 0;
  float fx = 0, fz = 1;
};

// Photo mode (1.1.0, the owner's device test of 19.11.2026): the minimap belongs to the HUD. Shown at all: not while
// photo mode hides the HUD (mask bit 1). The player's model counts as the player when its be_flag has bits 1 and 2
// (alive, drawn); in photo mode bit 2 alone, since "hide Leon" clears bit 1 and the minimap stays.
inline bool MinimapShown(bool photo, int photoMask) { return !(photo && (photoMask & 1)); }
inline bool PlayerModel(unsigned beFlag, bool photo) {
  const unsigned need = photo ? 4u : 6u;
  return (beFlag & need) == need;
}

// The player's pose from a model matrix (row-major 3x4, Re4CoreModel::matrix); false without a direction.
inline bool PoseFromMatrix(const float *m, Pose *p) {
  p->x = m[3];
  p->y = m[7];
  p->z = m[11];
  const float fx = m[2], fz = m[10], len = std::sqrt(fx * fx + fz * fz);
  if (!(len > 1e-4f))
    return false;
  p->fx = fx / len;
  p->fz = fz / len;
  return true;
}

// Edges (x0 z0 x1 z1 height, 5 floats each) to segments x0 y0 x1 y1 alpha in the map's square: `radius` world units
// to the map's edge, up = the way the player faces, right = his right (forward x up in the game's right-handed
// space, y up). Clipped to the circle; floors far above or below him fade (another storey: 25 % at 3000 units).
inline void Project(const float *edges, int n, const Pose &p, float radius, std::vector<float> &out) {
  out.clear();
  const float rx = -p.fz, rz = p.fx;  // the player's right
  const float inv = 1.0f / radius;
  for (int i = 0; i < n; i++) {
    const float *e = edges + i * 5;
    float ax = ((e[0] - p.x) * rx + (e[1] - p.z) * rz) * inv, ay = ((e[0] - p.x) * p.fx + (e[1] - p.z) * p.fz) * inv;
    float bx = ((e[2] - p.x) * rx + (e[3] - p.z) * rz) * inv, by = ((e[2] - p.x) * p.fx + (e[3] - p.z) * p.fz) * inv;
    // the part inside the unit circle: |a + t (b - a)| <= 1
    const float dx = bx - ax, dy = by - ay;
    const float A = dx * dx + dy * dy, B = 2.0f * (ax * dx + ay * dy), C = ax * ax + ay * ay - 1.0f;
    float t0 = 0.0f, t1 = 1.0f;
    if (A < 1e-12f) {
      if (C > 0.0f)
        continue;
    } else {
      const float disc = B * B - 4.0f * A * C;
      if (disc <= 0.0f)
        continue;
      const float s = std::sqrt(disc);
      t0 = std::fmax(0.0f, (-B - s) / (2.0f * A));
      t1 = std::fmin(1.0f, (-B + s) / (2.0f * A));
      if (t1 <= t0)
        continue;
    }
    const float dh = std::fabs(e[4] - p.y);
    const float alpha = dh <= 600.0f ? 1.0f : std::fmax(0.25f, 1.0f - (dh - 600.0f) / 3200.0f);
    out.push_back(ax + dx * t0);
    out.push_back(ay + dy * t0);
    out.push_back(ax + dx * t1);
    out.push_back(ay + dy * t1);
    out.push_back(alpha);
  }
}

// 1.1.6 (the project owner: treasures and items on the minimap): the room's pickups (re4_core_room_pickups: x, z,
// height, kind; kind & 7: 1 an item, 2 a treasure, 3 a blue medallion; | 8 hidden in a closed chest, a crate or an
// enemy) as dots in the map's square, placed as Project places the outline. `mode` 1: what lies, hangs or waits in
// the open; 2: the hidden ones too, as crates. Treasures gold, items blue, a medallion a blue ring round a white dot.
// Out of the map or more than 5 m above or below (not a medallion: they hang high): left out. Another storey fades as the outline does. Triangles into `tris`, lines into `lines`
// (x y r g b a each).
// 1.3.4 (a user's report: the rings of the hidden ones were hard to see on a phone while walking, lines of size/160
// pixels, 1 pixel on GPUs without wide lines; the project owner chose the crate of four proposals): a hidden one is a
// wood-coloured square with a soft dark rim and a dot of its content's colour, all triangles (the same on every GPU).
inline void PickupDots(const float *picks, int n, const Pose &p, float radius, int mode, std::vector<float> &tris,
                       std::vector<float> &lines) {
  if (mode <= 0)
    return;
  const float rx = -p.fz, rz = p.fx;
  const float inv = 1.0f / radius;
  const int kSides = 10;
  auto put = [](std::vector<float> &v, float x, float y, const float *c, float a) {
    v.insert(v.end(), {x, y, c[0], c[1], c[2], a});
  };
  static const float gold[3] = {1.0f, 0.80f, 0.18f}, blue[3] = {0.36f, 0.66f, 1.0f}, white[3] = {0.95f, 0.97f, 1.0f},
                     dark[3] = {0.0f, 0.0f, 0.0f}, wood[3] = {0.80f, 0.52f, 0.26f};
  // a shape's outline as unit points (a circle of 12, a square), and a band between two of its sizes with an alpha at
  // each edge (s0 0: a filled fan)
  static float circX[12], circY[12];
  static bool circMade = false;
  if (!circMade) {
    for (int k = 0; k < 12; k++) {
      circX[k] = std::cos(6.2831853f * k / 12);
      circY[k] = std::sin(6.2831853f * k / 12);
    }
    circMade = true;
  }
  static const float sqX[4] = {-1.0f, 1.0f, 1.0f, -1.0f}, sqY[4] = {1.0f, 1.0f, -1.0f, -1.0f};
  auto band = [&](float cx, float cy, const float *ux, const float *uy, int m, float s0, float s1, const float *c,
                  float a0, float a1) {
    for (int k = 0; k < m; k++) {
      const int j = (k + 1) % m;
      const float ix0 = cx + ux[k] * s0, iy0 = cy + uy[k] * s0, ix1 = cx + ux[j] * s0, iy1 = cy + uy[j] * s0;
      const float ox0 = cx + ux[k] * s1, oy0 = cy + uy[k] * s1, ox1 = cx + ux[j] * s1, oy1 = cy + uy[j] * s1;
      put(tris, ix0, iy0, c, a0);
      put(tris, ox0, oy0, c, a1);
      put(tris, ox1, oy1, c, a1);
      if (s0 > 0.0f) {
        put(tris, ix0, iy0, c, a0);
        put(tris, ox1, oy1, c, a1);
        put(tris, ix1, iy1, c, a0);
      }
    }
  };
  for (int i = 0; i < n; i++) {
    const float *e = picks + i * 4;
    const int kind = static_cast<int>(e[3]);
    const bool hidden = (kind & 8) != 0;
    if (hidden && mode < 2)
      continue;
    const float x = ((e[0] - p.x) * rx + (e[1] - p.z) * rz) * inv, y = ((e[0] - p.x) * p.fx + (e[1] - p.z) * p.fz) * inv;
    const float r = (kind & 7) == 2 ? 0.055f : 0.045f;
    if (x * x + y * y > (0.97f - r) * (0.97f - r))
      continue;
    // more than 5 m above or below him: not on his storey or the next (the village's start has 9 items 7 m under
    // the ground, a leftover of the prototype); a storey up or down fades as the outline does
    // (a blue medallion hangs high on purpose, in a tree or on a tower, and is shot from below: always full)
    const bool medallion = (kind & 7) == 3;
    const float dh = std::fabs(e[2] - p.y);
    if (dh > 5000.0f && !medallion)
      continue;
    const float alpha = dh <= 600.0f || medallion ? 1.0f : std::fmax(0.3f, 1.0f - (dh - 600.0f) / 3200.0f);
    const float *c = (kind & 7) == 2 ? gold : blue;
    if (hidden) {
      // a crate: the square (corners 1.25 x its radius out) on a soft dark rim, a darker edge, its content's dot
      band(x, y, sqX, sqY, 4, 0.0f, r * 1.25f, dark, 0.6f * alpha, 0.0f);
      band(x, y, sqX, sqY, 4, 0.0f, r * 0.92f, wood, alpha, alpha);
      band(x, y, sqX, sqY, 4, r * 0.80f, r * 0.92f, dark, 0.45f * alpha, 0.45f * alpha);
      band(x, y, circX, circY, 12, 0.0f, r * 0.42f, c, alpha, alpha);
      continue;
    }
    if (medallion) {
      // a medallion: a ring round a white dot
      for (int k = 0; k < kSides; k++) {
        const float a0 = 6.2831853f * k / kSides, a1 = 6.2831853f * (k + 1) / kSides;
        put(lines, x + std::cos(a0) * r, y + std::sin(a0) * r, c, alpha);
        put(lines, x + std::cos(a1) * r, y + std::sin(a1) * r, c, alpha);
      }
      c = white;
    }
    // a filled dot with a dark rim, so it stands out on the outline
    const float rr = (kind & 7) == 3 ? r * 0.45f : r;
    for (int k = 0; k < kSides; k++) {
      const float a0 = 6.2831853f * k / kSides, a1 = 6.2831853f * (k + 1) / kSides;
      const float rim = rr * 1.35f;
      put(tris, x, y, dark, 0.55f * alpha);
      put(tris, x + std::cos(a0) * rim, y + std::sin(a0) * rim, dark, 0.0f);
      put(tris, x + std::cos(a1) * rim, y + std::sin(a1) * rim, dark, 0.0f);
      put(tris, x, y, c, alpha);
      put(tris, x + std::cos(a0) * rr, y + std::sin(a0) * rr, c, alpha);
      put(tris, x + std::cos(a1) * rr, y + std::sin(a1) * rr, c, alpha);
    }
  }
}

// 1.3.8 (the project owner, 22.12.2026: enemies on the minimap beside the items and treasures; from the pictures the
// arrow, not a dot): the living enemies (Re4CoreModel::flags RE4_CORE_MODEL_ENEMY: x, z, height and the way each one
// faces, 5 floats each), placed, left out and faded by storey as PickupDots does. A red arrow that points where the
// enemy looks (up on the map: the way the player faces), the player's own a little smaller, with a dark rim; an enemy
// without a direction (lying flat) is a dot. Triangles only, the same on every GPU.
inline void EnemyArrows(const float *enemies, int n, const Pose &p, float radius, std::vector<float> &tris) {
  const float rx = -p.fz, rz = p.fx;
  const float inv = 1.0f / radius;
  static const float red[3] = {1.0f, 0.22f, 0.16f}, dark[3] = {0.0f, 0.0f, 0.0f};
  auto put = [&](float x, float y, const float *c, float a) {
    tris.insert(tris.end(), {x, y, c[0], c[1], c[2], a});
  };
  const int kSides = 12;
  for (int i = 0; i < n; i++) {
    const float *e = enemies + i * 5;
    const float x = ((e[0] - p.x) * rx + (e[1] - p.z) * rz) * inv, y = ((e[0] - p.x) * p.fx + (e[1] - p.z) * p.fz) * inv;
    // (0.1: the whole arrow stays inside the ring whichever way it points)
    const float r = 0.1f;
    if (x * x + y * y > (0.97f - r) * (0.97f - r))
      continue;
    const float dh = std::fabs(e[2] - p.y);
    if (dh > 5000.0f)
      continue;
    const float alpha = dh <= 600.0f ? 1.0f : std::fmax(0.3f, 1.0f - (dh - 600.0f) / 3200.0f);
    // where it looks, in the map's square
    float ux = e[3] * rx + e[4] * rz, uy = e[3] * p.fx + e[4] * p.fz;
    const float len = std::sqrt(ux * ux + uy * uy);
    // first larger and dark (the rim), then red
    for (int pass = 0; pass < 2; pass++) {
      const float a = pass == 0 ? 0.6f * alpha : alpha;
      const float *c = pass == 0 ? dark : red;
      if (len > 0.2f) {
        // the player's arrow, smaller: the tip, two corners and the notch between them
        const float s = pass == 0 ? 1.45f : 1.0f, vx = ux / len, vy = uy / len;
        const float tip = 0.085f * s, back = 0.06f * s, side = 0.056f * s, notch = 0.026f * s;
        const float tx = x + vx * tip, ty = y + vy * tip, nx = x - vx * notch, ny = y - vy * notch;
        put(tx, ty, c, a);
        put(x - vx * back - vy * side, y - vy * back + vx * side, c, a);
        put(nx, ny, c, a);
        put(tx, ty, c, a);
        put(nx, ny, c, a);
        put(x - vx * back + vy * side, y - vy * back - vx * side, c, a);
        continue;
      }
      const float rr = pass == 0 ? 0.07f : 0.05f;
      for (int k = 0; k < kSides; k++) {
        const float a0 = 6.2831853f * k / kSides, a1 = 6.2831853f * (k + 1) / kSides;
        put(x, y, c, a);
        put(x + std::cos(a0) * rr, y + std::sin(a0) * rr, c, a);
        put(x + std::cos(a1) * rr, y + std::sin(a1) * rr, c, a);
      }
    }
  }
}

// How far the map reaches (world units to its edge) for a room: 30 % of its longer side, at least 10 m (a
// corridor, a hut), at most 24 m (the village, the halls of the castle: 12 m showed one wall there).
inline float RoomRadius(const float *edges, int n) {
  if (n <= 0)
    return 10000.0f;
  float x0 = edges[0], x1 = edges[0], z0 = edges[1], z1 = edges[1];
  for (int i = 0; i < n; i++)
    for (int k = 0; k < 2; k++) {
      const float x = edges[i * 5 + k * 2], z = edges[i * 5 + k * 2 + 1];
      x0 = std::fmin(x0, x);
      x1 = std::fmax(x1, x);
      z0 = std::fmin(z0, z);
      z1 = std::fmax(z1, z);
    }
  return std::fmin(24000.0f, std::fmax(10000.0f, 0.3f * std::fmax(x1 - x0, z1 - z0)));
}

// --- where the map goes (owner's report 05.11.2026: right with "16:9" and "Stretched", too far left and over the
// picture's edge with "4:3", hanging into the bar below the picture with "4:3 (GC)") ---------------------------
// Rectangles on the screen in pixels, from its bottom left (OpenGL: y up).
struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
};

// "Native" (format 5, wish of the project owner, 07.11.2026): the screen's own aspect, measured from the surface.
// Wider than 16:9 the game's 3D is drawn wider while the player plays (patch 0214; NativeAspect3d below is what the
// core is told): such a picture (RE4_GX_CHUNK_WIDE, GxRenderer::XfbWide) shows the rows 56..392 of 448 over the whole
// screen, its HUD keeps the 16:9 shape in the middle; every other picture (the game's menus, the scope, movies)
// goes into the 16:9 box, as "16:9". Up to 16:9 (a 16:10 tablet, a 4:3 handheld) the game draws without its
// letterbox in play (as "4:3", re4_core_set_letterbox) and the screen shows the middle 336 x (16/9) / aspect rows
// (all 448 at 4:3) over its whole width: more above and below, nothing cut at the sides, the HUD and the menus in
// their 16:9 shape; narrower than 4:3 a 4:3 box. Exactly 16:9 (within half a percent) is "16:9".
struct NativeView {
  int mode = 0;      // 1 wider than 16:9, -1 narrower (no letterbox in play), 0 as "16:9"
  int top = 56, rows = 336;  // the EFB rows shown (of 448)
  Rect pic, hud;     // the picture's box and the HUD in it, from the screen's bottom left
};

inline int NativeMode(int width, int height) {
  if (width <= 0 || height <= 0)
    return 0;
  const double a = static_cast<double>(width) / height, wide = 16.0 / 9.0;
  return a > wide * 1.005 ? 1 : a < wide / 1.005 ? -1 : 0;
}

// The aspect of the game's 3D the core is told (x 10000, re4_core_set_view_aspect): 4/3 x aspect / (16/9) wider
// than 16:9, else 0 (the game's 4:3).
inline int NativeAspect3d(int width, int height) {
  return NativeMode(width, height) == 1 ? static_cast<int>(0.75 * width / height * 10000.0 + 0.5) : 0;
}

inline NativeView Native(int width, int height, bool wideChunk) {
  NativeView v;
  v.mode = NativeMode(width, height);
  if (v.mode == 1 && wideChunk) {
    v.pic = {0, 0, width, height};
    const int hudW = std::min(width, static_cast<int>(height * 16.0 / 9.0 + 0.5));
    v.hud = {(width - hudW) / 2, 0, hudW, height};
    return v;
  }
  if (v.mode == -1) {
    // the rows that fill the width at the screen's aspect (the 336 of the letterbox are 16:9), at most all 448
    const double a = static_cast<double>(width) / height;
    v.rows = std::min(448, static_cast<int>(336.0 * 16.0 / 9.0 / a + 0.5) & ~1);
    v.top = (448 - v.rows) / 2;
    int boxW = width, boxH = height;
    if (v.rows == 448) {
      boxH = std::min(height, static_cast<int>(width * 3.0 / 4.0 + 0.5));
      boxW = std::min(width, static_cast<int>(boxH * 4.0 / 3.0 + 0.5));
    }
    v.pic = {(width - boxW) / 2, (height - boxH) / 2, boxW, boxH};
    v.hud = {v.pic.x, v.pic.y + boxH * (56 - v.top) / v.rows, boxW, boxH * 336 / v.rows};
    return v;
  }
  // as "16:9": the 16:9 box in the middle
  int boxW = width, boxH = width * 9 / 16;
  if (boxH > height) {
    boxH = height;
    boxW = height * 16 / 9;
  }
  v.pic = {(width - boxW) / 2, (height - boxH) / 2, boxW, boxH};
  v.hud = v.pic;
  return v;
}

// The picture's box and the game's own HUD on the screen for the menu's picture format, as drawGx (core_mode.cpp)
// presents the XFB (`xh` lines): 0 "16:9" and 2 "Stretched" show the lines 56..391 of 448 (the game's letterboxed
// part) in the box; 1 "4:3 (GC)" all lines in a 4:3 frame of 480, the HUD in the lines 56..391 of it; 3 "4:3" all
// 448 lines in an exact 4:3 box (until 0.99.9 with the flat draws 15/14 wider than the box; since 0.99.10 as wide). The game draws its gauge
// (life, ammo) in those lines in each format (it sits at line 384 in all of them), so the map, placed in the
// HUD's rectangle, mirrors the gauge at the bottom right in every format. The boxes must stay those of drawGx.
inline void PictureRects(int format, int width, int height, int xh, Rect *hud, Rect *pic, bool wideChunk = false) {
  if (xh <= 0)
    xh = 448;
  if (format == 5) {
    // "Native" (the rows the XFB holds of the 448 do not matter: the shown part is in the game's 448)
    const NativeView v = Native(width, height, wideChunk);
    *pic = v.pic;
    *hud = v.hud;
    return;
  }
  if (format == 3) {
    int boxW = width, boxH = static_cast<int>(width * 3.0 / 4.0 + 0.5);
    if (boxH > height) {
      boxH = height;
      boxW = static_cast<int>(height * 4.0 / 3.0 + 0.5);
    }
    *pic = {(width - boxW) / 2, (height - boxH) / 2, boxW, boxH};
    *hud = {pic->x, pic->y + boxH * 56 / 448, boxW, boxH * 336 / 448};
  } else if (format == 1) {
    int boxW = width, boxH = width * 3 / 4;
    if (boxH > height) {
      boxH = height;
      boxW = height * 4 / 3;
    }
    const int picH = boxH * xh / 480;
    const int top = xh * 56 / 448, rows = xh * 336 / 448;
    *pic = {(width - boxW) / 2, (height - picH) / 2, boxW, picH};
    *hud = {pic->x, pic->y + picH * (xh - top - rows) / xh, boxW, picH * rows / xh};
  } else {
    int boxW = width, boxH = width * 9 / 16;
    if (format == 2) {
      boxH = height;
    } else if (boxH > height) {
      boxH = height;
      boxW = height * 16 / 9;
    }
    *pic = {(width - boxW) / 2, (height - boxH) / 2, boxW, boxH};
    *hud = *pic;
  }
}

// The part of the picture the screen shows: the box, but with "4:3 (GC)" (1) the rows 56..392 in it (the game's
// letterbox covers the others). The core puts the game's life gauge in its bottom right corner (patch 0215,
// re4_core_set_hud_layout), the map goes into its bottom left corner.
inline Rect Shown(int format, const Rect &hud, const Rect &pic) { return format == 1 ? hud : pic; }

// The map's square: a little over a quarter of the HUD's height, in the bottom left corner of the shown part, as
// far from its side as from its bottom: 4 % of its height (wish of the project owner, 07.11.2026: map and life gauge
// in the corners with the same margin, the gauge mirrors it at the bottom right; with "16:9" the place it had).
// (1.3.0, the project owner's decision 11.12.2026: three fixed places and three sizes) `place` 0 bottom left (the
// place it always had), 1 top left, 2 top right (the bottom right is the life gauge's), each as far from the side as
// from the top or bottom; `size` 0 small (20 % of the HUD's height), 1 medium (27 %, the size it always had), 2 large
// (35 %), at most as much of the HUD's width as before in proportion (medium 30 %).
enum { kPlaceBottomLeft = 0, kPlaceTopLeft = 1, kPlaceTopRight = 2, kPlaces = 3 };
enum { kSizeSmall = 0, kSizeMedium = 1, kSizeLarge = 2, kSizes = 3 };
inline int SizePercent(int size) { return size == kSizeSmall ? 20 : size == kSizeLarge ? 35 : 27; }

inline Rect Place(const Rect &hud, const Rect &shown, int place = kPlaceBottomLeft, int size = kSizeMedium) {
  const int pct = SizePercent(size);
  const int side = std::max(48, std::min(hud.h * pct / 100, hud.w * pct / 90));
  const int m = std::max(6, shown.h * 4 / 100);
  Rect r;
  r.x = place == kPlaceTopRight ? shown.x + shown.w - m - side : shown.x + m;
  r.y = place == kPlaceTopLeft || place == kPlaceTopRight ? shown.y + shown.h - m - side : shown.y + m;
  r.w = r.h = side;
  return r;
}

// (1.3.0) A map at a top place moves down below `away` (the app's Information HUD at the top) where they would meet,
// half the margin under it; never below the shown part's bottom. A map at the bottom keeps its place as before.
inline Rect Below(const Rect &at, const Rect &away, const Rect &shown, int place) {
  if (place != kPlaceTopLeft && place != kPlaceTopRight)
    return at;
  if (away.w <= 0 || away.h <= 0 || away.x >= at.x + at.w || at.x >= away.x + away.w || away.y >= at.y + at.h ||
      at.y >= away.y + away.h)
    return at;
  const int gap = std::max(3, shown.h * 2 / 100);
  Rect r = at;
  r.y = std::max(shown.y, away.y - gap - at.h);
  return r;
}

// What the core is told for its life gauge (re4_core_set_hud_layout): the game's rows the shown part has, how much
// wider one unit of the game's HUD shows across than down (x 10000) and whether the ring is drawn that much narrower
// to keep its shape (flags bit 0, "Stretched"). `native` as Native() gave it for format 5.
struct HudLayout {
  int top = 56, bottom = 392, stretch = 10000, flags = 0;
};
inline HudLayout Hud(int format, int width, int height, const NativeView &native) {
  HudLayout h;
  if (format == 3) {
    h.top = 0;  // "4:3": all 448 rows in an exact 4:3 box
    h.bottom = 448;
  } else if (format == 1) {
    h.stretch = 10714;  // "4:3 (GC)": the 448 rows in a 4:3 frame of 480, 15/14 as wide as exact
  } else if (format == 2 && height > 0) {
    // "Stretched": the 16:9 rows over the whole screen; the ring keeps its shape
    h.stretch = static_cast<int>(static_cast<double>(width) / height * 9.0 / 16.0 * 10000.0 + 0.5);
    h.flags = 1;
  } else if (format == 5 && native.mode == -1) {
    h.top = native.top;  // "Native" narrower than 16:9: the middle rows
    h.bottom = native.top + native.rows;
  }
  return h;
}

}  // namespace re4mm
