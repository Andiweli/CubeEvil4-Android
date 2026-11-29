// The minimap over the picture (the app's core_mode.cpp minimapBuild, the options' Graphics page): the current room's
// outline around the player, turning with him, at the bottom left of the game's HUD, and with "Treasures and items"
// the room's pickups as dots. The outline and the pickups come from the core (re4_core_room_outline /
// re4_core_room_pickups), the player from the core's snapshot (re4_core_acquire); minimap_view.h projects them and
// places the square as the app does; the Vulkan renderer draws it in Present (GxRenderer::SetOverlay).
#pragma once
#include "gx_core.h"

#include <chrono>
#include <vector>

namespace re4desk {

class Minimap {
public:
  bool on = false;
  int pickups = 0;            // 0 off, 1 shown, 2 the hidden ones too
  bool photo = false;         // photo mode is on
  int photoMask = 0;          // what it hides (1 the HUD: the minimap with it)
  // The map of this picture for the picture format `format` on a `width` x `height` screen with `xh` XFB lines
  // (`wide`: a 16:9 XFB); false: none now (off, no room, an event, a sub screen, no HUD).
  bool Build(int format, int width, int height, unsigned xh, bool wide, re4gx::GxOverlay *out);

private:
  std::vector<float> edges_, lines_, verts_, picks_;
  unsigned serial_ = ~0u, room_ = 0xFFFF, askedRoom_ = 0xFFFF, pickRoom_ = 0xFFFF;
  float radius_ = 10000.0f;
  std::chrono::steady_clock::time_point asked_, pickAsked_;
};

} // namespace re4desk
