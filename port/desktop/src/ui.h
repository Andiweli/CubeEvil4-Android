// The desktop version's menus with Dear ImGui (pictures approved by the project owner, 29.11.2026,
// builds/windows/design): the first-start setup (discs, data folder and memory card, import), the options over the
// paused game (a sidebar of pages: graphics, picture and window, controls with the button mapping, sound, cheats,
// discs and data, language, source, the error report, quit) and short notes over the game. Drawn by the Vulkan
// renderer into its screen pass (GxRenderer::SetUiHook). Mouse, keyboard and controller: up/down choose, left/right
// change a value, Enter / A switch, Esc / B back to the game, LB / RB or Page Up / Down the page.
#pragma once

#include <SDL3/SDL.h>

#include <string>
#include <vector>

namespace re4gx {
class GxRenderer;
}

namespace re4desk {

class Input;
class Settings;
struct Paths;

// what the shell has to do after a frame of the menus
enum UiRequest : unsigned {
  kUiStartGame = 1,     // the setup is done
  kUiCloseOptions = 2,  // back to the game
  kUiQuit = 4,
  kUiApply = 8,         // settings changed: apply them (ApplySettings)
  kUiFullscreen = 16,   // the window mode changed
  kUiRescale = 32,      // the internal resolution changed (between two pictures)
};

class Ui {
public:
  bool Init(SDL_Window *window, re4gx::GxRenderer *gx, Settings *settings, Paths *paths, Input *input,
            const std::string &version);
  // the window's events; true when the menus took it (not for the game)
  bool Event(const SDL_Event &e);
  // one frame of the menus: Begin, then Setup / Options / Notes, then End (before GxRenderer::Present)
  void Begin();
  unsigned Setup();
  unsigned Options();
  void Notes();
  // the Information HUD (the app's InfoHud): its line at the place the options chose (0 off), drawn over the picture
  void Hud(int place, const std::string &line);
  void End();
  // after each Present: Dear ImGui's Vulkan side once the renderer has its screen (GxRenderer::GetVkHandles)
  void AfterPresent();
  void OpenOptions();
  void ShowPage(int page);  // the options' page (the PC checks)
  void CloseOptions() { optionsOpen_ = false; }
  bool OptionsOpen() const { return optionsOpen_; }
  // the button mapping waits for a key (F1 and SELECT are not the options' then)
  bool Binding() const;
  // the setup's .gci files onto the game's memory card (the game stands): false while it has no card yet
  bool TakeOverCards();
  void Note(const std::string &text, float seconds = 4.0f);
  // the setup: whether it has to run (no complete discs, or the options asked for it)
  bool SetupWanted() const;
  // the game's state for the pages
  std::string release;          // "eu", "debug" ...
  std::string gpu;              // GxRenderer::ApiInfo
  bool coreRunning = false;
  // .gci files the setup chose to take over (imported once the game's memory card is there)
  std::vector<std::string> pendingCards;

  // the hook's side (GxRenderer::SetUiHook)
  void Draw(void *commandBuffer);

private:
  struct Impl;
  Impl *d_ = nullptr;
  bool optionsOpen_ = false;
};

// The settings to the renderer and the core (the app's core_mode.cpp setters); `start`: before the first picture
// (the options that need a restart too)
void ApplySettings(const Settings &s, re4gx::GxRenderer &gx, Input &input, bool coreRunning);
// The internal resolution in halves of the GameCube's (2: 1x ... 12: 6x) the settings give, or the default for a
// screen `screenHeight` pixels high (the smallest that draws at least as many lines as the screen has)
int ScaleHalves(const Settings &s, int screenHeight);
// The picture format (0 16:9, 1 4:3 (GC), 2 Stretched, 3 4:3, 5 Native) as the app's drawGx presents it
int PictureFormat(const Settings &s);
// The game's language (the European discs' numbers: 2 English, 3 German, 4 French, 5 Spanish, 6 Italian) the
// settings ask for; "Device language": the one of Windows, English when the game has none of it
int GameLanguage(const Settings &s);
int GameLanguageOfWindows();

} // namespace re4desk
