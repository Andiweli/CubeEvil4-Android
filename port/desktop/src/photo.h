// Photo mode (the app's PhotoMode.java; the options' Graphics page switch "Photo mode"): P on the keyboard or L3 on a
// controller (or the options' button) asks the core (re4_core_photo_mode); the chunks say when it is on
// (RE4_GX_CHUNK_PHOTO) or refused (RE4_GX_CHUNK_PHOTO_REFUSED). While it is on the game stands and the free camera
// takes the keyboard, the mouse and the controller (re4_core_photo_input each picture): WASD / the left stick move,
// the mouse / the right stick look, E/Q / the D-pad rise, Shift fast, Alt slow, the wheel, 5/6 or L/R the camera
// effect, 1-4 or X/Y/A/Z hide the HUD, Leon, the partner, the enemies, R / START back to the start; Esc, P, B or L3
// leave. Its overlay (Ui::Photo) fades after four seconds and comes back with each change (or H).
#pragma once
#include "re4_core.h"

#include <cstdint>
#include <set>
#include <string>

namespace re4desk {

class PhotoMode {
public:
  enum { kHud = 1, kLeon = 2, kPartner = 4, kEnemies = 8, kEffects = 6 };
  int mask = 0;           // what it hides
  int effect = 0;         // the camera effect (0 normal, 1 wide, 2 tele, 3 dolly zoom, 4 Dutch angle, 5 orbit)
  bool keyboardShown = true;  // the hint for the keyboard (else the controller's)

  bool Busy() const { return state_ != 0; }
  bool Active() const { return state_ == 2; }
  // asks the core; false: no photo mode here now (the core said no at once)
  void Request();
  void Leave();
  // the chunk's flags of each picture (on, refused); false when it ended or was refused (then a note)
  bool Picture(unsigned chunkFlags, bool *refused);
  // the keyboard while it is busy (all keys stay here); the mouse's counts; the wheel's notches
  void Key(int scancode, bool down);
  void Mouse(float dx, float dy, float radiansPerCount);
  void Wheel(int notches);
  // each picture while it is on: the controller's pad (mapped) to the camera, then re4_core_photo_input
  void Tick(const Re4CorePad &pad);
  // the overlay's strength now (0 gone, 1 shown)
  float Alpha() const;
  void Show();

private:
  void toggle(int bit);
  void step(int by);
  int state_ = 0;
  std::uint64_t askedAt_ = 0, onAt_ = 0, shownAt_ = 0;
  std::set<int> keys_;
  float yaw_ = 0, pitch_ = 0;
  bool reset_ = false, lastL_ = false, lastR_ = false;
  std::uint16_t lastButtons_ = 0;
};

} // namespace re4desk
