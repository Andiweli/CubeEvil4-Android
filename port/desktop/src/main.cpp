// CubeEvil4 for the desktop, first stage (29.11.2026): a window with the game's picture (the app's Vulkan renderer),
// its sound and a controller or the keyboard. The game core (libre4_main.dll and the module libraries in modules\)
// runs in this process, as in the Android app (port/whole/runtime/re4_core.h). No menus yet: those come after the
// project owner has seen pictures of them (port/docs/windows-port.md).
//
//   CubeEvil4.exe --data FOLDER [--scale N] [--size WxH] [--fullscreen] [--mute] [--shot FRAMES FILE.bmp]...
//   CubeEvil4.exe --data FOLDER --import-disc N IMAGE    imports disc N (ISO, GCM or RVZ), then ends
//
// --shot: after FRAMES pictures, the game's picture (the display copy) into FILE.bmp; the run ends after the last
// shot (the PC checks).
//
// FOLDER: the extracted discs as the PC checks use them (disc0\, disc1\ with sys\ and files\, see
// port/whole/runtime/dvd.cpp). Keys: Alt+Enter / F11 full screen; the controller as a GameCube pad (below).
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "disc_import.h"
#include "gx_core.h"
#include "re4_core.h"
#include "re4_gx_frame.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

extern "C" void re4_desktop_log(const char *tag, const char *text);

namespace {

std::mutex gLogLock;
FILE *gLogFile;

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

// --- input: a GameCube pad from an SDL gamepad and the keyboard ---------------------------------------------------

enum : uint16_t {
  kLeft = 0x0001, kRight = 0x0002, kDown = 0x0004, kUp = 0x0008, kZ = 0x0010, kR = 0x0020, kL = 0x0040,
  kA = 0x0100, kB = 0x0200, kX = 0x0400, kY = 0x0800, kStart = 0x1000
};

int8_t stick(Sint16 v, int range) {
  const float f = static_cast<float>(v) / 32767.0f;
  return static_cast<int8_t>(std::lround(std::max(-1.0f, std::min(1.0f, f)) * range));
}

Re4CorePad readPad(SDL_Gamepad *pad) {
  Re4CorePad p{};
  if (pad) {
    // the GameCube's layout by position: A south, B west (left of A), X east, Y north (the app's defaults)
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH)) p.buttons |= kA;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_WEST)) p.buttons |= kB;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST)) p.buttons |= kX;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_NORTH)) p.buttons |= kY;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START)) p.buttons |= kStart;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) p.buttons |= kZ;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) p.buttons |= kLeft;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) p.buttons |= kRight;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP)) p.buttons |= kUp;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) p.buttons |= kDown;
    p.stickX = stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), 100);
    p.stickY = stick(static_cast<Sint16>(-std::max<int>(-32767, SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY))), 100);
    p.substickX = stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX), 90);
    p.substickY = stick(static_cast<Sint16>(-std::max<int>(-32767, SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY))), 90);
    const int l = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) * 255 / 32767;
    const int r = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) * 255 / 32767;
    p.triggerL = static_cast<uint8_t>(std::max(0, std::min(255, l)));
    p.triggerR = static_cast<uint8_t>(std::max(0, std::min(255, r)));
    if (p.triggerL > 200) p.buttons |= kL;
    if (p.triggerR > 200) p.buttons |= kR;
  }
  // the keyboard (until the button mapping of the menus): WASD the stick, the arrows the C stick, Space A, Shift B,
  // E X, Q Y, Enter START, Tab Z, right mouse button / F R, left Ctrl L
  const bool *k = SDL_GetKeyboardState(nullptr);
  int kx = (k[SDL_SCANCODE_D] ? 1 : 0) - (k[SDL_SCANCODE_A] ? 1 : 0);
  int ky = (k[SDL_SCANCODE_W] ? 1 : 0) - (k[SDL_SCANCODE_S] ? 1 : 0);
  if (kx || ky) {
    p.stickX = static_cast<int8_t>(kx * 100);
    p.stickY = static_cast<int8_t>(ky * 100);
  }
  int cx = (k[SDL_SCANCODE_RIGHT] ? 1 : 0) - (k[SDL_SCANCODE_LEFT] ? 1 : 0);
  int cy = (k[SDL_SCANCODE_UP] ? 1 : 0) - (k[SDL_SCANCODE_DOWN] ? 1 : 0);
  if (cx || cy) {
    p.substickX = static_cast<int8_t>(cx * 90);
    p.substickY = static_cast<int8_t>(cy * 90);
  }
  if (k[SDL_SCANCODE_SPACE]) p.buttons |= kA;
  if (k[SDL_SCANCODE_LSHIFT]) p.buttons |= kB;
  if (k[SDL_SCANCODE_E]) p.buttons |= kX;
  if (k[SDL_SCANCODE_Q]) p.buttons |= kY;
  if (k[SDL_SCANCODE_RETURN]) p.buttons |= kStart;
  if (k[SDL_SCANCODE_TAB]) p.buttons |= kZ;
  if (k[SDL_SCANCODE_LCTRL]) {
    p.buttons |= kL;
    p.triggerL = 255;
  }
  float mx, my;
  if (k[SDL_SCANCODE_F] || (SDL_GetMouseState(&mx, &my) & SDL_BUTTON_RMASK)) {
    p.buttons |= kR;
    p.triggerR = 255;
  }
  return p;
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

// --- the picture's box in the window (the app's "Full screen": rows 56..391 of 448 in a 16:9 box) ------------------

void present(re4gx::GxRenderer &gx, int width, int height, unsigned xfbHeight) {
  const unsigned top = xfbHeight * 56 / 448, rows = xfbHeight * 336 / 448;
  int boxW = width, boxH = width * 9 / 16;
  if (boxH > height) {
    boxH = height;
    boxW = height * 16 / 9;
  }
  gx.Present((width - boxW) / 2, (height - boxH) / 2, boxW, boxH, top, rows);
}

} // namespace

extern "C" void re4_desktop_log(const char *tag, const char *text) {
  std::lock_guard<std::mutex> lock(gLogLock);
  std::fprintf(stderr, "[%s] %s\n", tag, text);
  if (gLogFile) {
    std::fprintf(gLogFile, "[%s] %s\n", tag, text);
    std::fflush(gLogFile);
  }
}

int main(int argc, char **argv) {
  std::string data, size = "1280x720";
  int scale = 2;
  bool fullscreen = false, mute = false;
  int importNumber = 0;
  std::string importImage;
  std::vector<std::pair<unsigned, std::string>> shots;
  for (int i = 1; i < argc; i++) {
    if (!std::strcmp(argv[i], "--data") && i + 1 < argc)
      data = argv[++i];
    else if (!std::strcmp(argv[i], "--scale") && i + 1 < argc)
      scale = std::max(1, std::min(8, std::atoi(argv[++i])));
    else if (!std::strcmp(argv[i], "--size") && i + 1 < argc)
      size = argv[++i];
    else if (!std::strcmp(argv[i], "--fullscreen"))
      fullscreen = true;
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
  gLogFile = std::fopen((dir + "/CubeEvil4.log").c_str(), "w");
  if (data.empty())
    data = dir + "/data";
  if (importNumber) {
    // the disc import without a window (the setup screens call the same, disc_import.h)
    re4desk::DiscFacts facts;
    std::string error;
    std::string lastPhase;
    int lastPercent = -1;
    const bool ok = re4desk::ImportDisc(
        importImage, data, importNumber, dir + "/assets",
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
    const bool both = re4desk::DiscsReady(data, &release);
    re4_desktop_log("import", ("disc " + std::to_string(facts.disc) + " of the " + re4desk::ReleaseTitle(facts.release) +
                               " imported" + (both ? "; both discs ready" : "")).c_str());
    quit(0);
  }
  int width = 1280, height = 720;
  std::sscanf(size.c_str(), "%dx%d", &width, &height);

  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD))
    fatal(SDL_GetError());
  SDL_Window *window = SDL_CreateWindow("CubeEvil4", width, height,
                                        SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN | (fullscreen ? SDL_WINDOW_FULLSCREEN : 0));
  if (!window)
    fatal(SDL_GetError());
  void *hwnd = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
  if (!hwnd)
    fatal("no window handle");

  // the app's defaults for the core (core_mode.cpp CoreBridge.start; a value set outside wins): no debug displays of
  // the debug build, no room selection at "New Game", the core's log beside the shell's
  auto setDefault = [](const char *name, const std::string &value) {
    if (!std::getenv(name))
      _putenv_s(name, value.c_str());
  };
  setDefault("RE4_DEBUG_HUD", "0");
  setDefault("RE4_ROOM_MENU", "0");
  setDefault("RE4_LOG_FILE", dir + "/CubeEvil4-core.log");
  // the core: MEM1 and the game's window first, then the renderer, then the game
  const std::string modules = dir + "/modules";
  if (!re4_core_reserve(data.c_str(), modules.c_str())) {
    std::string text = std::string("The game core cannot start: ") + re4_core_message();
    fatal(text.c_str());
  }
  re4gx::GxRenderer gx(re4gx::GxApi::kVulkan);
  int pw = width, ph = height;
  SDL_GetWindowSizeInPixels(window, &pw, &ph);
  gx.SetWindow(hwnd, pw, ph);
  re4gx::GxOptions options;
  gx.SetOptions(options);
  std::string error;
  if (gx.Api() != re4gx::GxApi::kVulkan || !gx.InitHalves(2 * scale, &error)) {
    std::string text = "Vulkan could not start: " + error;
    fatal(text.c_str());
  }
  re4_desktop_log("shell", gx.ApiInfo().c_str());
  // the shaders and pipelines of earlier runs (no stutter the second time), as the app's ShaderCache
  const std::string cache = dir + "/shader-cache";
  CreateDirectoryA(cache.c_str(), nullptr);
  if (!gx.SetProgramCache(cache))
    re4_desktop_log("shell", "no shader cache");
  // the depth of pictures that peek at it (GXPeekZ: torches and glows stay behind walls)
  gx.SetDepthSink([](const std::uint32_t *cells, std::uint32_t serial) { re4_core_gx_depth(cells, serial); });
  if (!re4_core_start()) {
    std::string text = std::string("The game could not start: ") + re4_core_message();
    fatal(text.c_str());
  }

  SDL_AudioSpec spec{SDL_AUDIO_S16, 2, 32000};
  SDL_AudioStream *audio =
      mute ? nullptr : SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, feedAudio, nullptr);
  if (mute)
    re4_desktop_log("shell", "sound off (--mute)");
  else if (audio)
    SDL_ResumeAudioStreamDevice(audio);
  else
    re4_desktop_log("shell", SDL_GetError());

  SDL_Gamepad *pad = nullptr;
  bool running = true;
  unsigned frames = 0;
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
        break;
      case SDL_EVENT_GAMEPAD_ADDED:
        if (!pad) {
          pad = SDL_OpenGamepad(e.gdevice.which);
          if (pad)
            re4_desktop_log("shell", (std::string("controller: ") + SDL_GetGamepadName(pad)).c_str());
        }
        break;
      case SDL_EVENT_GAMEPAD_REMOVED:
        if (pad && SDL_GetGamepadID(pad) == e.gdevice.which) {
          SDL_CloseGamepad(pad);
          pad = nullptr;
        }
        break;
      case SDL_EVENT_KEY_DOWN:
        if (e.key.key == SDLK_F11 || (e.key.key == SDLK_RETURN && (e.key.mod & SDL_KMOD_ALT))) {
          fullscreen = !fullscreen;
          SDL_SetWindowFullscreen(window, fullscreen);
        }
        break;
      default:
        break;
      }
    }
    Re4CorePad p = readPad(pad);
    re4_core_pad(&p);
    if (pad) {
      // the game's rumble motor (bits 0-3: on in the last four frames)
      const unsigned rumble = re4_core_rumble();
      SDL_RumbleGamepad(pad, (rumble & 1) ? 0xC000 : 0, (rumble & 1) ? 0xC000 : 0, 100);
    }
    if (re4_core_state() == RE4_CORE_ENDED || re4_core_state() == RE4_CORE_FAILED) {
      std::string text = std::string("The game stopped: ") + re4_core_message();
      fatal(text.c_str());
    }
    const Re4GxChunk *chunk = re4_core_gx_acquire();
    if (!chunk) {
      SDL_Delay(1);
      continue;
    }
    const unsigned xfbHeight = chunk->xfbHeight ? chunk->xfbHeight : 448;
    gx.Run(*chunk);
    re4_core_gx_release(chunk);
    present(gx, pw, ph, xfbHeight);
    if (++frames == 1)
      re4_desktop_log("shell", "first picture shown");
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
  quit(0);
}
