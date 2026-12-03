// The desktop shell's input (input.h): the Android app's ActionMap.java, CoreInput.pad and the captured mouse of
// CoreActivity, with the same defaults and numbers.
#include "input.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace re4desk {
namespace {

// the GameCube button of each action (ActionMap.OUT) and the action a combination holds first (ActionMap.HOLD)
const std::uint16_t kOut[kActions] = {0,     0,      0,  0,     kGcA, kGcB, kGcR, kGcA, kGcB, kGcL, kGcA,
                                      kGcX, kGcY, kGcZ, kGcStart, 0,  0,    0,    0,    0,    0,    0};
const int kHold[kActions] = {-1, -1, -1, -1, -1, -1, -1, kAim, kAim, -1, kKnife, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};

// CoreInput's numbers
const float kMainRaw = 101.0f, kCRaw = 92.0f;                     // the sticks' range in the pad's values
const float kTriggerClick = 0.85f, kTriggerUnclick = 0.70f;       // the triggers' digital L / R
const float kLatchPress = 0.5f, kLatchRelease = 0.25f;            // a trigger as a mapped key
// CoreActivity's: radians of the aim per mouse count, the camera's C stick per count, the menu pointer per count
const float kMouseAimRadians = 0.0025f, kMouseLook = 0.05f, kMenuPointerStep = 0.0015f;
const std::uint64_t kReportMs = 8, kWindowMs = 32, kRestMs = 60;

// the keyboard's fixed keys (ActionMap.fixedKeyboardButton): the arrows the D-pad, Enter A, Backspace B
std::uint16_t fixedKeyboardButton(int key) {
  switch (key) {
  case SDL_SCANCODE_UP: return kGcUp;
  case SDL_SCANCODE_DOWN: return kGcDown;
  case SDL_SCANCODE_LEFT: return kGcLeft;
  case SDL_SCANCODE_RIGHT: return kGcRight;
  case SDL_SCANCODE_RETURN:
  case SDL_SCANCODE_KP_ENTER: return kGcA;
  case SDL_SCANCODE_BACKSPACE: return kGcB;
  default: return 0;
  }
}

int pad(SDL_GamepadButton b) { return kPadButton + static_cast<int>(b); }

int raw(float v, float range) { return static_cast<int>(std::lround(std::max(-1.0f, std::min(1.0f, v)) * range)); }

float axis(SDL_Gamepad *g, SDL_GamepadAxis a) { return static_cast<float>(SDL_GetGamepadAxis(g, a)) / 32767.0f; }

std::uint64_t nowMs() { return SDL_GetTicks(); }

// a controller stick after the dead zone and the range in percent (CoreInput.shape): within the dead zone at rest
// (round: a diagonal keeps its direction), from there to the range stretched to the whole way, beyond it fully pushed
void shape(float *x, float *y, int deadZone, int range) {
  if (deadZone <= 0 && range >= 100)
    return;
  const float dead = deadZone / 100.0f, full = range / 100.0f;
  const float m = std::sqrt(*x * *x + *y * *y);
  if (m <= dead) {
    *x = *y = 0;
    return;
  }
  const float k = std::min(1.0f, (m - dead) / (full - dead)) / m;
  *x *= k;
  *y *= k;
}

const float kFirePress = 0.5f, kFireRelease = 0.35f;  // the alternate controls' R2 as A (CoreInput.FIRE_PRESS)
const int kTriggerPressed = 31;                        // L or R held: a weapon or the knife ready (TRIGGER_PRESSED)

} // namespace

ActionMap ActionMap::Defaults(Kind kind) {
  ActionMap m;
  m.kind_ = kind;
  if (kind == kController) {
    // A action, B run, R2 aim, R2+A fire, R2+B reload, L2 knife, L2+A slash, X Ashley, Y inventory, R1 map,
    // START options, SELECT the app's menu (by position: A the lower face button, B the right one)
    const int a = pad(SDL_GAMEPAD_BUTTON_SOUTH), b = pad(SDL_GAMEPAD_BUTTON_EAST);
    m.keys_[kAction] = {a};
    m.keys_[kRun] = {b};
    m.keys_[kAim] = {kPadRightTrigger};
    m.keys_[kFire] = {kPadRightTrigger, a};
    m.keys_[kReload] = {kPadRightTrigger, b};
    m.keys_[kKnife] = {kPadLeftTrigger};
    m.keys_[kSlash] = {kPadLeftTrigger, a};
    m.keys_[kAshley] = {pad(SDL_GAMEPAD_BUTTON_WEST)};
    m.keys_[kInventory] = {pad(SDL_GAMEPAD_BUTTON_NORTH)};
    m.keys_[kMap] = {pad(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)};
    m.keys_[kOptions] = {pad(SDL_GAMEPAD_BUTTON_START)};
    m.keys_[kAppMenu] = {pad(SDL_GAMEPAD_BUTTON_BACK)};
  } else {
    // WASD move, E action, left Shift run, the right mouse button aims, right + left fire, right + R reload, C knife,
    // C + left slash, Q Ashley, Tab inventory, M map, Esc options, F1 the app's menu, I K J L the C stick
    m.keys_[kMoveForward] = {SDL_SCANCODE_W};
    m.keys_[kMoveBack] = {SDL_SCANCODE_S};
    m.keys_[kMoveLeft] = {SDL_SCANCODE_A};
    m.keys_[kMoveRight] = {SDL_SCANCODE_D};
    m.keys_[kAction] = {SDL_SCANCODE_E};
    m.keys_[kRun] = {SDL_SCANCODE_LSHIFT};
    m.keys_[kAim] = {kMouseRight};
    m.keys_[kFire] = {kMouseRight, kMouseLeft};
    m.keys_[kReload] = {kMouseRight, SDL_SCANCODE_R};
    m.keys_[kKnife] = {SDL_SCANCODE_C};
    m.keys_[kSlash] = {SDL_SCANCODE_C, kMouseLeft};
    m.keys_[kAshley] = {SDL_SCANCODE_Q};
    m.keys_[kInventory] = {SDL_SCANCODE_TAB};
    m.keys_[kMap] = {SDL_SCANCODE_M};
    m.keys_[kOptions] = {SDL_SCANCODE_ESCAPE};
    m.keys_[kAppMenu] = {SDL_SCANCODE_F1};
    m.keys_[kCUp] = {SDL_SCANCODE_I};
    m.keys_[kCDown] = {SDL_SCANCODE_K};
    m.keys_[kCLeft] = {SDL_SCANCODE_J};
    m.keys_[kCRight] = {SDL_SCANCODE_L};
  }
  return m;
}

std::uint16_t ActionMap::Buttons(const Held &held, bool aimLatched, bool knifeLatched) const {
  std::uint16_t out = 0;
  std::vector<int> taken;
  for (int a = 0; a < kActions; a++) {
    const std::vector<int> &k = keys_[a];
    if (kHold[a] < 0 || k.size() != 2)
      continue;
    const bool first = held(k[0]);
    const bool latched = kHold[a] == kAim ? aimLatched : kHold[a] == kKnife && knifeLatched;
    if (!first && !latched)
      continue;
    if (first)
      out |= kOut[kHold[a]];
    if (held(k[1])) {
      out |= kOut[a];
      taken.push_back(k[1]);
    }
  }
  for (int a = 0; a < kActions; a++) {
    const std::vector<int> &k = keys_[a];
    if (kHold[a] >= 0 || k.size() != 1 || !held(k[0]))
      continue;
    if (std::find(taken.begin(), taken.end(), k[0]) == taken.end())
      out |= kOut[a];
  }
  return out;
}

bool ActionMap::SecondOfHeld(int key, const Held &held, bool aimLatched, bool knifeLatched) const {
  for (int a = 0; a < kActions; a++) {
    const std::vector<int> &k = keys_[a];
    if (kHold[a] < 0 || k.size() != 2 || k[1] != key)
      continue;
    const bool latched = kHold[a] == kAim ? aimLatched : kHold[a] == kKnife && knifeLatched;
    if (latched || held(k[0]))
      return true;
  }
  return false;
}

void ActionMap::Stick(const Held &held, float *x, float *y) const {
  auto on = [&](int a) { return keys_[a].size() == 1 && held(keys_[a][0]); };
  float sx = (on(kMoveRight) ? 1.0f : 0.0f) - (on(kMoveLeft) ? 1.0f : 0.0f);
  float sy = (on(kMoveBack) ? 1.0f : 0.0f) - (on(kMoveForward) ? 1.0f : 0.0f);
  if (sx != 0 && sy != 0) {
    sx *= 0.70710677f;
    sy *= 0.70710677f;
  }
  *x = sx;
  *y = sy;
}

void ActionMap::CStick(const Held &held, float *x, float *y) const {
  auto on = [&](int a) { return keys_[a].size() == 1 && held(keys_[a][0]); };
  float sx = (on(kCRight) ? 1.0f : 0.0f) - (on(kCLeft) ? 1.0f : 0.0f);
  float sy = (on(kCDown) ? 1.0f : 0.0f) - (on(kCUp) ? 1.0f : 0.0f);
  if (sx != 0 && sy != 0) {
    sx *= 0.70710677f;
    sy *= 0.70710677f;
  }
  *x = sx;
  *y = sy;
}

std::string ActionMap::Save() const {
  std::string out;
  for (int a = 0; a < kActions; a++) {
    if (keys_[a].empty())
      continue;
    if (!out.empty())
      out += ';';
    out += std::to_string(a) + ':';
    for (size_t k = 0; k < keys_[a].size(); k++)
      out += (k ? "+" : "") + std::to_string(keys_[a][k]);
  }
  return out;
}

void ActionMap::Load(const std::string &saved) {
  if (saved.empty())
    return;
  std::array<std::vector<int>, kActions> keys;
  size_t start = 0;
  while (start < saved.size()) {
    size_t end = saved.find(';', start);
    if (end == std::string::npos)
      end = saved.size();
    const std::string item = saved.substr(start, end - start);
    const size_t colon = item.find(':');
    if (colon != std::string::npos) {
      const int a = std::atoi(item.substr(0, colon).c_str());
      if (a >= 0 && a < kActions) {
        size_t s = colon + 1;
        while (s < item.size()) {
          size_t e = item.find('+', s);
          if (e == std::string::npos)
            e = item.size();
          keys[a].push_back(std::atoi(item.substr(s, e - s).c_str()));
          s = e + 1;
        }
      }
    }
    start = end + 1;
  }
  keys_ = keys;
}

void Input::Clear() {
  keyboard_.clear();
  appMenuHeld_ = true;  // (a key still held from the options does not open them again)
  appMenuAsked_ = false;
  lookX_ = lookY_ = 0;
  counts_.clear();
  lastMoveMs_ = 0;
  wheelRest_ = 0;
  menuPointer_ = false;
  menuChanged_ = false;
  carried_ = lastButtons_ = 0;
  padSuppressed_.clear();
  if (pad_) {
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
      if (SDL_GetGamepadButton(pad_, static_cast<SDL_GamepadButton>(b)))
        padSuppressed_.insert(kPadButton + b);
    if (axis(pad_, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) >= kLatchPress)
      padSuppressed_.insert(kPadLeftTrigger);
    if (axis(pad_, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) >= kLatchPress)
      padSuppressed_.insert(kPadRightTrigger);
  }
}

Input::Input()
    : keyboardMap_(ActionMap::Defaults(ActionMap::kKeyboard)), padMap_(ActionMap::Defaults(ActionMap::kController)),
      keyboardDefault_(ActionMap::Defaults(ActionMap::kKeyboard)),
      padDefault_(ActionMap::Defaults(ActionMap::kController)) {}

bool Input::Event(const SDL_Event &e) {
  switch (e.type) {
  case SDL_EVENT_KEY_DOWN:
  case SDL_EVENT_KEY_UP:
    if (e.key.repeat)
      return true;
    if (e.type == SDL_EVENT_KEY_DOWN) {
      const int code = static_cast<int>(e.key.scancode);
      // "Quick weapon switch": the keyboard's 1..9 pick the case's 1st..9th weapon, unless the mapping uses the key
      if (quickWeapon && !menu_ && code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_9 && !keyUsed(code))
        re4_core_quick_weapon(101 + (code - SDL_SCANCODE_1), nullptr, 0, nullptr);
      // "Reload without aiming": the reload's own key (its last) while the aim's key is not held
      const std::vector<int> &reload = keyboardMap_.Keys(kReload);
      const std::vector<int> &aim = keyboardMap_.Keys(kAim);
      if (quickReload && !menu_ && !reload.empty() && reload.back() == code &&
          (aim.empty() || !keyboard_.count(aim.front())))
        re4_core_quick_reload();
      keyboard_.insert(code);
    } else {
      keyboard_.erase(static_cast<int>(e.key.scancode));
    }
    return true;
  case SDL_EVENT_MOUSE_BUTTON_DOWN:
  case SDL_EVENT_MOUSE_BUTTON_UP: {
    const int key = e.button.button == SDL_BUTTON_LEFT ? kMouseLeft : e.button.button == SDL_BUTTON_RIGHT ? kMouseRight
                    : e.button.button == SDL_BUTTON_MIDDLE ? kMouseMiddle : e.button.button == SDL_BUTTON_X1 ? kMouseBack
                    : kMouseForward;
    const bool down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
    if (down)
      keyboard_.insert(key);
    else
      keyboard_.erase(key);
    // in a game menu a left click chooses the entry under the pointer (runtime/mouse_menu.cpp)
    if (menu_ && down && key == kMouseLeft)
      re4_core_mouse_menu(menuU_, menuV_, 1);
    return true;
  }
  case SDL_EVENT_MOUSE_MOTION:
    mouseMoved(e.motion.xrel, e.motion.yrel);
    return true;
  case SDL_EVENT_MOUSE_WHEEL: {
    // whole notches to the core: the scope and the binoculars zoom by them (CoreInput.wheel)
    const float v = e.wheel.y;
    if (v == 0)
      return true;
    if (wheelRest_ * v < 0)
      wheelRest_ = 0;
    wheelRest_ += v;
    const int notches = static_cast<int>(wheelRest_ + (wheelRest_ > 0 ? 1e-3f : -1e-3f));
    wheelRest_ -= static_cast<float>(notches);
    if (notches)
      re4_core_zoom(notches);
    return true;
  }
  case SDL_EVENT_GAMEPAD_ADDED:
    if (!pad_)
      pad_ = SDL_OpenGamepad(e.gdevice.which);
    return true;
  case SDL_EVENT_GAMEPAD_REMOVED:
    if (pad_ && SDL_GetGamepadID(pad_) == e.gdevice.which) {
      SDL_CloseGamepad(pad_);
      pad_ = nullptr;
    }
    return true;
  default:
    return false;
  }
}

void Input::mouseMoved(float dx, float dy) {
  if (dx == 0 && dy == 0)
    return;
  const std::uint64_t ms = nowMs();
  if (menu_) {
    // the game's menu: the pointer moves its highlight (CoreActivity.menuPointer)
    if (!menuPointer_) {
      menuPointer_ = true;
      menuU_ = menuV_ = 0.5f;
    }
    const float step = kMenuPointerStep * mouseSensitivity;
    menuU_ = std::max(0.0f, std::min(1.0f, menuU_ + dx * step));
    menuV_ = std::max(0.0f, std::min(1.0f, menuV_ + dy * step * 4.0f / 3.0f));
    re4_core_mouse_menu(menuU_, menuV_, 0);
    return;
  }
  menuPointer_ = false;
  // the aim (and the binoculars' view) by the counts themselves (CoreInput.mouseAim: yaw positive left, pitch up)
  const float k = kMouseAimRadians * mouseSensitivity;
  re4_core_aim_turn(-dx * k, (invertVertical ? dy : -dy) * k);
  if (bodyTurn)
    re4_core_body_turn(-dx * k * bodyTurnSpeed);
  // the camera: the counts of the last 32 ms as counts per 8 ms (MouseLookRate), as the C stick
  if (lastMoveMs_ == 0 || ms - lastMoveMs_ > kRestMs || ms < lastMoveMs_) {
    counts_.clear();
    moveStart_ = ms;
  }
  lastMoveMs_ = ms;
  counts_.push_back(Count{ms, dx, dy});
  counts_.erase(std::remove_if(counts_.begin(), counts_.end(), [&](const Count &c) { return ms - c.ms >= kWindowMs; }),
                counts_.end());
  float sx = 0, sy = 0;
  for (const Count &c : counts_) {
    sx += c.x;
    sy += c.y;
  }
  const std::uint64_t span = std::max(kReportMs, std::min(kWindowMs, ms - moveStart_ + kReportMs));
  const float rate = static_cast<float>(kReportMs) / static_cast<float>(span);
  const float lookK = kMouseLook * mouseSensitivity;
  lookX_ = zoomView_ || bodyTurn ? 0 : std::max(-1.0f, std::min(1.0f, sx * rate * lookK));
  lookY_ = zoomView_ ? 0 : std::max(-1.0f, std::min(1.0f, sy * rate * lookK));
}

std::uint16_t Input::defaultButton(int key) const {
  return padDefault_.Buttons([key](int k) { return k == key; });
}

std::uint16_t Input::padButtons(const std::set<int> &held, bool aimLatched, bool knifeLatched) {
  const auto is = [&](int k) { return held.count(k) != 0; };
  if (!qte_)
    return padMap_.Buttons(is, aimLatched, knifeLatched);
  // (1.2.5, CoreInput.mappedButtons) a key whose default button the prompt shows gives that button alone (unless held
  // when the prompt came up); every other key keeps the mapping, so the mapped key of the action works as well
  std::uint16_t shown = 0;
  std::set<int> taken;
  for (int k : held) {
    if (qteOld_.count(k))
      continue;
    const std::uint16_t b = defaultButton(k) & qte_;
    if (!b)
      continue;
    shown |= b;
    taken.insert(k);
  }
  if (taken.empty())
    return padMap_.Buttons(is, aimLatched, knifeLatched);
  return padMap_.Buttons([&](int k) { return is(k) && !taken.count(k); }, aimLatched, knifeLatched) | shown;
}

bool Input::IsAppMenuButton(int b) const {
  for (int k : padMap_.Keys(kAppMenu))
    if (k == kPadButton + b)
      return true;
  return false;
}

bool Input::keyUsed(int key) const {
  for (int a = 0; a < kActions; a++)
    for (int k : keyboardMap_.Keys(a))
      if (k == key)
        return true;
  return false;
}

Re4CorePad Input::Pad(unsigned rumble, unsigned qte) {
  const bool menuNow = (rumble & 0x10) != 0;
  const bool menuSwitched = menuNow != menu_;
  if (menuSwitched) {
    menu_ = menuNow;
    menuPointer_ = false;
  }
  zoomView_ = (rumble & 0x40) != 0;
  // the mouse at rest: the camera's C stick back to the middle
  if (lastMoveMs_ && nowMs() - lastMoveMs_ > kRestMs)
    lookX_ = lookY_ = 0;

  // the controller: its held keys (the triggers past half way as L2 / R2), its sticks (dead zone, range) and triggers
  std::set<int> padHeld;
  float lx = 0, ly = 0, rx = 0, ry = 0, l2 = 0, r2 = 0;
  std::uint16_t hats = 0;
  if (pad_) {
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
      if (SDL_GetGamepadButton(pad_, static_cast<SDL_GamepadButton>(b)))
        padHeld.insert(kPadButton + b);
    l2 = std::max(0.0f, axis(pad_, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
    r2 = std::max(0.0f, axis(pad_, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
    trigL_ = l2 >= (trigL_ ? kLatchRelease : kLatchPress);
    trigR_ = r2 >= (trigR_ ? kLatchRelease : kLatchPress);
    if (trigL_)
      padHeld.insert(kPadLeftTrigger);
    if (trigR_)
      padHeld.insert(kPadRightTrigger);
    lx = axis(pad_, SDL_GAMEPAD_AXIS_LEFTX);
    ly = axis(pad_, SDL_GAMEPAD_AXIS_LEFTY);
    rx = axis(pad_, SDL_GAMEPAD_AXIS_RIGHTX);
    ry = axis(pad_, SDL_GAMEPAD_AXIS_RIGHTY);
    shape(&lx, &ly, deadZone, stickRange);
    shape(&rx, &ry, deadZone, stickRange);
    if (padHeld.count(pad(SDL_GAMEPAD_BUTTON_DPAD_UP))) hats |= kGcUp;
    if (padHeld.count(pad(SDL_GAMEPAD_BUTTON_DPAD_DOWN))) hats |= kGcDown;
    if (padHeld.count(pad(SDL_GAMEPAD_BUTTON_DPAD_LEFT))) hats |= kGcLeft;
    if (padHeld.count(pad(SDL_GAMEPAD_BUTTON_DPAD_RIGHT))) hats |= kGcRight;
  }
  // (1.2.5) the keys held when the options opened or closed wait until let go
  for (auto it = padSuppressed_.begin(); it != padSuppressed_.end();) {
    if (padHeld.erase(*it))
      ++it;
    else
      it = padSuppressed_.erase(it);
  }
  const auto padIs = [&](int k) { return padHeld.count(k) != 0; };
  // (1.2.5, CoreInput.setMenu) a key held at the switch to or from a game menu: the buttons the new layout adds wait
  if (menuSwitched)
    menuChanged_ = !keyboard_.empty() || !padHeld.empty();
  // (1.2.5, CoreInput.setQtePrompt) the quick-time prompt (bit 5 a prompt; its buttons from the core): the keys held as
  // it comes up keep their mapped meaning until let go
  {
    const unsigned q = (rumble & 0x20) ? qte & (kGcA | kGcB | kGcX | kGcY | kGcZ | kGcL | kGcR) : 0;
    if (q != qte_) {
      qteOld_.clear();
      if (q)
        qteOld_ = padHeld;
      qte_ = q;
    }
    for (auto it = qteOld_.begin(); it != qteOld_.end();)
      it = padHeld.count(*it) ? std::next(it) : qteOld_.erase(it);
  }
  // the alternate controls (CoreInput.layoutButton, not in a game menu): Y = Z, LB = L, RB = Y, LT = R, RT = A
  const bool alt = alternate && pad_ && !menu_;
  // a key that shows a button of the quick-time prompt (with the player's mapping) is the game's, never the app's
  const bool ownMap = !menu_ && !alt;
  const auto prompted = [&](int k) { return ownMap && qte_ && (defaultButton(k) & qte_) != 0; };
  {
    // (1.2.5) "App menu" on the player's key while playing; in the game's menus (and with the alternate controls) on
    // SELECT, and on the player's key when its default gives no game button (CoreInput.appFunctionOf)
    bool appNow = false;
    for (int k : (ownMap ? padMap_ : padDefault_).Keys(kAppMenu))
      appNow |= padIs(k) && !prompted(k);
    if (menu_ && !alternate)
      for (int k : padMap_.Keys(kAppMenu))
        appNow |= padIs(k) && defaultButton(k) == 0;
    if (appNow && !appMenuHeld_)
      appMenuAsked_ = true;
    appMenuHeld_ = appNow;
  }
  std::uint16_t padBits = 0;
  float padL = 0, padR = 0, fireR2 = 0;
  if (alt) {
    if (padIs(pad(SDL_GAMEPAD_BUTTON_SOUTH))) padBits |= kGcA;
    if (padIs(pad(SDL_GAMEPAD_BUTTON_EAST))) padBits |= kGcB;
    if (padIs(pad(SDL_GAMEPAD_BUTTON_WEST))) padBits |= kGcX;
    if (padIs(pad(SDL_GAMEPAD_BUTTON_NORTH))) padBits |= kGcZ;
    if (padIs(pad(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER))) padBits |= kGcY;
    if (padIs(pad(SDL_GAMEPAD_BUTTON_START))) padBits |= kGcStart;
    padL = padIs(pad(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)) ? 1.0f : 0.0f;
    padR = l2;
    fireR2 = r2;
  } else {
    // (1.2.5) every controller button but the D-pad can be mapped: the player's layout while playing, the default one
    // in the game's menus and sub-screens (A confirms, B goes back), as the keyboard's
    padBits = menu_ ? padDefault_.Buttons(padIs) : padButtons(padHeld, false, false);
  }
  // the keyboard and the mouse: the player's mapping while playing, the default in the game's menus
  const ActionMap &keys = menu_ ? keyboardDefault_ : keyboardMap_;
  const auto held = [&](int k) { return keyboard_.count(k) != 0; };
  std::uint16_t keyBits = keys.Buttons(held);
  if (padBits & kGcL) padL = 1.0f;
  if (padBits & kGcR) padR = 1.0f;
  if (keyBits & kGcL) padL = 1.0f;
  if (keyBits & kGcR) padR = 1.0f;
  // the PC checks (1.2.4, the aim curve): RE4_TEST_AIM_STICK="X,Y,FROM,TO" a controller's left stick held at X, Y (-1..1,
  // y down) with R held, from FROM to TO seconds after the first Pad (scripted windows take no real controller)
  {
    static float testX = 0, testY = 0, testFrom = -1, testTo = -1;
    static std::uint64_t testStart = 0;
    static const bool test = [] {
      const char *e = std::getenv("RE4_TEST_AIM_STICK");
      return e && std::sscanf(e, "%f,%f,%f,%f", &testX, &testY, &testFrom, &testTo) == 4;
    }();
    if (test) {
      const std::uint64_t now = SDL_GetTicksNS();
      if (!testStart)
        testStart = now;
      const double t = static_cast<double>(now - testStart) / 1e9;
      if (t >= testFrom && t < testTo && !menu_) {
        lx = testX;
        ly = testY;
        padR = 1.0f;
      }
    }
  }
  // "Latch L and R": a press holds L or R until the next press; a latched one holds its combinations
  if (latchLR && !menu_) {
    const bool downL = padL >= (pressedL_ ? kLatchRelease : kLatchPress);
    const bool downR = padR >= (pressedR_ ? kLatchRelease : kLatchPress);
    if (downL && !pressedL_) latchedL_ = !latchedL_;
    if (downR && !pressedR_) latchedR_ = !latchedR_;
    pressedL_ = downL;
    pressedR_ = downR;
    padL = latchedL_ ? 1.0f : 0.0f;
    padR = latchedR_ ? 1.0f : 0.0f;
    if (!alt)
      padBits = padButtons(padHeld, latchedR_, latchedL_);
    keyBits = keys.Buttons(held, latchedR_, latchedL_);
  } else {
    latchedL_ = latchedR_ = pressedL_ = pressedR_ = false;
  }
  for (int k : keyboard_)
    keyBits |= fixedKeyboardButton(k);
  bool padB = ((padBits | keyBits) & kGcB) != 0;
  // "Latch B": a press holds B (Leon keeps running) until the next
  if (latchB && !menu_) {
    if (padB && !pressedB_) latchedB_ = !latchedB_;
    pressedB_ = padB;
    padB = latchedB_;
  } else {
    latchedB_ = pressedB_ = false;
  }
  // L or R held: a weapon or the knife ready; then the right stick aims (the alternate controls, "Controller aim with:
  // Right Stick"), the left stick's up and down is the C stick (the scope's and the binoculars' zoom) and, with "Move
  // and aim", the left stick and the move keys walk Leon (re4_core_move_aim)
  const bool weaponReady = std::lround(padL * 255.0f) >= kTriggerPressed || std::lround(padR * 255.0f) >= kTriggerPressed;
  const bool rightAim = weaponReady && !menu_ && (alt || controllerAimRight);
  const bool moving = weaponReady && !menu_ && moveAim;
  // (1.2.2) "Turn Leon with mouse": the controller's right stick sideways turns Leon while no weapon is ready (its up
  // and down stays the camera's; StickTurn turns him)
  stickTurn_ = 0;
  if (bodyTurn && pad_ && !weaponReady && !menu_) {
    stickTurn_ = -rx * kStickTurnRadians;
    rx = 0;
  }
  float mvX = 0, mvY = 0;
  if (rightAim && pad_) {
    if (moving) {
      mvX = lx;
      mvY = ly;
    }
    const float leftY = ly;
    lx = rx;
    ly = ry;
    rx = 0;
    ry = leftY;
  }
  float kx, ky, cx, cy;
  keys.Stick(held, &kx, &ky);
  keys.CStick(held, &cx, &cy);
  if (moving) {
    // the move keys walk Leon, the mouse aims
    if (kx * kx + ky * ky > mvX * mvX + mvY * mvY) {
      mvX = kx;
      mvY = ky;
    }
    kx = ky = 0;
  }
  if (kx * kx + ky * ky > lx * lx + ly * ly) {
    lx = kx;
    ly = ky;
  }
  // (1.2.4) "Aim curve": the stick that aims (the main stick: the left, or the right one moved there), while a weapon
  // or the knife is ready and no menu shows (CoreInput.pad)
  if (aimCurve && weaponReady && !menu_)
    AimCurve(&lx, &ly);
  float mx = lookX_, my = lookY_;
  if (cx != 0 || cy != 0) {  // the C stick's keys win over the mouse
    mx = cx;
    my = cy;
  }
  if (mx * mx + my * my > rx * rx + ry * ry) {
    rx = mx;
    ry = my;
  }
  const float moveX = moving ? mvX : 0, moveY = moving ? -mvY : 0;
  if (moveX != sentMoveX_ || moveY != sentMoveY_) {
    re4_core_move_aim(moveX, moveY);
    sentMoveX_ = moveX;
    sentMoveY_ = moveY;
  }
  // the quick weapon switch's "Next weapon" / "Previous weapon" (the core refuses when it is off)
  // (1.2.2) not a key that is the second of a held combination now (reload on aim + the next weapon's key)
  bool nextNow = false, prevNow = false;
  const bool aimL = latchLR && latchedR_, knifeL = latchLR && latchedL_;
  auto keyOn = [&](int k) { return held(k) && !keyboardMap_.SecondOfHeld(k, held, aimL, knifeL); };
  auto padOn = [&](int k) { return padIs(k) && !prompted(k) && !padMap_.SecondOfHeld(k, padIs, aimL, knifeL); };
  for (int k : keyboardMap_.Keys(kNextWeapon)) nextNow |= keyOn(k);
  for (int k : padMap_.Keys(kNextWeapon)) nextNow |= padOn(k);
  for (int k : keyboardMap_.Keys(kPrevWeapon)) prevNow |= keyOn(k);
  for (int k : padMap_.Keys(kPrevWeapon)) prevNow |= padOn(k);
  if (!menu_ && nextNow && !nextHeld_) re4_core_quick_weapon(1, nullptr, 0, nullptr);
  if (!menu_ && prevNow && !prevHeld_) re4_core_quick_weapon(-1, nullptr, 0, nullptr);
  nextHeld_ = nextNow;
  prevHeld_ = prevNow;

  std::uint16_t buttons = hats;
  const std::uint16_t mapped = padBits | keyBits;
  buttons |= mapped & ~(kGcL | kGcR | kGcB);
  if (padB)
    buttons |= kGcB;
  // the alternate controls' R2 as A
  fire_ = alt && fireR2 >= (fire_ ? kFireRelease : kFirePress);
  if (fire_)
    buttons |= kGcA;
  // L and R as the GameCube's analog triggers (the game reads the analog value); digital only at the end stop
  const float lt = padL, rt = padR;
  clickL_ = lt >= (clickL_ ? kTriggerUnclick : kTriggerClick);
  clickR_ = rt >= (clickR_ ? kTriggerUnclick : kTriggerClick);
  if (clickL_)
    buttons |= kGcL;
  if (clickR_)
    buttons |= kGcR;
  // (1.2.5, CoreInput.pad: carried) after a switch with a key held: the buttons new since the frame before wait until
  // let go (into the game the held actions A, B, L, R go on)
  if (menuChanged_) {
    carried_ = buttons & ~lastButtons_;
    if (!menu_)
      carried_ &= ~(kGcA | kGcB | kGcL | kGcR);
    menuChanged_ = false;
  }
  carried_ &= buttons;
  buttons &= ~carried_;
  lastButtons_ = buttons;
  Re4CorePad p{};
  p.buttons = buttons;
  p.stickX = static_cast<int8_t>(raw(lx, kMainRaw));
  p.stickY = static_cast<int8_t>(raw(-ly, kMainRaw));
  p.substickX = static_cast<int8_t>(raw(rx, kCRaw));
  p.substickY = static_cast<int8_t>(raw(-ry, kCRaw));
  p.triggerL = static_cast<uint8_t>(std::lround(lt * 255.0f));
  p.triggerR = static_cast<uint8_t>(std::lround(rt * 255.0f));
  return p;
}

void Input::AimCurve(float *x, float *y) {
  constexpr float kDead = 15.0f, kMax = 72.0f, kXY = 40.0f, kPower = 2.0f;
  const float rawX = std::fabs(*x) * kMainRaw, rawY = std::fabs(*y) * kMainRaw;
  const float ax = std::max(0.0f, std::round(rawX) - kDead), ay = std::max(0.0f, std::round(rawY) - kDead);
  const float length = std::sqrt(ax * ax + ay * ay);
  if (!(length > 0.0f))
    return;
  // the octagon's edge in this direction: kXY * major + (kMax - kXY) * minor = kXY * kMax
  const float major = std::max(ax, ay) / length, minor = std::min(ax, ay) / length;
  const float edge = kXY * kMax / (kXY * major + (kMax - kXY) * minor);
  if (length >= edge)
    return;
  const float curved = std::max(1.0f, edge * std::pow(length / edge, kPower));
  const float k = curved / length;
  const float sx = *x < 0 ? -1.0f : *x > 0 ? 1.0f : 0.0f, sy = *y < 0 ? -1.0f : *y > 0 ? 1.0f : 0.0f;
  *x = sx * (ax > 0.0f ? ax * k + kDead : rawX) / kMainRaw;
  *y = sy * (ay > 0.0f ? ay * k + kDead : rawY) / kMainRaw;
}

void Input::StickTurn(bool allowed) {
  const std::uint64_t now = SDL_GetTicksNS();
  if (allowed && stickTurn_ != 0 && stickTurnAt_ != 0 && now > stickTurnAt_) {
    const float dt = std::min(0.05f, static_cast<float>(now - stickTurnAt_) / 1e9f);
    re4_core_body_turn(stickTurn_ * dt * bodyTurnSpeed);
  }
  stickTurnAt_ = now;
}

} // namespace re4desk
