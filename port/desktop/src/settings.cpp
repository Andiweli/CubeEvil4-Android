// The desktop version's settings and folders (settings.h).
#include "settings.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace re4desk {
namespace {

#ifdef _WIN32
std::wstring wide(const std::string &s) {
  if (s.empty())
    return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

std::string narrow(const wchar_t *w) {
  const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
  if (n > 1)
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
  return s;
}
#endif

std::string slashes(std::string s) {
  std::replace(s.begin(), s.end(), '\\', '/');
  while (s.size() > 3 && s.back() == '/')
    s.pop_back();
  return s;
}

std::string userFolder() {
#ifdef _WIN32
  PWSTR path = nullptr;
  std::string out;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &path)) && path)
    out = narrow(path);
  CoTaskMemFree(path);
  if (out.empty()) {
    const char *appdata = std::getenv("APPDATA");
    out = appdata ? appdata : ".";
  }
  return slashes(out) + "/CubeEvil4";
#else
  const char *home = std::getenv("HOME");
  return std::string(home ? home : ".") + "/.local/share/CubeEvil4";
#endif
}

bool fileExists(const std::string &path) {
  std::error_code ec;
  return std::filesystem::exists(std::filesystem::u8path(path), ec);
}

} // namespace

bool Settings::Load(const std::string &file) {
  file_ = file;
  values_.clear();
  std::ifstream in(std::filesystem::u8path(file), std::ios::binary);
  if (!in)
    return false;
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (line.empty() || line[0] == '#' || line[0] == ';')
      continue;
    const size_t eq = line.find('=');
    if (eq == std::string::npos)
      continue;
    values_[line.substr(0, eq)] = line.substr(eq + 1);
  }
  return true;
}

bool Settings::Save() const {
  if (file_.empty())
    return false;
  const std::string tmp = file_ + ".new";
  {
    std::ofstream out(std::filesystem::u8path(tmp), std::ios::binary | std::ios::trunc);
    if (!out)
      return false;
    out << "# CubeEvil4 settings (written by the game; the options menu changes them)\r\n";
    for (const auto &kv : values_)
      out << kv.first << '=' << kv.second << "\r\n";
    if (!out)
      return false;
  }
#ifdef _WIN32
  return MoveFileExW(wide(tmp).c_str(), wide(file_).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
  return std::rename(tmp.c_str(), file_.c_str()) == 0;
#endif
}

int Settings::Int(const std::string &key, int fallback) const {
  auto it = values_.find(key);
  if (it == values_.end() || it->second.empty())
    return fallback;
  char *end = nullptr;
  const long v = std::strtol(it->second.c_str(), &end, 10);
  return end && *end == '\0' ? static_cast<int>(v) : fallback;
}

std::string Settings::Str(const std::string &key, const std::string &fallback) const {
  auto it = values_.find(key);
  return it == values_.end() ? fallback : it->second;
}

bool MakeDirs(const std::string &path) {
  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::u8path(path), ec);
  return std::filesystem::is_directory(std::filesystem::u8path(path), ec);
}

void OpenFolder(const std::string &path) {
#ifdef _WIN32
  std::string p = path;
  std::replace(p.begin(), p.end(), '/', '\\');
  ShellExecuteW(nullptr, L"explore", wide(p).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
  (void)path;
#endif
}

Paths FindPaths(const std::string &exeDir, Settings *settings) {
  Paths p;
  p.exeDir = exeDir;
  p.userDir = userFolder();
  if (fileExists(exeDir + "/settings.ini")) {
    p.portable = true;
    p.configDir = exeDir;
    settings->Load(exeDir + "/settings.ini");
    p.dataDir = exeDir + "/data";
  } else {
    p.configDir = p.userDir;
    MakeDirs(p.configDir);
    settings->Load(p.configDir + "/settings.ini");
    const std::string other = settings->Str("dataDir");
    p.dataDir = other.empty() ? p.userDir : slashes(other);
  }
  MakeDirs(p.dataDir);
  return p;
}

void ChooseDataFolder(Paths *paths, Settings *settings, int choice, const std::string &other) {
  if (choice == 1) {
    // portable: settings.ini beside the exe says so from now on; the user folder's own stays as it was
    paths->portable = true;
    paths->configDir = paths->exeDir;
    paths->dataDir = paths->exeDir + "/data";
    settings->Erase("dataDir");
    settings->SetFile(paths->exeDir + "/settings.ini");
  } else {
    paths->portable = false;
    paths->configDir = paths->userDir;
    MakeDirs(paths->configDir);
    settings->SetFile(paths->configDir + "/settings.ini");
    if (choice == 2 && !other.empty()) {
      paths->dataDir = slashes(other);
      settings->SetStr("dataDir", paths->dataDir);
    } else {
      paths->dataDir = paths->userDir;
      settings->Erase("dataDir");
    }
  }
  MakeDirs(paths->dataDir);
  settings->Save();
}

} // namespace re4desk
