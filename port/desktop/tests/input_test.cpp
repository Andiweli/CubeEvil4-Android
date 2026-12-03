// The desktop shell's button mapping against the Android app's rules (ActionMap.java, its host tests
// tests/ActionMapTests.java): the defaults and the two-key combinations. Run: input_test.exe (exit 0 = all fine).
#include "input.h"

#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <set>
#include <utility>

using namespace re4desk;

static int gFailed;

static void expect(const char *what, std::uint16_t got, std::uint16_t want) {
  if (got != want) {
    std::printf("FAIL %s: 0x%04x, expected 0x%04x\n", what, got, want);
    gFailed++;
  } else {
    std::printf("ok   %s\n", what);
  }
}

static std::uint16_t press(const ActionMap &m, std::initializer_list<int> keys) {
  std::set<int> held(keys);
  return m.Buttons([&](int k) { return held.count(k) != 0; });
}

int main() {
  const ActionMap kb = ActionMap::Defaults(ActionMap::kKeyboard);
  expect("keyboard E = A", press(kb, {SDL_SCANCODE_E}), kGcA);
  expect("keyboard Shift = B", press(kb, {SDL_SCANCODE_LSHIFT}), kGcB);
  expect("right mouse = R (aim)", press(kb, {kMouseRight}), kGcR);
  expect("right + left mouse = R + A (fire)", press(kb, {kMouseRight, kMouseLeft}), kGcR | kGcA);
  expect("left mouse alone = nothing", press(kb, {kMouseLeft}), 0);
  expect("right mouse + R = R + B (reload)", press(kb, {kMouseRight, SDL_SCANCODE_R}), kGcR | kGcB);
  expect("C = L (knife)", press(kb, {SDL_SCANCODE_C}), kGcL);
  expect("C + left mouse = L + A (slash)", press(kb, {SDL_SCANCODE_C, kMouseLeft}), kGcL | kGcA);
  expect("Q = X (Ashley)", press(kb, {SDL_SCANCODE_Q}), kGcX);
  expect("Tab = Y (inventory)", press(kb, {SDL_SCANCODE_TAB}), kGcY);
  expect("M = Z (map)", press(kb, {SDL_SCANCODE_M}), kGcZ);
  expect("Esc = START", press(kb, {SDL_SCANCODE_ESCAPE}), kGcStart);
  float x, y;
  std::set<int> wd = {SDL_SCANCODE_W, SDL_SCANCODE_D};
  kb.Stick([&](int k) { return wd.count(k) != 0; }, &x, &y);
  expect("W + D = up right, diagonal of length 1", (x > 0.70f && x < 0.71f && y < -0.70f && y > -0.71f) ? 1 : 0, 1);

  const ActionMap pad = ActionMap::Defaults(ActionMap::kController);
  const int a = kPadButton + SDL_GAMEPAD_BUTTON_SOUTH, b = kPadButton + SDL_GAMEPAD_BUTTON_EAST;
  expect("controller A = A", press(pad, {a}), kGcA);
  expect("controller B = B", press(pad, {b}), kGcB);
  expect("R2 = R (aim)", press(pad, {kPadRightTrigger}), kGcR);
  expect("R2 + A = R + A (fire)", press(pad, {kPadRightTrigger, a}), kGcR | kGcA);
  expect("R2 + B = R + B (reload), not run as well", press(pad, {kPadRightTrigger, b}), kGcR | kGcB);
  expect("L2 + A = L + A (slash)", press(pad, {kPadLeftTrigger, a}), kGcL | kGcA);
  expect("X = X (Ashley)", press(pad, {kPadButton + SDL_GAMEPAD_BUTTON_WEST}), kGcX);
  expect("Y = Y (inventory)", press(pad, {kPadButton + SDL_GAMEPAD_BUTTON_NORTH}), kGcY);
  expect("R1 = Z (map)", press(pad, {kPadButton + SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER}), kGcZ);
  expect("START = START", press(pad, {kPadButton + SDL_GAMEPAD_BUTTON_START}), kGcStart);
  // (1.2.2) the second key of a held combination is that combination's (not the next weapon's on the same key)
  std::set<int> aimHeld = {kPadRightTrigger};
  auto aimOn = [&](int k) { return aimHeld.count(k) != 0; };
  auto none = [](int) { return false; };
  expect("B with R2 held: reload's second key", pad.SecondOfHeld(b, aimOn, false, false) ? 1 : 0, 1);
  expect("B alone: no combination's", pad.SecondOfHeld(b, none, false, false) ? 1 : 0, 0);
  expect("B with aim latched: reload's second key", pad.SecondOfHeld(b, none, true, false) ? 1 : 0, 1);
  expect("A with the knife latched: slash's second key", pad.SecondOfHeld(a, none, false, true) ? 1 : 0, 1);
  expect("Q with right mouse held: no combination's", kb.SecondOfHeld(SDL_SCANCODE_Q, [](int k) { return k == kMouseRight; },
                                                                     false, false) ? 1 : 0, 0);
  // (1.2.5) every controller button but the D-pad can be mapped: "Action" moved onto X (the options swap Ashley onto A);
  // fire stays aim + A, and A alone is Ashley's now
  ActionMap moved = ActionMap::Defaults(ActionMap::kController);
  moved.Load("4:131074;5:131073;6:131329;7:131329+131072;8:131329+131073;9:131328;10:131328+131072;11:131072;12:131075;"
             "13:131082;14:131078;15:131076");
  const int padX = kPadButton + SDL_GAMEPAD_BUTTON_WEST;
  expect("mapped: X = A (action)", press(moved, {padX}), kGcA);
  expect("mapped: A = X (Ashley)", press(moved, {a}), kGcX);
  expect("mapped: R2 + A = R + A (fire), not Ashley", press(moved, {kPadRightTrigger, a}), kGcR | kGcA);
  expect("mapped: B = B", press(moved, {b}), kGcB);
  ActionMap again = ActionMap::Defaults(ActionMap::kController);
  again.Load(pad.Save());
  expect("defaults saved and loaded: the same text", again.Save() == pad.Save() ? 1 : 0, 1);
  // (1.2.4) "Aim curve" (CoreInput.aimCurve, AimCurveTest): the raw values the pad gets (x 101, rounded)
  auto curved = [](float x, float y) {
    Input::AimCurve(&x, &y);
    return std::pair<int, int>(static_cast<int>(std::lround(x * 101.0f)), static_cast<int>(std::lround(y * 101.0f)));
  };
  expect("aim curve: half up 51 -> 33", curved(0.0f, 51.0f / 101.0f).second, 33);
  expect("aim curve: half down keeps the sign", static_cast<std::uint16_t>(-curved(0.0f, -51.0f / 101.0f).second), 33);
  expect("aim curve: full push stays", curved(1.0f, 0.0f).first, 101);
  expect("aim curve: dead zone stays", curved(10.0f / 101.0f, 0.0f).first, 10);
  expect("aim curve: just past the dead zone 16 stays 16", curved(16.0f / 101.0f, 0.0f).first, 16);
  expect("aim curve: the edge 87 stays", curved(87.0f / 101.0f, 0.0f).first, 87);
  std::printf("%s (%d failed)\n", gFailed ? "SOME FAILED" : "all passed", gFailed);
  return gFailed ? 1 : 0;
}
