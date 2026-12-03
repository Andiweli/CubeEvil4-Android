// Controllers, keyboard and mouse as the GameCube pad of the game (the desktop shell): the Android app's ActionMap
// (the actions on keys, two-key combinations such as aim + fire) and the parts of its CoreInput / CoreActivity that a
// PC has (the triggers, the captured mouse as aim and camera, the wheel's zoom, the mouse in the game's menus).
// The keys: keyboard SDL scancodes, mouse buttons kMouseLeft..., controller buttons kPadButton + SDL_GamepadButton,
// the triggers kPadLeftTrigger / kPadRightTrigger.
#pragma once

#include "re4_core.h"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace re4desk {

enum : int {
  kMouseLeft = 0x10001, kMouseRight, kMouseMiddle, kMouseBack, kMouseForward,
  kPadButton = 0x20000, kPadLeftTrigger = 0x20100, kPadRightTrigger
};

// GameCube buttons (PADStatus)
enum : std::uint16_t {
  kGcLeft = 0x0001, kGcRight = 0x0002, kGcDown = 0x0004, kGcUp = 0x0008, kGcZ = 0x0010, kGcR = 0x0020, kGcL = 0x0040,
  kGcA = 0x0100, kGcB = 0x0200, kGcX = 0x0400, kGcY = 0x0800, kGcStart = 0x1000
};

// the app's actions (ActionMap.java; their numbers are the app's, the settings keep them)
enum Action : int {
  kMoveForward, kMoveBack, kMoveLeft, kMoveRight, kAction, kRun, kAim, kFire, kReload, kKnife, kSlash, kAshley,
  kInventory, kMap, kOptions, kAppMenu, kCUp, kCDown, kCLeft, kCRight, kNextWeapon, kPrevWeapon, kActions
};

class ActionMap {
public:
  enum Kind { kController = 0, kKeyboard = 1 };
  static ActionMap Defaults(Kind kind);
  // the GameCube buttons of the held keys (ActionMap.buttons): combinations act on their second key while their first
  // is held (or its aim / knife latched), and their second key then does nothing else
  using Held = std::function<bool(int key)>;
  std::uint16_t Buttons(const Held &held, bool aimLatched = false, bool knifeLatched = false) const;
  // (1.2.2, ActionMap.secondOfHeld) whether `key` is the second key of a combination whose first key is held now (or
  // whose aim / knife is latched): then it is that combination's, not a single action's (the next weapon on a key that
  // is also reload's second made reload impossible)
  bool SecondOfHeld(int key, const Held &held, bool aimLatched, bool knifeLatched) const;
  // the move keys' stick and the C stick's keys: x right, y down, -1..1
  void Stick(const Held &held, float *x, float *y) const;
  void CStick(const Held &held, float *x, float *y) const;
  const std::vector<int> &Keys(int action) const { return keys_[action]; }
  void Set(int action, const std::vector<int> &keys) { keys_[action] = keys; }
  Kind GetKind() const { return kind_; }
  // the settings' form: "action:key+key;..." (only the actions that have keys)
  std::string Save() const;
  void Load(const std::string &saved);

private:
  Kind kind_ = kController;
  std::array<std::vector<int>, kActions> keys_;
};

class Input {
public:
  Input();
  // events of the window (SDL_EVENT_KEY_*, MOUSE_*, GAMEPAD_*); true when the event was the game's input
  bool Event(const SDL_Event &e);
  // once a frame: the pad for re4_core_pad, from the controller, the keyboard and the mouse; `rumble` is the core's
  // word of the frame before (re4_core_rumble: bit 4 a game menu, bit 5 a button prompt, bit 6 the scope or the
  // binoculars); `qte` the quick-time prompt's GameCube buttons then (re4_core_qte_buttons, 0 none)
  Re4CorePad Pad(unsigned rumble, unsigned qte = 0);
  SDL_Gamepad *Gamepad() const { return pad_; }
  bool Menu() const { return menu_; }  // a game menu is open (the pad's word)
  // (1.2.5) the controller's key of "App menu" (SELECT by default; any button now) went down since the last call: the
  // player's key while playing; SELECT in the game's menus, and the player's key there when its default gives no game
  // button (Pad notes it)
  bool TakeAppMenu() {
    const bool asked = appMenuAsked_;
    appMenuAsked_ = false;
    return asked;
  }
  // whether the controller's button `b` (SDL_GamepadButton) is the player's "App menu" key
  bool IsAppMenuButton(int b) const;
  // the player's mapping (the options' button mapping page; the defaults: ActionMap::Defaults)
  ActionMap &KeyboardMap() { return keyboardMap_; }
  ActionMap &PadMap() { return padMap_; }
  // the held keys and the mouse's camera forgotten (the options opened or closed)
  void Clear();
  float mouseSensitivity = 1.0f;
  bool invertVertical = false;
  // the app's controls (CoreInput; the options' Controls page): the controller sticks' dead zone and range in percent,
  // aiming with the right stick, the alternate controls, latching L/R and B, "Move and aim", "Turn Leon with mouse",
  // the quick weapon switch's keys, "Reload without aiming"
  int deadZone = 0, stickRange = 100;
  bool controllerAimRight = false, alternate = false, latchLR = false, latchB = false, moveAim = false;
  bool bodyTurn = false, quickWeapon = false, quickReload = true;
  // (1.2.4, CoreInput.setAimCurve; GitHub issue 417) "Aim curve": the stick that aims on a curve while a weapon or the
  // knife is ready (AimCurve); the mouse and the move stick of "Move and aim" are not touched
  bool aimCurve = false;
  // The main stick `x`, `y` (-1..1, as Pad sends it times kMainRaw) on the aim curve (CoreInput.aimCurve): on the game's
  // own scale (PADClamp: 15 off each axis, the octagon 72 straight, its corner edge at 40) the push past the dead zone
  // as a share u of the way to the edge becomes edge * u^2, at least 1, in the same direction; inside the dead zone and
  // at the edge (the full push, the keys) as it is. Half way: a quarter of the turn.
  static void AimCurve(float *x, float *y);
  float bodyTurnSpeed = 1.0f;
  // (1.2.2, CoreInput.stickTurnRate) with "Turn Leon with mouse": a controller's right stick held sideways turns Leon
  // while no weapon is ready; once a shown picture, by the time since the last call (at most 50 ms; `allowed` false: the
  // photo mode or the options, no turn)
  void StickTurn(bool allowed);
  static constexpr float kStickTurnRadians = 3.0f;  // a second at full deflection (times the turn speed)
private:
  float stickTurn_ = 0;           // radians a second, left positive (the last Pad)
  std::uint64_t stickTurnAt_ = 0; // SDL_GetTicksNS of the last StickTurn
  bool keyUsed(int key) const;
  bool latchedL_ = false, latchedR_ = false, latchedB_ = false, pressedL_ = false, pressedR_ = false, pressedB_ = false;
  bool fire_ = false, nextHeld_ = false, prevHeld_ = false;
  float sentMoveX_ = 0, sentMoveY_ = 0;
  void mouseMoved(float dx, float dy);
  std::set<int> keyboard_;  // held keyboard keys and mouse buttons
  SDL_Gamepad *pad_ = nullptr;
  // (1.2.5) the game's menus take the controller's default layout as the keyboard's: A confirms, B goes back there,
  // whatever the player mapped (ActionMap.java: "the game's menus keep the device's default")
  ActionMap keyboardMap_, padMap_, keyboardDefault_, padDefault_;
  bool menu_ = false, zoomView_ = false;
  bool appMenuHeld_ = true, appMenuAsked_ = false;
  // (1.2.5, CoreInput.setQtePrompt / mappedButtons) the quick-time prompt's GameCube buttons (0 none): with the player's
  // controller mapping a key whose DEFAULT button the prompt shows gives that button alone, every other key keeps the
  // mapping; the keys held when the prompt came up (qteOld_) keep their mapped meaning until let go
  unsigned qte_ = 0;
  std::set<int> qteOld_;
  std::uint16_t defaultButton(int key) const;  // the GameCube buttons `key` alone gives in the default layout
  std::uint16_t padButtons(const std::set<int> &held, bool aimLatched, bool knifeLatched);
  // (1.2.5, CoreInput.setMenu: menuChanged / carried) a key held across the switch to or from a game menu: a button that
  // only the new layout gives waits until it is let go
  bool menuChanged_ = false;
  // (1.2.5) the controller's keys held when the options opened or closed (Clear): not the game's until let go (B that
  // closed the options no longer goes back in the game's menu as well)
  std::set<int> padSuppressed_;
  std::uint16_t carried_ = 0, lastButtons_ = 0;
  float lookX_ = 0, lookY_ = 0;  // the mouse as the camera's C stick (-1..1)
  std::uint64_t lastMoveMs_ = 0;
  float wheelRest_ = 0;
  // MouseLookRate: the counts of the last 32 ms, as counts per 8 ms (a usual mouse's report)
  struct Count {
    std::uint64_t ms;
    float x, y;
  };
  std::vector<Count> counts_;
  std::uint64_t moveStart_ = 0;
  bool trigL_ = false, trigR_ = false, clickL_ = false, clickR_ = false;
  float menuU_ = 0.5f, menuV_ = 0.5f;
  bool menuPointer_ = false;
};

} // namespace re4desk
