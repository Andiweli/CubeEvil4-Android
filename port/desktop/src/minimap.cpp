// The minimap over the picture: the app's core_mode.cpp minimapBuild with the core's snapshot read here (minimap.h).
#include "minimap.h"

#include "minimap_view.h"
#include "re4_core.h"

#include <algorithm>
#include <cmath>

extern "C" void re4_desktop_log(const char *tag, const char *text);

namespace re4desk {

bool Minimap::Build(int format, int width, int height, unsigned xh, bool wide, re4gx::GxOverlay *out) {
  if (!on || !re4mm::MinimapShown(photo, photoMask))
    return false;
  // the player's pose and the room from the core's snapshot (only while the game's main loop runs, no event, no sub
  // screen, a HUD of ours)
  const Re4CoreSnapshot *s = re4_core_acquire();
  if (!s)
    return false;
  bool found = false;
  re4mm::Pose pose;
  const unsigned room = s->room;
  if (s->rno[0] == 3 && !(s->screen & (RE4_CORE_SCREEN_SUB | RE4_CORE_SCREEN_EVENT | RE4_CORE_SCREEN_NOHUD))) {
    for (unsigned i = 0; i < s->nModels && i < RE4_CORE_MAX_MODELS; i++) {
      const Re4CoreModel &m = s->models[i];
      if (m.manager == 0 && m.id == 0 && re4mm::PlayerModel(m.beFlag, photo)) {
        found = re4mm::PoseFromMatrix(m.matrix, &pose);
        break;
      }
    }
  }
  re4_core_release(s);
  if (!found)
    return false;
  // the outline: again when the room changed, else once a second (the room's pieces may change)
  const auto now = std::chrono::steady_clock::now();
  if (room != askedRoom_ || now - asked_ > std::chrono::seconds(1)) {
    askedRoom_ = room;
    asked_ = now;
    static std::vector<float> buffer(12000 * 5);
    unsigned info[2] = {0, 0xFFFF};
    const int n = re4_core_room_outline(buffer.data(), 12000, info);
    if (info[0] != serial_) {
      serial_ = info[0];
      room_ = info[1];
      edges_.assign(buffer.begin(), buffer.begin() + std::max(0, n) * 5);
      radius_ = re4mm::RoomRadius(edges_.data(), std::max(0, n));
      char line[96];
      std::snprintf(line, sizeof(line), "r%03x, %d edges, %.0f m around the player", info[1], n, radius_ / 1000.0f);
      re4_desktop_log("minimap", line);
    }
  }
  if (room_ != room || edges_.empty())
    return false;
  re4mm::Project(edges_.data(), static_cast<int>(edges_.size() / 5), pose, radius_, lines_);
  std::vector<float> &v = verts_;
  v.clear();
  auto put = [&](float x, float y, float r, float g, float b, float a) { v.insert(v.end(), {x, y, r, g, b, a}); };
  // the disc (a fan as triangles)
  const int kSides = 48;
  for (int i = 0; i < kSides; i++) {
    const float a0 = 6.2831853f * i / kSides, a1 = 6.2831853f * (i + 1) / kSides;
    put(0, 0, 0.0f, 0.0f, 0.0f, 0.45f);
    put(std::cos(a0), std::sin(a0), 0.0f, 0.0f, 0.0f, 0.45f);
    put(std::cos(a1), std::sin(a1), 0.0f, 0.0f, 0.0f, 0.45f);
  }
  const int discVerts = static_cast<int>(v.size() / 6);
  // the player: an arrow pointing up
  put(0.0f, 0.13f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(-0.08f, -0.09f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(0.0f, -0.04f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(0.0f, 0.13f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(0.0f, -0.04f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(0.08f, -0.09f, 1.0f, 0.78f, 0.25f, 0.95f);
  const int triVerts = static_cast<int>(v.size() / 6);
  // the treasures and items, asked again five times a second (they fall, are taken)
  static std::vector<float> dotTris, dotLines;
  dotTris.clear();
  dotLines.clear();
  if (pickups > 0) {
    if (now - pickAsked_ > std::chrono::milliseconds(200) || pickRoom_ != room) {
      pickAsked_ = now;
      static std::vector<float> got(160 * 4);
      unsigned info[2] = {0, 0xFFFF};
      const int n = re4_core_room_pickups(got.data(), 160, info);
      picks_.assign(got.begin(), got.begin() + std::max(0, n) * 4);
      pickRoom_ = info[1];
    }
    if (pickRoom_ == room)
      re4mm::PickupDots(picks_.data(), static_cast<int>(picks_.size() / 4), pose, radius_, pickups, dotTris, dotLines);
  }
  for (size_t i = 0; i + 4 < lines_.size(); i += 5) {
    const float a = 0.85f * lines_[i + 4];
    put(lines_[i], lines_[i + 1], 0.86f, 0.92f, 0.86f, a);
    put(lines_[i + 2], lines_[i + 3], 0.86f, 0.92f, 0.86f, a);
  }
  for (int i = 0; i < kSides; i++) {
    const float a0 = 6.2831853f * i / kSides, a1 = 6.2831853f * (i + 1) / kSides;
    put(std::cos(a0) * 0.99f, std::sin(a0) * 0.99f, 0.86f, 0.92f, 0.86f, 0.5f);
    put(std::cos(a1) * 0.99f, std::sin(a1) * 0.99f, 0.86f, 0.92f, 0.86f, 0.5f);
  }
  const int lineVerts = static_cast<int>(v.size() / 6) - triVerts;
  const int dotFirst = static_cast<int>(v.size() / 6);
  v.insert(v.end(), dotTris.begin(), dotTris.end());
  const int dotLineFirst = static_cast<int>(v.size() / 6);
  v.insert(v.end(), dotLines.begin(), dotLines.end());
  const int dotTriVerts = dotLineFirst - dotFirst, dotLineVerts = static_cast<int>(v.size() / 6) - dotLineFirst;
  // its square at the bottom left of the game's HUD, mirroring the gauge at the bottom right in every format
  re4mm::Rect hud, pic;
  re4mm::PictureRects(format, width, height, static_cast<int>(xh), &hud, &pic, wide);
  const re4mm::Rect at = re4mm::Place(hud, re4mm::Shown(format, hud, pic));
  out->verts = v;
  out->parts = {{false, 0, discVerts}, {true, triVerts, lineVerts}};
  if (dotTriVerts > 0) out->parts.push_back({false, dotFirst, dotTriVerts});
  if (dotLineVerts > 0) out->parts.push_back({true, dotLineFirst, dotLineVerts});
  out->parts.push_back({false, discVerts, triVerts - discVerts});
  out->x = at.x;
  out->y = at.y;
  out->size = at.w;
  out->lineWidth = std::max(1.0f, static_cast<float>(at.w) / 160.0f);
  return true;
}

} // namespace re4desk
