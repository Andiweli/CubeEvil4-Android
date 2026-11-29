// The desktop version's settings and folders (decision of the project owner, 29.11.2026): the data (the imported
// discs, the memory card, the shader cache, logs and reports) in the user folder (%APPDATA%\CubeEvil4) by default;
// "portable" keeps everything beside CubeEvil4.exe (a settings.ini there says so); another folder can be chosen.
// The settings: settings.ini (key=value lines, UTF-8) in the user folder, or beside the exe when portable.
#pragma once

#include <map>
#include <string>

namespace re4desk {

struct Paths {
  std::string exeDir;     // the folder of CubeEvil4.exe ('/' separators)
  std::string configDir;  // settings.ini, the log
  std::string dataDir;    // disc1\, disc2\, the memory card, shader-cache\, reports\ (the core's data folder)
  bool portable = false;
  std::string userDir;    // %APPDATA%\CubeEvil4
};

class Settings {
public:
  bool Load(const std::string &file);
  bool Save() const;
  const std::string &File() const { return file_; }
  void SetFile(const std::string &file) { file_ = file; }
  int Int(const std::string &key, int fallback) const;
  void SetInt(const std::string &key, int value) { values_[key] = std::to_string(value); }
  std::string Str(const std::string &key, const std::string &fallback = "") const;
  void SetStr(const std::string &key, const std::string &value) { values_[key] = value; }
  bool Has(const std::string &key) const { return values_.count(key) != 0; }
  void Erase(const std::string &key) { values_.erase(key); }

private:
  std::string file_;
  std::map<std::string, std::string> values_;
};

// Where things are: portable when the exe's folder holds settings.ini; else the user folder, whose settings.ini may
// name another data folder (dataDir=...). Creates the folders.
Paths FindPaths(const std::string &exeDir, Settings *settings);
// The data folder after the setup's choice (0 the user folder, 1 portable, 2 `other`): the settings move with it.
void ChooseDataFolder(Paths *paths, Settings *settings, int choice, const std::string &other);

// Folders with UTF-8 names (Windows: CreateDirectoryW for each part)
bool MakeDirs(const std::string &path);
// Shows a folder in Explorer
void OpenFolder(const std::string &path);

} // namespace re4desk
