// The player's language packs (the app's LanguagePacks.java; port/docs/sprachpakete.md): fan translations for the
// European discs, imported from a ZIP or a folder by the app's own checks (language_pack.cpp re4lang::ImportZip /
// ImportFolder) into the data folder's language\packs\<id>\ (overlay.tsv, pack.properties, the kept files). The core
// reads the chosen one (RE4_LANGUAGE_PACK, _ID, _ON at the start; re4_core_restart_game with 0x200 | 0x100 | id << 12
// when the game language changes to it).
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace re4desk {

struct LangPack {
  int id = 0;
  std::string name, source, imported;
  int language = 0;  // the game language whose texts it replaces (2 English .. 6 Italian; 0 the Japanese slot)
  int replaced = 0, files = 0;
  std::uint64_t bytes = 0;
};

// the packs' folder: <data>\language\packs
std::string LangPackRoot(const std::string &dataDir);
// the packs there, by id
std::vector<LangPack> LangPacks(const std::string &dataDir);
bool LangPackInfo(const std::string &dataDir, int id, LangPack *out);
void LangPackDelete(const std::string &dataDir, int id);
// imports a ZIP or a folder as the next pack: "" when done (*id the new pack's), else the refusal as the app's
// language_pack.h Describe ("reason\tfile\tdetail..."); progress(done, total) in bytes
std::string LangPackImport(const std::string &dataDir, const std::string &source, int *id,
                           const std::function<void(std::uint64_t, std::uint64_t)> &progress,
                           const std::atomic<bool> *cancel);

} // namespace re4desk
