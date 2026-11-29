// Photo mode: the app's PhotoMode.java for keyboard, mouse and controller (photo.h).
#include "photo.h"

#include "input.h"
#include "re4_gx_frame.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>

extern "C" void re4_desktop_log(const char *tag, const char *text);

namespace re4desk {
namespace {
const std::uint64_t kAskMs = 800, kFadeAfterMs = 4000, kFadeMs = 500;
const float kMainRaw = 101.0f, kCRaw = 92.0f;  // the pad's sticks (input.cpp)
int s8(float v) { return static_cast<int>(std::lround(std::max(-1.0f, std::min(1.0f, v)) * 127.0f)) & 0xFF; }
int s16(float radians) {
  return static_cast<int>(std::lround(std::max(-30000.0f, std::min(30000.0f, radians * 8192.0f)))) & 0xFFFF;
}
} // namespace

void PhotoMode::Request() {
  if (state_ != 0)
    return;
  re4_core_photo_mode(1, mask);
  state_ = 1;
  askedAt_ = SDL_GetTicks();
  keys_.clear();
  re4_desktop_log("photo", "asked");
}

void PhotoMode::Leave() {
  if (state_ == 0)
    return;
  re4_core_photo_mode(0, 0);
  state_ = 0;
  keys_.clear();
  re4_desktop_log("photo", "left");
}

bool PhotoMode::Picture(unsigned chunkFlags, bool *refused) {
  *refused = false;
  if (state_ == 0)
    return false;
  const std::uint64_t now = SDL_GetTicks();
  const bool on = (chunkFlags & RE4_GX_CHUNK_PHOTO) != 0;
  if (state_ == 1) {
    if (on) {
      state_ = 2;
      onAt_ = now;
      effect = 0;
      lastButtons_ = 0;
      lastL_ = lastR_ = false;
      Show();
      re4_desktop_log("photo", "on");
      return true;
    }
    if ((chunkFlags & RE4_GX_CHUNK_PHOTO_REFUSED) || now - askedAt_ > kAskMs) {
      re4_core_photo_mode(0, 0);
      state_ = 0;
      *refused = true;
      re4_desktop_log("photo", "not here");
      return false;
    }
    return true;
  }
  if (!on && now - onAt_ > 1000) {
    state_ = 0;
    keys_.clear();
    re4_desktop_log("photo", "ended by the game");
    return false;
  }
  return true;
}

void PhotoMode::Show() { shownAt_ = SDL_GetTicks(); }

float PhotoMode::Alpha() const {
  if (state_ != 2)
    return 0;
  const std::uint64_t since = SDL_GetTicks() - shownAt_;
  if (since <= kFadeAfterMs)
    return 1;
  return since >= kFadeAfterMs + kFadeMs ? 0 : 1.0f - static_cast<float>(since - kFadeAfterMs) / kFadeMs;
}

void PhotoMode::toggle(int bit) {
  mask ^= bit;
  re4_core_photo_mode(2, mask);
  Show();
}

void PhotoMode::step(int by) {
  effect = (effect + by + kEffects) % kEffects;
  Show();
}

void PhotoMode::Key(int code, bool down) {
  keyboardShown = true;
  if (!down) {
    keys_.erase(code);
    return;
  }
  const bool first = keys_.insert(code).second;
  if (!first || state_ != 2)
    return;
  switch (code) {
  case SDL_SCANCODE_ESCAPE:
  case SDL_SCANCODE_P: Leave(); break;
  case SDL_SCANCODE_1: toggle(kHud); break;
  case SDL_SCANCODE_2: toggle(kLeon); break;
  case SDL_SCANCODE_3: toggle(kPartner); break;
  case SDL_SCANCODE_4: toggle(kEnemies); break;
  case SDL_SCANCODE_R: reset_ = true; Show(); break;
  case SDL_SCANCODE_5: step(-1); break;
  case SDL_SCANCODE_6: step(1); break;
  case SDL_SCANCODE_H: Show(); break;
  default: break;
  }
}

void PhotoMode::Mouse(float dx, float dy, float k) {
  keyboardShown = true;
  yaw_ += dx * k;
  pitch_ -= dy * k;
}

void PhotoMode::Wheel(int notches) {
  if (state_ == 2 && notches)
    step(notches > 0 ? 1 : -1);
}

void PhotoMode::Tick(const Re4CorePad &p) {
  if (state_ != 2)
    return;
  const std::uint16_t b = p.buttons, pressed = static_cast<std::uint16_t>(b & ~lastButtons_);
  lastButtons_ = b;
  if (pressed)
    keyboardShown = false;
  if (pressed & kGcB) {
    Leave();
    return;
  }
  if (pressed & kGcX) toggle(kHud);
  if (pressed & kGcY) toggle(kLeon);
  if (pressed & kGcA) toggle(kPartner);
  if (pressed & kGcZ) toggle(kEnemies);
  if (pressed & kGcStart) {
    reset_ = true;
    Show();
  }
  float mx = p.stickX / kMainRaw, mz = p.stickY / kMainRaw;
  const float turn = p.substickX / kCRaw, tilt = p.substickY / kCRaw;
  float rise = ((b & kGcUp) ? 1.0f : 0.0f) - ((b & kGcDown) ? 1.0f : 0.0f);
  const bool nowL = (b & kGcL) || p.triggerL > 127, nowR = (b & kGcR) || p.triggerR > 127;
  if (nowL && !lastL_) step(-1);
  if (nowR && !lastR_) step(1);
  lastL_ = nowL;
  lastR_ = nowR;
  const auto held = [&](std::initializer_list<int> codes) {
    for (int c : codes)
      if (keys_.count(c))
        return true;
    return false;
  };
  bool slow = false, fast = false;
  if (!keys_.empty()) {
    const float kx = (held({SDL_SCANCODE_D, SDL_SCANCODE_RIGHT}) ? 1.0f : 0.0f) -
                     (held({SDL_SCANCODE_A, SDL_SCANCODE_LEFT}) ? 1.0f : 0.0f);
    const float kz = (held({SDL_SCANCODE_W, SDL_SCANCODE_UP}) ? 1.0f : 0.0f) -
                     (held({SDL_SCANCODE_S, SDL_SCANCODE_DOWN}) ? 1.0f : 0.0f);
    const float ky = (held({SDL_SCANCODE_E, SDL_SCANCODE_SPACE, SDL_SCANCODE_PAGEUP}) ? 1.0f : 0.0f) -
                     (held({SDL_SCANCODE_Q, SDL_SCANCODE_C, SDL_SCANCODE_PAGEDOWN}) ? 1.0f : 0.0f);
    if (kx != 0) mx = kx;
    if (kz != 0) mz = kz;
    if (ky != 0) rise = ky;
    slow = held({SDL_SCANCODE_LALT, SDL_SCANCODE_RALT, SDL_SCANCODE_LCTRL});
    fast = held({SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT});
  }
  const int speed = slow && !fast ? 1 : fast && !slow ? 2 : 0;
  const int a = s8(mx) | s8(mz) << 8 | s8(rise) << 16 | s8(turn) << 24;
  const int bw = s8(tilt) | speed << 8 | (reset_ ? 0x10000 : 0) | effect << 17;
  const int c = s16(yaw_) | s16(pitch_) << 16;
  reset_ = false;
  yaw_ = pitch_ = 0;
  re4_core_photo_input(a, bw, c);
}

} // namespace re4desk
