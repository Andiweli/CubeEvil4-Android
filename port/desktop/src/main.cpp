// CubeEvil4 for Windows (since 29.11.2026, port/docs/windows-port.md): a window with the game's picture (the app's
// Vulkan renderer), its sound, controllers, keyboard and mouse, and the menus (src/ui.cpp, Dear ImGui): the setup at
// the first start (the player's disc images, the data folder, the memory card), the options over the paused game
// (F1, or SELECT on the controller). The game core (libre4_main.dll and the module libraries in modules\) runs in
// this process, as in the Android app (port/whole/runtime/re4_core.h).
//
//   CubeEvil4.exe [--data FOLDER] [--scale N] [--size WxH] [--fullscreen] [--mute] [--shot FRAMES FILE.bmp]...
//   CubeEvil4.exe [--data FOLDER] --import-disc N IMAGE    imports disc N (ISO, GCM or RVZ), then ends
//
// The data folder: %APPDATA%\CubeEvil4 by default, beside the exe when settings.ini is there (portable), or the one
// the setup chose (src/settings.h); --data overrides it (the PC checks: imported discs or their disc0\ layout).
// --shot: after FRAMES pictures, the game's picture (the display copy) into FILE.bmp; the run ends after the last
// shot (the PC checks; no setup, no menus).
// Keys: F1 / SELECT the options, Alt+Enter / F11 full screen; the game's keys as in the app (src/input.cpp).
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "disc_import.h"
#include "display_pacing.h"
#include "gx_auto_level.h"
#include "gx_core.h"
#include "hud_sensors.h"
#include "picture_cadence.h"
#include "input.h"
#include "minimap.h"
#include "minimap_view.h"
#include "photo.h"
#include "re4_core.h"
#include "re4_gx_frame.h"
#include "settings.h"
#include "text.h"
#include "vblank.h"
#include "ui.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <fcntl.h>
#include <stdlib.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

extern "C" void re4_log_file(const char *path);  // runtime/log.cpp
extern "C" void re4_desktop_log(const char *tag, const char *text);
extern "C" int re4_desktop_log_tail(char *out, int size);

namespace {

// The PC checks (1.2.5, the free controller buttons; the project owner has no controller on Windows):
// RE4_TEST_VPAD="NAME@FROM-TO[,NAME@FROM-TO...]" attaches SDL's virtual controller and holds the button NAME (A B X Y
// LB RB LT RT START BACK L3 R3 UP DOWN LEFT RIGHT, the left stick LSUP LSDOWN LSLEFT LSRIGHT; A the lower face
// button) from FROM to TO seconds after the start.
// The presses go the controller's whole way: events, the options, the mapping, the pad.
struct TestPad {
  SDL_Joystick *joy = nullptr;
  struct Hold {
    int button = -1, axis = -1, sign = 1;
    double from = 0, to = 0;
  };
  std::vector<Hold> holds;
  void Start() {
    const char *e = std::getenv("RE4_TEST_VPAD");
    if (!e || !*e)
      return;
    static const struct {
      const char *name;
      int button, axis;
    } names[] = {{"A", SDL_GAMEPAD_BUTTON_SOUTH, -1}, {"B", SDL_GAMEPAD_BUTTON_EAST, -1},
                 {"X", SDL_GAMEPAD_BUTTON_WEST, -1}, {"Y", SDL_GAMEPAD_BUTTON_NORTH, -1},
                 {"LB", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, -1}, {"RB", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, -1},
                 {"LT", -1, SDL_GAMEPAD_AXIS_LEFT_TRIGGER}, {"RT", -1, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER},
                 {"START", SDL_GAMEPAD_BUTTON_START, -1}, {"BACK", SDL_GAMEPAD_BUTTON_BACK, -1},
                 {"L3", SDL_GAMEPAD_BUTTON_LEFT_STICK, -1}, {"R3", SDL_GAMEPAD_BUTTON_RIGHT_STICK, -1},
                 {"UP", SDL_GAMEPAD_BUTTON_DPAD_UP, -1}, {"DOWN", SDL_GAMEPAD_BUTTON_DPAD_DOWN, -1},
                 {"LEFT", SDL_GAMEPAD_BUTTON_DPAD_LEFT, -1}, {"RIGHT", SDL_GAMEPAD_BUTTON_DPAD_RIGHT, -1},
                 // the left stick pushed fully: up, down, left, right
                 {"LSUP", -2, SDL_GAMEPAD_AXIS_LEFTY}, {"LSDOWN", -1, SDL_GAMEPAD_AXIS_LEFTY},
                 {"LSLEFT", -2, SDL_GAMEPAD_AXIS_LEFTX}, {"LSRIGHT", -1, SDL_GAMEPAD_AXIS_LEFTX}};
    std::string list = e;
    size_t start = 0;
    while (start < list.size()) {
      size_t end = list.find(',', start);
      if (end == std::string::npos)
        end = list.size();
      const std::string item = list.substr(start, end - start);
      start = end + 1;
      const size_t at = item.find('@');
      Hold h;
      if (at == std::string::npos || std::sscanf(item.c_str() + at + 1, "%lf-%lf", &h.from, &h.to) != 2)
        continue;
      for (const auto &n : names)
        if (item.compare(0, at, n.name) == 0 && std::strlen(n.name) == at) {
          h.button = n.button < 0 ? -1 : n.button;
          h.axis = n.axis;
          h.sign = n.button == -2 ? -1 : 1;
        }
      if (h.button >= 0 || h.axis >= 0)
        holds.push_back(h);
    }
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    d.name = "CubeEvil4 test controller";
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
    joy = id ? SDL_OpenJoystick(id) : nullptr;
  }
  void Tick() {
    if (!joy)
      return;
    const double t = static_cast<double>(SDL_GetTicks()) / 1000.0;
    // a button held by any of its entries
    bool down[SDL_GAMEPAD_BUTTON_COUNT] = {}, axis[SDL_GAMEPAD_AXIS_COUNT] = {};
    int stick[2] = {0, 0};
    for (const Hold &h : holds) {
      const bool on = t >= h.from && t < h.to;
      if (h.button >= 0)
        down[h.button] |= on;
      else if (h.axis == SDL_GAMEPAD_AXIS_LEFTX || h.axis == SDL_GAMEPAD_AXIS_LEFTY)
        stick[h.axis] += on ? h.sign : 0;
      else
        axis[h.axis] |= on;
    }
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
      SDL_SetJoystickVirtualButton(joy, b, down[b]);
    for (int a = 0; a < 2; a++)
      SDL_SetJoystickVirtualAxis(joy, a, stick[a] < 0 ? -32768 : stick[a] > 0 ? 32767 : 0);
    SDL_SetJoystickVirtualAxis(joy, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, axis[SDL_GAMEPAD_AXIS_LEFT_TRIGGER] ? 32767 : -32768);
    SDL_SetJoystickVirtualAxis(joy, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, axis[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] ? 32767 : -32768);
  }
};
TestPad gTestPad;

std::mutex gLogLock;
FILE *gLogFile;
std::string gLogTail;  // the last lines, for the error report

std::string exeDir() {
#ifdef _WIN32
  wchar_t wide[MAX_PATH];
  DWORD n = GetModuleFileNameW(nullptr, wide, MAX_PATH);
  char path[MAX_PATH * 3] = "";
  if (n)
    WideCharToMultiByte(CP_UTF8, 0, wide, static_cast<int>(n), path, sizeof(path) - 1, nullptr, nullptr);
  std::string s = path;
  std::replace(s.begin(), s.end(), '\\', '/');
  const size_t slash = s.rfind('/');
  return slash == std::string::npos ? std::string(".") : s.substr(0, slash);
#else
  return ".";
#endif
}

FILE *openUtf8(const std::string &path, const char *mode) {
#ifdef _WIN32
  const int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
  std::wstring w(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, w.data(), n);
  std::wstring m(mode, mode + std::strlen(mode));
  return _wfopen(w.c_str(), m.c_str());
#else
  return std::fopen(path.c_str(), mode);
#endif
}

[[noreturn]] void quit(int code) {
  // the game's static destructors must not run (as on the GameCube, where the game never ends)
  std::fflush(nullptr);
#ifdef _WIN32
  TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
#endif
  std::_Exit(code);
}

void fatal(const char *what) {
  re4_desktop_log("shell", what);
  SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "CubeEvil4", what, nullptr);
  quit(1);
}

// --- sound: the core's 32 kHz stereo into an SDL stream (SDL resamples to the device) -----------------------------

void SDLCALL feedAudio(void *, SDL_AudioStream *stream, int additional, int) {
  static std::vector<int16_t> buffer;
  const int frames = additional / 4;
  if (frames <= 0)
    return;
  buffer.resize(static_cast<size_t>(frames) * 2);
  re4_core_audio(buffer.data(), frames);
  SDL_PutAudioStreamData(stream, buffer.data(), frames * 4);
}

// --- the picture's box in the window: the app's picture formats (core_mode.cpp drawGx) -----------------------------
// 0 "16:9": the rows 56..391 of 448 (the game's letterboxed part) in a 16:9 box; 2 "Stretched": those over the whole
// window; 1 "4:3 (GC)": all rows in a 4:3 frame of 480 lines; 3 "4:3": all 448 rows in an exact 4:3 box, the game's
// bars left out while playing; 5 "Native": the window's own aspect (minimap_view.h)

struct PictureState {
  int letterbox = -1, aspect3d = -1;
  re4mm::HudLayout hud{-1, -1, -1, -1};
};

// the minimap (the options' Graphics page): drawn by the renderer over each picture (SetOverlay before Present)
re4desk::Minimap gMinimap;

// (1.2.2, 1.2.3) 60 FPS on a monitor faster than 60 Hz: display_pacing.h (DisplayPacing) and vblank.h

void present(re4gx::GxRenderer &gx, PictureState &sent, int format, int width, int height, unsigned xh) {
  const bool xfbWide = gx.XfbWide();
  const re4mm::NativeView native = re4mm::Native(width, height, xfbWide);
  const int noBars = format == 3 || (format == 5 && native.mode == -1) ? 1 : 0;
  if (noBars != sent.letterbox) {
    re4_core_set_letterbox(noBars);
    sent.letterbox = noBars;
  }
  const int aspect3d = format == 5 ? re4mm::NativeAspect3d(width, height) : 0;
  if (aspect3d != sent.aspect3d) {
    re4_core_set_view_aspect(aspect3d);
    sent.aspect3d = aspect3d;
  }
  const re4mm::HudLayout hud = re4mm::Hud(format, width, height, native);
  if (hud.top != sent.hud.top || hud.bottom != sent.hud.bottom || hud.stretch != sent.hud.stretch ||
      hud.flags != sent.hud.flags) {
    re4_core_set_hud_layout(hud.top | hud.bottom << 16, hud.stretch, hud.flags);
    sent.hud = hud;
  }
  const bool crop = !(format == 3 || format == 1);
  if (format == 5)
    gx.SetShownRows(native.top, native.top + native.rows);
  else
    gx.SetShownRows(crop ? 56 : 0, crop ? 392 : 1 << 16);
  gx.SetWiden(1.0f);
  re4gx::GxOverlay map;
  if (!gMinimap.Build(format, width, height, xh, xfbWide, &map))
    map = re4gx::GxOverlay();
  gx.SetOverlay(map);
  if (format == 5) {
    const unsigned top = xh * static_cast<unsigned>(native.top) / 448,
                   rows = xh * static_cast<unsigned>(native.rows) / 448;
    gx.Present(native.pic.x, native.pic.y, native.pic.w, native.pic.h, top, rows);
  } else if (format == 3) {
    int boxW = width, boxH = static_cast<int>(width * 3.0 / 4.0 + 0.5);
    if (boxH > height) {
      boxH = height;
      boxW = static_cast<int>(height * 4.0 / 3.0 + 0.5);
    }
    gx.Present((width - boxW) / 2, (height - boxH) / 2, boxW, boxH);
  } else if (format == 1) {
    int boxW = width, boxH = width * 3 / 4;
    if (boxH > height) {
      boxH = height;
      boxW = height * 4 / 3;
    }
    const int picH = boxH * static_cast<int>(xh) / 480;
    gx.Present((width - boxW) / 2, (height - picH) / 2, boxW, picH);
  } else {
    const unsigned top = xh * 56 / 448, rows = xh * 336 / 448;
    int boxW = width, boxH = width * 9 / 16;
    if (format == 2) {
      boxH = height;
    } else if (boxH > height) {
      boxH = height;
      boxW = height * 16 / 9;
    }
    gx.Present((width - boxW) / 2, (height - boxH) / 2, boxW, boxH, top, rows);
  }
}

} // namespace

extern "C" void re4_desktop_log(const char *tag, const char *text) {
  std::lock_guard<std::mutex> lock(gLogLock);
  std::fprintf(stderr, "[%s] %s\n", tag, text);
  if (gLogFile) {
    std::fprintf(gLogFile, "[%s] %s\n", tag, text);
    std::fflush(gLogFile);
  }
  gLogTail += std::string("[") + tag + "] " + text + "\r\n";
  if (gLogTail.size() > 192 * 1024)
    gLogTail.erase(0, gLogTail.size() - 128 * 1024);
}

extern "C" int re4_desktop_log_tail(char *out, int size) {
  std::lock_guard<std::mutex> lock(gLogLock);
  if (!out || size <= 0)
    return 0;
  const size_t n = std::min(gLogTail.size(), static_cast<size_t>(size));
  std::memcpy(out, gLogTail.data() + (gLogTail.size() - n), n);
  return static_cast<int>(n);
}

int main(int argc, char **argv) {
#ifdef _WIN32
  // files open binary: the RVZ reader (the app's disc_rvz.cpp) opens with open(), which is text mode by default
  // here (line ends and ^Z changed in the read data: "The RVZ file is damaged"); as the language pack tool does
  _set_fmode(_O_BINARY);
#endif
  std::string data, size;
  int scaleArg = 0;
  bool fullscreenArg = false, mute = false;
  int importNumber = 0;
  std::string importImage;
  std::vector<std::pair<unsigned, std::string>> shots;
  for (int i = 1; i < argc; i++) {
    if (!std::strcmp(argv[i], "--data") && i + 1 < argc)
      data = argv[++i];
    else if (!std::strcmp(argv[i], "--scale") && i + 1 < argc)
      scaleArg = std::max(1, std::min(6, std::atoi(argv[++i])));
    else if (!std::strcmp(argv[i], "--size") && i + 1 < argc)
      size = argv[++i];
    else if (!std::strcmp(argv[i], "--fullscreen"))
      fullscreenArg = true;
    else if (!std::strcmp(argv[i], "--import-disc") && i + 2 < argc) {
      importNumber = std::atoi(argv[i + 1]);
      importImage = argv[i + 2];
      i += 2;
    } else if (!std::strcmp(argv[i], "--mute"))
      mute = true;
    else if (!std::strcmp(argv[i], "--shot") && i + 2 < argc) {
      const unsigned at = static_cast<unsigned>(std::atoi(argv[i + 1]));
      shots.emplace_back(at, argv[i + 2]);
      i += 2;
    }
  }
  const std::string dir = exeDir();
  re4desk::Settings settings;
  re4desk::Paths paths = re4desk::FindPaths(dir, &settings);
  if (!data.empty())
    paths.dataDir = data;
  gLogFile = openUtf8(paths.configDir + "/CubeEvil4.log", "w");
  re4_desktop_log("shell", ("CubeEvil4 " RE4_DESKTOP_VERSION " for Windows; data " + paths.dataDir +
                            (paths.portable ? " (portable)" : "")).c_str());
  re4desk::text::SetLanguage(settings.Int("menuLanguage", -1));
  {
    // (1.2.6, the project owner 04.12.2026: "Ganz raus") no "Player character" on Windows: a story set to Ada, HUNK,
    // Krauser or Wesker before (the cheat word's bits 5..7) starts as Leon again; the bits leave the settings and a
    // test's RE4_CHEATS (the core reads it before the shell's first word), and ApplySettings never sends them
    constexpr int kCharacterBits = 7 << 5;
    if (const int cheats = settings.Int("cheats", 0); cheats & kCharacterBits) {
      settings.SetInt("cheats", cheats & ~kCharacterBits);
      settings.Save();
      re4_desktop_log("shell", "the player character of the settings (no longer on Windows) taken out: Leon");
    }
    if (const char *e = std::getenv("RE4_CHEATS"); e && *e) {
      const int v = static_cast<int>(std::strtoul(e, nullptr, 0));
      if (v & kCharacterBits)
        _putenv_s("RE4_CHEATS", std::to_string(v & ~kCharacterBits).c_str());
    }
  }

  if (importNumber) {
    // the disc import without a window (the setup does the same, disc_import.h)
    re4desk::DiscFacts facts;
    std::string error;
    std::string lastPhase;
    int lastPercent = -1;
    const bool ok = re4desk::ImportDisc(
        importImage, paths.dataDir, importNumber, dir + "/assets",
        [&](const std::string &phase, std::uint64_t done, std::uint64_t total) {
          const int percent = total ? static_cast<int>(done * 100 / total) : 0;
          if (phase != lastPhase || percent / 10 != lastPercent / 10) {
            char line[256];
            std::snprintf(line, sizeof(line), "%s: %d %%", phase.c_str(), percent);
            re4_desktop_log("import", line);
            lastPhase = phase;
            lastPercent = percent;
          }
          return true;
        },
        &facts, &error);
    if (!ok) {
      re4_desktop_log("import", ("failed: " + error).c_str());
      quit(1);
    }
    std::string release;
    const bool both = re4desk::DiscsReady(paths.dataDir, &release);
    re4_desktop_log("import", ("disc " + std::to_string(facts.disc) + " of the " + re4desk::ReleaseTitle(facts.release) +
                               " imported" + (both ? "; both discs ready" : "")).c_str());
    quit(0);
  }

  const bool checks = !shots.empty();  // the PC checks: no setup, no menus, the mouse stays free
  // (the PC checks' virtual controller: its events also while the scripted window has no focus)
  if (std::getenv("RE4_TEST_VPAD"))
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD))
    fatal(SDL_GetError());
  gTestPad.Start();
  int width = settings.Int("windowWidth", 1280), height = settings.Int("windowHeight", 720);
  if (!size.empty())
    std::sscanf(size.c_str(), "%dx%d", &width, &height);
  width = std::max(640, width);
  height = std::max(400, height);
  bool fullscreen = fullscreenArg || (!checks && settings.Int("fullscreen", 0) != 0);
  SDL_Window *window = SDL_CreateWindow("CubeEvil4", width, height,
                                        SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                            (fullscreen ? SDL_WINDOW_FULLSCREEN : 0));
  if (!window)
    fatal(SDL_GetError());
  void *hwnd = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
  if (!hwnd)
    fatal("no window handle");
  // (1.2.3) the monitor's vblanks for the core's fields (vblank.h); RE4_VBLANKS=0 leaves them out (the PC checks)
  re4desk::VBlankFeed vblankFeed;
  if (const char *v = std::getenv("RE4_VBLANKS"); !v || std::strcmp(v, "0") != 0)
    vblankFeed.Start(hwnd);

  // the renderer: its multisampling and filtering before Init (the options say "at the next start")
  re4gx::GxRenderer gx(re4gx::GxApi::kVulkan);
  int pw = width, ph = height;
  SDL_GetWindowSizeInPixels(window, &pw, &ph);
  gx.SetWindow(hwnd, pw, ph);
  re4gx::GxOptions options;
  const int aa = settings.Int("aa", 2);
  options.samples = aa == 1 ? 2 : aa == 2 ? 4 : 1;
  const float anisotropy[] = {1.0f, 2.0f, 4.0f, 8.0f, 16.0f};
  options.anisotropy = anisotropy[std::max(0, std::min(4, settings.Int("aniso", 4)))];
  gx.SetOptions(options);
  int halves = scaleArg ? 2 * scaleArg : re4desk::ScaleHalves(settings, ph);
  std::string error;
  if (gx.Api() != re4gx::GxApi::kVulkan || !gx.InitHalves(halves, &error)) {
    std::string message = "Vulkan could not start: " + error;
    fatal(message.c_str());
  }
  re4_desktop_log("shell", gx.ApiInfo().c_str());

  re4desk::Input input;
  input.PadMap().Load(settings.Str("map.pad"));
  input.KeyboardMap().Load(settings.Str("map.kb"));
  re4desk::Ui ui;
  if (!ui.Init(window, &gx, &settings, &paths, &input, RE4_DESKTOP_VERSION))
    re4_desktop_log("shell", "the menus have no Vulkan loader");
  {
    // "Vulkan · NVIDIA GeForce RTX 4060" of "Vulkan 1.4.357 (used as 1.1), NVIDIA GeForce RTX 4060 (vendor ...), ..."
    const std::string info = gx.ApiInfo();
    const size_t comma = info.find("), "), paren = info.find(" (vendor");
    ui.gpu = comma != std::string::npos && paren != std::string::npos && paren > comma + 3
                 ? "Vulkan \xC2\xB7 " + info.substr(comma + 3, paren - comma - 3)
                 : info;
  }

  // the first start (or the options asked for it): the setup until "Start game"
  std::error_code ec;
  const bool checkLayout = std::filesystem::exists(std::filesystem::u8path(paths.dataDir + "/disc0"), ec);
  if (!checks && !checkLayout && data.empty() && ui.SetupWanted()) {
    SDL_SetWindowTitle(window, re4desk::text::T(re4str::desk_setup_title));
    bool started = false;
    while (!started) {
      SDL_Event e;
      while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_QUIT)
          quit(0);
        if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
          pw = e.window.data1;
          ph = e.window.data2;
          gx.SetWindow(hwnd, pw, ph);
        }
        if (e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_REMOVED)
          input.Event(e);
        ui.Event(e);
      }
      ui.Begin();
      const unsigned r = ui.Setup();
      ui.End();
      gx.Present(0, 0, pw, ph);
      ui.AfterPresent();
      if (r & re4desk::kUiQuit)
        quit(0);
      if (r & re4desk::kUiStartGame)
        started = true;
    }
    SDL_SetWindowTitle(window, "CubeEvil4");
  }
  {
    std::string release;
    const bool imported = re4desk::DiscsReady(paths.dataDir, &release);
    if (!imported && !checkLayout)
      fatal("No game discs imported (start CubeEvil4.exe without --data to set them up).");
    ui.release = release;
    if (imported)
      re4_desktop_log("shell", ("discs: " + re4desk::ReleaseTitle(release)).c_str());
  }
  // the shaders and pipelines of earlier runs (no stutter the second time), as the app's ShaderCache
  const std::string cache = paths.dataDir + "/shader-cache";
  if (settings.Int("clearShaders", 0) != 0) {
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::u8path(cache), ec);
    settings.Erase("clearShaders");
    settings.Save();
    re4_desktop_log("shell", "shader cache cleared as asked in the options");
  }
  if (settings.Int("wipeAtStart", 0) != 0) {
    // the memory card's file and the instant save (with its unfinished copies), before the core opens them; the core
    // makes a new, formatted card (the app's PlayerWipe)
    std::error_code ec;
    for (const char *f : {"/memcard/card-a.bin", "/instant/slot-0.ce4save", "/instant/slot-0.ce4save.tmp",
                          "/instant/slot-0.ce4save.import"})
      std::filesystem::remove(std::filesystem::u8path(paths.dataDir + f), ec);
    settings.Erase("wipeAtStart");
    settings.Save();
    re4_desktop_log("shell", "delete all data as asked in the options: memory card and instant save deleted");
  }
  re4desk::MakeDirs(cache);
  if (!gx.SetProgramCache(cache))
    re4_desktop_log("shell", "no shader cache");

  // the app's defaults for the core (core_mode.cpp CoreBridge.start; a value set outside wins): no debug displays of
  // the debug build, no room selection at "New Game", the core's log beside the shell's, the game's language
  auto setDefault = [](const char *name, const std::string &value) {
    if (!std::getenv(name))
      _putenv_s(name, value.c_str());
  };
  setDefault("RE4_DEBUG_HUD", "0");
  setDefault("RE4_ROOM_MENU", "0");
  // the core's log beside the shell's (the app's CoreBridge.start: re4_log_file; an env variable the core never read
  // until 1.2.1, so a crash left no core log)
  re4_log_file((paths.configDir + "/CubeEvil4-core.log").c_str());
  setDefault("RE4_GAME_LANGUAGE", std::to_string(re4desk::GameLanguage(settings)));
  // the language packs (the app: RE4_LANGUAGE_PACK, _ID, _ON with the European discs; a restart may choose another)
  if (ui.release == "eu") {
    const int pack = re4desk::LanguagePackChosen(settings);
    setDefault("RE4_LANGUAGE_PACK", re4desk::LanguagePackFolder());
    setDefault("RE4_LANGUAGE_PACK_ID", std::to_string(pack));
    setDefault("RE4_LANGUAGE_PACK_ON", pack != 0 ? "1" : "0");
  }
  // "Skip intro" (the options; the app: RE4_SKIP_INTRO at the start, runtime/title_skip.cpp)
  if (settings.Int("skipIntro", 0) != 0)
    setDefault("RE4_SKIP_INTRO", "1");
  // the core: MEM1 and the game's window first, then the game
  const std::string modules = dir + "/modules";
  if (!re4_core_reserve(paths.dataDir.c_str(), modules.c_str())) {
    std::string message = std::string("The game core cannot start: ") + re4_core_message();
    fatal(message.c_str());
  }
  // the depth of pictures that peek at it (GXPeekZ: torches and glows stay behind walls)
  gx.SetDepthSink([](const std::uint32_t *cells, std::uint32_t serial) { re4_core_gx_depth(cells, serial); });
  re4desk::ApplySettings(settings, gx, input, false);
  gx.TakeTexturesDropped();  // (nothing sent yet: the core's first chunk carries every texture anyway)
  if (!re4_core_start()) {
    std::string message = std::string("The game could not start: ") + re4_core_message();
    fatal(message.c_str());
  }
  ui.coreRunning = true;

  SDL_AudioSpec spec{SDL_AUDIO_S16, 2, 32000};
  SDL_AudioStream *audio =
      mute ? nullptr : SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, feedAudio, nullptr);
  if (mute)
    re4_desktop_log("shell", "sound off (--mute)");
  else if (audio)
    SDL_ResumeAudioStreamDevice(audio);
  else
    re4_desktop_log("shell", SDL_GetError());

  // the mouse captured for the game (aim and camera), as the app does; given back while the window is not in front
  // or the options are open. Not in the PC checks' runs: they must not take the mouse of whoever works at the PC.
  auto captureMouse = [&](bool on) { SDL_SetWindowRelativeMouseMode(window, on && !checks); };
  captureMouse(true);
  PictureState pictureSent;
  unsigned rumble = 0;
  unsigned xfbHeight = 448;
  bool running = true, havePicture = false, paused = false;
  unsigned frames = 0, cardTries = 0;
  bool restartWanted = false;
  // photo mode (the options' switch; P, L3 or the options' button)
  re4desk::PhotoMode photo;
  const float kPhotoRadians = 0.0025f;  // a mouse count (input.cpp kMouseAimRadians) times the sensitivity
  auto photoAllowed = [&]() { return settings.Int("photoMode", 0) != 0 && !input.Menu() && !ui.OptionsOpen(); };
  // frame skip and 60 FPS (the options' Performance page)
  re4gx::ChunkRate chunkRate;
  re4gx::AutoSkip autoSkip;
  re4desk::ChunkPhase chunkPhase;        // (1.2.3) the 60 FPS pacing check in the log
  re4desk::DisplayPacing displayPacing;  // (1.2.3) each picture's presents (display_pacing.h)
  const Re4GxChunk *kept = nullptr, *waiting = nullptr;  // the chunk for the next in-between picture, one to draw next
  bool recording = false;
  int cpuSkipSent = 0;
  // the Information HUD's numbers (the app's CoreActivity.showHud): the game's pictures and the screen's a second
  unsigned hudChunks = 0, hudShown = 0;
  std::uint64_t hudSince = SDL_GetTicks();
  std::string hudLine;
  re4desk::Ui::HudExtra hudExtra;
  re4desk::HudSensors hudSensors;  // (1.2.2) the temperature and the battery, read on their thread while shown
  auto hudUpdate = [&]() {
    const std::uint64_t now = SDL_GetTicks();
    if (now - hudSince < 500)
      return;
    const double seconds = (now - hudSince) / 1000.0;
    const int game = static_cast<int>(std::lround(hudChunks / seconds)), shown = static_cast<int>(std::lround(hudShown / seconds));
    hudChunks = hudShown = 0;
    hudSince = now;
    std::string line;
    auto add = [&](const std::string &part) {
      if (part.empty())
        return;
      if (!line.empty())
        line += " \xC2\xB7 ";
      line += part;
    };
    if (settings.Int("hudFps", 1))
      add(settings.Int("smooth60", 0) ? re4desk::text::F(re4str::ingame_fps_smooth, {std::to_string(game), std::to_string(shown)})
                                      : re4desk::text::F(re4str::ingame_fps, {std::to_string(game)}));
    if (settings.Int("hudHz", 1)) {
      const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
      if (mode && mode->refresh_rate > 0)
        add(std::to_string(static_cast<int>(std::lround(mode->refresh_rate))) + " Hz");
    }
    if (settings.Int("hudResolution", 1)) {
      const int halves = re4desk::ScaleHalves(settings, ph);
      char r[64];
      std::snprintf(r, sizeof(r), "%d\xC3\x97%d (%g\xC3\x97)", 640 * halves / 2, 448 * halves / 2, halves / 2.0);
      add(r);
    }
    if (settings.Int("hudTime", 1)) {
      const int t = re4_core_cheat_action(25);
      char h[32];
      if (t < 0)
        std::snprintf(h, sizeof(h), "--:--:--");
      else
        std::snprintf(h, sizeof(h), "%02d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
      add(h);
    }
    hudLine = line;
    // (1.2.2) the temperature and the battery (off until ticked; left out where the PC has none)
    const bool place = settings.Int("fpsPlace", 0) != 0;
    const bool wantT = place && settings.Int("hudTemperature", 0) != 0, wantB = place && settings.Int("hudBattery", 0) != 0;
    hudSensors.Want(wantT, wantB);
    const re4desk::HudReading reading = hudSensors.Read();
    hudExtra = re4desk::Ui::HudExtra();
    if (wantT && reading.hasTemperature) {
      hudExtra.temperature = std::string(reading.source) + " " + re4desk::HudSensors::Degrees(reading.celsius);
      hudExtra.heat = reading.heat;
    }
    if (wantB && reading.hasBattery) {
      hudExtra.battery = reading.percent;
      hudExtra.plugged = reading.plugged;
    }
  };
  auto dropKept = [&]() {
    if (kept)
      re4_core_gx_release(kept);
    kept = nullptr;
  };
  auto saveWindow = [&]() {
    if (!fullscreen && !checks) {
      int w = 0, h = 0;
      SDL_GetWindowSize(window, &w, &h);
      if (w > 0 && h > 0 && (w != settings.Int("windowWidth", 0) || h != settings.Int("windowHeight", 0))) {
        settings.SetInt("windowWidth", w);
        settings.SetInt("windowHeight", h);
        settings.Save();
      }
    }
  };
  auto setFullscreen = [&](bool on) {
    if (!on)
      saveWindow();
    fullscreen = on;
    SDL_SetWindowFullscreen(window, fullscreen);
    if (!checks) {
      settings.SetInt("fullscreen", fullscreen ? 1 : 0);
      settings.Save();
    }
  };
  auto openOptions = [&]() {
    if (checks || ui.OptionsOpen())
      return;
    photo.Leave();
    ui.OpenOptions();
    paused = re4_core_pause(1, 100) != 0;
    input.Clear();
    captureMouse(false);
  };
  auto closeOptions = [&]() {
    ui.CloseOptions();
    re4_core_pause(0, 0);
    paused = false;
    input.Clear();
    captureMouse(SDL_GetKeyboardFocus() == window);
    saveWindow();
  };
  while (running) {
    gTestPad.Tick();
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      switch (e.type) {
      case SDL_EVENT_QUIT:
        running = false;
        break;
      case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        pw = e.window.data1;
        ph = e.window.data2;
        gx.SetWindow(hwnd, pw, ph);
        ui.Event(e);
        break;
      case SDL_EVENT_WINDOW_FOCUS_LOST:
        captureMouse(false);
        ui.Event(e);
        break;
      case SDL_EVENT_WINDOW_FOCUS_GAINED:
        captureMouse(!ui.OptionsOpen());
        ui.Event(e);
        break;
      case SDL_EVENT_GAMEPAD_ADDED:
      case SDL_EVENT_GAMEPAD_REMOVED:
        input.Event(e);
        if (e.type == SDL_EVENT_GAMEPAD_ADDED && input.Gamepad())
          re4_desktop_log("shell", (std::string("controller: ") + SDL_GetGamepadName(input.Gamepad())).c_str());
        break;
      case SDL_EVENT_KEY_UP:
        if (photo.Busy()) {
          photo.Key(static_cast<int>(e.key.scancode), false);
          break;
        }
        if (ui.OptionsOpen())
          ui.Event(e);
        else
          input.Event(e);
        break;
      case SDL_EVENT_MOUSE_MOTION:
        if (photo.Busy() && !ui.OptionsOpen()) {
          photo.Mouse(e.motion.xrel, e.motion.yrel, kPhotoRadians * input.mouseSensitivity);
          break;
        }
        if (ui.OptionsOpen())
          ui.Event(e);
        else
          input.Event(e);
        break;
      case SDL_EVENT_MOUSE_WHEEL:
        if (photo.Busy() && !ui.OptionsOpen()) {
          photo.Wheel(e.wheel.y > 0 ? 1 : e.wheel.y < 0 ? -1 : 0);
          break;
        }
        if (ui.OptionsOpen())
          ui.Event(e);
        else
          input.Event(e);
        break;
      case SDL_EVENT_KEY_DOWN:
        if (photo.Busy() && !ui.OptionsOpen() && e.key.key != SDLK_F1 && e.key.key != SDLK_F11) {
          if (!e.key.repeat)
            photo.Key(static_cast<int>(e.key.scancode), true);
          break;
        }
        if (e.key.scancode == SDL_SCANCODE_P && !e.key.repeat && photoAllowed()) {
          // P asks for photo mode, unless the button mapping uses it
          bool used = false;
          for (int a = 0; a < re4desk::kActions; a++)
            for (int k : input.KeyboardMap().Keys(a))
              used |= k == SDL_SCANCODE_P;
          if (!used) {
            input.Clear();
            photo.Request();
            break;
          }
        }
        if (e.key.key == SDLK_F11 || (e.key.key == SDLK_RETURN && (e.key.mod & SDL_KMOD_ALT))) {
          if (!e.key.repeat)
            setFullscreen(!fullscreen);
          break;
        }
        if (e.key.key == SDLK_F1 && !ui.Binding()) {
          // F1 opens the options and closes them again
          if (!e.key.repeat) {
            if (ui.OptionsOpen())
              closeOptions();
            else
              openOptions();
          }
          break;
        }
        if (ui.OptionsOpen())
          ui.Event(e);
        else
          input.Event(e);
        break;
      case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        // L3: photo mode on (with the option) and off again
        if (e.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_STICK && !ui.OptionsOpen()) {
          if (photo.Busy()) {
            photo.Leave();
            break;
          }
          if (photoAllowed()) {
            input.Clear();
            photo.Request();
            break;
          }
        }
        if (ui.OptionsOpen() && !ui.Binding()) {
          // (1.2.5) the options close on SELECT (BACK / VIEW / SHARE) as F1, on B (the options' own), and on the
          // player's "App menu" key unless the options need that button (A, B, LB / RB, the D-pad); they open on the
          // player's key while playing (Input::TakeAppMenu, after the pad below: a trigger can be the key too)
          const auto b = static_cast<SDL_GamepadButton>(e.gbutton.button);
          const bool nav = b == SDL_GAMEPAD_BUTTON_SOUTH || b == SDL_GAMEPAD_BUTTON_EAST ||
                           b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER || b == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER ||
                           (b >= SDL_GAMEPAD_BUTTON_DPAD_UP && b <= SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
          if (b == SDL_GAMEPAD_BUTTON_BACK || (!nav && input.IsAppMenuButton(b))) {
            closeOptions();
            break;
          }
        }
        if (ui.OptionsOpen())
          ui.Event(e);
        else
          input.Event(e);
        break;
      default:
        if (ui.OptionsOpen())
          ui.Event(e);
        else
          input.Event(e);
        break;
      }
    }
    if (re4_core_state() == RE4_CORE_ENDED || re4_core_state() == RE4_CORE_FAILED) {
      std::string message = std::string("The game stopped: ") + re4_core_message();
      fatal(message.c_str());
    }

    if (ui.OptionsOpen()) {
      // the options over the paused game: the last picture again at the display's pace (Present waits for it)
      if (!paused)
        paused = re4_core_pause(1, 0) != 0;
      const Re4CorePad neutral{};
      re4_core_pad(&neutral);
      dropKept();
      if (const Re4GxChunk *chunk = re4_core_gx_acquire()) {
        xfbHeight = chunk->xfbHeight ? chunk->xfbHeight : 448;
        gx.Run(*chunk);
        re4_core_gx_release(chunk);
        havePicture = true;
      }
      ui.Begin();
      const unsigned r = ui.Options();
      ui.Notes();
      ui.End();
      if (r & re4desk::kUiApply) {
        re4desk::ApplySettings(settings, gx, input, true);
        // (1.2.5, a Windows user's report 03.12.2026: "Sharper menu text" while playing turned the loaded textures
        // white) a setting that drops every texture ("Sharper menu text", HD textures, their groups, the PSone
        // demake): the game core sends them all again, as the app does (core_mode.cpp drawGx, TakeTexturesDropped)
        if (gx.TakeTexturesDropped()) {
          dropKept();
          if (waiting)
            re4_core_gx_release(waiting);
          waiting = nullptr;
          re4_core_gx_detach();
          re4_desktop_log("shell", "the game's textures are sent again (a setting dropped them)");
        }
      }
      if (r & re4desk::kUiFullscreen)
        setFullscreen(settings.Int("fullscreen", 0) != 0);
      if (r & re4desk::kUiRescale) {
        halves = re4desk::ScaleHalves(settings, ph);
        gx.RescaleHalves(halves);
      }
      if (r & re4desk::kUiQuit)
        running = false;
      if (havePicture)
        present(gx, pictureSent, re4desk::PictureFormat(settings), pw, ph, xfbHeight);
      else
        gx.Present(0, 0, pw, ph);
      ui.AfterPresent();
      if (r & re4desk::kUiCloseOptions)
        closeOptions();
      if (r & re4desk::kUiRestart) {
        // a new process with the same command line, this one ends as at Quit
        restartWanted = true;
        running = false;
      }
      if (r & re4desk::kUiPhoto) {
        closeOptions();
        photo.Request();
      }
      continue;
    }

    // (1.2.5) a quick-time prompt (bit 5 a button prompt): its GameCube buttons from the core (0 for the plain "A" of
    // doors and ladders); with the player's mapping the keys that show them press them
    const unsigned qte = (rumble & 0x20) ? re4_core_qte_buttons() : 0;
    {
      static unsigned lastQte = 0;
      static int qteLines = 0;
      if (qte != lastQte && qte && qteLines++ < 40) {
        char line[96];
        std::snprintf(line, sizeof line, "quick-time prompt 0x%04x: the keys whose default shows it press it", qte);
        re4_desktop_log("input", line);
      }
      lastQte = qte;
    }
    Re4CorePad p = input.Pad(rumble, qte);
    if (input.TakeAppMenu()) {
      // (1.2.5) the controller's "App menu" key (SELECT by default) opens the options, as F1
      openOptions();
      continue;
    }
    if (photo.Busy()) {
      photo.Tick(p);
      p = Re4CorePad{};
    }
    input.StickTurn(!photo.Busy());
    re4_core_pad(&p);
    rumble = re4_core_rumble();
    if (input.Gamepad()) {
      // the game's rumble motor (bits 0-3: on in the last four frames), unless the options switched it off
      const bool on = (rumble & 1) && settings.Int("vibration", 1) != 0;
      SDL_RumbleGamepad(input.Gamepad(), on ? 0xC000 : 0, on ? 0xC000 : 0, 100);
    }
    // the options' Performance page: frame skip Off / Normal / Aggressive / Auto and 60 FPS (one or the other; the
    // app's core_mode.cpp drawGx: CoreMenu.sendFrameSkip, SmoothPacer, AutoSkip)
    const bool smoothOn = settings.Int("smooth60", 0) != 0;
    gMinimap.on = settings.Int("minimap", 0) != 0;
    gMinimap.pickups = std::max(0, std::min(2, settings.Int("minimapPickups", 0)));
    const int skipMode = smoothOn ? 0 : std::max(0, std::min(3, settings.Int("frameSkip", 0)));
    if (smoothOn != recording) {
      gx.SetRecording(smoothOn);
      recording = smoothOn;
      if (!smoothOn)
        dropKept();
    }
    const Re4GxChunk *chunk = waiting ? waiting : re4_core_gx_acquire();
    waiting = nullptr;
    if (!chunk) {
      SDL_Delay(1);
      continue;
    }
    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    chunkRate.Note(t);
    if (skipMode == 3) {
      if (autoSkip.Note(t, chunk->sequence))
        re4_desktop_log("shell", autoSkip.cpu ? "frame skip Auto: the game's own too"
                                 : autoSkip.on ? "frame skip Auto: on" : "frame skip Auto: off");
    } else if (autoSkip.on || !autoSkip.marks.empty()) {
      autoSkip.on = autoSkip.cpu = false;
      autoSkip.Reset();
    }
    const int cpuSkip = skipMode == 2 ? 1 : skipMode == 3 && autoSkip.on && autoSkip.cpu ? 2 : 0;
    if (cpuSkip != cpuSkipSent) {
      re4_core_set_cpu_skip(cpuSkip);
      cpuSkipSent = cpuSkip;
    }
    // behind (the next chunk is there already): with frame skip this one is left out (its state applied)
    const bool skipNow = skipMode == 1 || (skipMode == 3 && autoSkip.on);
    if (skipNow) {
      if (const Re4GxChunk *next = re4_core_gx_acquire()) {
        if (gx.CanSkip(*chunk, *next)) {
          gx.Skip(*chunk);
          re4_core_gx_release(chunk);
          chunk = next;
        } else {
          waiting = next;  // drawn next
        }
      }
    }
    xfbHeight = chunk->xfbHeight ? chunk->xfbHeight : 448;
    if (photo.Busy()) {
      bool refused = false;
      if (!photo.Picture(chunk->flags, &refused) && refused)
        ui.Note(re4desk::text::T(re4str::ingame_photo_not_here), 4.0f);
    }
    gMinimap.photo = photo.Active();
    gMinimap.photoMask = photo.mask;
    // 60 FPS: the picture between the last chunk and this one first (not while the game runs at 60 itself: movies,
    // the title), then this one; it is kept for the next in-between picture
    hudChunks++;
    hudUpdate();
    if (smoothOn) {
      const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
      const double rate = mode && mode->refresh_rate > 0 ? mode->refresh_rate : vblankFeed.Refresh();
      std::string line;
      if (displayPacing.Note(rate, vblankFeed.Alive(), &line))
        re4_desktop_log("shell", line.c_str());
      double phase = 0, period = 0;
      if (!vblankFeed.Phase(&phase, &period))
        period = 0;
      if (chunkPhase.Note(t, phase, period, &line))
        re4_desktop_log("shell", line.c_str());
    }
    // (1.2.3) the chunk's presents fill its time on the screen (display_pacing.h): 6 at 180 Hz, the in-between
    // picture half of them, the game's picture the rest; without 60 FPS each picture once, as before
    const bool sixtyChunks = chunkRate.Sixty(t);
    const int refreshes = smoothOn ? displayPacing.Refreshes(sixtyChunks ? 1 : 2) : 1;
    int gameCopies = refreshes;
    auto show = [&]() {
      ui.Begin();
      ui.Notes();
      ui.Hud(settings.Int("fpsPlace", 0), hudLine, hudExtra);
      ui.Photo(photo.Alpha(), photo.mask, photo.effect, photo.keyboardShown);
      ui.End();
      present(gx, pictureSent, re4desk::PictureFormat(settings), pw, ph, xfbHeight);
      ui.AfterPresent();
    };
    if (smoothOn && kept && !sixtyChunks && !displayPacing.even30 && gx.Interpolate(*kept, *chunk, 0.5f)) {
      hudShown++;
      const int between = std::max(1, re4desk::DisplayPacing::BetweenShare(refreshes));
      gameCopies = std::max(1, refreshes - between);
      for (int copy = 0; copy < between; copy++)
        show();
    }
    dropKept();
    gx.Run(*chunk);
    if (smoothOn)
      kept = chunk;
    else
      re4_core_gx_release(chunk);
    havePicture = true;
    hudShown++;
    for (int copy = 0; copy < gameCopies; copy++)
      show();
    if (++frames == 1) {
      re4_desktop_log("shell", "first picture shown");
      if (!checks)
        ui.Note(re4desk::text::T(re4str::desk_hint), 8.0f);
    }
    // the PC checks: the options open on page RE4_TEST_OPTIONS ("PAGE" or "PAGE@SECONDS" since the first picture;
    // 0 the instant save ...), once
    static std::uint64_t firstPictureMs = SDL_GetTicks();
    // the PC checks: photo mode asked RE4_TEST_PHOTO seconds after the first picture (with the option on)
    static const char *testPhoto = std::getenv("RE4_TEST_PHOTO");
    if (testPhoto && SDL_GetTicks() - firstPictureMs >= static_cast<std::uint64_t>(std::atof(testPhoto) * 1000.0)) {
      testPhoto = nullptr;
      if (photoAllowed())
        photo.Request();
    }
    static const char *testOptions = std::getenv("RE4_TEST_OPTIONS");
    if (testOptions) {
      const char *at = std::strchr(testOptions, '@');
      const std::uint64_t ms = static_cast<std::uint64_t>((at ? std::atof(at + 1) : 15.0) * 1000.0);
      if (SDL_GetTicks() - firstPictureMs >= ms) {
        ui.ShowPage(std::atoi(testOptions));
        openOptions();
        testOptions = nullptr;
      }
    }
    // saves the setup chose to take over: once the game's memory card is there (tried every 5 seconds, a minute long)
    if (!ui.pendingCards.empty() && frames >= 600 && frames % 300 == 0) {
      if (re4_core_pause(1, 200)) {
        if (ui.TakeOverCards() || ++cardTries > 12)
          ui.pendingCards.clear();
      }
      re4_core_pause(0, 0);
    }
    for (auto it = shots.begin(); it != shots.end();) {
      if (frames < it->first) {
        ++it;
        continue;
      }
      std::vector<std::uint8_t> rgba;
      unsigned w = 0, h = 0;
      if (gx.ReadXfb(&rgba, &w, &h) && w && h) {
        SDL_Surface *shot = SDL_CreateSurfaceFrom(static_cast<int>(w), static_cast<int>(h), SDL_PIXELFORMAT_XBGR8888,
                                                  rgba.data(), static_cast<int>(w * 4));
        const bool saved = shot && SDL_SaveBMP(shot, it->second.c_str());
        SDL_DestroySurface(shot);
        char line[512];
        std::snprintf(line, sizeof(line), "shot at picture %u: %s %ux%u%s", frames, it->second.c_str(), w, h,
                      saved ? "" : " (not saved)");
        re4_desktop_log("shell", line);
      }
      it = shots.erase(it);
      if (shots.empty())
        running = false;
    }
  }
  saveWindow();
  // the renderer's caches to disk (the driver's pipelines, the rooms' programs: no stutter at the next start)
  dropKept();
  if (waiting)
    re4_core_gx_release(waiting);
  gx.Release();
  if (restartWanted) {
    std::wstring line = GetCommandLineW();
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
      CloseHandle(pi.hThread);
      CloseHandle(pi.hProcess);
    }
    re4_desktop_log("shell", "restarted as asked in the options");
  }
  quit(0);
}
