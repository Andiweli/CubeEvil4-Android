// The desktop version's menus (ui.h), drawn with Dear ImGui into the Vulkan renderer's screen pass.
#include "ui.h"

#include "disc_import.h"
#include "gx_core.h"
#include "input.h"
#include "re4_card_files.h"
#include "re4_core.h"
#include "re4_instant.h"
#include "tex_pack.h"
#include "langpacks.h"
#include "language_pack.h"
#include "settings.h"
#include "text.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_vulkan.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

extern "C" void re4_desktop_log(const char *tag, const char *text);
extern "C" int re4_desktop_log_tail(char *out, int size);

namespace re4desk {

using namespace re4str;
using text::F;
using text::T;
using text::V;
using text::VT;

namespace {

// --- the look of the pictures (builds/windows/design/style.css) ---------------------------------------------------
const ImU32 kBg = IM_COL32(0x1a, 0x1e, 0x1c, 0xff);
const ImU32 kBgDim = IM_COL32(0x10, 0x12, 0x11, 0xe8);
const ImU32 kSide = IM_COL32(0x1f, 0x24, 0x22, 0xff);
const ImU32 kCell = IM_COL32(0x22, 0x28, 0x26, 0xff);
const ImU32 kCellHover = IM_COL32(0x2a, 0x31, 0x2e, 0xff);
const ImU32 kLine = IM_COL32(0x33, 0x3a, 0x37, 0xff);
const ImU32 kGold = IM_COL32(0xe0, 0xc0, 0x7a, 0xff);
const ImU32 kGoldFill = IM_COL32(0x4a, 0x3f, 0x27, 0xff);
const ImU32 kGoldDim = IM_COL32(0x8a, 0x76, 0x4b, 0xff);
const ImU32 kText = IM_COL32(0xec, 0xea, 0xe4, 0xff);
const ImU32 kTextDim = IM_COL32(0x9c, 0xa3, 0x9f, 0xff);
const ImU32 kGreen = IM_COL32(0x7f, 0xc8, 0x7a, 0xff);
const ImU32 kOrange = IM_COL32(0xf0, 0x9a, 0x4a, 0xff);

enum Page { kInstant, kGraphics, kWindow, kControls, kPerformance, kSound, kCheats, kData, kLanguage, kSource, kPages };

// the settings' defaults (also ApplySettings)
int setting(const Settings &s, const char *key) {
  static const std::map<std::string, int> defaults = {
      {"scale", 0},      {"aa", 2},        {"aniso", 4},       {"upscaler", 1},       {"shadows", 1},
      {"bloom", 0},      {"dof", 1},       {"dofStatic", 0},   {"flares", 0},         {"sharpen", 0},
      {"tvFilter", 0},   {"crt", 0},       {"colour", 0},      {"colourStrength", 2}, {"wordSharpen", 0},
      {"view", 3},       {"aspect", 0},    {"fullscreen", 0},  {"music", 100},        {"effects", 100},
      {"mouse", 100},    {"invert", 0},    {"autoAim", 0},     {"alwaysRun", 0},      {"aimSpeed", 100},
      {"vibration", 1},  {"cheats", 0},    {"menuLanguage", -1}, {"gameLanguage", 0}, {"laser", 0},
      {"setup", 0},
      // the parity with the app's menu (30.11.2026): its defaults
      {"farCamera", 0},  {"fov", 0},        {"rapid", 0},       {"parry", 0},          {"gentleQte", 1},
      {"quickWeapon", 0}, {"quickGrenades", 0}, {"moveAim", 0}, {"bodyTurn", 0},       {"bodyTurnSpeed", 100},
      {"deadZone", 0},   {"stickRange", 100}, {"controllerAim", 0}, {"alternate", 0},  {"latchLR", 0},
      {"latchB", 0},     {"quickReload", 1}, {"leonJacket", 0},  {"stack", 0},          {"merchant", 0},
      {"enemySeed", 0},  {"moreEnemies", 0}, {"healthBars", 0},  {"bloody", 0},         {"weather", 1},
      {"neckBreak", 0},  {"aimSight", 0},   {"aimCurve", 0},
      {"special", 1},    {"particles", 0},  {"shadowsLight", 1}, {"psx", 0},           {"musicOn", 1},
      {"effectsOn", 1},  {"skipIntro", 0},
      {"frameSkip", 0},  {"smooth60", 0},
      {"minimap", 0},    {"minimapPickups", 0}, {"photoMode", 0},
      {"hdTextures", 1}, {"hdHalf", 0},     {"hdCostumes", 1},  {"hdWeapons", 1},
      {"fpsPlace", 0},   {"hudFps", 1},     {"hudHz", 1},       {"hudResolution", 1},  {"hudTime", 1},  {"hudTemperature", 0}, {"hudBattery", 0},
  };
  auto it = defaults.find(key);
  return s.Int(key, it == defaults.end() ? 0 : it->second);
}

const int kViewPercent[] = {35, 50, 65, 100, 160};

// the player's HD texture pack (the app's TexturePacks: one pack, copied into the data folder's textures\pack.c4tex)
std::string gTexturePack;      // its file (Ui::Init)
std::atomic<int> gTexturePackSerial{0};
std::string gDataDir;  // the data folder (Ui::Init): the language packs  // +1 each time it was imported or deleted (ApplySettings opens it again)

std::string sizeText(std::uint64_t bytes) {
  char b[32];
  if (bytes >= (1ull << 30))
    std::snprintf(b, sizeof(b), "%.1f GB", bytes / 1073741824.0);
  else if (bytes >= (1ull << 20))
    std::snprintf(b, sizeof(b), "%.0f MB", bytes / 1048576.0);
  else
    std::snprintf(b, sizeof(b), "%.0f KB", bytes / 1024.0);
  return b;
}

std::string decimal(double v) {
  // "1.5" / "1,5" as the language writes it
  char b[32];
  if (std::fabs(v - std::round(v)) < 1e-6)
    std::snprintf(b, sizeof(b), "%d", static_cast<int>(std::lround(v)));
  else
    std::snprintf(b, sizeof(b), "%.1f", v);
  std::string s = b;
  const std::string code = text::Code(text::Language());
  if (code != "en" && code != "zh" && code != "hi")
    std::replace(s.begin(), s.end(), '.', ',');
  return s;
}

std::string nowStamp() {
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char b[32];
  std::strftime(b, sizeof(b), "%Y%m%d-%H%M%S", &tm);
  return b;
}

std::string windowsPath(std::string p) {
#ifdef _WIN32
  std::replace(p.begin(), p.end(), '/', '\\');
#endif
  return p;
}

std::string fileName(const std::string &path) {
  const size_t slash = path.find_last_of("/\\");
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string fontsFolder() {
#ifdef _WIN32
  wchar_t w[MAX_PATH];
  const UINT n = GetWindowsDirectoryW(w, MAX_PATH);
  char s[MAX_PATH * 3] = "";
  if (n)
    WideCharToMultiByte(CP_UTF8, 0, w, static_cast<int>(n), s, sizeof(s) - 1, nullptr, nullptr);
  return std::string(s) + "\\Fonts\\";
#else
  return "/usr/share/fonts/";
#endif
}

bool exists(const std::string &path) {
  std::error_code ec;
  return std::filesystem::exists(std::filesystem::u8path(path), ec);
}

PFN_vkGetInstanceProcAddr gGetProc = nullptr;
VkInstance gInstance = VK_NULL_HANDLE;

PFN_vkVoidFunction loadVk(const char *name, void *) { return gGetProc ? gGetProc(gInstance, name) : nullptr; }

void uiHook(void *user, void *commandBuffer) { static_cast<Ui *>(user)->Draw(commandBuffer); }

// an image chosen in a file dialog of the setup (SDL calls back from its own thread)
struct Chosen {
  int slot = 0;  // 1, 2 a disc; 3 the data folder; 4 the setup's .gci files; 5 the options' import; 6 export folder
  std::vector<std::string> paths;
};

} // namespace

// the release's name in the menu's language (disc_import.cpp's ReleaseTitle stays English for the logs)
std::string releaseName(const std::string &release) {
  if (release == "debug") return T(desk_release_debug);
  if (release == "eu") return T(desk_release_eu);
  if (release == "us") return T(desk_release_us);
  if (release == "jp") return T(desk_release_jp);
  if (release == "kr") return T(desk_release_kr);
  return ReleaseTitle(release);
}

// --- the state behind the menus -------------------------------------------------------------------------------------

struct Ui::Impl {
  Ui *ui = nullptr;
  SDL_Window *window = nullptr;
  re4gx::GxRenderer *gx = nullptr;
  Settings *settings = nullptr;
  Paths *paths = nullptr;
  Input *input = nullptr;
  std::string version;
  float scale = 1.0f;  // the display's scale (DPI)
  ImFont *regular = nullptr, *bold = nullptr;
  bool vkReady = false;
  bool frame = false;  // Begin started a Dear ImGui frame
  std::uint64_t renderPass = 0;
  ImDrawData *drawData = nullptr;
  int menuLanguageApplied = -2;

  // notes over the game
  std::string note;
  double noteUntil = 0;

  // keyboard / controller: the value cell that had the focus in the last frame and the steps asked for it
  ImGuiID stepTarget = 0, stepTargetNow = 0;
  int pendingStep = 0;
  int pendingPage = 0;
  bool closeAsked = false;
  // the help line of the focused or hovered cell
  std::string help;

  // the options
  int page = kInstant, lastPage = -1;
  bool quitAsked = false;
  unsigned request = 0;
  // the button mapping: the row waiting for a key (-1 none), its column (0 controller, 1 keyboard)
  int bindAction = -1, bindColumn = 0;
  // (1.2.5) the controller's row waits kBindSeconds since bindSince; the triggers' last state while it waits
  static constexpr double kBindSeconds = 5.0;
  double bindSince = 0;
  bool bindTrigL = false, bindTrigR = false;
  std::string mapNote;

  // the setup
  int step = 0;
  std::string disc[3];
  DiscFacts facts[3];
  std::string discError[3];
  int folderChoice = 0;
  std::string otherFolder;
  int cardChoice = 0;
  std::thread importer;
  std::atomic<int> importDisc{0};
  std::atomic<std::uint64_t> importDone{0}, importTotal{0};
  std::atomic<bool> importFinished{false};
  std::string importError;  // set by the import thread before importFinished
  double importStart = 0;
  bool importOk = false;

  // file dialogs: their answers, taken in Begin
  std::mutex chosenLock;
  std::vector<Chosen> chosen;
  // the PC checks: rows whose real file dialog opens by itself, one after the other (RE4_SETUP_DIALOGS, e.g. "21")
  std::string testDialogs;
  bool dialogOpen = false;
  int testFrames = 0;
  // the PC checks: Next, Set up and Start game pressed by themselves after 3 s on their page (RE4_SETUP_AUTO)
  bool testAuto = false;
  int autoFrames = 0;
  bool autoPress() {
    if (!testAuto || ++autoFrames < 180)
      return false;
    autoFrames = 0;
    return true;
  }

  // --- drawing helpers ---
  float S(float v) const { return v * scale; }
  void sectionTitle(const char *title);
  void cellText(ImDrawList *dl, ImFont *font, float size, ImVec2 center, ImU32 colour, const char *s);
  bool choice(const char *id, const char *label, const std::vector<std::string> &values, int *index, float width,
              const char *helpText = nullptr, bool enabled = true);
  bool toggle(const char *id, const char *label, bool on, float width, const char *helpText = nullptr,
              const char *onText = nullptr, const char *offText = nullptr);
  bool slider(const char *id, const char *label, int *value, int lo, int hi, int step, const std::string &shown,
              float width, const char *helpText = nullptr);
  bool button(const char *id, const char *label, float width, bool primary = false, bool enabled = true,
              float height = 0);
  // (1.2.3) an action selector (the app's ArrowSelector.setAction): its name small on top, the value below; the arrows
  // (and left / right) only choose, a click in the middle (Enter, A) does the action: true then. `lit` while it shows
  // that it was done (the app's flash)
  bool picker(const char *id, const char *label, const std::vector<std::string> &values, int *index, float width,
              bool lit, bool enabled = true);
  void paragraph(const char *logical, float width, ImU32 colour = kTextDim);
  void helpLine(float width);
  // a pair of cells side by side
  float pageWidth = 0;  // the page's width (set where a page starts: the cells of a row share it)
  float half() const { return (pageWidth - S(12)) * 0.5f; }
  // the cells of a row (sameRow between them) in the language's order: right to left in Arabic. place() at the start
  // of each cell; noPlace leaves the next cell where the caller put it
  bool rowNext = false, noPlace = false;
  float rowX = 0, rowUsed = 0;
  void sameRow() {
    ImGui::SameLine(0, S(12));
    rowNext = true;
  }
  void place(float width) {
    if (noPlace) {
      noPlace = rowNext = false;
      return;
    }
    if (!rowNext) {
      rowX = ImGui::GetCursorPosX();
      rowUsed = 0;
    }
    rowNext = false;
    if (text::RightToLeft()) {
      const float avail = pageWidth > 0 ? pageWidth : ImGui::GetContentRegionAvail().x;
      ImGui::SetCursorPosX(rowX + std::max(0.0f, avail - rowUsed - width));
    }
    rowUsed += width + S(12);
  }

  bool setInt(const char *key, int v) {
    if (setting(*settings, key) == v)
      return false;
    settings->SetInt(key, v);
    settings->Save();
    request |= kUiApply;
    return true;
  }

  // a question with two answers (the app's dialogs): Cancel / `ok`; `red` the character warning's look
  struct Ask {
    bool open = false, red = false;
    std::string title, text, ok, cancel;
    std::function<void()> yes, no;
  } ask;
  void askDialog();
  void question(const std::string &title, const std::string &text, const std::string &ok, std::function<void()> yes,
                bool red = false, std::function<void()> no = nullptr, const std::string &cancel = std::string()) {
    ask.open = true;
    ask.red = red;
    ask.title = title;
    ask.text = text;
    ask.ok = ok;
    ask.cancel = cancel.empty() ? std::string(T(ingame_cancel)) : cancel;
    ask.yes = std::move(yes);
    ask.no = std::move(no);
  }

  // the instant save and the cheats' buttons: the core does them on its game thread while the menu holds the game;
  // asked from a thread of their own (the app's InstantSlot / Cheat threads), the answer taken in the next frame
  std::thread work;
  ~Impl() {
    langCancel = true;
    if (langWork.joinable())
      langWork.join();
    texCancel = true;
    if (texWork.joinable())
      texWork.join();
    if (work.joinable())
      work.join();
  }
  std::atomic<int> workDone{0};  // 0 idle, 1 running, 2 answered
  int workKind = 0, workWhat = 0, workResult = 0;
  Re4InstantInfo workInfo = {};
  void startWork(int kind, int what);
  void takeWork();
  // the slot as the core said it last: {result, present, canSave, canLoad, ...}
  bool slotKnown = false, slotPresent = false, slotCanSave = false, slotCanLoad = false;
  std::string slotDetails, slotDate, slotStatus;
  std::string cheatNote;
  Id cheatLabel = ingame_cheats;
  // the cheat's name for its answer and whether an owned item is raised to its highest levels (CoreMenu.cheatAction:
  // the weapon buttons, the special weapons of "Into the case")
  std::string cheatName;
  bool cheatRaises = false;
  // (1.2.3) "Into the case": the four selectors' items shown and when their light goes out (ImGui time)
  int pickAt[5] = {0, 0, 0, 0, 0};
  double pickLitUntil[6] = {0, 0, 0, 0, 0, 0};  // [5]: the First Aid Spray's button (1.2.4)
  void cheatPicker(int which, const char *id, Id label, float width);
  bool testPickNext(int which, int *index);
  void instantShow(int result, const Re4InstantInfo &info);
  // the texture pack's import (a copy on a thread of its own, as the app's TexturePacks.importPack)
  std::thread texWork;
  std::atomic<int> texState{0};  // 0 idle, 1 copying, 2 done (texResult)
  std::atomic<bool> texCancel{false};
  std::atomic<std::uint64_t> texDone{0}, texTotal{0};
  std::string texResult;  // the note after it
  void texImport(const std::string &file);
  // the player data's ZIP (the app's PlayerBackup): its export into a folder, its import with the .gci files
  void exportZip(const std::string &folder);
  void importZip(const std::string &file, int *imported, std::string *last);
  // the language pack's import (the app's LanguagePacks.importFrom on a thread of its own)
  std::thread langWork;
  std::atomic<int> langState{0};  // 0 idle, 1 importing, 2 done
  std::atomic<bool> langCancel{false};
  std::atomic<std::uint64_t> langDone{0}, langTotal{0};
  std::string langResult, langNote;
  int langNew = 0;
  void langImport(const std::string &source);
  void langTake();
  void chooseGameLanguage(int choice);
  void texTake();
  void pageMods(float w);
  void cheatButton(const char *id, int what, Id label, float width);

  // pages
  void pageInstant();
  void pagePerformance();
  void pageGraphics();
  void pageWindow();
  void pageControls();
  void pageSound();
  void pageCheats();
  void pageData();
  void pageLanguage();
  void pageSource();
  void saveReport();
  void quitDialog();
  void mappingTable();
  bool bindEvent(const SDL_Event &e);
  std::string keyName(int key, bool pad) const;
  void importCards(const std::vector<std::string> &files);
  void exportCards(const std::string &folder);

  // setup
  void setupDiscs();
  void setupFolder();
  void setupImport();
  void takeDisc(const std::string &path, int row = 0);
  void openDialog(int slot);
};

// --- fonts and style ------------------------------------------------------------------------------------------------

bool Ui::Init(SDL_Window *window, re4gx::GxRenderer *gx, Settings *settings, Paths *paths, Input *input,
              const std::string &version) {
  d_ = new Impl;
  d_->ui = this;
  d_->window = window;
  d_->gx = gx;
  d_->settings = settings;
  d_->paths = paths;
  d_->input = input;
  d_->version = version;
  d_->scale = std::max(1.0f, SDL_GetWindowDisplayScale(window));
  text::SetLanguage(setting(*settings, "menuLanguage"));
  d_->folderChoice = paths->portable ? 1 : 0;
  gTexturePack = paths->dataDir + "/textures/pack.c4tex";
  gDataDir = paths->dataDir;
  d_->menuLanguageApplied = setting(*settings, "menuLanguage");

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
  ImGui_ImplSDL3_InitForVulkan(window);
  // the controller goes to the menus through Event (left / right change values, B closes, LB / RB turn pages)
  ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);

  // Segoe UI with the scripts it lacks merged in (glyphs loaded as they are needed)
  const std::string fonts = fontsFolder();
  auto add = [&](const char *file, bool merge, ImFont *into) -> ImFont * {
    const std::string path = fonts + file;
    if (!exists(path))
      return nullptr;
    ImFontConfig cfg;
    cfg.MergeMode = merge;
    (void)into;  // a merged font goes into the last one added
    cfg.OversampleH = 2;
    return io.Fonts->AddFontFromFileTTF(path.c_str(), 0.0f, &cfg);
  };
  auto family = [&](const char *main, const char *alt) -> ImFont * {
    ImFont *f = add(main, false, nullptr);
    if (!f && alt)
      f = add(alt, false, nullptr);
    if (!f)
      return nullptr;
    add("seguisym.ttf", true, f);
    if (!add("Nirmala.ttf", true, f))
      add("Nirmala.ttc", true, f);
    add("msyh.ttc", true, f);
    add("arial.ttf", true, f);
    return f;
  };
  d_->regular = family("segoeui.ttf", "arial.ttf");
  d_->bold = family("seguisb.ttf", "segoeuib.ttf");
  if (!d_->regular)
    d_->regular = io.Fonts->AddFontDefault();
  if (!d_->bold)
    d_->bold = d_->regular;
  io.FontDefault = d_->regular;

  ImGuiStyle &st = ImGui::GetStyle();
  ImGui::StyleColorsDark(&st);
  st.FontSizeBase = 17.0f;
  st.FontScaleDpi = d_->scale;
  st.WindowRounding = 0;
  st.FrameRounding = 4;
  st.WindowBorderSize = 0;
  st.WindowPadding = ImVec2(0, 0);
  st.ItemSpacing = ImVec2(12, 10);
  st.ScrollbarSize = 10;
  st.Colors[ImGuiCol_WindowBg] = ImGui::ColorConvertU32ToFloat4(kBg);
  st.Colors[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
  st.Colors[ImGuiCol_Text] = ImGui::ColorConvertU32ToFloat4(kText);
  st.Colors[ImGuiCol_NavCursor] = ImGui::ColorConvertU32ToFloat4(kGold);
  st.Colors[ImGuiCol_ScrollbarGrab] = ImGui::ColorConvertU32ToFloat4(kLine);
  st.Colors[ImGuiCol_PopupBg] = ImGui::ColorConvertU32ToFloat4(kSide);
  st.Colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.6f);
  st.ScaleAllSizes(d_->scale);

  // Vulkan's own loader for the backend (vulkan-1.dll is there: the renderer runs on it)
#ifdef _WIN32
  if (HMODULE vk = LoadLibraryW(L"vulkan-1.dll"))
    gGetProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
        reinterpret_cast<void *>(GetProcAddress(vk, "vkGetInstanceProcAddr")));
#endif
  gx->SetUiHook(uiHook, this);
  // the PC checks: the setup's images given beforehand (RE4_SETUP_DISC1 / RE4_SETUP_DISC2)
  if (const char *image = std::getenv("RE4_SETUP_DISC1"))
    d_->takeDisc(image, 1);
  if (const char *image = std::getenv("RE4_SETUP_DISC2"))
    d_->takeDisc(image, 2);
  if (const char *rows = std::getenv("RE4_SETUP_DIALOGS"))
    d_->testDialogs = rows;
  d_->testAuto = std::getenv("RE4_SETUP_AUTO") != nullptr;
  return gGetProc != nullptr;
}

void Ui::AfterPresent() {
  re4gx::GxVkHandles h;
  if (!d_->gx->GetVkHandles(&h))
    return;
  if (d_->vkReady && h.renderPass == d_->renderPass)
    return;
  if (d_->vkReady) {
    // the screen's pass is new (another surface format): the backend's pipeline anew
    ImGui_ImplVulkan_Shutdown();
    d_->vkReady = false;
  }
  gInstance = static_cast<VkInstance>(h.instance);
  if (!ImGui_ImplVulkan_LoadFunctions(h.apiVersion, loadVk, nullptr)) {
    re4_desktop_log("ui", "Dear ImGui: the Vulkan functions could not be loaded");
    return;
  }
  ImGui_ImplVulkan_InitInfo info{};
  info.ApiVersion = h.apiVersion;
  info.Instance = static_cast<VkInstance>(h.instance);
  info.PhysicalDevice = static_cast<VkPhysicalDevice>(h.physicalDevice);
  info.Device = static_cast<VkDevice>(h.device);
  info.QueueFamily = h.queueFamily;
  info.Queue = static_cast<VkQueue>(h.queue);
  info.DescriptorPoolSize = 16;
  // more vertex buffers than the swapchain has pictures in flight, so a resized swapchain never reuses one too early
  info.MinImageCount = std::max<std::uint32_t>(2, h.minImages);
  info.ImageCount = std::max<std::uint32_t>(8, h.images);
  info.PipelineInfoMain.RenderPass = (VkRenderPass)(h.renderPass);
  info.PipelineInfoMain.Subpass = 0;
  info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
  if (!ImGui_ImplVulkan_Init(&info)) {
    re4_desktop_log("ui", "Dear ImGui: the Vulkan backend did not start");
    return;
  }
  d_->renderPass = h.renderPass;
  d_->vkReady = true;
  re4_desktop_log("ui", "menus ready (Dear ImGui " IMGUI_VERSION ", Vulkan)");
}

void Ui::Draw(void *commandBuffer) {
  if (d_->vkReady && d_->drawData && d_->drawData->TotalVtxCount > 0)
    ImGui_ImplVulkan_RenderDrawData(d_->drawData, static_cast<VkCommandBuffer>(commandBuffer));
  d_->drawData = nullptr;
}

// --- events ---------------------------------------------------------------------------------------------------------

bool Ui::Event(const SDL_Event &e) {
  Impl &d = *d_;
  if (e.type == SDL_EVENT_DROP_FILE && !coreRunning) {
    if (e.drop.data)
      d.takeDisc(e.drop.data);
    return true;
  }
  const bool menus = optionsOpen_ || !coreRunning;
  if (!menus) {
    // the game has the input; the menus only follow the mouse's position and the window
    if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || e.type == SDL_EVENT_WINDOW_FOCUS_GAINED ||
        e.type == SDL_EVENT_WINDOW_FOCUS_LOST)
      ImGui_ImplSDL3_ProcessEvent(&e);
    return false;
  }
  if (d.bindAction >= 0 && d.bindEvent(e))
    return true;
  ImGuiIO &io = ImGui::GetIO();
  switch (e.type) {
  case SDL_EVENT_KEY_DOWN:
  case SDL_EVENT_KEY_UP: {
    const bool down = e.type == SDL_EVENT_KEY_DOWN;
    if (down && (e.key.key == SDLK_LEFT || e.key.key == SDLK_RIGHT) && d.stepTarget) {
      d.pendingStep += e.key.key == SDLK_LEFT ? -1 : 1;
      return true;
    }
    if ((e.key.key == SDLK_LEFT || e.key.key == SDLK_RIGHT) && d.stepTarget)
      return true;
    if (down && (e.key.key == SDLK_PAGEUP || e.key.key == SDLK_PAGEDOWN)) {
      d.pendingPage += e.key.key == SDLK_PAGEUP ? -1 : 1;
      return true;
    }
    if (down && e.key.key == SDLK_ESCAPE && optionsOpen_ && !e.key.repeat) {
      d.closeAsked = true;
      return true;
    }
    ImGui_ImplSDL3_ProcessEvent(&e);
    return true;
  }
  case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
  case SDL_EVENT_GAMEPAD_BUTTON_UP: {
    const bool down = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    const auto b = static_cast<SDL_GamepadButton>(e.gbutton.button);
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    if ((b == SDL_GAMEPAD_BUTTON_DPAD_LEFT || b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT) && d.stepTarget) {
      if (down)
        d.pendingStep += b == SDL_GAMEPAD_BUTTON_DPAD_LEFT ? -1 : 1;
      return true;
    }
    if (b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER || b == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) {
      if (down)
        d.pendingPage += b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER ? -1 : 1;
      return true;
    }
    if (b == SDL_GAMEPAD_BUTTON_EAST && optionsOpen_) {
      if (down)
        d.closeAsked = true;
      return true;
    }
    ImGuiKey key = ImGuiKey_None;
    switch (b) {
    case SDL_GAMEPAD_BUTTON_SOUTH: key = ImGuiKey_GamepadFaceDown; break;
    case SDL_GAMEPAD_BUTTON_EAST: key = ImGuiKey_GamepadFaceRight; break;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: key = ImGuiKey_GamepadDpadUp; break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: key = ImGuiKey_GamepadDpadDown; break;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: key = ImGuiKey_GamepadDpadLeft; break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: key = ImGuiKey_GamepadDpadRight; break;
    default: break;
    }
    if (key != ImGuiKey_None)
      io.AddKeyEvent(key, down);
    return true;
  }
  case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    const float v = static_cast<float>(e.gaxis.value) / 32767.0f;
    auto dead = [](float x) { return x > 0.35f ? std::min(1.0f, (x - 0.35f) / 0.5f) : 0.0f; };
    if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) {
      io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickUp, dead(-v) > 0, dead(-v));
      io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickDown, dead(v) > 0, dead(v));
    }
    return true;
  }
  default:
    ImGui_ImplSDL3_ProcessEvent(&e);
    return true;
  }
}

// --- frames ---------------------------------------------------------------------------------------------------------

void Ui::Begin() {
  Impl &d = *d_;
  {
    std::vector<Chosen> chosen;
    {
      std::lock_guard<std::mutex> lock(d.chosenLock);
      chosen.swap(d.chosen);
    }
    for (const Chosen &c : chosen) {
      d.dialogOpen = false;
      if (c.paths.empty())
        continue;
      if (c.slot == 1 || c.slot == 2)
        d.takeDisc(c.paths[0], c.slot);
      else if (c.slot == 3) {
        d.otherFolder = c.paths[0];
        d.folderChoice = 2;
      } else if (c.slot == 4) {
        pendingCards = c.paths;
        d.cardChoice = 1;
      } else if (c.slot == 5)
        d.importCards(c.paths);
      else if (c.slot == 6)
        d.exportCards(c.paths[0]);
      else if (c.slot == 10)
        d.exportZip(c.paths[0]);
      else if (c.slot == 8 || c.slot == 9)
        d.langImport(c.paths[0]);
      else if (c.slot == 7) {
        const std::string file = c.paths[0];
        std::error_code ec;
        if (std::filesystem::exists(std::filesystem::u8path(gTexturePack), ec))
          d.question(T(ingame_hd_replace), F(ingame_hd_replace_text, {fileName(gTexturePack)}), T(ingame_replace),
                     [&d, file]() { d.texImport(file); });
        else
          d.texImport(file);
      }
    }
  }
  const int lang = setting(*d.settings, "menuLanguage");
  if (lang != d.menuLanguageApplied) {
    text::SetLanguage(lang);
    d.menuLanguageApplied = lang;
  }
  // nothing until the backend has the renderer's screen (the first Present makes it; AfterPresent)
  d.frame = d.vkReady;
  if (!d.frame)
    return;
  ImGui_ImplVulkan_NewFrame();
  ImGui_ImplSDL3_NewFrame();
  ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_HasGamepad;
  ImGui::NewFrame();
  d.stepTargetNow = 0;
  d.help.clear();
  d.request = 0;
}

void Ui::End() {
  Impl &d = *d_;
  if (!d.frame)
    return;
  d.stepTarget = d.stepTargetNow;
  d.pendingStep = 0;
  d.pendingPage = 0;
  d.closeAsked = false;
  ImGui::Render();
  d.drawData = ImGui::GetDrawData();
  // the font's new glyphs to the GPU now, outside the renderer's pass
  if (d.vkReady && d.drawData && d.drawData->Textures)
    for (ImTextureData *tex : *d.drawData->Textures)
      if (tex->Status != ImTextureStatus_OK)
        ImGui_ImplVulkan_UpdateTexture(tex);
  if (!d.vkReady)
    d.drawData = nullptr;
}

void Ui::Note(const std::string &textLine, float seconds) {
  d_->note = textLine;
  d_->noteUntil = ImGui::GetTime() + seconds;
}

void Ui::Notes() {
  Impl &d = *d_;
  if (!d.frame)
    return;
  if (d.note.empty() || ImGui::GetTime() > d.noteUntil)
    return;
  const ImVec2 size = ImGui::GetIO().DisplaySize;
  ImDrawList *dl = ImGui::GetForegroundDrawList();
  const char *s = V(d.note);
  const float size16 = ImGui::GetFontSize() * 0.94f;
  const ImVec2 ts = d.regular->CalcTextSizeA(size16, FLT_MAX, 0, s);
  const float pad = d.S(10);
  const ImVec2 p0((size.x - ts.x) * 0.5f - pad, size.y - ts.y - d.S(40) - pad);
  const ImVec2 p1(p0.x + ts.x + pad * 2, p0.y + ts.y + pad * 2);
  const float fade = std::min(1.0f, static_cast<float>(d.noteUntil - ImGui::GetTime()) * 2.0f);
  dl->AddRectFilled(p0, p1, IM_COL32(0x10, 0x12, 0x11, static_cast<int>(0xd8 * fade)), d.S(6));
  dl->AddText(d.regular, size16, ImVec2(p0.x + pad, p0.y + pad),
              IM_COL32(0xec, 0xea, 0xe4, static_cast<int>(0xff * fade)), s);
}

namespace {

// (1.2.2) the battery's outline in the HUD's colour, filled by its level, the % inside; green with a yellow bolt before
// it while plugged in, red at 15 % and below (the app's BatteryIcon, the same proportions): its width for the text size
// `fs`, drawn when `dl` is given with its left edge at `x` and the text's line from `y` to `y + fs`
float batteryIcon(ImDrawList *dl, ImFont *bold, float fs, float x, float y, int percent, bool plugged, ImU32 ink) {
  percent = std::max(0, std::min(100, percent));
  const std::string label = std::to_string(percent) + "%";
  const float inner = fs * 0.78f;
  const float tw = bold->CalcTextSizeA(inner, FLT_MAX, 0, label.c_str()).x;
  const float boltW = plugged ? fs * 0.55f : 0, bodyW = tw + fs * 0.75f, nubW = fs * 0.16f;
  const float width = boltW + bodyW + nubW + fs * 0.1f;
  if (!dl)
    return width;
  const float mid = y + fs * 0.5f, h = fs * 0.9f, stroke = std::max(1.0f, fs * 0.09f);
  if (plugged) {
    const float bw = boltW * 0.8f, bt = mid - h * 0.5f, bh = h;
    const ImVec2 bolt[6] = {ImVec2(x + bw * 0.62f, bt), ImVec2(x + bw * 0.05f, bt + bh * 0.58f),
                            ImVec2(x + bw * 0.45f, bt + bh * 0.58f), ImVec2(x + bw * 0.32f, bt + bh),
                            ImVec2(x + bw * 0.95f, bt + bh * 0.40f), ImVec2(x + bw * 0.55f, bt + bh * 0.40f)};
    dl->AddConcavePolyFilled(bolt, 6, IM_COL32(0xFF, 0xD5, 0x4F, 0xFF));
  }
  const float left = x + boltW, right = left + bodyW;
  const ImVec2 b0(left + stroke / 2, mid - h / 2), b1(right - stroke / 2, mid + h / 2);
  const float r = h * 0.18f, inset = stroke * 1.4f;
  const float fillW = (b1.x - b0.x - 2 * inset) * static_cast<float>(percent) / 100.0f;
  if (fillW > 0) {
    const ImU32 fill = plugged ? IM_COL32(0x35, 0xA0, 0x4A, 0xFF)
                       : percent <= 15 ? IM_COL32(0xD8, 0x44, 0x3A, 0xFF) : IM_COL32(0x8A, 0x8A, 0x8A, 0xFF);
    dl->AddRectFilled(ImVec2(b0.x + inset, b0.y + inset), ImVec2(b0.x + inset + fillW, b1.y - inset), fill, r * 0.6f);
  }
  dl->AddRect(b0, b1, ink, r, stroke);
  const float nh = h * 0.42f;
  dl->AddRectFilled(ImVec2(right, mid - nh / 2), ImVec2(right + nubW, mid + nh / 2), ink, nubW * 0.4f);
  // the % in the middle, white with a dark edge
  const ImVec2 at(left + (bodyW - tw) / 2, mid - inner * 0.5f);
  const ImU32 shade = IM_COL32(0, 0, 0, 0xd0);
  for (int dx = -1; dx <= 1; dx++)
    for (int dy = -1; dy <= 1; dy++)
      if (dx || dy)
        dl->AddText(bold, inner, ImVec2(at.x + dx, at.y + dy), shade, label.c_str());
  dl->AddText(bold, inner, at, IM_COL32(0xFF, 0xFF, 0xFF, 0xFF), label.c_str());
  return width;
}

} // namespace

void Ui::Hud(int place, const std::string &line, const HudExtra &extra) {
  // bottom left, bottom centre, top left, top centre (CoreActivity.FPS_PLACE)
  Impl &d = *d_;
  const bool battery = extra.battery >= 0;
  if (!d.frame || place <= 0 || place > 4 || (line.empty() && extra.temperature.empty() && !battery) || optionsOpen_)
    return;
  const ImVec2 size = ImGui::GetIO().DisplaySize;
  ImDrawList *dl = ImGui::GetForegroundDrawList();
  const float fs = ImGui::GetFontSize() * 0.9f;
  // the parts: the line, the temperature in its colour, the battery's icon; " · " between them
  const std::string gap = " \xC2\xB7 ";
  std::string first = line, temperature;
  if (!extra.temperature.empty())
    temperature = (first.empty() ? "" : gap) + extra.temperature;
  const std::string beforeIcon = battery && !(first.empty() && temperature.empty()) ? gap : "";
  const float w1 = first.empty() ? 0 : d.regular->CalcTextSizeA(fs, FLT_MAX, 0, V(first)).x;
  const float w2 = temperature.empty() ? 0 : d.regular->CalcTextSizeA(fs, FLT_MAX, 0, V(temperature)).x;
  const float w3 = beforeIcon.empty() ? 0 : d.regular->CalcTextSizeA(fs, FLT_MAX, 0, V(beforeIcon)).x;
  const float w4 = battery ? batteryIcon(nullptr, d.bold, fs, 0, 0, extra.battery, extra.plugged, kText) : 0;
  const ImVec2 ts(w1 + w2 + w3 + w4, d.regular->CalcTextSizeA(fs, FLT_MAX, 0, "Hy").y);
  const float pad = d.S(6), margin = d.S(10);
  const bool top = place >= 3, centre = place == 2 || place == 4;
  const ImVec2 p0(centre ? (size.x - ts.x) * 0.5f - pad : margin, top ? margin : size.y - ts.y - pad * 2 - margin);
  const ImVec2 p1(p0.x + ts.x + pad * 2, p0.y + ts.y + pad * 2);
  dl->AddRectFilled(p0, p1, IM_COL32(0x10, 0x12, 0x11, 0xb0), d.S(4));
  float x = p0.x + pad;
  const float y = p0.y + pad;
  if (!first.empty())
    dl->AddText(d.regular, fs, ImVec2(x, y), kText, V(first));
  x += w1;
  if (!temperature.empty()) {
    // (the app's InfoHud.WARM / HOT)
    const ImU32 colour = extra.heat >= 2 ? IM_COL32(0xFF, 0x6E, 0x5A, 0xFF)
                         : extra.heat == 1 ? IM_COL32(0xFF, 0xD5, 0x4F, 0xFF) : kText;
    if (!first.empty()) {
      dl->AddText(d.regular, fs, ImVec2(x, y), kText, V(gap));
      const float g = d.regular->CalcTextSizeA(fs, FLT_MAX, 0, V(gap)).x;
      dl->AddText(d.regular, fs, ImVec2(x + g, y), colour, V(extra.temperature));
    } else {
      dl->AddText(d.regular, fs, ImVec2(x, y), colour, V(temperature));
    }
  }
  x += w2;
  if (!beforeIcon.empty())
    dl->AddText(d.regular, fs, ImVec2(x, y), kText, V(beforeIcon));
  x += w3;
  if (battery)
    batteryIcon(dl, d.bold, fs, x, y, extra.battery, extra.plugged, kText);
}

void Ui::Photo(float alpha, int mask, int effect, bool keyboard) {
  Impl &d = *d_;
  if (!d.frame || alpha <= 0 || optionsOpen_)
    return;
  const ImVec2 size = ImGui::GetIO().DisplaySize;
  ImDrawList *dl = ImGui::GetForegroundDrawList();
  const int a = static_cast<int>(alpha * 255.0f);
  const ImU32 box = IM_COL32(0x10, 0x12, 0x11, static_cast<int>(alpha * 0xb0)), ink = IM_COL32(0xec, 0xea, 0xe4, a);
  const float fs = ImGui::GetFontSize(), small = fs * 0.85f, pad = d.S(10), gap = d.S(8), chipH = d.S(30);
  // the title, the four parts (green shown, grey hidden) and the camera effect (blue when not normal)
  const Id names[4] = {ingame_photo_hud, ingame_photo_leon, ingame_photo_partner, ingame_photo_enemies};
  const Id effects[6] = {ingame_photo_fx_normal, ingame_photo_fx_wide, ingame_photo_fx_tele, ingame_photo_fx_dolly,
                         ingame_photo_fx_dutch, ingame_photo_fx_orbit};
  std::string chips[5];
  float widths[5];
  const char *title = VT(ingame_photo_title);
  float w = d.bold->CalcTextSizeA(fs, FLT_MAX, 0, title).x + 2 * pad;
  for (int i = 0; i < 5; i++) {
    chips[i] = i < 4 ? std::string((mask & (1 << i)) ? "\xE2\x97\x8B " : "\xE2\x97\x8F ") + T(names[i])
                     : std::string("\xE2\x97\x86 ") + T(effects[std::max(0, std::min(5, effect))]);
    widths[i] = d.regular->CalcTextSizeA(small, FLT_MAX, 0, V(chips[i])).x + 2 * pad;
    w += widths[i] + gap;
  }
  const ImVec2 p0(d.S(16), d.S(16));
  dl->AddRectFilled(p0, ImVec2(p0.x + w + gap, p0.y + chipH + 2 * gap), box, d.S(10));
  dl->AddText(d.bold, fs, ImVec2(p0.x + pad, p0.y + gap + (chipH - fs) * 0.5f), ink, title);
  float x = p0.x + pad + d.bold->CalcTextSizeA(fs, FLT_MAX, 0, title).x + pad + gap;
  for (int i = 0; i < 5; i++) {
    const bool hidden = i < 4 && (mask & (1 << i));
    const ImU32 fill = i < 4 ? (hidden ? IM_COL32(0x55, 0x55, 0x55, static_cast<int>(alpha * 0xe0))
                                       : IM_COL32(0x2e, 0x7d, 0x32, static_cast<int>(alpha * 0xe0)))
                             : (effect == 0 ? IM_COL32(0x55, 0x55, 0x55, static_cast<int>(alpha * 0xe0))
                                            : IM_COL32(0x1e, 0x5a, 0xa8, static_cast<int>(alpha * 0xe0)));
    dl->AddRectFilled(ImVec2(x, p0.y + gap), ImVec2(x + widths[i], p0.y + gap + chipH), fill, chipH * 0.5f);
    dl->AddText(d.regular, small, ImVec2(x + pad, p0.y + gap + (chipH - small) * 0.5f), ink, V(chips[i]));
    x += widths[i] + gap;
  }
  // the hint at the bottom, centred, wrapped
  const char *hint = VT(keyboard ? ingame_photo_hint_keys : ingame_photo_hint_pad);
  const float lw = std::min(size.x - d.S(32), d.S(900));
  const ImVec2 ts = d.regular->CalcTextSizeA(small, FLT_MAX, lw - 2 * pad, hint);
  const ImVec2 b0((size.x - lw) * 0.5f, size.y - d.S(16) - ts.y - 2 * gap);
  dl->AddRectFilled(b0, ImVec2(b0.x + lw, b0.y + ts.y + 2 * gap), box, d.S(10));
  dl->AddText(d.regular, small, ImVec2(b0.x + (lw - ts.x) * 0.5f, b0.y + gap), ink, hint, nullptr, lw - 2 * pad);
}

// --- the cells of the pictures --------------------------------------------------------------------------------------

void Ui::Impl::sectionTitle(const char *title) {
  ImGui::Dummy(ImVec2(0, S(4)));
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  std::string upper = title;
  // the Latin section titles in capitals, spaced (others as they are)
  bool latin = true;
  for (unsigned char c : upper)
    if (c >= 0x80)
      latin = false;
  if (latin)
    for (char &c : upper)
      c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  const char *s = V(upper);
  const float size = ImGui::GetFontSize() * 0.78f;
  const ImVec2 ts = bold->CalcTextSizeA(size, FLT_MAX, 0, s);
  const bool rtl = text::RightToLeft();
  const float x = rtl ? p.x + w - ts.x : p.x;
  dl->AddText(bold, size, ImVec2(x, p.y), kTextDim, s);
  const float ly = p.y + ts.y * 0.55f;
  if (rtl)
    dl->AddLine(ImVec2(p.x, ly), ImVec2(x - S(12), ly), kLine);
  else
    dl->AddLine(ImVec2(p.x + ts.x + S(12), ly), ImVec2(p.x + w, ly), kLine);
  ImGui::Dummy(ImVec2(w, ts.y + S(2)));
}

void Ui::Impl::cellText(ImDrawList *dl, ImFont *font, float size, ImVec2 center, ImU32 colour, const char *s) {
  const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0, s);
  dl->AddText(font, size, ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f), colour, s);
}

bool Ui::Impl::choice(const char *id, const char *label, const std::vector<std::string> &values, int *index,
                      float width, const char *helpText, bool enabled) {
  const float h = S(56);
  place(width);
  const bool rtl = text::RightToLeft();
  ImGui::PushID(id);
  ImGui::BeginDisabled(!enabled);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const bool pressed = ImGui::InvisibleButton("cell", ImVec2(width, h));
  const ImGuiID cellId = ImGui::GetItemID();
  const bool hovered = ImGui::IsItemHovered(), focused = ImGui::IsItemFocused();
  ImGui::EndDisabled();
  int step = 0;
  if (pressed && enabled) {
    const float mx = ImGui::GetIO().MousePos.x;
    // a click on the back arrow (left; right in Arabic) steps back, anywhere else forward (Enter / A forward too)
    const bool mouse = ImGui::GetIO().MouseReleased[0] || ImGui::GetIO().MouseClicked[0];
    step = mouse && (rtl ? mx > p.x + width - S(44) : mx < p.x + S(44)) ? -1 : 1;
  }
  if (focused && enabled) {
    stepTargetNow = cellId;
    if (stepTarget == cellId && pendingStep)
      step = rtl ? -pendingStep : pendingStep;  // (Arabic: left is forward)
  }
  if ((focused || hovered) && helpText)
    help = helpText;
  const int n = static_cast<int>(values.size());
  bool changed = false;
  if (step && n > 0) {
    const int next = std::max(0, std::min(n - 1, *index + step));
    if (next != *index) {
      *index = next;
      changed = true;
    }
  }
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec2 q(p.x + width, p.y + h);
  dl->AddRectFilled(p, q, hovered ? kCellHover : kCell, S(5));
  dl->AddRect(p, q, focused ? kGold : kLine, S(5), focused ? S(1.5f) : S(1));
  const ImU32 arrow = enabled ? kText : kTextDim;
  dl->AddLine(ImVec2(p.x + S(42), p.y + S(1)), ImVec2(p.x + S(42), q.y - S(1)), kLine);
  dl->AddLine(ImVec2(q.x - S(42), p.y + S(1)), ImVec2(q.x - S(42), q.y - S(1)), kLine);
  const float fs = ImGui::GetFontSize();
  // back on the left and forward on the right; mirrored in Arabic (forward points left)
  const bool back = *index > 0, forward = *index < n - 1;
  cellText(dl, bold, fs * 1.1f, ImVec2(p.x + S(21), p.y + h * 0.5f), (rtl ? forward : back) ? arrow : kLine,
           "\xE2\x80\xB9");
  cellText(dl, bold, fs * 1.1f, ImVec2(q.x - S(21), p.y + h * 0.5f), (rtl ? back : forward) ? arrow : kLine,
           "\xE2\x80\xBA");
  const float cx = p.x + width * 0.5f;
  cellText(dl, regular, fs * 0.74f, ImVec2(cx, p.y + S(13)), kTextDim, V(label));
  const std::string value = n > 0 && *index >= 0 && *index < n ? values[static_cast<size_t>(*index)] : "";
  cellText(dl, bold, fs * 0.98f, ImVec2(cx, p.y + S(30)), enabled ? (*index > 0 || n == 1 ? kGold : kText) : kTextDim,
           V(value));
  // the dots below the value: one per choice, the chosen one gold
  if (n > 1 && n <= 12) {
    const float gap = S(8), r = S(2.2f);
    float x = cx - gap * (n - 1) * 0.5f;
    for (int i = 0; i < n; i++, x += gap)
      dl->AddCircleFilled(ImVec2(x, p.y + S(46)), r, (rtl ? n - 1 - i : i) == *index ? kGold : kLine);
  }
  ImGui::PopID();
  return changed;
}

bool Ui::Impl::toggle(const char *id, const char *label, bool on, float width, const char *helpText, const char *onText,
                      const char *offText) {
  const float h = S(56);
  place(width);
  ImGui::PushID(id);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const bool pressed = ImGui::InvisibleButton("cell", ImVec2(width, h));
  const bool hovered = ImGui::IsItemHovered(), focused = ImGui::IsItemFocused();
  if (focused) {
    // left / right switch too
    stepTargetNow = ImGui::GetItemID();
  }
  bool flip = pressed;
  if (focused && stepTarget == ImGui::GetItemID() && pendingStep)
    flip = ((text::RightToLeft() ? -pendingStep : pendingStep) > 0) != on;
  if ((focused || hovered) && helpText)
    help = helpText;
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec2 q(p.x + width, p.y + h);
  dl->AddRectFilled(p, q, on ? kGoldFill : (hovered ? kCellHover : kCell), S(5));
  dl->AddRect(p, q, focused ? kGold : (on ? kGoldDim : kLine), S(5), focused ? S(1.5f) : S(1));
  const float fs = ImGui::GetFontSize();
  const float cx = p.x + width * 0.5f;
  cellText(dl, regular, fs * 0.74f, ImVec2(cx, p.y + S(18)), on ? kGold : kTextDim, V(label));
  cellText(dl, bold, fs * 0.98f, ImVec2(cx, p.y + S(37)), on ? kGold : kText,
           V(on ? (onText ? onText : T(ingame_on)) : (offText ? offText : T(ingame_off))));
  ImGui::PopID();
  return flip;
}

bool Ui::Impl::slider(const char *id, const char *label, int *value, int lo, int hi, int step, const std::string &shown,
                      float width, const char *helpText) {
  const float h = S(56);  // (1.2.5) every cell of the options as high as the toggles and selectors (owner)
  place(width);
  const bool rtl = text::RightToLeft();
  ImGui::PushID(id);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("cell", ImVec2(width, h));
  const bool hovered = ImGui::IsItemHovered(), focused = ImGui::IsItemFocused(), active = ImGui::IsItemActive();
  const float fs = ImGui::GetFontSize();
  const float labelW = std::min(width * 0.36f, S(220));
  // the bar from x0 (the lowest value) to x1; Arabic: the label on the right, the value on the left, the bar mirrored
  const float x0 = rtl ? p.x + width - labelW : p.x + labelW, x1 = rtl ? p.x + S(70) : p.x + width - S(70);
  int v = *value;
  if (active && ImGui::IsMouseDown(0) && x1 != x0) {
    const float t = std::max(0.0f, std::min(1.0f, (ImGui::GetIO().MousePos.x - x0) / (x1 - x0)));
    v = lo + static_cast<int>(std::lround(t * (hi - lo) / step)) * step;
  }
  if (focused) {
    stepTargetNow = ImGui::GetItemID();
    if (stepTarget == ImGui::GetItemID() && pendingStep)
      v += (rtl ? -pendingStep : pendingStep) * step;
  }
  v = std::max(lo, std::min(hi, v));
  const bool changed = v != *value;
  *value = v;
  if ((focused || hovered) && helpText)
    help = helpText;
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec2 q(p.x + width, p.y + h);
  dl->AddRectFilled(p, q, hovered ? kCellHover : kCell, S(5));
  dl->AddRect(p, q, focused ? kGold : kLine, S(5), focused ? S(1.5f) : S(1));
  const char *l = V(label);
  const float lw = bold->CalcTextSizeA(fs * 0.92f, FLT_MAX, 0, l).x;
  dl->AddText(bold, fs * 0.92f, ImVec2(rtl ? q.x - S(16) - lw : p.x + S(16), p.y + (h - fs * 0.92f) * 0.5f - S(1)),
              kText, l);
  const float y = p.y + h * 0.5f;
  const float t = hi > lo ? static_cast<float>(v - lo) / static_cast<float>(hi - lo) : 0.0f;
  dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), kLine, S(3));
  dl->AddLine(ImVec2(x0, y), ImVec2(x0 + (x1 - x0) * t, y), kGold, S(3));
  dl->AddCircleFilled(ImVec2(x0 + (x1 - x0) * t, y), S(8), kGold);
  const char *sv = V(shown);
  const ImVec2 ts = regular->CalcTextSizeA(fs * 0.92f, FLT_MAX, 0, sv);
  dl->AddText(regular, fs * 0.92f, ImVec2(rtl ? p.x + S(16) : q.x - S(16) - ts.x, y - ts.y * 0.5f), kText, sv);
  ImGui::PopID();
  return changed;
}

bool Ui::Impl::button(const char *id, const char *label, float width, bool primary, bool enabled, float height) {
  const float h = height > 0 ? height : S(56);  // (1.2.5) as high as the toggles and selectors (owner)
  place(width);
  ImGui::PushID(id);
  ImGui::BeginDisabled(!enabled);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const bool pressed = ImGui::InvisibleButton("button", ImVec2(width, h));
  const bool hovered = ImGui::IsItemHovered(), focused = ImGui::IsItemFocused();
  ImGui::EndDisabled();
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec2 q(p.x + width, p.y + h);
  dl->AddRectFilled(p, q, primary && enabled ? kGoldFill : (hovered && enabled ? kCellHover : kCell), S(5));
  dl->AddRect(p, q, focused ? kGold : (primary && enabled ? kGoldDim : kLine), S(5), focused ? S(1.5f) : S(1));
  cellText(dl, bold, ImGui::GetFontSize() * 1.0f, ImVec2(p.x + width * 0.5f, p.y + h * 0.5f),
           !enabled ? kTextDim : primary ? kGold : kText, V(label));
  ImGui::PopID();
  return pressed && enabled;
}

bool Ui::Impl::picker(const char *id, const char *label, const std::vector<std::string> &values, int *index,
                      float width, bool lit, bool enabled) {
  const float h = S(56);
  place(width);
  const bool rtl = text::RightToLeft();
  ImGui::PushID(id);
  ImGui::BeginDisabled(!enabled);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const bool pressed = ImGui::InvisibleButton("cell", ImVec2(width, h));
  const ImGuiID cellId = ImGui::GetItemID();
  const bool hovered = ImGui::IsItemHovered(), focused = ImGui::IsItemFocused();
  ImGui::EndDisabled();
  int step = 0;
  bool act = false;
  if (pressed && enabled) {
    // a click on an arrow chooses (the back arrow left; right in Arabic), in the middle (or Enter / A) the action
    const float mx = ImGui::GetIO().MousePos.x;
    const bool mouse = ImGui::GetIO().MouseReleased[0] || ImGui::GetIO().MouseClicked[0];
    const bool left = mouse && mx < p.x + S(44), right = mouse && mx > p.x + width - S(44);
    if (left || right)
      step = (left != rtl) ? -1 : 1;
    else
      act = true;
  }
  if (focused && enabled) {
    stepTargetNow = cellId;
    if (stepTarget == cellId && pendingStep)
      step = rtl ? -pendingStep : pendingStep;
  }
  const int n = static_cast<int>(values.size());
  if (step && n > 0)
    *index = std::max(0, std::min(n - 1, *index + step));
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec2 q(p.x + width, p.y + h);
  dl->AddRectFilled(p, q, lit ? kGoldFill : (hovered ? kCellHover : kCell), S(5));
  dl->AddRect(p, q, focused ? kGold : (lit ? kGoldDim : kLine), S(5), focused ? S(1.5f) : S(1));
  const ImU32 arrow = enabled ? kText : kTextDim;
  dl->AddLine(ImVec2(p.x + S(42), p.y + S(1)), ImVec2(p.x + S(42), q.y - S(1)), kLine);
  dl->AddLine(ImVec2(q.x - S(42), p.y + S(1)), ImVec2(q.x - S(42), q.y - S(1)), kLine);
  const float fs = ImGui::GetFontSize();
  const bool back = *index > 0, forward = *index < n - 1;
  cellText(dl, bold, fs * 1.1f, ImVec2(p.x + S(21), p.y + h * 0.5f), (rtl ? forward : back) ? arrow : kLine,
           "\xE2\x80\xB9");
  cellText(dl, bold, fs * 1.1f, ImVec2(q.x - S(21), p.y + h * 0.5f), (rtl ? back : forward) ? arrow : kLine,
           "\xE2\x80\xBA");
  const float cx = p.x + width * 0.5f;
  cellText(dl, regular, fs * 0.74f, ImVec2(cx, p.y + S(13)), lit ? kGold : kTextDim, V(label));
  const std::string value = n > 0 && *index >= 0 && *index < n ? values[static_cast<size_t>(*index)] : "";
  cellText(dl, bold, fs * 0.98f, ImVec2(cx, p.y + S(30)), !enabled ? kTextDim : lit ? kGold : kText, V(value));
  if (n > 1 && n <= 16) {
    const float gap = S(8), r = S(2.2f);
    float x = cx - gap * (n - 1) * 0.5f;
    for (int i = 0; i < n; i++, x += gap)
      dl->AddCircleFilled(ImVec2(x, p.y + S(46)), r, (rtl ? n - 1 - i : i) == *index ? kGold : kLine);
  }
  ImGui::PopID();
  return act && enabled;
}

void Ui::Impl::paragraph(const char *logical, float width, ImU32 colour) {
  // wrapped by words in the text's own order, then each line shaped (Arabic: right aligned)
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const float size = ImGui::GetFontSize() * 0.9f;
  const bool rtl = text::RightToLeft();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  float y = p.y;
  std::string all = logical ? logical : "";
  size_t start = 0;
  while (start <= all.size()) {
    size_t nl = all.find('\n', start);
    const std::string para = all.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
    std::string line;
    size_t i = 0;
    auto flush = [&](const std::string &l) {
      const char *s = V(l);
      const ImVec2 ts = regular->CalcTextSizeA(size, FLT_MAX, 0, s);
      dl->AddText(regular, size, ImVec2(rtl ? p.x + width - ts.x : p.x, y), colour, s);
      y += size * 1.3f;
    };
    while (i <= para.size()) {
      size_t sp = para.find(' ', i);
      const std::string word = para.substr(i, sp == std::string::npos ? std::string::npos : sp - i);
      const std::string trial = line.empty() ? word : line + " " + word;
      // CJK has no spaces: break inside the word by characters when it alone is too wide
      if (regular->CalcTextSizeA(size, FLT_MAX, 0, V(trial)).x > width && !line.empty()) {
        flush(line);
        line = word;
      } else {
        line = trial;
      }
      while (regular->CalcTextSizeA(size, FLT_MAX, 0, V(line)).x > width && line.size() > 3) {
        // cut at a character boundary that fits
        size_t cut = line.size();
        do {
          cut--;
          while (cut > 0 && (static_cast<unsigned char>(line[cut]) & 0xC0) == 0x80)
            cut--;
        } while (cut > 1 && regular->CalcTextSizeA(size, FLT_MAX, 0, V(line.substr(0, cut))).x > width);
        flush(line.substr(0, cut));
        line = line.substr(cut);
      }
      if (sp == std::string::npos)
        break;
      i = sp + 1;
    }
    if (!line.empty())
      flush(line);
    if (nl == std::string::npos)
      break;
    start = nl + 1;
  }
  ImGui::Dummy(ImVec2(width, y - p.y));
}

void Ui::Impl::helpLine(float width) {
  if (!help.empty()) {
    ImGui::Dummy(ImVec2(0, S(2)));
    paragraph(help.c_str(), width);
  }
}

// --- the options ----------------------------------------------------------------------------------------------------

void Ui::ShowPage(int page) {
  if (page >= 0 && page < kPages)
    d_->page = page;
}

void Ui::OpenOptions() {
  optionsOpen_ = true;
  d_->lastPage = -1;
  d_->cheatNote.clear();
  d_->note.clear();
  d_->quitAsked = false;
  d_->bindAction = -1;
  ImGui::GetIO().ClearInputKeys();
}

unsigned Ui::Options() {
  Impl &d = *d_;
  if (!d.frame)
    return 0;
  d.takeWork();
  // the PC checks: RE4_TEST_UI_ACTION does one action of the menus once they are open ("texpack:FILE",
  // "langpack:FILE", "langchoose:ID", "exportzip:FOLDER", "set:KEY=VALUE", "bind:ACTION", "wipe",
  // "shaders")
  static std::string testAction = std::getenv("RE4_TEST_UI_ACTION") ? std::getenv("RE4_TEST_UI_ACTION") : "";
  if (!testAction.empty()) {
    const std::string a = testAction;
    testAction.clear();
    const size_t colon = a.find(':');
    const std::string what = a.substr(0, colon), arg = colon == std::string::npos ? "" : a.substr(colon + 1);
    re4_desktop_log("ui", ("check: " + a).c_str());
    if (what == "texpack") d.texImport(arg);
    else if (what == "langpack") d.langImport(arg);
    else if (what == "langchoose") d.chooseGameLanguage(100 + std::atoi(arg.c_str()));
    else if (what == "exportzip") d.exportZip(arg);
    else if (what == "set") {
      // (1.2.5) "set:KEY=VALUE": a setting changed as by its switch, the options closed again (the game goes on)
      const size_t eq = arg.find('=');
      if (eq != std::string::npos) {
        d.setInt(arg.substr(0, eq).c_str(), std::atoi(arg.c_str() + eq + 1));
        d.closeAsked = true;
      }
    } else if (what == "bind") {
      // (1.2.5) "bind:ACTION": the controller's cell of ACTION waits for a button, as when it is chosen
      d.bindAction = std::atoi(arg.c_str());
      d.bindColumn = 0;
      d.bindSince = ImGui::GetTime();
      d.bindTrigL = d.bindTrigR = false;
      d.mapNote.clear();
    } else if (what == "wipe" || what == "shaders") {
      d.settings->SetInt(what == "wipe" ? "wipeAtStart" : "clearShaders", 1);
      d.settings->Save();
      d.request |= kUiRestart;
    }
  }
  // the instant save's slot looked at each time its page shows (the app: refreshInstant)
  if (d.page == kInstant && d.lastPage != kInstant && coreRunning)
    d.startWork(1, RE4_INSTANT_STATUS);
  d.lastPage = d.page;
  if (d.pendingPage) {
    d.page = (d.page + d.pendingPage + kPages) % kPages;
    d.bindAction = -1;
  }
  const ImVec2 size = ImGui::GetIO().DisplaySize;
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::ColorConvertU32ToFloat4(kBgDim));
  ImGui::Begin("##options", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus);
  ImGui::PopStyleColor();
  const float sideW = d.S(250), footH = d.S(40);
  const bool rtl = text::RightToLeft();
  const float sideX = rtl ? size.x - sideW : 0, pageX = rtl ? 0 : sideW;
  ImDrawList *dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(ImVec2(sideX, 0), ImVec2(sideX + sideW, size.y - footH), kSide);
  dl->AddLine(ImVec2(rtl ? sideX : sideW, 0), ImVec2(rtl ? sideX : sideW, size.y - footH), kLine);

  // the sidebar: the title, Continue, the pages, the report, Quit
  ImGui::SetCursorScreenPos(ImVec2(sideX + d.S(14), d.S(18)));
  ImGui::BeginChild("##side", ImVec2(sideW - d.S(28), size.y - footH - d.S(24)), ImGuiChildFlags_NavFlattened,
                    ImGuiWindowFlags_NoScrollbar);
  {
    const float w = ImGui::GetContentRegionAvail().x;
    ImDrawList *sl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    sl->AddRectFilled(p, ImVec2(p.x + d.S(38), p.y + d.S(38)), IM_COL32(0xb4, 0x22, 0x22, 0xff), d.S(7));
    d.cellText(sl, d.bold, ImGui::GetFontSize() * 1.1f, ImVec2(p.x + d.S(19), p.y + d.S(19)), kText, "4");
    sl->AddText(d.bold, ImGui::GetFontSize() * 1.08f, ImVec2(p.x + d.S(50), p.y - d.S(2)), kText, "CubeEvil4");
    // "CubeEvil4 Options": the brand stands in the first line already
    std::string title = T(ingame_title);
    const size_t brand = title.find("CubeEvil4");
    if (brand != std::string::npos) {
      title.erase(brand, 9);
      while (!title.empty() && title.front() == ' ')
        title.erase(0, 1);
      while (!title.empty() && title.back() == ' ')
        title.pop_back();
    }
    sl->AddText(d.bold, ImGui::GetFontSize() * 1.08f, ImVec2(p.x + d.S(50), p.y + d.S(19)), kText, V(title));
    ImGui::Dummy(ImVec2(w, d.S(54)));
    // the entries' height: lower in a low window, so that all of them fit (13 entries under the title)
    const float eh = std::max(d.S(26), std::min(d.S(40), (size.y - footH - d.S(24) - d.S(150)) / 13.0f -
                                                                ImGui::GetStyle().ItemSpacing.y));
    auto entry = [&](const char *id, const char *label, bool selected) {
      ImGui::PushID(id);
      const ImVec2 q = ImGui::GetCursorScreenPos();
      const bool pressed = ImGui::InvisibleButton("e", ImVec2(w, eh));
      const bool hovered = ImGui::IsItemHovered(), focused = ImGui::IsItemFocused();
      if (selected) {
        sl->AddRectFilled(q, ImVec2(q.x + w, q.y + eh), kGoldFill, d.S(5));
        sl->AddRect(q, ImVec2(q.x + w, q.y + eh), focused ? kGold : kGoldDim, d.S(5));
      } else if (hovered || focused) {
        sl->AddRectFilled(q, ImVec2(q.x + w, q.y + eh), kCellHover, d.S(5));
        if (focused)
          sl->AddRect(q, ImVec2(q.x + w, q.y + eh), kGold, d.S(5));
      }
      const char *s = V(label);
      const float fs = ImGui::GetFontSize();
      const ImVec2 ts = d.regular->CalcTextSizeA(fs, FLT_MAX, 0, s);
      sl->AddText(selected ? d.bold : d.regular, fs,
                  ImVec2(rtl ? q.x + w - d.S(14) - ts.x : q.x + d.S(14), q.y + (eh - fs) * 0.5f - d.S(1)),
                  selected ? kGold : kText, s);
      ImGui::PopID();
      return pressed;
    };
    if (entry("continue", (std::string("\xE2\x96\xB6  ") + T(desk_resume)).c_str(), false))
      d.closeAsked = true;
    ImGui::Dummy(ImVec2(0, d.S(2)));
    sl->AddLine(ImGui::GetCursorScreenPos(), ImVec2(ImGui::GetCursorScreenPos().x + w, ImGui::GetCursorScreenPos().y),
                kLine);
    ImGui::Dummy(ImVec2(0, d.S(4)));
    const Id names[kPages] = {ingame_instant, ingame_graphics, desk_page_window,   ingame_controls, ingame_performance,
                              ingame_audio,   ingame_cheats,   desk_page_data,     desk_page_language, ingame_source};
    for (int i = 0; i < kPages; i++)
      if (entry(std::to_string(i).c_str(), T(names[i]), d.page == i)) {
        d.page = i;
        d.bindAction = -1;
      }
    ImGui::Dummy(ImVec2(0, d.S(2)));
    sl->AddLine(ImGui::GetCursorScreenPos(), ImVec2(ImGui::GetCursorScreenPos().x + w, ImGui::GetCursorScreenPos().y),
                kLine);
    ImGui::Dummy(ImVec2(0, d.S(4)));
    if (entry("report", T(ingame_report_save), false))
      d.saveReport();
    if (entry("quit", T(ingame_quit), false))
      d.quitAsked = true;
  }
  ImGui::EndChild();

  // the page
  ImGui::SetCursorScreenPos(ImVec2(pageX + d.S(28), d.S(22)));
  ImGui::BeginChild("##page", ImVec2(size.x - sideW - d.S(56), size.y - footH - d.S(30)), ImGuiChildFlags_NavFlattened);
  d.pageWidth = ImGui::GetContentRegionAvail().x - d.S(14);  // (room for the scroll bar)
  // the PC checks: the page scrolled down by RE4_TEST_SCROLL pixels (pictures of a long page)
  static const char *testScroll = std::getenv("RE4_TEST_SCROLL");
  if (testScroll)
    ImGui::SetScrollY(static_cast<float>(std::atof(testScroll)));
  switch (d.page) {
  case kInstant: d.pageInstant(); break;
  case kPerformance: d.pagePerformance(); break;
  case kGraphics: d.pageGraphics(); break;
  case kWindow: d.pageWindow(); break;
  case kControls: d.pageControls(); break;
  case kSound: d.pageSound(); break;
  case kCheats: d.pageCheats(); break;
  case kData: d.pageData(); break;
  case kLanguage: d.pageLanguage(); break;
  case kSource: d.pageSource(); break;
  default: break;
  }
  d.helpLine(ImGui::GetContentRegionAvail().x);
  ImGui::Dummy(ImVec2(0, d.S(12)));
  ImGui::EndChild();

  // the footer: the keys
  {
    const float y = size.y - footH;
    dl->AddRectFilled(ImVec2(0, y), ImVec2(size.x, size.y), kSide);
    dl->AddLine(ImVec2(0, y), ImVec2(size.x, y), kLine);
    float x = d.S(24);
    const float fs = ImGui::GetFontSize() * 0.82f;
    auto key = [&](const char *k, const char *what) {
      const ImVec2 ks = d.bold->CalcTextSizeA(fs, FLT_MAX, 0, k);
      const float cy = y + footH * 0.5f;
      dl->AddRectFilled(ImVec2(x, cy - ks.y * 0.5f - d.S(3)), ImVec2(x + ks.x + d.S(12), cy + ks.y * 0.5f + d.S(3)),
                        kCell, d.S(3));
      dl->AddRect(ImVec2(x, cy - ks.y * 0.5f - d.S(3)), ImVec2(x + ks.x + d.S(12), cy + ks.y * 0.5f + d.S(3)), kLine,
                  d.S(3));
      dl->AddText(d.bold, fs, ImVec2(x + d.S(6), cy - ks.y * 0.5f), kText, k);
      x += ks.x + d.S(18);
      const char *w = V(what);
      const ImVec2 ws = d.regular->CalcTextSizeA(fs, FLT_MAX, 0, w);
      dl->AddText(d.regular, fs, ImVec2(x, cy - ws.y * 0.5f), kTextDim, w);
      x += ws.x + d.S(26);
    };
    key("\xE2\x86\x91 \xE2\x86\x93", T(desk_footer_choose));
    key("\xE2\x86\x90 \xE2\x86\x92", T(desk_footer_change));
    key("Enter / A", T(desk_footer_toggle));
    key("Esc / B", T(desk_footer_back));
    key("LB / RB", T(desk_footer_page));
    const char *m = VT(desk_footer_mouse);
    dl->AddText(d.regular, fs, ImVec2(x, y + (footH - fs) * 0.5f), kTextDim, m);
  }
  if (d.quitAsked)
    d.quitDialog();
  else if (d.ask.open)
    d.askDialog();
  ImGui::End();

  unsigned out = d.request;
  if (d.closeAsked && d.bindAction < 0 && !d.quitAsked && !d.ask.open) {
    optionsOpen_ = false;
    out |= kUiCloseOptions;
  }
  return out;
}

void Ui::Impl::quitDialog() {
  ImGui::OpenPopup("##quit");
  const ImVec2 size = ImGui::GetIO().DisplaySize;
  ImGui::SetNextWindowPos(ImVec2(size.x * 0.5f, size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(S(460), 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(24), S(22)));
  ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(kSide));
  if (ImGui::BeginPopupModal("##quit", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize)) {
    const float w = ImGui::GetContentRegionAvail().x;
    const float pageWidthSaved = pageWidth;
    pageWidth = w;
    paragraph(T(ingame_end_question), w, kText);
    ImGui::Dummy(ImVec2(0, S(8)));
    const float bw = (w - S(12)) * 0.5f;
    if (button("cancel", T(ingame_cancel), bw) || closeAsked) {
      quitAsked = false;
      closeAsked = false;
      ImGui::CloseCurrentPopup();
    }
    sameRow();
    if (button("end", T(ingame_end), bw, true))
      request |= kUiQuit;
    pageWidth = pageWidthSaved;
    ImGui::EndPopup();
  }
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
}

void Ui::Impl::pageGraphics() {
  Settings &s = *settings;
  sectionTitle(T(ingame_display));
  {
    // the internal resolution in halves of the GameCube's: 1x .. 6x
    int screenH = 0;
    SDL_GetWindowSizeInPixels(window, nullptr, &screenH);
    const int halves = ScaleHalves(s, screenH);
    std::vector<std::string> values;
    for (int h = 2; h <= 12; h++)
      values.push_back(decimal(h / 2.0) + "\xC3\x97  (" + std::to_string(640 * h / 2) + " \xC3\x97 " +
                       std::to_string(448 * h / 2) + ")");
    int index = halves - 2;
    if (choice("scale", T(desk_internal_resolution), values, &index, half(), T(desk_internal_resolution_help))) {
      setInt("scale", index + 2);
      request |= kUiRescale;
    }
    sameRow();
    int aa = setting(s, "aa");
    const std::vector<std::string> aas = {T(ingame_off), "MSAA 2\xC3\x97", "MSAA 4\xC3\x97", "FXAA"};
    const std::string aaHelp = std::string(T(ingame_fxaa_help)) + " " + T(desk_restart_needed);
    if (choice("aa", T(desk_antialiasing), aas, &aa, half(), aaHelp.c_str()))
      setInt("aa", aa);
    int up = setting(s, "upscaler");
    const std::vector<std::string> ups = {T(ingame_off), T(ingame_upscaler_sgsr), T(ingame_upscaler_fsr)};
    if (choice("upscaler", T(ingame_upscaler), ups, &up, half(), T(ingame_upscaler_help)))
      setInt("upscaler", up);
    sameRow();
    int aniso = setting(s, "aniso");
    const std::vector<std::string> anis = {T(ingame_off), "2\xC3\x97", "4\xC3\x97", "8\xC3\x97", "16\xC3\x97"};
    if (choice("aniso", T(ingame_texture_filter), anis, &aniso, half(), T(desk_restart_needed)))
      setInt("aniso", aniso);
    int shadows = setting(s, "shadows");
    const std::vector<std::string> sh = {T(ingame_off), T(ingame_rt_shadows_figures), T(ingame_rt_shadows_objects)};
    if (choice("shadows", T(ingame_rt_shadows), sh, &shadows, half(), T(ingame_rt_shadows_help)))
      setInt("shadows", shadows);
    sameRow();
    int bloom = setting(s, "bloom");
    const std::vector<std::string> bl = {T(ingame_off), T(ingame_dof_light), T(ingame_dof_strong)};
    if (choice("bloom", T(ingame_bloom), bl, &bloom, half(), T(ingame_bloom_help)))
      setInt("bloom", bloom);
  }
  sectionTitle(T(ingame_effects));
  {
    int dof = setting(s, "dof");
    const std::vector<std::string> dofs = {T(ingame_off), T(ingame_dof_light), T(ingame_dof_strong)};
    if (choice("dof", T(ingame_dof), dofs, &dof, half(), T(ingame_dof_help)))
      setInt("dof", dof);
    sameRow();
    int focus = setting(s, "dofStatic");
    const std::vector<std::string> foci = {T(ingame_dof_dynamic), T(ingame_dof_static)};
    if (choice("focus", T(ingame_dof_focus), foci, &focus, half(), T(ingame_dof_help), dof > 0))
      setInt("dofStatic", focus);
    int flares = setting(s, "flares");
    const std::vector<std::string> fl = {T(ingame_off), T(ingame_flares_lens), T(ingame_flares_both)};
    if (choice("flares", T(ingame_flares), fl, &flares, half(), T(ingame_flares_help)))
      setInt("flares", flares);
    sameRow();
    int sharpen = setting(s, "sharpen");
    const std::vector<std::string> shp = {T(ingame_off), T(ingame_dof_light), T(ingame_dof_strong)};
    if (choice("sharpen", T(ingame_sharpen), shp, &sharpen, half(), T(ingame_sharpen_help)))
      setInt("sharpen", sharpen);
    int colour = setting(s, "colour");
    const std::vector<std::string> cols = {T(ingame_off), T(ingame_colour_warm), T(ingame_colour_horror)};
    if (choice("colour", T(ingame_colour), cols, &colour, half(), T(ingame_colour_help)))
      setInt("colour", colour);
    sameRow();
    int strength = setting(s, "colourStrength") - 1;
    const std::vector<std::string> strs = {T(ingame_dof_light), T(ingame_dof_strong)};
    if (choice("strength", T(ingame_colour_strength), strs, &strength, half(), T(ingame_colour_help), colour > 0))
      setInt("colourStrength", strength + 1);
    int crt = setting(s, "crt");
    const std::vector<std::string> crts = {T(ingame_off), T(ingame_dof_light), T(ingame_dof_strong)};
    if (choice("crt", T(ingame_crt), crts, &crt, half(), T(ingame_crt_help)))
      setInt("crt", crt);
    sameRow();
    if (toggle("tv", T(ingame_tv_filter), setting(s, "tvFilter") != 0, half()))
      setInt("tvFilter", setting(s, "tvFilter") ? 0 : 1);
    if (toggle("words", T(ingame_sharper_text), setting(s, "wordSharpen") != 0, half(), T(ingame_sharper_text_help)))
      setInt("wordSharpen", setting(s, "wordSharpen") ? 0 : 1);
    sameRow();
    if (toggle("psx", T(ingame_psx), setting(s, "psx") != 0, half(), T(ingame_filter_help)))
      setInt("psx", setting(s, "psx") ? 0 : 1);
  }
  sectionTitle(T(ingame_optional_features));
  {
    // the minimap and its treasures and items (the app's Display page)
    if (toggle("minimap", T(ingame_minimap), setting(s, "minimap") != 0, half()))
      setInt("minimap", setting(s, "minimap") ? 0 : 1);
    sameRow();
    int picks = setting(s, "minimapPickups");
    const std::vector<std::string> pickNames = {T(ingame_off), T(ingame_on), T(ingame_minimap_pickups_hidden)};
    if (choice("picks", T(ingame_minimap_pickups), pickNames, &picks, half(), T(ingame_minimap_pickups_help),
               setting(s, "minimap") != 0))
      setInt("minimapPickups", picks);
    // photo mode: the switch (P / L3 then ask for it) and a button that starts it from here
    if (toggle("photo", T(ingame_photo_mode), setting(s, "photoMode") != 0, half(), T(ingame_photo_mode_help)))
      setInt("photoMode", setting(s, "photoMode") ? 0 : 1);
    sameRow();
    if (button("photostart", T(ingame_photo_start), half(), false, setting(s, "photoMode") != 0 && ui->coreRunning,
               S(56)))
      request |= kUiPhoto;
    // the Information HUD: its place (off, bottom left, bottom centre, top left, top centre), then what it shows
    int place = setting(s, "fpsPlace");
    const std::vector<std::string> places = {T(ingame_off), T(ingame_fps_bottom_left), T(ingame_fps_bottom_centre),
                                             T(ingame_fps_top_left), T(ingame_fps_top_centre)};
    if (choice("hud", T(ingame_info_hud), places, &place, half(), T(ingame_hud_help)))
      setInt("fpsPlace", place);
    sameRow();
    const std::string help = std::string(T(ingame_skip_intro_help)) + " " + T(desk_restart_needed);
    if (toggle("intro", T(ingame_skip_intro), setting(s, "skipIntro") != 0, half(), help.c_str()))
      setInt("skipIntro", setting(s, "skipIntro") ? 0 : 1);
    if (place != 0) {
      // (1.2.2) the temperature and the battery, off until ticked (the PC's own help: what Windows lets it read)
      const char *keys[] = {"hudFps", "hudHz", "hudResolution", "hudTime", "hudTemperature", "hudBattery"};
      const Id labels[] = {ingame_hud_fps, ingame_hud_hz, ingame_resolution, ingame_hud_time, ingame_hud_temperature,
                           ingame_hud_battery};
      const std::string hudHelp = std::string(T(ingame_hud_help)) + " " + T(desk_hud_temperature_help);
      for (int i = 0; i < 6; i++) {
        if (i % 2)
          sameRow();
        if (toggle(keys[i], T(labels[i]), setting(s, keys[i]) != 0, half(), i >= 4 ? hudHelp.c_str() : T(ingame_hud_help)))
          setInt(keys[i], setting(s, keys[i]) ? 0 : 1);
      }
    }
  }
}

void Ui::Impl::pagePerformance() {
  // the app's PERFORMANCE page: the view distance and the Potato mode's switches (CoreBridge.potatoMask)
  Settings &s = *settings;
  sectionTitle(T(ingame_potato));
  int view = setting(s, "view");
  const std::vector<std::string> views = {T(ingame_view_very_short), T(ingame_view_short), T(ingame_view_medium),
                                          T(ingame_view_normal), T(ingame_view_far)};
  if (choice("view", T(ingame_potato_view), views, &view, half(), T(ingame_view_help)))
    setInt("view", view);
  sameRow();
  int particles = setting(s, "particles");
  const std::vector<std::string> parts = {T(ingame_particles_normal), T(ingame_particles_less), T(ingame_particles_none)};
  if (choice("particles", T(ingame_potato_particles), parts, &particles, half(), T(ingame_potato_help)))
    setInt("particles", particles);
  if (toggle("weather", T(ingame_potato_weather), setting(s, "weather") != 0, half(), T(ingame_potato_help)))
    setInt("weather", setting(s, "weather") ? 0 : 1);
  sameRow();
  if (toggle("special", T(ingame_potato_special), setting(s, "special") != 0, half(), T(ingame_potato_help)))
    setInt("special", setting(s, "special") ? 0 : 1);
  if (toggle("light", T(ingame_potato_shadows), setting(s, "shadowsLight") != 0, half(), T(ingame_potato_help)))
    setInt("shadowsLight", setting(s, "shadowsLight") ? 0 : 1);
  paragraph(T(ingame_potato_help), ImGui::GetContentRegionAvail().x);
  // frame skip Off / Auto / Normal / Aggressive and 60 FPS: one or the other (the app's CoreMenu.performance)
  sectionTitle(T(ingame_performance));
  {
    const int modes[] = {0, 3, 1, 2};
    const std::vector<std::string> names = {T(ingame_off), T(ingame_skip_auto), T(ingame_skip_normal),
                                            T(ingame_skip_aggressive)};
    int index = 0;
    for (int i = 0; i < 4; i++)
      if (modes[i] == setting(s, "frameSkip"))
        index = i;
    const std::string help = std::string(T(ingame_skip_auto_help)) + " " + T(ingame_skip_or_smooth);
    if (choice("skip", T(ingame_frame_skip), names, &index, half(), help.c_str())) {
      setInt("frameSkip", modes[index]);
      if (modes[index] != 0)
        setInt("smooth60", 0);
    }
    sameRow();
    const std::string smoothHelp = std::string(T(ingame_smooth_help)) + " " + T(ingame_skip_or_smooth);
    if (toggle("smooth", T(ingame_smooth60), setting(s, "smooth60") != 0, half(), smoothHelp.c_str())) {
      const bool on = setting(s, "smooth60") == 0;
      setInt("smooth60", on ? 1 : 0);
      if (on)
        setInt("frameSkip", 0);
    }
  }
}

void Ui::Impl::pageWindow() {
  Settings &s = *settings;
  sectionTitle(T(desk_page_window));
  const bool full = setting(s, "fullscreen") != 0;
  if (toggle("full", T(desk_fullscreen), full, half(), T(desk_hint), T(desk_fullscreen), T(desk_window))) {
    setInt("fullscreen", full ? 0 : 1);
    request |= kUiFullscreen;
  }
  sameRow();
  const int formats[] = {0, 1, 3, 2, 5};
  const std::vector<std::string> names = {"16:9", T(ingame_original_43), T(ingame_43_no_bars), T(ingame_stretched),
                                          T(ingame_native)};
  const int format = setting(s, "aspect");
  int index = 0;
  for (int i = 0; i < 5; i++)
    if (formats[i] == format)
      index = i;
  if (choice("aspect", T(ingame_picture), names, &index, half()))
    setInt("aspect", formats[index]);
}

std::string Ui::Impl::keyName(int key, bool pad) const {
  if (key == kMouseLeft) return T(desk_mouse_left);
  if (key == kMouseRight) return T(desk_mouse_right);
  if (key == kMouseMiddle) return T(desk_mouse_middle);
  if (key == kMouseBack) return T(desk_mouse_back);
  if (key == kMouseForward) return T(desk_mouse_forward);
  if (key >= kPadButton) {
    SDL_GamepadType type = SDL_GAMEPAD_TYPE_XBOXONE;
    if (SDL_Gamepad *g = input->Gamepad())
      type = SDL_GetGamepadType(g);
    const bool ps = type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5;
    const bool nintendo = type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO ||
                          type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR;
    if (key == kPadLeftTrigger) return ps ? "L2" : nintendo ? "ZL" : "LT";
    if (key == kPadRightTrigger) return ps ? "R2" : nintendo ? "ZR" : "RT";
    const auto b = static_cast<SDL_GamepadButton>(key - kPadButton);
    switch (b) {
    case SDL_GAMEPAD_BUTTON_SOUTH:
    case SDL_GAMEPAD_BUTTON_EAST:
    case SDL_GAMEPAD_BUTTON_WEST:
    case SDL_GAMEPAD_BUTTON_NORTH: {
      const SDL_GamepadButtonLabel l = input->Gamepad() ? SDL_GetGamepadButtonLabel(input->Gamepad(), b)
                                                        : SDL_GetGamepadButtonLabelForType(type, b);
      switch (l) {
      case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
      case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
      case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
      case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
      case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return "\xE2\x9C\x95";
      case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return "\xE2\x97\x8B";
      case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return "\xE2\x96\xA1";
      case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return "\xE2\x96\xB3";
      default: break;
      }
      return b == SDL_GAMEPAD_BUTTON_SOUTH ? "A" : b == SDL_GAMEPAD_BUTTON_EAST ? "B" : b == SDL_GAMEPAD_BUTTON_WEST ? "X" : "Y";
    }
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return ps ? "L1" : nintendo ? "L" : "LB";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return ps ? "R1" : nintendo ? "R" : "RB";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return "L3";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return "R3";
    case SDL_GAMEPAD_BUTTON_START: return ps ? "OPTIONS" : nintendo ? "+" : "START";
    case SDL_GAMEPAD_BUTTON_BACK: return ps ? (type == SDL_GAMEPAD_TYPE_PS5 ? "CREATE" : "SHARE") : nintendo ? "\xE2\x88\x92" : "BACK / VIEW";
    default: return "?";
    }
  }
  (void)pad;
  const char *n = SDL_GetScancodeName(static_cast<SDL_Scancode>(key));
  return n && *n ? n : "?";
}

namespace {

// the rows of the button mapping page (the app's ActionMap actions), whether the controller's / the keyboard's
// column can be changed
struct MapRow {
  int action;
  Id label;
  bool padFree, keyFree;
};
// (1.2.5, the project owner: "all controller buttons free, only the D-pad stays fixed") every action of the controller's
// column but the moves and the C stick (the sticks)
const MapRow kRows[] = {
    {kAction, ingame_act_action, true, true},        {kRun, ingame_act_run, true, true},
    {kAim, ingame_act_aim, true, true},              {kFire, ingame_act_fire, true, true},
    {kReload, ingame_act_reload, true, true},        {kKnife, ingame_act_knife, true, true},
    {kSlash, ingame_act_slash, true, true},          {kAshley, ingame_act_ashley, true, true},
    {kInventory, ingame_act_inventory, true, true},  {kMap, ingame_act_map, true, true},
    {kOptions, ingame_act_options, true, true},      {kAppMenu, ingame_act_menu_app, true, false},
    {kMoveForward, ingame_act_forward, false, true}, {kMoveBack, ingame_act_back, false, true},
    {kMoveLeft, ingame_act_left, false, true},       {kMoveRight, ingame_act_right, false, true},
    {kCUp, ingame_act_c_up, false, true},            {kCDown, ingame_act_c_down, false, true},
    {kCLeft, ingame_act_c_left, false, true},        {kCRight, ingame_act_c_right, false, true},
};

// the controller's free buttons: (1.2.5) all but the D-pad (A, B, X, Y, the shoulders, the triggers, START, SELECT, L3,
// R3); until 1.2.4 X, Y, L1, R1, L3, R3 only
bool padFreeButton(int key) {
  if (key == kPadLeftTrigger || key == kPadRightTrigger)
    return true;
  const int b = key - kPadButton;
  return b >= 0 && b < SDL_GAMEPAD_BUTTON_COUNT && b != SDL_GAMEPAD_BUTTON_DPAD_UP && b != SDL_GAMEPAD_BUTTON_DPAD_DOWN &&
         b != SDL_GAMEPAD_BUTTON_DPAD_LEFT && b != SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
}

// the keyboard's fixed keys (the D-pad, confirm, back; the options and the window)
bool keyboardFixed(int key) {
  switch (key) {
  case SDL_SCANCODE_UP: case SDL_SCANCODE_DOWN: case SDL_SCANCODE_LEFT: case SDL_SCANCODE_RIGHT:
  case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_BACKSPACE: case SDL_SCANCODE_F1:
  case SDL_SCANCODE_F11:
    return true;
  default:
    return false;
  }
}

bool combo(int action) { return action == kFire || action == kReload || action == kSlash; }

// a new key for an action: a combination changes its second key; a single key swaps with the action that had it
void assign(ActionMap &m, int action, int key) {
  if (combo(action)) {
    std::vector<int> k = m.Keys(action);
    if (k.size() == 2 && k[0] != key) {
      k[1] = key;
      m.Set(action, k);
    }
    return;
  }
  const std::vector<int> old = m.Keys(action);
  for (int a = 0; a < kActions; a++) {
    if (a == action || combo(a))
      continue;
    const std::vector<int> &k = m.Keys(a);
    if (k.size() == 1 && k[0] == key)
      m.Set(a, old.size() == 1 ? old : std::vector<int>());
  }
  m.Set(action, {key});
  // the combinations follow their first action's key
  auto follow = [&](int a, int first) {
    std::vector<int> k = m.Keys(a);
    // (1.2.2, ActionMap.withKey) not when it would hold and press one key
    if (k.size() == 2 && m.Keys(first).size() == 1 && k[1] != m.Keys(first)[0])
      k[0] = m.Keys(first)[0];
    m.Set(a, k);
  };
  follow(kFire, kAim);
  follow(kReload, kAim);
  follow(kSlash, kKnife);
}

} // namespace

bool Ui::Impl::bindEvent(const SDL_Event &e) {
  // the row waits for a key: Esc cancels; the keyboard column takes keys and mouse buttons, the controller's its
  // free buttons
  ActionMap &m = bindColumn == 0 ? input->PadMap() : input->KeyboardMap();
  int key = 0;
  if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
    if (e.key.scancode == SDL_SCANCODE_ESCAPE && (bindAction != kOptions || bindColumn == 0)) {
      bindAction = -1;
      return true;
    }
    if (bindColumn == 0)
      return true;
    key = static_cast<int>(e.key.scancode);
    if (keyboardFixed(key)) {
      mapNote = T(ingame_map_fixed_key);
      return true;
    }
  } else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && bindColumn == 1) {
    key = e.button.button == SDL_BUTTON_LEFT ? kMouseLeft : e.button.button == SDL_BUTTON_RIGHT ? kMouseRight
          : e.button.button == SDL_BUTTON_MIDDLE ? kMouseMiddle : e.button.button == SDL_BUTTON_X1 ? kMouseBack
          : kMouseForward;
  } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
             (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && bindColumn == 0 &&
              (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER))) {
    // (1.2.5) B is free now, so it no longer cancels: the action's own key again (no change), Esc or kBindSeconds
    // without a press do (mappingTable); the triggers past half way are LT / RT
    if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
      const bool left = e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER;
      bool &was = left ? bindTrigL : bindTrigR;
      const bool now = e.gaxis.value > 16384;
      if (!now || was) {
        was = now;
        return true;
      }
      was = true;
      key = left ? kPadLeftTrigger : kPadRightTrigger;
    } else {
      if (bindColumn != 0)
        return true;
      key = kPadButton + e.gbutton.button;
    }
    if (!padFreeButton(key)) {
      mapNote = T(ingame_map_fixed_dpad);  // (1.2.5) only the D-pad is fixed
      return true;
    }
  } else if (e.type == SDL_EVENT_KEY_UP || e.type == SDL_EVENT_MOUSE_BUTTON_UP || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
             e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
    return true;
  } else {
    return false;
  }
  if (!key)
    return true;
  assign(m, bindAction, key);
  settings->SetStr(bindColumn == 0 ? "map.pad" : "map.kb", m.Save());
  settings->Save();
  mapNote.clear();
  bindAction = -1;
  return true;
}

void Ui::Impl::mappingTable() {
  const float w = ImGui::GetContentRegionAvail().x;
  const float c1 = w * 0.40f, c2 = w * 0.24f;
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const float fs = ImGui::GetFontSize();
  const bool rtl = text::RightToLeft();
  // a column's left edge (x0 .. x0 + cw in the left-to-right table), and its text's place in it (Arabic: mirrored)
  auto colX = [&](float left, float x0, float cw) { return rtl ? left + w - (x0 - left) - cw : x0; };
  auto textX = [&](float x, float cw, ImFont *font, float size, const char *s) {
    return rtl ? x + cw - S(12) - font->CalcTextSizeA(size, FLT_MAX, 0, s).x : x + S(12);
  };
  {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float size = fs * 0.74f;
    const char *heads[3] = {VT(desk_mapping_action), VT(desk_mapping_controller), VT(desk_mapping_keyboard)};
    const float x0s[3] = {p.x, p.x + c1, p.x + c1 + c2}, cws[3] = {c1, c2, w - c1 - c2};
    for (int i = 0; i < 3; i++) {
      const float x = colX(p.x, x0s[i], cws[i]);
      dl->AddText(bold, size, ImVec2(textX(x, cws[i], bold, size, heads[i]), p.y), kTextDim, heads[i]);
    }
    ImGui::Dummy(ImVec2(w, size + S(4)));
  }
  auto keys = [&](const std::vector<int> &k, bool pad) {
    std::string s;
    for (size_t i = 0; i < k.size(); i++)
      s += (i ? " + " : "") + keyName(k[i], pad);
    return s.empty() ? std::string("\xE2\x80\x94") : s;
  };
  for (const MapRow &r : kRows) {
    ImGui::PushID(r.action);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = S(38);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), kCell, S(4));
    {
      const char *label = VT(r.label);
      const float x = colX(p.x, p.x, c1);
      dl->AddText(bold, fs * 0.9f, ImVec2(textX(x, c1, bold, fs * 0.9f, label), p.y + (h - fs * 0.9f) * 0.5f), kText,
                  label);
    }
    for (int col = 0; col < 2; col++) {
      const float cw = col == 0 ? c2 : w - c1 - c2;
      const float x = colX(p.x, col == 0 ? p.x + c1 : p.x + c1 + c2, cw);
      const bool free = col == 0 ? r.padFree : r.keyFree;
      ImGui::SetCursorScreenPos(ImVec2(x, p.y));
      ImGui::PushID(col);
      bool pressed = false;
      if (free)
        pressed = ImGui::InvisibleButton("k", ImVec2(cw, h));
      else
        ImGui::Dummy(ImVec2(cw, h));
      const bool hovered = free && ImGui::IsItemHovered(), focused = free && ImGui::IsItemFocused();
      ImGui::PopID();
      const bool waiting = bindAction == r.action && bindColumn == col;
      if (pressed) {
        bindAction = r.action;
        bindColumn = col;
        bindSince = ImGui::GetTime();
        // (a trigger held as the row was chosen counts only once let go and pressed again)
        SDL_Gamepad *g = input->Gamepad();
        bindTrigL = g && SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 16384;
        bindTrigR = g && SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 16384;
        mapNote.clear();
      }
      if (waiting)
        dl->AddRectFilled(ImVec2(x, p.y), ImVec2(x + cw, p.y + h), kGoldFill, S(4));
      else if (hovered || focused)
        dl->AddRectFilled(ImVec2(x, p.y), ImVec2(x + cw, p.y + h), kCellHover, S(4));
      if (focused)
        dl->AddRect(ImVec2(x, p.y), ImVec2(x + cw, p.y + h), kGold, S(4));
      std::string shown;
      if (waiting) {
        // (1.2.5) the controller's column: the seconds left before it gives up (B can be mapped now)
        const double left = kBindSeconds - (ImGui::GetTime() - bindSince);
        if (col == 0 && left <= 0) {
          bindAction = -1;
          shown = keys(input->PadMap().Keys(r.action), true);
        } else {
          shown = T(desk_mapping_press);
          if (col == 0)
            shown += " (" + std::to_string(static_cast<int>(std::ceil(std::max(0.0, left)))) + ")";
        }
      } else if (col == 0) {
        if (r.action >= kMoveForward && r.action <= kMoveRight)
          shown = T(desk_left_stick);
        else if (r.action >= kCUp && r.action <= kCRight)
          shown = T(desk_right_stick);
        else
          shown = keys(input->PadMap().Keys(r.action), true);
      } else {
        shown = keys(input->KeyboardMap().Keys(r.action), false);
      }
      const char *sv = V(shown);
      ImFont *font = free || waiting ? bold : regular;
      const float tx = textX(x, cw, font, fs * 0.9f, sv);
      dl->AddText(font, fs * 0.9f, ImVec2(tx, p.y + (h - fs * 0.9f) * 0.5f),
                  waiting || free ? kGold : kText, sv);
      if (!free && !waiting) {
        const ImVec2 ts = font->CalcTextSizeA(fs * 0.9f, FLT_MAX, 0, sv);
        const char *fixedWord = VT(desk_mapping_fixed);
        const float fw = regular->CalcTextSizeA(fs * 0.74f, FLT_MAX, 0, fixedWord).x;
        dl->AddText(regular, fs * 0.74f,
                    ImVec2(rtl ? tx - S(6) - fw : tx + S(6) + ts.x, p.y + (h - fs * 0.74f) * 0.5f), kTextDim,
                    fixedWord);
      }
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h + S(5)));
    ImGui::Dummy(ImVec2(w, 0));
    ImGui::PopID();
  }
}

void Ui::Impl::pageControls() {
  Settings &s = *settings;
  auto flip = [&](const char *key) { setInt(key, setting(s, key) ? 0 : 1); };
  {
    const float third = (pageWidth - S(24)) / 3.0f;
    SDL_Gamepad *g = input->Gamepad();
    const std::vector<std::string> pad = {g ? std::string(SDL_GetGamepadName(g) ? SDL_GetGamepadName(g) : "?")
                                            : std::string(T(desk_controller_none))};
    int zero = 0;
    choice("pad", T(ingame_map_controller), pad, &zero, third);
    sameRow();
    if (toggle("vibration", T(ingame_vibration), setting(s, "vibration") != 0, third))
      flip("vibration");
    sameRow();
    if (toggle("alternate", T(ingame_alternate), setting(s, "alternate") != 0, third, T(ingame_alternate_help)))
      flip("alternate");
  }
  // COMFORT CONTROLS (the app's "Control type" and "Assists")
  sectionTitle(T(ingame_comfort));
  if (toggle("autoaim", T(ingame_auto_aim), setting(s, "autoAim") != 0, half(), T(ingame_auto_aim_help)))
    flip("autoAim");
  sameRow();
  if (toggle("run", T(ingame_always_run), setting(s, "alwaysRun") != 0, half(), T(ingame_always_run_help)))
    flip("alwaysRun");
  if (toggle("latch", T(ingame_latch), setting(s, "latchLR") != 0, half(), T(ingame_latch_help)))
    flip("latchLR");
  sameRow();
  if (toggle("latchb", T(ingame_latch_b), setting(s, "latchB") != 0, half(), T(ingame_latch_help)))
    flip("latchB");
  if (toggle("parry", T(ingame_knife_parry), setting(s, "parry") != 0, half(), T(ingame_knife_parry_help)))
    flip("parry");
  sameRow();
  int rapid = setting(s, "rapid");
  const std::vector<std::string> rapids = {T(ingame_off), T(ingame_rapid_firearms), T(ingame_rapid_knife),
                                           T(ingame_rapid_both)};
  if (choice("rapid", T(ingame_rapid_fire), rapids, &rapid, half(), T(ingame_rapid_fire_help)))
    setInt("rapid", rapid);
  if (toggle("quick", T(ingame_quick_weapon), setting(s, "quickWeapon") != 0, half(), T(ingame_quick_weapon_help)))
    flip("quickWeapon");
  sameRow();
  if (toggle("grenades", T(ingame_quick_weapon_grenades), setting(s, "quickGrenades") != 0, half(),
             T(ingame_quick_weapon_help)))
    flip("quickGrenades");
  if (toggle("qte", T(ingame_gentle_qte), setting(s, "gentleQte") != 0, half(), T(ingame_gentle_qte_help)))
    flip("gentleQte");
  sameRow();
  if (toggle("reload", T(ingame_quick_reload), setting(s, "quickReload") != 0, half(), T(ingame_quick_reload_help)))
    flip("quickReload");
  if (toggle("turn", T(ingame_body_turn), setting(s, "bodyTurn") != 0, half(), T(ingame_body_turn_help)))
    flip("bodyTurn");
  sameRow();
  int turn = setting(s, "bodyTurnSpeed");
  if (slider("turnspeed", T(ingame_body_turn_speed), &turn, 25, 400, 25, decimal(turn / 100.0) + "\xC3\x97", half(),
             T(ingame_body_turn_help)))
    setInt("bodyTurnSpeed", turn);
  // AIMING
  sectionTitle(T(ingame_aiming_section));
  {
    int mouse = setting(s, "mouse");
    if (slider("mouse", T(ingame_mouse_sensitivity), &mouse, 25, 300, 25, decimal(mouse / 100.0) + "\xC3\x97", half()))
      setInt("mouse", mouse);
    sameRow();
    if (toggle("invert", T(ingame_aim_invert_v), setting(s, "invert") != 0, half()))
      flip("invert");
    int speed = setting(s, "aimSpeed");
    if (slider("speed", T(ingame_aim_speed), &speed, 50, 300, 10, std::to_string(speed) + " %", half(),
               T(ingame_aim_help)))
      setInt("aimSpeed", speed);
    sameRow();
    // "Controller aim with": locked to the right stick while "Move and aim" is on (the app's aimLocked)
    const bool moveAim = setting(s, "moveAim") != 0;
    int aimWith = moveAim ? 1 : setting(s, "controllerAim");
    const std::vector<std::string> sticks = {T(ingame_aim_left_stick), T(ingame_aim_right_stick)};
    if (choice("aimwith", T(ingame_side_controller_aim), sticks, &aimWith, half(), T(ingame_controller_aim_help),
               !moveAim))
      setInt("controllerAim", aimWith);
  }
  // CONTROLLER, KEYBOARD AND MOUSE: the sticks
  sectionTitle(T(ingame_controller_section));
  {
    int dead = setting(s, "deadZone");
    if (slider("dead", T(ingame_stick_dead_zone), &dead, 0, 30, 5, std::to_string(dead) + " %", half(),
               T(ingame_stick_help)))
      setInt("deadZone", dead);
    sameRow();
    int range = setting(s, "stickRange");
    if (slider("range", T(ingame_stick_range), &range, 50, 100, 5, std::to_string(range) + " %", half(),
               T(ingame_stick_help)))
      setInt("stickRange", range);
    if (toggle("moveaim", T(ingame_move_aim), setting(s, "moveAim") != 0, half(), T(ingame_move_aim_help)))
      flip("moveAim");
    // (1.2.4, GitHub issue 417) "Aim curve" under the stick options, off by default (CoreMenu: under Move and aim)
    sameRow();
    if (toggle("aimcurve", T(ingame_aim_curve), setting(s, "aimCurve") != 0, half(), T(ingame_aim_curve_help)))
      flip("aimCurve");
  }
  // PLAYER VIEW: far camera, field of view; the laser's colour
  sectionTitle(T(ingame_player_view));
  {
    if (toggle("far", T(ingame_far_camera), setting(s, "farCamera") != 0, half(), T(ingame_far_camera_help)))
      flip("farCamera");
    sameRow();
    int fov = setting(s, "fov");
    char shown[16];
    std::snprintf(shown, sizeof(shown), fov > 0 ? "+%d\xC2\xB0" : "%d\xC2\xB0", fov);
    if (slider("fov", T(ingame_fov), &fov, -15, 15, 1, shown, half(), T(ingame_fov_help)))
      setInt("fov", fov);
    int laser = setting(s, "laser");
    const std::vector<std::string> lasers = {T(ingame_laser_red), T(ingame_laser_blue), T(ingame_laser_green),
                                             T(ingame_laser_yellow)};
    if (choice("laser", T(ingame_laser_section), lasers, &laser, half()))
      setInt("laser", laser);
    // (1.2.3) beside the colour: the aim sight, the game's laser beam, its dot only, a small crosshair or none
    // (runtime/laser_colour.cpp, patch 0272; the app's CoreMenu, AIM_SIGHT)
    sameRow();
    int sight = std::max(0, std::min(3, setting(s, "aimSight")));
    const std::vector<std::string> sights = {T(ingame_aim_sight_beam), T(ingame_aim_sight_dot),
                                             T(ingame_aim_sight_cross), T(ingame_off)};
    if (choice("sight", T(ingame_aim_sight), sights, &sight, half(), T(ingame_aim_sight_help)))
      setInt("aimSight", sight);
  }
  sectionTitle(T(ingame_controller_config));
  mappingTable();
  if (!mapNote.empty())
    paragraph(mapNote.c_str(), ImGui::GetContentRegionAvail().x, kOrange);
  paragraph(T(desk_mapping_help), ImGui::GetContentRegionAvail().x);
  // (1.2.5) A and B in the game's menus and at quick-time prompts (CoreMenu: under ingame_map_fixed_controller)
  paragraph(T(ingame_map_controller_menus), ImGui::GetContentRegionAvail().x);
  if (button("reset", T(desk_mapping_reset), S(300))) {
    input->PadMap() = ActionMap::Defaults(ActionMap::kController);
    input->KeyboardMap() = ActionMap::Defaults(ActionMap::kKeyboard);
    settings->Erase("map.pad");
    settings->Erase("map.kb");
    settings->Save();
  }
  paragraph(T(ingame_keyboard_c_help), ImGui::GetContentRegionAvail().x);
}

void Ui::Impl::pageSound() {
  Settings &s = *settings;
  sectionTitle(T(ingame_volume));
  const float w = ImGui::GetContentRegionAvail().x;
  (void)w;
  int music = setting(s, "music");
  if (slider("music", T(ingame_music_volume), &music, 0, 100, 5, std::to_string(music) + " %", half(),
             T(ingame_volume_help)))
    setInt("music", music);
  sameRow();
  if (toggle("musicon", T(ingame_music_volume), setting(s, "musicOn") != 0, half(), T(ingame_volume_help)))
    setInt("musicOn", setting(s, "musicOn") ? 0 : 1);
  int effects = setting(s, "effects");
  if (slider("effects", T(ingame_effects_volume), &effects, 0, 100, 5, std::to_string(effects) + " %", half(),
             T(ingame_volume_help)))
    setInt("effects", effects);
  sameRow();
  if (toggle("effectson", T(ingame_effects_volume), setting(s, "effectsOn") != 0, half(), T(ingame_volume_help)))
    setInt("effectsOn", setting(s, "effectsOn") ? 0 : 1);
}

namespace {
// the cheat word's bits (CoreMenu: INVISIBLE_BIT, RANDOM_ITEMS_BIT, SEED_SHIFT, STEADY_AIM_BIT, the character)
constexpr int kSpecialCostume = 256, kInvisible = 512, kRandomItems = 1024, kSeedShift = 11;
constexpr int kSeedBits = 0xFFFFF << kSeedShift, kCharacterBits = 7 << 5, kExtrasKept = 16;
constexpr unsigned kSteadyAim = 0x80000000u;
int newSeed(int lo) {
  // a seed for the randomizers (the app: new java.util.Random().nextInt)
  static unsigned state = static_cast<unsigned>(std::time(nullptr)) * 2654435761u;
  state = state * 1664525u + 1013904223u;
  return lo + static_cast<int>((state >> 8) % static_cast<unsigned>((1 << 20) - lo));
}
} // namespace

void Ui::Impl::cheatButton(const char *id, int what, Id label, float width) {
  // a one-shot cheat (re4_core_cheat_action): the core does it while the menu holds the game
  if (button(id, T(label), width, false, workDone.load() == 0 && ui->coreRunning)) {
    cheatLabel = label;
    cheatName = T(label);
    cheatRaises = what == 1 || (what >= 5 && what <= 9);
    startWork(2, what);
  }
}

namespace {
// (1.2.3) "Into the case" (CoreMenu PICK_*; runtime/cheats.cpp: the core's action 0x100 + the item): the four lists in
// the app's order, the Handgun first (the project owner, 01.12.2026)
constexpr int kCheatPut = 0x100;
struct PickList {
  std::vector<int> ids;
  std::vector<Id> names;
};
const PickList &pickList(int which) {
  static const PickList lists[5] = {
      {{0x23, 0x21, 0x30, 0x25, 0x27, 0x36, 0x2C, 0x2E, 0x94, 0x2D, 0x2F, 0x29, 0x2A, 0x35},
       {ingame_item_handgun, ingame_item_punisher, ingame_item_tmp, ingame_item_red9, ingame_item_blacktail,
        ingame_cheat_mine, ingame_item_shotgun, ingame_item_rifle, ingame_item_riot_gun, ingame_item_striker,
        ingame_item_rifle_semi, ingame_item_broken_butterfly, ingame_cheat_killer7, ingame_cheat_rocket}},
      {{0x03, 0x34, 0x37, 0x6D},
       {ingame_cheat_matilda, ingame_cheat_chicago, ingame_cheat_handcannon, ingame_item_infinite_launcher}},
      {{0x3F, 0x42, 0x43, 0x44, 0x45, 0xC5, 0xAA},
       {ingame_item_silencer, ingame_item_stock_red9, ingame_item_stock_tmp, ingame_item_scope_rifle,
        ingame_item_scope_semi, ingame_item_scope_infrared, ingame_item_scope_mine}},
      {{0x0E, 0x02, 0x01}, {ingame_item_flash_grenade, ingame_item_incendiary, ingame_item_hand_grenade}},
      // (1.2.4) "Health": the herbs green, red, yellow (CoreMenu PICK_HERBS)
      {{0x06, 0x19, 0x1C}, {ingame_item_green_herb, ingame_item_red_herb, ingame_item_yellow_herb}},
  };
  return lists[which];
}
} // namespace

bool Ui::Impl::testPickNext(int which, int *index) {
  // the PC checks: RE4_TEST_PICK="W:I,W:I,..." presses selector W (0 Weapon .. 3 Grenade, 4 Herb; 5:0 the First Aid
  // Spray's button) with item I shown, one after the other, each once the answer to the one before has come (as a
  // click in its middle)
  static std::vector<std::pair<int, int>> testPicks = [] {
    std::vector<std::pair<int, int>> v;
    if (const char *e = std::getenv("RE4_TEST_PICK"))
      for (const char *c = e; *c;) {
        int w = 0, i = 0, used = 0;
        if (std::sscanf(c, "%d:%d%n", &w, &i, &used) != 2 || used <= 0)
          break;
        v.emplace_back(w, i);
        c += used;
        if (*c == ',')
          c++;
      }
    return v;
  }();
  if (testPicks.empty() || testPicks.front().first != which || workDone.load() != 0 || !ui->coreRunning)
    return false;
  if (index)
    *index = testPicks.front().second;
  testPicks.erase(testPicks.begin());
  return true;
}

void Ui::Impl::cheatPicker(int which, const char *id, Id label, float width) {
  // a selector of "Into the case": the arrows choose, the middle (Enter, A) puts the item shown into the case once and
  // lights the cell up for a moment (the app's CoreMenu.cheatPicker, CHEAT_FLASH_MS)
  const PickList &list = pickList(which);
  std::vector<std::string> names;
  for (Id n : list.names)
    names.push_back(T(n));
  int &at = pickAt[which];
  at = std::max(0, std::min(static_cast<int>(names.size()) - 1, at));
  const double now = ImGui::GetTime();
  int testAt = -1;
  const bool testPress = testPickNext(which, &testAt);
  if (testPress)
    at = std::max(0, std::min(static_cast<int>(names.size()) - 1, testAt));
  if (picker(id, T(label), names, &at, width, now < pickLitUntil[which], workDone.load() == 0 && ui->coreRunning) ||
      testPress) {
    pickLitUntil[which] = now + 0.6;
    cheatName = names[static_cast<size_t>(at)];
    cheatRaises = which == 1;  // a special weapon owned already: raised
    startWork(2, kCheatPut + list.ids[static_cast<size_t>(at)]);
  }
}

void Ui::Impl::pageCheats() {
  Settings &s = *settings;
  // the PC checks: RE4_TEST_CHEAT_UI=N presses the cheat button N once while the game runs
  static int testCheat = std::getenv("RE4_TEST_CHEAT_UI") ? std::atoi(std::getenv("RE4_TEST_CHEAT_UI")) : 0;
  if (testCheat > 0 && workDone.load() == 0 && ui->coreRunning) {
    cheatLabel = ingame_cheat_money;
    cheatName = T(cheatLabel);
    cheatRaises = testCheat == 1 || (testCheat >= 5 && testCheat <= 9);
    startWork(2, testCheat);
    testCheat = 0;
  }
  const int bits = setting(s, "cheats");
  auto setBits = [&](int v) { setInt("cheats", v); };
  auto bitToggle = [&](const char *id, Id label, unsigned bit, const char *help = nullptr) {
    if (toggle(id, T(label), (static_cast<unsigned>(bits) & bit) != 0, half(), help ? help : T(desk_cheats_help)))
      setBits(static_cast<int>(static_cast<unsigned>(bits) ^ bit));
  };
  auto flip = [&](const char *key) { setInt(key, setting(s, key) ? 0 : 1); };
  // PLAYER: health, ammo; invisibility, one-hit kill; steady aim, the costumes
  sectionTitle(T(ingame_cheat_section_player));
  bitToggle("health", ingame_cheat_health, 1);
  sameRow();
  bitToggle("ammo", ingame_cheat_ammo, 2);
  bitToggle("invisible", ingame_cheat_invisible, kInvisible);
  sameRow();
  bitToggle("onehit", ingame_cheat_onehit, 4);
  bitToggle("steady", ingame_cheat_steady, kSteadyAim);
  sameRow();
  {
    // Normal / Leon's jacket / Special (CoreMenu.costumeSwitch: the special costume is bit 256, the jacket its own)
    int costume = (bits & kSpecialCostume) ? 2 : setting(s, "leonJacket") ? 1 : 0;
    const std::vector<std::string> costumes = {T(ingame_cheat_costume_normal), T(ingame_cheat_costume_jacket),
                                               T(ingame_cheat_costume_special)};
    if (choice("costume", T(ingame_cheat_costume), costumes, &costume, half(), T(desk_cheats_help))) {
      setInt("leonJacket", costume == 1 ? 1 : 0);
      setBits(costume == 2 ? (bits | kSpecialCostume) : (bits & ~kSpecialCostume));
    }
  }
  // WEAPONS (1.2.3, the project owner's items 6 and 7): "Into the case", four selectors instead of the six weapon
  // buttons; a weapon at its base levels, a special weapon at its highest (CoreMenu.cheatPicker)
  sectionTitle(T(ingame_cheat_section_weapons));
  paragraph(T(ingame_side_into_case), ImGui::GetContentRegionAvail().x, kTextDim);
  cheatPicker(0, "pickweapon", ingame_cheat_pick_weapon, half());
  sameRow();
  cheatPicker(1, "pickspecial", ingame_cheat_pick_special, half());
  cheatPicker(2, "pickupgrade", ingame_cheat_pick_upgrade, half());
  sameRow();
  cheatPicker(3, "pickgrenade", ingame_cheat_pick_grenade, half());
  // GENERAL & INVENTORY: (1.2.4) health; automatic QTEs, the extra games; the case, the money; stack items, refill;
  // the merchant
  sectionTitle(T(ingame_cheat_section_game));
  // (1.2.4, the project owner's item 4) "Health" before the rest: a First Aid Spray into the case at each press, and the
  // herbs as the "Into the case" selectors (CoreMenu: FIRST_AID_SPRAY, PICK_HERBS; the core's action 0x100 + the item)
  paragraph(T(ingame_side_health), ImGui::GetContentRegionAvail().x, kTextDim);
  {
    const double now = ImGui::GetTime();
    bool spray = button("spray", T(ingame_item_first_aid_spray), half(), now < pickLitUntil[5],
                        workDone.load() == 0 && ui->coreRunning);
    if (!spray && testPickNext(5, nullptr)) spray = true;
    if (spray) {
      pickLitUntil[5] = now + 0.6;
      cheatName = T(ingame_item_first_aid_spray);
      cheatRaises = false;
      startWork(2, kCheatPut + 0x05);
    }
  }
  sameRow();
  cheatPicker(4, "pickherb", ingame_cheat_pick_herb, half());
  bitToggle("qte", ingame_cheat_qte, 8);
  sameRow();
  cheatButton("extras", 4, ingame_cheat_extras, half());
  cheatButton("case", 2, ingame_cheat_case, half());
  sameRow();
  cheatButton("money", 3, ingame_cheat_money, half());
  {
    int stack = setting(s, "stack");
    const std::vector<std::string> steps = {T(ingame_stack_standard), "250", "500", "999"};
    if (choice("stack", T(ingame_cheat_stack), steps, &stack, half(), T(ingame_cheat_stack_help)))
      setInt("stack", stack);
  }
  sameRow();
  cheatButton("refill", 10, ingame_cheat_refill, half());
  const int merchant = setting(s, "merchant");
  if (toggle("weapons", T(ingame_cheat_merchant_weapons), (merchant & 1) != 0, half(), T(ingame_cheat_merchant_help)))
    setInt("merchant", merchant ^ 1);
  sameRow();
  if (toggle("tunes", T(ingame_cheat_merchant_tunes), (merchant & 2) != 0, half(), T(ingame_cheat_merchant_help)))
    setInt("merchant", merchant ^ 2);
  if (!cheatNote.empty())
    paragraph(cheatNote.c_str(), ImGui::GetContentRegionAvail().x, kGold);
  // ENEMIES AND WORLD: random items and enemies; health bars, more enemies; bloody mode, neck break
  sectionTitle(T(ingame_cheat_section_world));
  if (toggle("items", T(ingame_cheat_random_items), (bits & kRandomItems) != 0, half(),
             T(ingame_cheat_random_items_help))) {
    // a new seed each time it goes on (CoreMenu.withRandomItems)
    const int clean = bits & ~(kRandomItems | kSeedBits);
    setBits((bits & kRandomItems) ? clean : clean | kRandomItems | ((newSeed(0) << kSeedShift) & kSeedBits));
  }
  sameRow();
  if (toggle("enemies", T(ingame_cheat_random_enemies), setting(s, "enemySeed") != 0, half(),
             T(ingame_cheat_random_enemies_help)))
    setInt("enemySeed", setting(s, "enemySeed") ? 0 : newSeed(1));
  if (toggle("bars", T(ingame_health_bars), setting(s, "healthBars") != 0, half(), T(ingame_health_bars_help)))
    flip("healthBars");
  sameRow();
  if (toggle("more", T(ingame_more_enemies), setting(s, "moreEnemies") != 0, half(), T(ingame_more_enemies_help)))
    setInt("moreEnemies", setting(s, "moreEnemies") ? 0 : newSeed(1));
  if (toggle("bloody", T(ingame_cheat_bloody), setting(s, "bloody") != 0, half(), T(ingame_cheat_bloody_help)))
    flip("bloody");
  // "Neck break (HUNK)" beside it (1.2.2, GitHub issue 401; CoreMenu's place): Leon finishes a staggered Ganado as
  // HUNK does; off by default
  sameRow();
  if (toggle("neck", T(ingame_cheat_neck_break), setting(s, "neckBreak") != 0, half(),
             T(ingame_cheat_neck_break_help)))
    flip("neckBreak");
  // PLAYER CHARACTER: Leon; Ada, HUNK; Krauser, Wesker (a warning before any but Leon)
  sectionTitle(T(ingame_cheat_character));
  {
    const char *names[] = {"Leon", "Ada", "HUNK", "Krauser", "Wesker"};
    const int values[] = {0, 2, 3, 4, 5};
    const int current = (bits & kCharacterBits) >> 5;
    for (int i = 0; i < 5; i++) {
      if (i == 2 || i == 4)
        sameRow();
      const float width = i == 0 ? pageWidth : half();
      if (button(names[i], names[i], width, values[i] == current)) {
        const int value = values[i];
        auto choose = [this, value]() {
          const int now = setting(*settings, "cheats");
          setInt("cheats", (now & ~kCharacterBits) | (value << 5));
        };
        if (value == 0 || value == current)
          choose();
        else
          question(names[i], T(ingame_cheat_character_warning), T(ingame_understood), choose, true);
      }
    }
    paragraph(T(ingame_cheat_character_help), ImGui::GetContentRegionAvail().x);
  }
  paragraph(T(ingame_cheats_help), ImGui::GetContentRegionAvail().x);
  pageMods(ImGui::GetContentRegionAvail().x);
}

void Ui::Impl::texImport(const std::string &file) {
  if (texState.load() != 0)
    return;
  if (texWork.joinable())
    texWork.join();
  texCancel = false;
  texDone = 0;
  texTotal = 0;
  texState = 1;
  texWork = std::thread([this, file]() {
    // copied as pack.c4tex.part, checked by opening it, then put in place of the old one
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path target = fs::u8path(gTexturePack), part = fs::u8path(gTexturePack + ".part");
    fs::create_directories(target.parent_path(), ec);
    std::string result;
    std::ifstream in(fs::u8path(file), std::ios::binary);
    const std::uint64_t total = in ? static_cast<std::uint64_t>(fs::file_size(fs::u8path(file), ec)) : 0;
    texTotal = total;
    const fs::space_info space = fs::space(target.parent_path(), ec);
    if (!in) {
      result = F(ingame_hd_read_failed, {fileName(file)});
    } else if (!ec && space.available < total + (100ull << 20)) {
      result = F(ingame_hd_no_space, {sizeText(total), sizeText(space.available)});
    } else {
      std::ofstream out(part, std::ios::binary | std::ios::trunc);
      std::vector<char> buffer(8 << 20);
      std::uint64_t done = 0;
      while (out && in && !texCancel) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize n = in.gcount();
        if (n <= 0)
          break;
        out.write(buffer.data(), n);
        done += static_cast<std::uint64_t>(n);
        texDone = done;
      }
      out.close();
      std::string why;
      std::size_t images = 0;
      bool opened = false;
      if (!texCancel && out && done == total) {
        re4gx::TexPack check;  // (closed again before the rename)
        opened = check.Open(part.u8string(), &why);
        images = check.Count();
      }
      if (texCancel) {
        result = T(ingame_hd_cancelled);
      } else if (!out || done != total) {
        result = T(ingame_hd_incomplete);
      } else if (!opened) {
        result = why.find("version") != std::string::npos ? T(ingame_hd_other_version) : T(ingame_hd_not_pack);
        re4_desktop_log("textures", ("not a pack: " + why).c_str());
      } else {
        fs::remove(target, ec);
        fs::rename(part, target, ec);
        result = ec ? F(ingame_hd_read_failed, {ec.message()}) : F(ingame_hd_imported, {std::to_string(images)});
        gTexturePackSerial++;
      }
      fs::remove(part, ec);
    }
    re4_desktop_log("textures", result.c_str());
    texResult = result;
    texState = 2;
  });
}

void Ui::Impl::texTake() {
  if (texState.load() != 2)
    return;
  if (texWork.joinable())
    texWork.join();
  texState = 0;
  cheatNote = texResult;
  request |= kUiApply;
}

void Ui::Impl::pageMods(float w) {
  // MODS: the HD texture pack (the app's CoreMenu.mods): its line, Import (Cancel while it runs) and Delete, the
  // switch, Sharpness, Costumes and Weapons
  Settings &s = *settings;
  texTake();
  sectionTitle(T(ingame_mods));
  std::error_code ec;
  const bool have = std::filesystem::exists(std::filesystem::u8path(gTexturePack), ec);
  std::string line;
  if (texState.load() == 1) {
    line = F(ingame_hd_importing, {sizeText(texDone.load()), sizeText(texTotal.load())});
  } else if (have) {
    static int shownSerial = -1;
    static std::string shown;
    if (shownSerial != gTexturePackSerial.load()) {
      shownSerial = gTexturePackSerial.load();
      re4gx::TexPack pack;
      std::string why;
      if (pack.Open(gTexturePack, &why)) {
        const std::string name = pack.Info("name").empty() ? fileName(gTexturePack) : pack.Info("name");
        shown = F(ingame_hd_info, {name, std::to_string(pack.Count()),
                                   sizeText(std::filesystem::file_size(std::filesystem::u8path(gTexturePack), ec)),
                                   pack.Info("created")});
      } else {
        shown = T(ingame_hd_damaged);
      }
    }
    line = shown;
  } else {
    line = T(ingame_hd_none);
  }
  paragraph(line.c_str(), w, kText);
  if (texState.load() == 1) {
    if (button("hdcancel", T(ingame_hd_cancel), half()))
      texCancel = true;
  } else if (button("hdimport", T(ingame_hd_import), half()))
    openDialog(7);
  sameRow();
  if (button("hddelete", T(ingame_hd_delete), half(), false, have && texState.load() == 0))
    question(T(ingame_hd_delete), T(ingame_hd_delete_text), T(ingame_hd_delete_yes), [this]() {
      std::error_code e;
      std::filesystem::remove(std::filesystem::u8path(gTexturePack), e);
      gTexturePackSerial++;
      cheatNote = T(ingame_hd_deleted);
      request |= kUiApply;
    });
  if (toggle("hdon", T(ingame_hd_textures), setting(s, "hdTextures") != 0 && have, half(), T(ingame_hd_help)))
    setInt("hdTextures", setting(s, "hdTextures") ? 0 : 1);
  sameRow();
  int half_ = setting(s, "hdHalf");
  const std::vector<std::string> sharp = {T(ingame_hd_full), T(ingame_hd_half)};
  if (choice("hdhalf", T(ingame_hd_sharpness), sharp, &half_, half(), T(ingame_hd_help), have))
    setInt("hdHalf", half_);
  const std::vector<std::string> groups = {T(ingame_hd_original), T(ingame_hd_pack)};
  int costumes = setting(s, "hdCostumes");
  if (choice("hdcostumes", T(ingame_hd_costumes), groups, &costumes, half(), T(ingame_hd_groups_help), have))
    setInt("hdCostumes", costumes);
  sameRow();
  int weapons = setting(s, "hdWeapons");
  if (choice("hdweapons", T(ingame_hd_weapons), groups, &weapons, half(), T(ingame_hd_groups_help), have))
    setInt("hdWeapons", weapons);
  paragraph(T(ingame_hd_help), w);

  // LANGUAGE PACKS (the app's CoreMenu.languagePack): each pack's line with Delete, the import's progress, Import
  langTake();
  sectionTitle(T(ingame_lang_packs));
  const std::vector<LangPack> packs = LangPacks(paths->dataDir);
  const int inUse = ui->coreRunning ? LanguagePackChosen(s) : 0;
  const char *names[7] = {"", "", "English", "Deutsch", "Fran\xC3\xA7" "ais", "Espa\xC3\xB1ol", "Italiano"};
  for (const LangPack &p : packs) {
    const std::string replaced = p.language == 0 ? T(ingame_lang_japanese_mode) : names[std::max(2, std::min(6, p.language))];
    std::string info = F(ingame_lang_info, {p.name, replaced, std::to_string(p.replaced), sizeText(p.bytes), p.imported});
    if (inUse == p.id)
      info += " \xC2\xB7 " + std::string(T(ingame_lang_in_use));
    paragraph(info.c_str(), w, kText);
    const int id = p.id;
    const std::string name = p.name;
    if (button(("langdel" + std::to_string(id)).c_str(), T(ingame_lang_delete), half(), false, langState.load() == 0))
      question(T(ingame_lang_delete), F(ingame_lang_delete_text, {name}), T(ingame_hd_delete_yes), [this, id]() {
        // the pack in use: the game goes back to Windows' language first
        if (LanguagePackChosen(*settings) == id)
          chooseGameLanguage(0);
        LangPackDelete(paths->dataDir, id);
        langNote = T(ingame_lang_deleted);
      });
  }
  if (langState.load() == 1)
    paragraph(F(ingame_lang_importing, {sizeText(langDone.load()), sizeText(langTotal.load())}).c_str(), w, kGold);
  else if (!langNote.empty())
    paragraph(langNote.c_str(), w, kGold);
  else if (packs.empty())
    paragraph(T(ingame_lang_none), w, kText);
  if (langState.load() == 1) {
    if (button("langcancel", T(ingame_hd_cancel), half()))
      langCancel = true;
  } else {
    if (button("langzip", (std::string(T(ingame_lang_import)) + " (" + T(ingame_lang_zip) + ")").c_str(), half()))
      openDialog(8);
    sameRow();
    if (button("langfolder", (std::string(T(ingame_lang_import)) + " (" + T(ingame_lang_folder) + ")").c_str(), half()))
      openDialog(9);
  }
  paragraph(T(ingame_lang_help), w);
}

void Ui::Impl::langImport(const std::string &source) {
  if (langState.load() != 0)
    return;
  if (langWork.joinable())
    langWork.join();
  langCancel = false;
  langDone = 0;
  langTotal = 0;
  langNote.clear();
  langState = 1;
  const std::string data = paths->dataDir;
  langWork = std::thread([this, source, data]() {
    int id = 0;
    langResult = LangPackImport(data, source, &id, [this](std::uint64_t done, std::uint64_t total) {
      langDone = done;
      langTotal = total;
    }, &langCancel);
    langNew = langResult.empty() ? id : 0;
    langState = 2;
  });
}

void Ui::Impl::langTake() {
  if (langState.load() != 2)
    return;
  if (langWork.joinable())
    langWork.join();
  langState = 0;
  if (!langResult.empty()) {
    // the refusal's text (CoreMenu.languageProblem): "reason\tfile\tdetail..."
    const size_t t1 = langResult.find('\t');
    const int reason = std::atoi(langResult.substr(0, t1).c_str());
    std::string file = t1 == std::string::npos ? "" : langResult.substr(t1 + 1, langResult.find('\t', t1 + 1) - t1 - 1);
    switch (reason) {
    case 1: langNote = T(ingame_lang_no_discs); break;
    case 2: langNote = T(ingame_lang_not_european); break;
    case 3: langNote = F(ingame_lang_program_file, {file}); break;
    case 4: langNote = F(ingame_lang_not_text, {file}); break;
    case 5: langNote = F(ingame_lang_more_than_text, {file}); break;
    case 6: langNote = F(ingame_lang_not_on_disc, {file}); break;
    case 7: langNote = F(ingame_lang_damaged, {file}); break;
    case 8: langNote = T(ingame_lang_no_changes); break;
    case 9: langNote = T(ingame_lang_no_space); break;
    case 11: langNote = T(ingame_lang_not_pack); break;
    case 12: langNote = T(ingame_lang_cancelled); break;
    case 13: langNote = F(ingame_lang_two_copies, {file}); break;
    case 15: langNote = T(ingame_lang_no_language); break;
    case 16: langNote = T(ingame_lang_bad_zip); break;
    default: langNote = F(ingame_lang_read_failed, {file.empty() ? langResult : file}); break;
    }
    return;
  }
  LangPack pack;
  if (!LangPackInfo(paths->dataDir, langNew, &pack))
    return;
  // a pack of the same name before it goes (the app: Info.replaces), unless it is in use
  for (const LangPack &old : LangPacks(paths->dataDir))
    if (old.id != pack.id && old.name == pack.name && LanguagePackChosen(*settings) != old.id)
      LangPackDelete(paths->dataDir, old.id);
  const char *names[7] = {"", "", "English", "Deutsch", "Fran\xC3\xA7" "ais", "Espa\xC3\xB1ol", "Italiano"};
  const std::string replaced =
      pack.language == 0 ? T(ingame_lang_japanese_mode) : names[std::max(2, std::min(6, pack.language))];
  const std::string text = (pack.language == 0 ? F(ingame_lang_imported_text_japanese, {std::to_string(pack.replaced)})
                                                : F(ingame_lang_imported_text, {std::to_string(pack.replaced), replaced})) +
                           " " + pack.name;
  const int id = pack.id;
  const bool european = ui->release == "eu";
  if (european && ui->coreRunning)
    question(T(ingame_lang_imported_title), text, T(ingame_lang_play), [this, id]() { chooseGameLanguage(100 + id); },
             false, nullptr, T(ingame_lang_later));
  else
    langNote = text;
}

void Ui::Impl::chooseGameLanguage(int choice) {
  // the game language and the language pack (CoreActivity.changeGameLanguage): restarts the game with them
  setInt("gameLanguage", choice);
  if (!ui->coreRunning || ui->release != "eu")
    return;
  const int id = LanguagePackChosen(*settings);
  re4_core_restart_game(GameLanguage(*settings) | 0x200 | (id != 0 ? 0x100 | id << 12 : 0));
  closeAsked = true;
}

// --- the instant save (the app's main page: CoreMenu.home, instant, showInstant) ----------------------------------

void Ui::Impl::startWork(int kind, int what) {
  if (workDone.load() != 0)
    return;
  if (work.joinable())
    work.join();
  workKind = kind;
  workWhat = what;
  workDone = 1;
  if (kind == 1)
    slotStatus = T(what == 0 ? ingame_instant_checking : ingame_instant_working);
  work = std::thread([this, kind, what]() {
    Re4InstantInfo info = {};
    const int result = kind == 1 ? re4_core_instant(what, &info) : re4_core_cheat_action(what);
    workInfo = info;
    workResult = result;
    workDone = 2;
  });
}

void Ui::Impl::takeWork() {
  if (workDone.load() != 2)
    return;
  if (work.joinable())
    work.join();
  workDone = 0;
  const int result = workResult;
  if (workKind == 1) {
    if (workWhat != RE4_INSTANT_STATUS) {
      char line[160];
      std::snprintf(line, sizeof(line), "instant save: %s, result %d (r%03x, play time %u s)",
                    workWhat == RE4_INSTANT_SAVE ? "save" : "load", result, workInfo.room, workInfo.playTime);
      re4_desktop_log("ui", line);
    }
    instantShow(result, workInfo);
    if (workWhat == 2 && result == RE4_INSTANT_OK)
      closeAsked = true;  // loaded: back to the game (the app closes its menu)
    else if (workWhat == 1 && result == RE4_INSTANT_OK)
      slotStatus = T(ingame_instant_saved);
    return;
  }
  // a cheat's answer (CoreMenu.cheatAction): 1 done, 2 already / raised, 0 not now, -1 no room, 3 queued
  const int what = workWhat;
  re4_desktop_log("ui", ("cheat button " + std::to_string(what) + ": result " + std::to_string(result)).c_str());
  if (what == 4 && (result == 1 || result == 2 || result == 3)) {
    setInt("cheats", setting(*settings, "cheats") | kExtrasKept);
    if (result == 2) {
      cheatNote = T(ingame_cheat_extras_already);
    } else {
      question(T(ingame_language_restart_title), T(ingame_cheat_extras_text), T(ingame_restart),
               [this]() {
                 re4_core_restart_game(0);
                 closeAsked = true;
               },
               false, [this]() { cheatNote = T(ingame_cheat_extras_later); }, T(ingame_later));
    }
    return;
  }
  const std::string label = cheatName.empty() ? std::string(T(cheatLabel)) : cheatName;
  if (result == 1) cheatNote = F(ingame_cheat_done, {label});
  else if (result == 2 && what == 10) cheatNote = T(ingame_cheat_refill_full);
  else if (result == 2 && cheatRaises) cheatNote = F(ingame_cheat_raised, {label});
  else if (result == 2) cheatNote = F(ingame_cheat_already, {label});
  else if (result == 0) cheatNote = T(ingame_cheat_not_now);
  else if (result == -1) cheatNote = T(ingame_cheat_no_room);
  else if (result == 3) cheatNote = T(ingame_cheat_queued);
  else cheatNote = T(ingame_cheat_unsupported);
  re4_desktop_log("ui", ("cheat note: " + cheatNote).c_str());
}

void Ui::Impl::instantShow(int result, const Re4InstantInfo &info) {
  slotKnown = true;
  slotCanSave = info.canSave != 0;
  slotCanLoad = info.canLoad != 0;
  if (result == RE4_INSTANT_BUSY) {
    slotStatus = T(ingame_instant_unavailable);  // busy: the slot's details stay
    if (slotDetails.empty())
      slotDetails = "\xE2\x80\x94";
    return;
  }
  slotPresent = info.present != 0;
  if (slotPresent) {
    char room[16], play[32], chapter[16];
    std::snprintf(room, sizeof(room), "r%03x", info.room);
    std::snprintf(play, sizeof(play), "%02u:%02u:%02u", info.playTime / 3600, info.playTime / 60 % 60, info.playTime % 60);
    std::snprintf(chapter, sizeof(chapter), "%u\xE2\x80\x93%u", info.chapter / 100, info.chapter % 100);
    slotDetails = F(ingame_slot_details, {chapter, room, play});
    const std::time_t when = static_cast<std::time_t>(info.savedAt);
    char date[64] = "";
    if (const std::tm *t = std::localtime(&when))
      std::strftime(date, sizeof(date), "%Y-%m-%d %H:%M", t);
    slotDate = F(ingame_slot_date, {date});
  } else {
    slotDetails = T(ingame_instant_empty);
    slotDate.clear();
  }
  if (result == RE4_INSTANT_UNSUPPORTED) slotStatus = T(ingame_instant_unsupported);
  else if (result == RE4_INSTANT_BAD) slotStatus = T(ingame_instant_damaged);
  else if (result == RE4_INSTANT_IO) slotStatus = T(ingame_instant_failed);
  else if (!slotCanSave && info.reserved != 0) slotStatus = T(ingame_instant_no_save);
  else if (!slotCanSave && !slotCanLoad) slotStatus = T(ingame_instant_unavailable);
  else slotStatus.clear();
}

void Ui::Impl::pageInstant() {
  sectionTitle(T(ingame_instant));
  const float w = ImGui::GetContentRegionAvail().x;
  // the slot's box: its name and details at the start side, Save and Load at the end
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = S(96);
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), kCell, S(6));
  dl->AddRect(p, ImVec2(p.x + w, p.y + h), kLine, S(6));
  const bool rtl = text::RightToLeft();
  const float fs = ImGui::GetFontSize();
  auto line = [&](ImFont *font, float size, float y, ImU32 colour, const std::string &t) {
    const char *v = V(t);
    const float tw = font->CalcTextSizeA(size, FLT_MAX, 0, v).x;
    dl->AddText(font, size, ImVec2(rtl ? p.x + w - S(16) - tw : p.x + S(16), p.y + y), colour, v);
  };
  line(bold, fs * 1.05f, S(12), kText, T(ingame_slot));
  line(regular, fs * 0.85f, S(40), kTextDim, slotKnown ? slotDetails : std::string(T(ingame_instant_checking)));
  if (!slotDate.empty())
    line(regular, fs * 0.85f, S(62), kTextDim, slotDate);
  const bool idle = workDone.load() == 0 && ui->coreRunning;
  // the PC checks: RE4_TEST_INSTANT_UI=save / load does it once the slot allows (without the question)
  static std::string testInstant = std::getenv("RE4_TEST_INSTANT_UI") ? std::getenv("RE4_TEST_INSTANT_UI") : "";
  if (idle && slotKnown && !testInstant.empty()) {
    if (testInstant == "save" && slotCanSave) {
      testInstant.clear();
      startWork(1, RE4_INSTANT_SAVE);
    } else if (testInstant == "load" && slotCanLoad) {
      testInstant.clear();
      startWork(1, RE4_INSTANT_LOAD);
    }
  }
  const float bw = S(150);
  ImGui::SetCursorScreenPos(ImVec2(rtl ? p.x + S(16) + bw + S(12) : p.x + w - S(16) - 2 * bw - S(12), p.y + S(20)));
  noPlace = true;
  if (button("save", T(ingame_instant_save), bw, true, idle && slotCanSave)) {
    if (slotPresent)
      question(T(ingame_instant_overwrite_title), T(ingame_instant_overwrite), T(ingame_replace),
               [this]() { startWork(1, RE4_INSTANT_SAVE); });
    else
      startWork(1, RE4_INSTANT_SAVE);
  }
  ImGui::SameLine(0, S(12));
  ImGui::SetCursorScreenPos(ImVec2(rtl ? p.x + S(16) : p.x + w - S(16) - bw, p.y + S(20)));
  noPlace = true;
  if (button("load", T(ingame_instant_load), bw, false, idle && slotCanLoad))
    question(T(ingame_instant_load_title), T(ingame_instant_load_warning), T(ingame_instant_load),
             [this]() { startWork(1, RE4_INSTANT_LOAD); });
  ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h + S(10)));
  ImGui::Dummy(ImVec2(w, 0));
  if (!ui->coreRunning)
    paragraph(T(ingame_instant_unavailable), w, kOrange);
  else if (!slotStatus.empty())
    paragraph(slotStatus.c_str(), w, slotStatus == T(ingame_instant_saved) ? kGreen : kOrange);
}

void Ui::Impl::askDialog() {
  ImGui::OpenPopup("##ask");
  const ImVec2 size = ImGui::GetIO().DisplaySize;
  ImGui::SetNextWindowPos(ImVec2(size.x * 0.5f, size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(S(480), 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(24), S(22)));
  ImGui::PushStyleColor(ImGuiCol_PopupBg,
                        ImGui::ColorConvertU32ToFloat4(ask.red ? IM_COL32(0x3a, 0x1c, 0x1c, 0xff) : kSide));
  if (ImGui::BeginPopupModal("##ask", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize)) {
    const float w = ImGui::GetContentRegionAvail().x;
    const float pageWidthSaved = pageWidth;
    pageWidth = w;
    if (!ask.title.empty()) {
      const char *t = V(ask.title);
      const float tw = bold->CalcTextSizeA(ImGui::GetFontSize() * 1.2f, FLT_MAX, 0, t).x;
      const ImVec2 q = ImGui::GetCursorScreenPos();
      ImGui::GetWindowDrawList()->AddText(bold, ImGui::GetFontSize() * 1.2f, ImVec2(q.x + (w - tw) * 0.5f, q.y), kText, t);
      ImGui::Dummy(ImVec2(w, ImGui::GetFontSize() * 1.6f));
    }
    paragraph(ask.text.c_str(), w, kText);
    ImGui::Dummy(ImVec2(0, S(8)));
    const float bw = (w - S(12)) * 0.5f;
    bool done = false;
    if (button("no", ask.cancel.c_str(), bw) || closeAsked) {
      closeAsked = false;
      done = true;
      if (ask.no)
        ask.no();
    }
    sameRow();
    if (!done && button("yes", ask.ok.c_str(), bw, true)) {
      done = true;
      if (ask.yes)
        ask.yes();
    }
    if (done) {
      ask.open = false;
      ImGui::CloseCurrentPopup();
    }
    pageWidth = pageWidthSaved;
    ImGui::EndPopup();
  }
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
}

void Ui::Impl::pageData() {
  sectionTitle(T(desk_folder));
  const float w = ImGui::GetContentRegionAvail().x;
  paragraph(F(desk_data_folder, {windowsPath(paths->dataDir)}).c_str(), w, kText);
  if (button("open", T(desk_open_data_folder), S(300)))
    OpenFolder(paths->dataDir);
  sectionTitle(T(ingame_discs));
  paragraph(F(desk_discs_release, {ui->release.empty() ? std::string("\xE2\x80\x94") : releaseName(ui->release)}).c_str(), w,
            kText);
  const bool again = setting(*settings, "setup") != 0;
  if (toggle("again", T(desk_import_discs_pc), again, w, T(desk_restart_needed)))
    setInt("setup", again ? 0 : 1);
  sectionTitle(T(ingame_card));
  if (button("import", T(ingame_import), half()))
    openDialog(5);
  sameRow();
  if (button("export", T(desk_card_export), half()))
    openDialog(6);
  if (button("exportzip", T(ingame_export_zip), half()))
    openDialog(10);
  sameRow();
  if (button("wipe", T(ingame_wipe), half()))
    question(T(ingame_wipe), T(ingame_wipe_text), T(ingame_wipe_yes), [this]() {
      // the card's file and the instant save go at the next start, before the core opens them (PlayerWipe)
      settings->SetInt("wipeAtStart", 1);
      settings->Save();
      request |= kUiRestart;
    }, true, nullptr, T(ingame_wipe_cancel));
  paragraph(T(desk_card_help), w);
  sectionTitle(T(ingame_shader_cache));
  if (button("shaders", T(ingame_shader_clear), half()))
    question(T(ingame_shader_clear), T(ingame_shader_clear_text), T(ingame_restart), [this]() {
      settings->SetInt("clearShaders", 1);
      settings->Save();
      request |= kUiRestart;
    });
  paragraph(T(ingame_shader_cache_help), w);
}

void Ui::Impl::exportZip(const std::string &folder) {
  // CubeEvil4-backup-<time>.zip (PlayerBackup.fileName): the manifest, memory-card/<Dolphin's .gci names>, the
  // instant save; no settings (the PC's are not the app's)
  struct Entry {
    std::string name;
    std::vector<unsigned char> data;
  };
  std::vector<Entry> entries;
  std::vector<std::string> cardNames;
  Re4CardFile list[128];
  const int n = re4_core_card_list(list, 128);
  if (n < 0) {
    ui->Note(n == RE4_CARD_BUSY ? T(ingame_card_busy) : T(ingame_card_none), 6.0f);
    return;
  }
  for (int i = 0; i < n; i++) {
    char name[160] = "";
    if (re4_core_card_file_name(list[i].index, name, sizeof(name)) < 0)
      continue;
    std::vector<unsigned char> data(RE4_GCI_HEADER + list[i].blocks * RE4_CARD_BLOCK);
    char note[256] = "";
    const int size = re4_core_card_export(list[i].index, data.data(), static_cast<unsigned>(data.size()), note,
                                          sizeof(note));
    if (size <= 0)
      continue;
    data.resize(static_cast<size_t>(size));
    entries.push_back({std::string("memory-card/") + name, data});
    cardNames.push_back(name);
  }
  std::ifstream instant(std::filesystem::u8path(paths->dataDir + "/instant/slot-0.ce4save"), std::ios::binary);
  std::vector<unsigned char> slot((std::istreambuf_iterator<char>(instant)), std::istreambuf_iterator<char>());
  if (!slot.empty())
    entries.push_back({"instant/slot-0.ce4save", slot});
  char made[32];
  const std::time_t now = std::time(nullptr);
  std::strftime(made, sizeof(made), "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&now));
  std::string manifest = "{\n \"cubeevil4_backup\": 1,\n \"app\": \"CubeEvil4 " + version +
                         " for Windows\",\n \"versionCode\": 0,\n \"device\": \"Windows PC\",\n \"made\": \"" + made +
                         "\",\n \"memoryCard\": [";
  for (size_t i = 0; i < cardNames.size(); i++)
    manifest += std::string(i ? ", " : "") + "\"" + cardNames[i] + "\"";
  manifest += std::string("],\n \"touchLayout\": false,\n \"instantSave\": ") + (slot.empty() ? "false" : "true") +
              ",\n \"settings\": false\n}\n";
  entries.insert(entries.begin(), {"CubeEvil4-backup.json", std::vector<unsigned char>(manifest.begin(), manifest.end())});
  // a ZIP with stored entries (local headers, the central directory, its end)
  std::vector<unsigned char> zip, central;
  auto u16 = [](std::vector<unsigned char> &v, unsigned x) {
    v.push_back(static_cast<unsigned char>(x));
    v.push_back(static_cast<unsigned char>(x >> 8));
  };
  auto u32 = [&](std::vector<unsigned char> &v, std::uint32_t x) {
    u16(v, x & 0xFFFF);
    u16(v, x >> 16);
  };
  for (const Entry &e : entries) {
    const std::uint32_t crc = re4lang::Crc32(e.data.data(), e.data.size());
    const std::uint32_t at = static_cast<std::uint32_t>(zip.size());
    u32(zip, 0x04034b50); u16(zip, 20); u16(zip, 0x0800); u16(zip, 0); u16(zip, 0); u16(zip, 0x21);
    u32(zip, crc); u32(zip, static_cast<std::uint32_t>(e.data.size())); u32(zip, static_cast<std::uint32_t>(e.data.size()));
    u16(zip, static_cast<unsigned>(e.name.size())); u16(zip, 0);
    zip.insert(zip.end(), e.name.begin(), e.name.end());
    zip.insert(zip.end(), e.data.begin(), e.data.end());
    u32(central, 0x02014b50); u16(central, 20); u16(central, 20); u16(central, 0x0800); u16(central, 0); u16(central, 0);
    u16(central, 0x21); u32(central, crc); u32(central, static_cast<std::uint32_t>(e.data.size()));
    u32(central, static_cast<std::uint32_t>(e.data.size())); u16(central, static_cast<unsigned>(e.name.size()));
    u16(central, 0); u16(central, 0); u16(central, 0); u16(central, 0); u32(central, 0); u32(central, at);
    central.insert(central.end(), e.name.begin(), e.name.end());
  }
  const std::uint32_t dirAt = static_cast<std::uint32_t>(zip.size());
  zip.insert(zip.end(), central.begin(), central.end());
  u32(zip, 0x06054b50); u16(zip, 0); u16(zip, 0); u16(zip, static_cast<unsigned>(entries.size()));
  u16(zip, static_cast<unsigned>(entries.size())); u32(zip, static_cast<std::uint32_t>(central.size())); u32(zip, dirAt);
  u16(zip, 0);
  char stamp[32];
  std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", std::localtime(&now));
  const std::string file = folder + "/CubeEvil4-backup-" + stamp + ".zip";
  std::ofstream out(std::filesystem::u8path(file), std::ios::binary);
  out.write(reinterpret_cast<const char *>(zip.data()), static_cast<std::streamsize>(zip.size()));
  re4_desktop_log("card", ("player data: " + file + ", " + std::to_string(cardNames.size()) + " saves" +
                           (slot.empty() ? "" : ", the instant save")).c_str());
  ui->Note(out ? F(desk_card_exported, {std::to_string(cardNames.size())}) + " \xC2\xB7 " + fileName(file)
               : F(ingame_failed, {fileName(file)}), 6.0f);
}

void Ui::Impl::importZip(const std::string &file, int *imported, std::string *last) {
  // the app's player data (PlayerBackup) or any ZIP with .gci files: the saves onto the card, the instant save when
  // there is none here (else asked)
  std::ifstream in(std::filesystem::u8path(file), std::ios::binary);
  std::error_code ec;
  const std::uint64_t size = static_cast<std::uint64_t>(std::filesystem::file_size(std::filesystem::u8path(file), ec));
  re4lang::ZipRead read = [&in](std::uint64_t at, void *buf, size_t n) {
    in.clear();
    in.seekg(static_cast<std::streamoff>(at));
    in.read(static_cast<char *>(buf), static_cast<std::streamsize>(n));
    return static_cast<size_t>(in.gcount()) == n;
  };
  std::vector<re4lang::ZipEntry> list;
  std::string why;
  if (!in || ec || !re4lang::ZipList(read, size, list, why)) {
    *last = F(ingame_import_bad, {fileName(file), why});
    return;
  }
  for (const re4lang::ZipEntry &e : list) {
    std::string lower = e.name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
    re4lang::Bytes data;
    if (lower.size() > 4 && lower.substr(lower.size() - 4) == ".gci") {
      if (e.size > (8u << 20) || !re4lang::ZipExtract(read, e, data, why))
        continue;
      char note[256] = "";
      const int r = re4_core_card_import(data.data(), static_cast<unsigned>(data.size()), 0, note, sizeof(note));
      const std::string name = fileName(e.name);
      if (r == RE4_CARD_OK) {
        (*imported)++;
        *last = F(ingame_imported, {name});
      } else if (r == RE4_CARD_EXISTS) {
        *last = F(ingame_import_exists, {name});
      } else if (r == RE4_CARD_NOSPACE) {
        *last = F(ingame_import_no_space, {name});
      } else {
        *last = F(ingame_import_bad, {name, note});
      }
    } else if (lower == "instant/slot-0.ce4save" && e.size < (1u << 20) && re4lang::ZipExtract(read, e, data, why)) {
      const std::string target = paths->dataDir + "/instant/slot-0.ce4save";
      auto write = [this, target, data]() {
        MakeDirs(paths->dataDir + "/instant");
        std::ofstream out(std::filesystem::u8path(target + ".import"), std::ios::binary);
        out.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
        out.close();
        std::error_code e2;
        std::filesystem::rename(std::filesystem::u8path(target + ".import"), std::filesystem::u8path(target), e2);
        ui->Note(T(ingame_backup_instant_imported), 6.0f);
        slotKnown = false;
      };
      if (std::filesystem::exists(std::filesystem::u8path(target), ec))
        question(T(ingame_instant), T(ingame_backup_instant_exists), T(ingame_replace), write, false,
                 [this]() { ui->Note(T(ingame_backup_instant_skipped), 6.0f); }, T(ingame_skip));
      else
        write();
    }
  }
}

void Ui::Impl::pageLanguage() {
  Settings &s = *settings;
  sectionTitle(T(desk_page_language));
  std::vector<std::string> names = {T(desk_menu_language_windows)};
  for (int i = 0; i < re4str::kLanguages; i++)
    names.push_back(text::Endonym(i));
  int menu = setting(s, "menuLanguage") + 1;
  if (choice("menu", T(desk_menu_language), names, &menu, half()))
    setInt("menuLanguage", menu - 1);
  sameRow();
  // the game's own language (the European discs: English, German, French, Spanish, Italian)
  const bool european = ui->release == "eu";
  std::vector<int> codes = {0, 2, 3, 4, 5, 6};
  std::vector<std::string> games = {T(ingame_language_device), "English", "Deutsch", "Fran\xC3\xA7" "ais",
                                    "Espa\xC3\xB1ol", "Italiano"};
  // the language packs (100 + id), with the European discs
  if (european)
    for (const LangPack &p : LangPacks(paths->dataDir)) {
      codes.push_back(100 + p.id);
      games.push_back(p.name);
    }
  int game = 0;
  for (size_t i = 0; i < codes.size(); i++)
    if (codes[i] == setting(s, "gameLanguage"))
      game = static_cast<int>(i);
  if (choice("game", T(ingame_game_language), games, &game, half(),
             european ? T(ingame_language_help) : T(desk_game_language_eu), european))
    chooseGameLanguage(codes[game]);
}

void Ui::Impl::pageSource() {
  sectionTitle(T(ingame_source));
  const float w = ImGui::GetContentRegionAvail().x;
  paragraph(F(desk_version, {version}).c_str(), w, kText);
  const char *url = "https://github.com/Andiweli/CubeEvil4-Android";
  paragraph(F(ingame_source_line, {url}).c_str(), w);
  if (button("open", T(desk_open_source), S(300)))
    SDL_OpenURL(url);
  ImGui::Dummy(ImVec2(0, S(6)));
  paragraph("Dear ImGui (MIT), SDL 3 (zlib), llvm-mingw (Apache-2.0 with LLVM exception), glslang (BSD-3-Clause and "
            "others), zstd (BSD), AMD FidelityFX FSR 1 (MIT), Qualcomm Snapdragon GSR (BSD-3-Clause): the folder "
            "licences beside CubeEvil4.exe.",
            w);
}

void Ui::Impl::saveReport() {
  // the logs of this run, the settings and the graphics into reports\CubeEvil4-report-<time>.txt in the data folder
  const std::string folder = paths->dataDir + "/reports";
  MakeDirs(folder);
  const std::string file = folder + "/CubeEvil4-report-" + nowStamp() + ".txt";
  std::ofstream out(std::filesystem::u8path(file), std::ios::binary);
  if (!out) {
    ui->Note(F(ingame_report_failed, {windowsPath(file)}));
    return;
  }
  out << "CubeEvil4 " << version << " for Windows - error report " << nowStamp() << "\r\n";
  out << "graphics: " << ui->gpu << "\r\ndiscs: " << ui->release << "\r\n\r\n--- settings\r\n";
  std::ifstream in(std::filesystem::u8path(settings->File()), std::ios::binary);
  out << in.rdbuf() << "\r\n--- the shell's log\r\n";
  std::vector<char> tail(256 * 1024);
  const int n = re4_desktop_log_tail(tail.data(), static_cast<int>(tail.size()));
  if (n > 0)
    out.write(tail.data(), n);
  out << "\r\n--- the game core's log\r\n";
  const int m = re4_core_log_tail(tail.data(), static_cast<int>(tail.size()));
  if (m > 0)
    out.write(tail.data(), m);
  out.close();
  ui->Note(F(desk_report_saved_to, {windowsPath(file)}), 6.0f);
  OpenFolder(folder);
}

void Ui::Impl::openDialog(int slot) {
  auto callback = [](void *user, const char *const *files, int) {
    auto *pair = static_cast<std::pair<Impl *, int> *>(user);
    Chosen c;
    c.slot = pair->second;
    for (const char *const *f = files; f && *f; f++)
      c.paths.push_back(*f);
    {
      std::lock_guard<std::mutex> lock(pair->first->chosenLock);
      pair->first->chosen.push_back(c);
    }
    delete pair;
  };
  auto *user = new std::pair<Impl *, int>(this, slot);
  dialogOpen = true;
  if (slot == 3 || slot == 6 || slot == 9 || slot == 10) {
    SDL_ShowOpenFolderDialog(callback, user, window, nullptr, false);
  } else if (slot == 8) {
    static const SDL_DialogFileFilter zips[] = {{"ZIP (*.zip)", "zip"}, {"*", "*"}};
    SDL_ShowOpenFileDialog(callback, user, window, zips, 2, nullptr, false);
  } else if (slot == 7) {
    static const SDL_DialogFileFilter packs[] = {{"CubeEvil4 texture packs (*.c4tex)", "c4tex"}, {"*", "*"}};
    SDL_ShowOpenFileDialog(callback, user, window, packs, 2, nullptr, false);
  } else if (slot == 5) {
    static const SDL_DialogFileFilter saves[] = {{"Saves (*.gci, *.zip)", "gci;zip"}, {"*", "*"}};
    SDL_ShowOpenFileDialog(callback, user, window, saves, 2, nullptr, true);
  } else if (slot == 4) {
    static const SDL_DialogFileFilter gci[] = {{"GameCube saves (*.gci)", "gci"}};
    SDL_ShowOpenFileDialog(callback, user, window, gci, 1, nullptr, true);
  } else {
    static const SDL_DialogFileFilter images[] = {{"GameCube disc images (*.iso, *.gcm, *.rvz)", "iso;gcm;rvz"},
                                                  {"*", "*"}};
    SDL_ShowOpenFileDialog(callback, user, window, images, 2, nullptr, false);
  }
}

void Ui::Impl::importCards(const std::vector<std::string> &files) {
  int imported = 0;
  std::string last;
  for (const std::string &f : files) {
    std::string ext = f.size() > 4 ? f.substr(f.size() - 4) : "";
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    if (ext == ".zip") {
      importZip(f, &imported, &last);
      continue;
    }
    std::ifstream in(std::filesystem::u8path(f), std::ios::binary);
    std::vector<unsigned char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    char note[256] = "";
    const int r = re4_core_card_import(data.data(), static_cast<unsigned>(data.size()), 0, note, sizeof(note));
    const std::string name = fileName(f);
    if (r == RE4_CARD_OK) {
      imported++;
      last = F(ingame_imported, {name});
    } else if (r == RE4_CARD_EXISTS) {
      last = F(ingame_import_exists, {name});
    } else if (r == RE4_CARD_BUSY) {
      last = T(ingame_card_busy);
    } else if (r == RE4_CARD_NOCARD) {
      last = T(ingame_card_none);
    } else if (r == RE4_CARD_NOSPACE) {
      last = F(ingame_import_no_space, {name});
    } else {
      last = F(ingame_import_bad, {name, note});
    }
    re4_desktop_log("card", (name + ": " + std::to_string(r) + " " + note).c_str());
  }
  ui->Note(files.size() > 1 ? F(desk_cards_taken, {std::to_string(imported)}) + " · " + last : last, 6.0f);
}

void Ui::Impl::exportCards(const std::string &folder) {
  Re4CardFile list[128];
  const int n = re4_core_card_list(list, 128);
  if (n < 0) {
    ui->Note(n == RE4_CARD_BUSY ? T(ingame_card_busy) : T(ingame_card_none), 6.0f);
    return;
  }
  int done = 0;
  for (int i = 0; i < n; i++) {
    char name[160] = "";
    if (re4_core_card_file_name(list[i].index, name, sizeof(name)) < 0)
      continue;
    std::vector<unsigned char> data(RE4_GCI_HEADER + list[i].blocks * RE4_CARD_BLOCK);
    char note[256] = "";
    const int size = re4_core_card_export(list[i].index, data.data(), static_cast<unsigned>(data.size()), note,
                                          sizeof(note));
    if (size <= 0)
      continue;
    std::ofstream out(std::filesystem::u8path(folder + "/" + name), std::ios::binary);
    out.write(reinterpret_cast<const char *>(data.data()), size);
    if (out)
      done++;
  }
  ui->Note(F(desk_card_exported, {std::to_string(done)}), 6.0f);
}

bool Ui::Binding() const { return optionsOpen_ && d_->bindAction >= 0; }

bool Ui::TakeOverCards() {
  Re4CardFile probe[1];
  const int n = re4_core_card_list(probe, 1);
  if (n == RE4_CARD_NOCARD || n == RE4_CARD_BUSY)
    return false;
  d_->importCards(pendingCards);
  return true;
}

// --- the setup ------------------------------------------------------------------------------------------------------

bool Ui::SetupWanted() const {
  std::string r;
  return !DiscsReady(d_->paths->dataDir, &r) || setting(*d_->settings, "setup") != 0;
}

void Ui::Impl::takeDisc(const std::string &path, int row) {
  // a folder: its images; an image: by the disc number it says (RVZ too: its header keeps the disc's first bytes);
  // an image that says none: the row it was chosen in, else the first row without a disc
  std::error_code ec;
  const auto p = std::filesystem::u8path(path);
  if (std::filesystem::is_directory(p, ec)) {
    for (const auto &entry : std::filesystem::directory_iterator(p, ec)) {
      std::string ext = entry.path().extension().u8string();
      std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
      if (ext == ".iso" || ext == ".gcm" || ext == ".rvz")
        takeDisc(entry.path().u8string());
    }
    return;
  }
  DiscFacts f;
  std::string error;
  if (!InspectDisc(path, &f, &error)) {
    const int slot = row == 1 || row == 2 ? row : disc[1].empty() ? 1 : 2;
    disc[slot] = path;
    facts[slot] = DiscFacts();
    discError[slot] = error;
    return;
  }
  const int slot = f.disc == 1 || f.disc == 2 ? f.disc : row == 1 || row == 2 ? row : disc[1].empty() ? 1 : 2;
  disc[slot] = path;
  facts[slot] = f;
  discError[slot].clear();
}

unsigned Ui::Setup() {
  Impl &d = *d_;
  if (!d.frame)
    return 0;
  if (d.step == 0 && !d.testDialogs.empty() && !d.dialogOpen && ++d.testFrames > 60) {
    const int row = d.testDialogs[0] - '0';
    d.testDialogs.erase(0, 1);
    d.testFrames = 0;
    if (row == 1 || row == 2)
      d.openDialog(row);
  }
  const ImVec2 size = ImGui::GetIO().DisplaySize;
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(size);
  ImGui::Begin("##setup", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
  const float w = std::min(size.x - d.S(48), d.S(560));
  ImGui::SetCursorScreenPos(ImVec2((size.x - w) * 0.5f, std::max(d.S(24), size.y * 0.08f)));
  ImGui::BeginChild("##card", ImVec2(w, size.y - std::max(d.S(24), size.y * 0.08f) - d.S(16)),
                    ImGuiChildFlags_NavFlattened);
  d.pageWidth = ImGui::GetContentRegionAvail().x;
  switch (d.step) {
  case 0: d.setupDiscs(); break;
  case 1: d.setupFolder(); break;
  default: d.setupImport(); break;
  }
  ImGui::EndChild();
  ImGui::End();
  return d.request;
}

namespace {
void heading(ImFont *bold, float scale, const char *title) {
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  const bool rtl = text::RightToLeft();
  const char *t = V(title);
  const float fs = ImGui::GetFontSize();
  const ImVec2 tt = bold->CalcTextSizeA(fs * 1.6f, FLT_MAX, 0, t);
  // the icon at the start side, the title after it (Arabic: from the right)
  const ImVec2 p(rtl ? p0.x + w - 44 * scale : p0.x, p0.y);
  dl->AddRectFilled(p, ImVec2(p.x + 44 * scale, p.y + 44 * scale), IM_COL32(0xb4, 0x22, 0x22, 0xff), 8 * scale);
  const char *four = "4";
  const ImVec2 ts = bold->CalcTextSizeA(fs * 1.3f, FLT_MAX, 0, four);
  dl->AddText(bold, fs * 1.3f, ImVec2(p.x + 22 * scale - ts.x * 0.5f, p.y + 22 * scale - ts.y * 0.5f), kText, four);
  dl->AddText(bold, fs * 1.6f, ImVec2(rtl ? p.x - 14 * scale - tt.x : p.x + 58 * scale, p.y + 22 * scale - tt.y * 0.5f),
              kText, t);
  ImGui::Dummy(ImVec2(0, 56 * scale));
}
} // namespace

void Ui::Impl::setupDiscs() {
  heading(bold, scale, T(desk_welcome));
  const float w = ImGui::GetContentRegionAvail().x;
  paragraph(T(desk_welcome_text), w, kText);
  sectionTitle(T(desk_discs));
  for (int n = 1; n <= 2; n++) {
    ImGui::PushID(n);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = S(76);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), kCell, S(6));
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), kLine, S(6));
    const float fs = ImGui::GetFontSize();
    const bool ok = !disc[n].empty() && discError[n].empty() && facts[n].disc == n;
    std::string title = F(desk_disc, {std::to_string(n)});
    if (ok)
      title += "  \xE2\x9C\x93";
    const bool rtl = text::RightToLeft();
    // the card's lines from its start side (Arabic: right aligned, the button on the left)
    auto at = [&](ImFont *font, float size, const char *s) {
      return rtl ? p.x + w - S(16) - font->CalcTextSizeA(size, FLT_MAX, 0, s).x : p.x + S(16);
    };
    const char *titleV = V(title);
    dl->AddText(bold, fs * 1.05f, ImVec2(at(bold, fs * 1.05f, titleV), p.y + S(10)), kText, titleV);
    std::string line1 = disc[n].empty() ? T(desk_disc_not_chosen) : windowsPath(disc[n]);
    if (line1.size() > 60)
      line1 = "\xE2\x80\xA6" + line1.substr(line1.size() - 58);
    const char *line1V = V(line1);
    dl->AddText(regular, fs * 0.8f, ImVec2(at(regular, fs * 0.8f, line1V), p.y + S(33)), kTextDim, line1V);
    std::string line2;
    ImU32 colour = kGreen;
    if (!discError[n].empty()) {
      line2 = discError[n];
      colour = kOrange;
    } else if (!disc[n].empty() && facts[n].disc != n) {
      line2 = F(desk_disc, {std::to_string(facts[n].disc)});
      colour = kOrange;
    } else if (ok) {
      // an RVZ of G4BE08 or G4BJ08 parts debug/US and Japanese/Korean only after the unpacking: its game id then
      line2 = facts[n].release.empty() ? F(desk_disc_detected, {facts[n].gameId, "RVZ"})
                                       : F(desk_disc_detected, {releaseName(facts[n].release), facts[n].gameId});
    }
    if (!line2.empty()) {
      const char *line2V = V(line2);
      dl->AddText(regular, fs * 0.8f, ImVec2(at(regular, fs * 0.8f, line2V), p.y + S(52)), colour, line2V);
    }
    ImGui::SetCursorScreenPos(ImVec2(rtl ? p.x + S(16) : p.x + w - S(136), p.y + S(16)));
    noPlace = true;
    if (button("choose", disc[n].empty() ? T(desk_choose) : T(desk_change), S(120), disc[n].empty() && (n == 1 || !disc[1].empty()),
               true, S(44)))
      openDialog(n);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h + S(10)));
    ImGui::Dummy(ImVec2(w, 0));
    ImGui::PopID();
  }
  const bool both = !disc[1].empty() && !disc[2].empty() && discError[1].empty() && discError[2].empty() &&
                    facts[1].disc == 1 && facts[2].disc == 2;
  const bool same = both && facts[1].gameId == facts[2].gameId &&
                    (facts[1].release == facts[2].release || facts[1].release.empty() || facts[2].release.empty());
  if (both && !same)
    paragraph(F(desk_disc_mixed, {facts[1].release.empty() ? facts[1].gameId : releaseName(facts[1].release),
                                  facts[2].release.empty() ? facts[2].gameId : releaseName(facts[2].release)})
                  .c_str(),
              w, kOrange);
  paragraph((std::string(T(desk_drop)) + " " + T(desk_images_unchanged)).c_str(), w);
  ImGui::Dummy(ImVec2(0, S(6)));
  const float bw = (w - S(12)) * 0.5f;
  if (button("cancel", T(ingame_cancel), bw))
    request |= kUiQuit;
  sameRow();
  if (button("next", T(desk_next), bw, same, same) || (same && testDialogs.empty() && !dialogOpen && autoPress()))
    step = 1;
}

void Ui::Impl::setupFolder() {
  heading(bold, scale, T(desk_where));
  const float w = ImGui::GetContentRegionAvail().x;
  paragraph(T(desk_where_text), w, kText);
  auto radio = [&](const char *id, const std::string &label, const std::string &below, bool on) {
    ImGui::PushID(id);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float fs = ImGui::GetFontSize();
    const float h = below.empty() ? S(34) : S(50);
    const bool pressed = ImGui::InvisibleButton("r", ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered(), focused = ImGui::IsItemFocused();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (hovered || focused)
      dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), kCellHover, S(4));
    if (focused)
      dl->AddRect(p, ImVec2(p.x + w, p.y + h), kGold, S(4));
    const bool rtl = text::RightToLeft();
    const ImVec2 c(rtl ? p.x + w - S(16) : p.x + S(16), p.y + S(17));
    dl->AddCircle(c, S(8), on ? kGold : kTextDim, 0, S(1.5f));
    if (on)
      dl->AddCircleFilled(c, S(4.5f), kGold);
    auto at = [&](float size, const char *s) {
      return rtl ? p.x + w - S(34) - regular->CalcTextSizeA(size, FLT_MAX, 0, s).x : p.x + S(34);
    };
    const char *labelV = V(label);
    dl->AddText(regular, fs, ImVec2(at(fs, labelV), p.y + S(17) - fs * 0.55f), kText, labelV);
    if (!below.empty()) {
      const char *belowV = V(below);
      dl->AddText(regular, fs * 0.8f, ImVec2(at(fs * 0.8f, belowV), p.y + S(30)), kTextDim, belowV);
    }
    ImGui::PopID();
    return pressed;
  };
  sectionTitle(T(desk_folder));
  if (radio("user", T(desk_folder_user), windowsPath(paths->userDir), folderChoice == 0))
    folderChoice = 0;
  if (radio("portable", T(desk_folder_portable), T(desk_folder_portable_help), folderChoice == 1))
    folderChoice = 1;
  if (radio("other", T(desk_folder_other), folderChoice == 2 ? windowsPath(otherFolder) : std::string(),
            folderChoice == 2))
    openDialog(3);
  sectionTitle(T(desk_card));
  if (radio("new", T(desk_card_new), "", cardChoice == 0)) {
    cardChoice = 0;
    ui->pendingCards.clear();
  }
  std::string taken;
  if (cardChoice == 1 && !ui->pendingCards.empty())
    taken = F(desk_cards_taken, {std::to_string(ui->pendingCards.size())});
  if (radio("take", T(desk_card_take), taken, cardChoice == 1))
    openDialog(4);
  ImGui::Dummy(ImVec2(0, S(8)));
  const float bw = (w - S(12)) * 0.5f;
  if (button("back", T(desk_back), bw))
    step = 0;
  sameRow();
  if (button("go", T(desk_set_up), bw, true) || autoPress()) {
    ChooseDataFolder(paths, settings, folderChoice, otherFolder);
    settings->SetInt("setup", 0);
    settings->Save();
    // both discs one after the other on a thread of their own
    step = 2;
    importOk = false;
    importFinished = false;
    importStart = ImGui::GetTime();
    if (importer.joinable())
      importer.join();
    const std::string data = paths->dataDir, catalog = paths->exeDir + "/assets", d1 = disc[1], d2 = disc[2];
    importer = std::thread([this, data, catalog, d1, d2]() {
      std::string error;
      bool ok = true;
      for (int n = 1; n <= 2 && ok; n++) {
        importDisc = n;
        importDone = 0;
        importTotal = 1;
        DiscFacts f;
        ok = ImportDisc(n == 1 ? d1 : d2, data, n, catalog,
                        [this](const std::string &, std::uint64_t done, std::uint64_t total) {
                          importDone = done;
                          importTotal = total ? total : 1;
                          return true;
                        },
                        &f, &error);
        if (!ok)
          error = F(desk_import_failed, {std::to_string(n), error});
      }
      importError = error;
      importOk = ok;
      importFinished = true;
    });
  }
}

void Ui::Impl::setupImport() {
  heading(bold, scale, T(desk_almost));
  const float w = ImGui::GetContentRegionAvail().x;
  ImDrawList *dl = ImGui::GetWindowDrawList();
  if (!importFinished) {
    const int n = importDisc.load();
    const double total = static_cast<double>(importTotal.load()), done = static_cast<double>(importDone.load());
    // the two discs as one bar: disc 1 the first half
    const double part = total > 0 ? std::min(1.0, done / total) : 0.0;
    const double all = (std::max(1, n) - 1 + part) / 2.0;
    paragraph(F(desk_reading, {std::to_string(std::max(1, n))}).c_str(), w, kText);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + S(8)), kLine, S(4));
    dl->AddRectFilled(p, ImVec2(p.x + w * static_cast<float>(all), p.y + S(8)), kGold, S(4));
    ImGui::Dummy(ImVec2(w, S(14)));
    const double elapsed = ImGui::GetTime() - importStart;
    const int left = all > 0.02 ? static_cast<int>(elapsed / all * (1.0 - all)) : 0;
    paragraph(F(desk_progress, {std::to_string(static_cast<int>(all * 100)), std::to_string(left)}).c_str(), w);
    return;
  }
  if (importer.joinable())
    importer.join();
  if (!importOk) {
    paragraph(importError.c_str(), w, kOrange);
    ImGui::Dummy(ImVec2(0, S(8)));
    if (button("back", T(desk_back), w))
      step = 0;
    return;
  }
  DiscsReady(paths->dataDir, &ui->release);
  sectionTitle(T(desk_ready));
  const std::string check = "\xE2\x9C\x93  ";
  paragraph((check + F(desk_ready_discs, {releaseName(ui->release)})).c_str(), w, kText);
  paragraph((check + F(desk_ready_graphics, {ui->gpu})).c_str(), w, kText);
  if (SDL_Gamepad *g = input->Gamepad())
    paragraph((check + F(desk_ready_controller, {SDL_GetGamepadName(g) ? SDL_GetGamepadName(g) : "?"})).c_str(), w,
              kText);
  else
    paragraph((check + T(desk_ready_no_controller)).c_str(), w, kText);
  paragraph((check + T(desk_ready_keyboard)).c_str(), w, kText);
  ImGui::Dummy(ImVec2(0, S(4)));
  paragraph(T(desk_settings_any_time), w);
  ImGui::Dummy(ImVec2(0, S(8)));
  if (button("start", T(desk_start_game), w, true, true, S(56)) || autoPress())
    request |= kUiStartGame;
}

// --- the settings to the renderer and the core ----------------------------------------------------------------------

int ScaleHalves(const Settings &s, int screenHeight) {
  const int chosen = setting(s, "scale");
  if (chosen >= 2 && chosen <= 12)
    return chosen;
  // the smallest level whose 336 shown lines reach the screen's height (1080: 3.5x), at least 2x, at most 4x
  int h = 4;
  while (h < 8 && 336 * h / 2 < screenHeight)
    h++;
  return h;
}

int PictureFormat(const Settings &s) { return setting(s, "aspect"); }

int GameLanguageOfWindows() {
  const std::string code = text::Code(text::WindowsLanguage());
  return code == "de" ? 3 : code == "fr" ? 4 : code == "es" ? 5 : code == "it" ? 6 : 2;
}

int GameLanguage(const Settings &s) {
  const int chosen = setting(s, "gameLanguage");
  // a language pack (100 + its id): the language whose texts it replaces (its Japanese slot: 0)
  LangPack pack;
  if (chosen > 100 && LangPackInfo(gDataDir, chosen - 100, &pack))
    return pack.language;
  return chosen >= 2 && chosen <= 6 ? chosen : GameLanguageOfWindows();
}

int LanguagePackChosen(const Settings &s) {
  const int chosen = setting(s, "gameLanguage");
  LangPack pack;
  return chosen > 100 && LangPackInfo(gDataDir, chosen - 100, &pack) ? chosen - 100 : 0;
}

std::string LanguagePackFolder() { return LangPackRoot(gDataDir); }

void ApplySettings(const Settings &s, re4gx::GxRenderer &gx, Input &input, bool coreRunning) {
  // each setter only when its value changed (some drop textures or programs)
  static std::map<std::string, int> sent;
  auto changed = [&](const char *key, int v) {
    auto it = sent.find(key);
    if (it != sent.end() && it->second == v)
      return false;
    sent[key] = v;
    return true;
  };
  // the Potato mode (CoreBridge.potatoMask): bit 0 weather off, 1 special effects off, 2..3 particles, 4 shadows and
  // light off; bits 5/6 the real-time shadows (RealtimeShadows.coreBits: only with "Shadows & light" on)
  const int view = std::max(0, std::min(4, setting(s, "view")));
  const int potatoMask = (setting(s, "weather") ? 0 : 1) | (setting(s, "special") ? 0 : 2) |
                         (std::max(0, std::min(2, setting(s, "particles"))) << 2) | (setting(s, "shadowsLight") ? 0 : 16);
  const int shadows = setting(s, "shadowsLight") ? std::max(0, std::min(2, setting(s, "shadows"))) : 0;
  const int shadowBits = shadows <= 0 ? 0 : shadows >= 2 ? 32 | 64 : 32;
  // the bloom: off while a Potato switch is on or the view is nearer than Normal (CoreBridge.bloomSent)
  const int bloom = potatoMask == 0 && (view == 3 || view == 4) ? setting(s, "bloom") : 0;
  const int aa = setting(s, "aa");
  if (changed("fxaa", aa == 3)) gx.SetFxaa(aa == 3);
  if (changed("upscaler", setting(s, "upscaler"))) gx.SetUpscaler(setting(s, "upscaler"));
  if (changed("bloom", bloom)) gx.SetBloom(bloom);
  if (changed("shadows", shadows)) gx.SetShadows(shadows);
  const int colour = setting(s, "colour"), strength = setting(s, "colourStrength");
  if (changed("colour", colour * 16 + strength)) gx.SetColour(colour, strength);
  if (changed("crt", setting(s, "crt"))) gx.SetCrt(setting(s, "crt"));
  if (changed("sharpen", setting(s, "sharpen"))) gx.SetSharpen(setting(s, "sharpen"));
  if (changed("tvFilter", setting(s, "tvFilter"))) gx.SetTvFilter(setting(s, "tvFilter") != 0);
  if (changed("psx", setting(s, "psx"))) gx.SetPsx(setting(s, "psx") != 0);
  if (changed("wordSharpen", setting(s, "wordSharpen"))) gx.SetWordSharpen(setting(s, "wordSharpen") != 0);
  const int flares = setting(s, "flares");
  if (changed("flares", flares)) {
    gx.SetFlares(flares > 0);
    gx.SetFlareHalos(flares == 2);
  }
  // the HD texture pack (the app's TexturePacks.apply: on, sharpness, a budget; the groups kept as the game's)
  {
    static std::shared_ptr<re4gx::TexPack> pack;
    const int serial = gTexturePackSerial.load();
    std::error_code ec;
    const bool on = setting(s, "hdTextures") != 0 && !gTexturePack.empty() &&
                    std::filesystem::exists(std::filesystem::u8path(gTexturePack), ec);
    const int half = setting(s, "hdHalf") != 0 ? 1 : 0;
    if (changed("hdPack", on ? 1 + half + serial * 4 : 0)) {
      if (!on) {
        pack.reset();
      } else if (!pack || serial != sent["hdSerial"] || !pack->IsOpen()) {
        auto opened = std::make_shared<re4gx::TexPack>();
        std::string why;
        if (opened->Open(gTexturePack, &why)) {
          pack = opened;
          re4_desktop_log("textures", ("on: " + opened->Info("name") + ", " + std::to_string(opened->Count()) +
                                       " images").c_str());
        } else {
          pack.reset();
          re4_desktop_log("textures", ("cannot be used: " + why).c_str());
        }
      }
      sent["hdSerial"] = serial;
      gx.SetTexturePack(pack, static_cast<unsigned>(half), static_cast<std::size_t>(2048) << 20);
    }
    const unsigned keep = (setting(s, "hdCostumes") ? 0u : re4gx::kGroupCostumes) |
                          (setting(s, "hdWeapons") ? 0u : re4gx::kGroupWeapons);
    if (changed("hdKeep", static_cast<int>(keep)))
      gx.SetTexturePackKeep(keep);
  }
  const int dof = setting(s, "dof");
  if (changed("dofStrong", dof == 2)) gx.SetDofStrong(dof == 2);
  if (changed("dofStatic", setting(s, "dofStatic"))) gx.SetDofStatic(setting(s, "dofStatic") != 0);
  // the pad's shaping (CoreInput): sticks, aiming, alternate controls, latches, move and aim, turning Leon
  input.mouseSensitivity = setting(s, "mouse") / 100.0f;
  input.invertVertical = setting(s, "invert") != 0;
  input.deadZone = std::max(0, std::min(30, setting(s, "deadZone")));
  input.stickRange = std::max(50, std::min(100, setting(s, "stickRange")));
  input.moveAim = setting(s, "moveAim") != 0;
  input.aimCurve = setting(s, "aimCurve") != 0;
  input.controllerAimRight = input.moveAim || setting(s, "controllerAim") != 0;
  input.alternate = setting(s, "alternate") != 0;
  input.latchLR = setting(s, "latchLR") != 0;
  input.latchB = setting(s, "latchB") != 0;
  input.bodyTurn = setting(s, "bodyTurn") != 0;
  input.bodyTurnSpeed = std::max(25, std::min(400, setting(s, "bodyTurnSpeed"))) / 100.0f;
  input.quickWeapon = setting(s, "quickWeapon") != 0;
  input.quickReload = setting(s, "quickReload") != 0;
  (void)coreRunning;
  re4_core_set_dof(dof > 0);
  re4_core_set_potato(potatoMask | shadowBits);
  re4_core_set_view_distance(kViewPercent[view]);
  // the volume with the mute switches (CoreBridge.sendSoundVolume: muted is 0)
  const int music = setting(s, "musicOn") ? std::max(0, std::min(100, setting(s, "music"))) : 0;
  const int effects = setting(s, "effectsOn") ? std::max(0, std::min(100, setting(s, "effects"))) : 0;
  re4_core_set_sound_volume(music | effects << 8);
  // the aim word (core_mode.cpp drawGx, runtime/aim_options.cpp): every bit each time, as the core reads them all
  const int rapid = std::max(0, std::min(3, setting(s, "rapid")));
  const unsigned aim = (setting(s, "invert") ? 1u : 0u) | (setting(s, "autoAim") ? 2u : 0u) |
                       (setting(s, "alwaysRun") ? 4u : 0u) | (setting(s, "farCamera") ? 8u : 0u) |
                       (setting(s, "vibration") ? 0x30u : 0x20u) |                          // bits 4/5 the vibration
                       static_cast<unsigned>(setting(s, "merchant") & 3) << 6 |             // bits 6/7 the merchant
                       static_cast<unsigned>(std::max(50, std::min(300, setting(s, "aimSpeed")))) << 8 |
                       ((rapid & 2) ? 1u << 19 : 0u) |                                      // bit 19 rapid knife
                       (setting(s, "healthBars") ? 1u << 20 : 0u) |                          // bit 20 health bars
                       static_cast<unsigned>(std::max(0, std::min(3, setting(s, "stack")))) << 21 |
                       (setting(s, "bloody") ? 1u << 23 : 0u) |                              // bit 23 bloody mode
                       static_cast<unsigned>(std::max(-15, std::min(15, setting(s, "fov"))) + 32) << 24 |
                       ((rapid & 1) ? 1u << 30 : 0u) |                                      // bit 30 rapid fire
                       (setting(s, "parry") ? 0x80000000u : 0u);                             // bit 31 knife parry
  re4_core_set_aim(static_cast<int>(aim));
  re4_core_set_cheats(setting(s, "cheats"));
  re4_core_set_leon_jacket(setting(s, "leonJacket") != 0);
  {
    // the colour in bits 0..3, (1.2.3) the aim sight in bits 4..7 (CoreActivity.laserSight; a test's RE4_LASER_MODE
    // wins)
    int sight = std::max(0, std::min(3, setting(s, "aimSight")));
    if (const char *m = std::getenv("RE4_LASER_MODE"); m && *m >= '0' && *m <= '3')
      sight = *m - '0';
    re4_core_set_laser_colour(std::max(0, std::min(3, setting(s, "laser"))) | sight << 4);
  }
  re4_core_set_gentle_qte(setting(s, "gentleQte") != 0);
  // the cheat "Neck break (HUNK)" (1.2.2; a test's RE4_NECK_BREAK wins, as in CoreActivity)
  if (!std::getenv("RE4_NECK_BREAK"))
    re4_core_set_neck_break(setting(s, "neckBreak") != 0);
  if (changed("enemySeed", setting(s, "enemySeed"))) re4_core_set_enemy_random(setting(s, "enemySeed"));
  if (changed("moreEnemies", setting(s, "moreEnemies"))) re4_core_set_more_enemies(setting(s, "moreEnemies"));
  // the quick weapon switch (CoreActivity.quickWeaponHow): on, grenades; no swipe on a PC (8), the D-pad as chosen
  const int quick = setting(s, "quickWeapon") != 0 ? 1 : 0;
  if (changed("quickWeapon", quick | setting(s, "quickGrenades") << 1))
    re4_core_quick_weapon(0x40000000 | quick | (setting(s, "quickGrenades") ? 2 : 0) | 8, nullptr, 0, nullptr);
}

} // namespace re4desk
