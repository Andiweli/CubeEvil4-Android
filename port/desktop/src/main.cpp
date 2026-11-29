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
#include "gx_core.h"
#include "input.h"
#include "minimap_view.h"
#include "re4_core.h"
#include "re4_gx_frame.h"
#include "settings.h"
#include "text.h"
#include "ui.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <fcntl.h>
#include <stdlib.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

extern "C" void re4_desktop_log(const char *tag, const char *text);
extern "C" int re4_desktop_log_tail(char *out, int size);

namespace {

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
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD))
    fatal(SDL_GetError());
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
  setDefault("RE4_LOG_FILE", paths.configDir + "/CubeEvil4-core.log");
  setDefault("RE4_GAME_LANGUAGE", std::to_string(re4desk::GameLanguage(settings)));
  // the core: MEM1 and the game's window first, then the game
  const std::string modules = dir + "/modules";
  if (!re4_core_reserve(paths.dataDir.c_str(), modules.c_str())) {
    std::string message = std::string("The game core cannot start: ") + re4_core_message();
    fatal(message.c_str());
  }
  // the depth of pictures that peek at it (GXPeekZ: torches and glows stay behind walls)
  gx.SetDepthSink([](const std::uint32_t *cells, std::uint32_t serial) { re4_core_gx_depth(cells, serial); });
  re4desk::ApplySettings(settings, gx, input, false);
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
      case SDL_EVENT_KEY_DOWN:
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
        if (e.gbutton.button == SDL_GAMEPAD_BUTTON_BACK && !ui.Binding()) {
          // SELECT (BACK / VIEW / SHARE) as F1
          if (ui.OptionsOpen())
            closeOptions();
          else
            openOptions();
          break;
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
      if (r & re4desk::kUiApply)
        re4desk::ApplySettings(settings, gx, input, true);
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
      continue;
    }

    Re4CorePad p = input.Pad(rumble);
    re4_core_pad(&p);
    rumble = re4_core_rumble();
    if (input.Gamepad()) {
      // the game's rumble motor (bits 0-3: on in the last four frames), unless the options switched it off
      const bool on = (rumble & 1) && settings.Int("vibration", 1) != 0;
      SDL_RumbleGamepad(input.Gamepad(), on ? 0xC000 : 0, on ? 0xC000 : 0, 100);
    }
    const Re4GxChunk *chunk = re4_core_gx_acquire();
    if (!chunk) {
      SDL_Delay(1);
      continue;
    }
    xfbHeight = chunk->xfbHeight ? chunk->xfbHeight : 448;
    gx.Run(*chunk);
    re4_core_gx_release(chunk);
    havePicture = true;
    ui.Begin();
    ui.Notes();
    ui.End();
    present(gx, pictureSent, re4desk::PictureFormat(settings), pw, ph, xfbHeight);
    ui.AfterPresent();
    if (++frames == 1) {
      re4_desktop_log("shell", "first picture shown");
      if (!checks)
        ui.Note(re4desk::text::T(re4str::desk_hint), 8.0f);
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
  gx.Release();
  quit(0);
}
