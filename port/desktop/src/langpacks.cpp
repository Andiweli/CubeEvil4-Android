// The player's language packs (langpacks.h): the app's LanguagePacks.java on the PC, the import by language_pack.cpp.
#include "langpacks.h"

#include "language_pack.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>

extern "C" void re4_desktop_log(const char *tag, const char *text);

namespace re4desk {
namespace fs = std::filesystem;
namespace {

// a .properties value back to UTF-8: \uXXXX (with surrogate pairs), \t \n \r \f and the escaped characters
std::string unescape(const std::string &v) {
  std::string out;
  for (size_t i = 0; i < v.size(); i++) {
    if (v[i] != '\\' || i + 1 >= v.size()) {
      out += v[i];
      continue;
    }
    const char c = v[++i];
    if (c == 'u' && i + 4 < v.size() + 0) {
      unsigned cp = static_cast<unsigned>(std::strtoul(v.substr(i + 1, 4).c_str(), nullptr, 16));
      i += 4;
      if (cp >= 0xD800 && cp < 0xDC00 && i + 6 < v.size() + 1 && v[i + 1] == '\\' && v[i + 2] == 'u') {
        const unsigned lo = static_cast<unsigned>(std::strtoul(v.substr(i + 3, 4).c_str(), nullptr, 16));
        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
        i += 6;
      }
      if (cp < 0x80) {
        out += static_cast<char>(cp);
      } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | cp >> 6);
        out += static_cast<char>(0x80 | (cp & 0x3F));
      } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | cp >> 12);
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
      } else {
        out += static_cast<char>(0xF0 | cp >> 18);
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
      }
    } else {
      out += c == 't' ? '\t' : c == 'n' ? '\n' : c == 'r' ? '\r' : c == 'f' ? '\f' : c;
    }
  }
  return out;
}

std::map<std::string, std::string> properties(const fs::path &file) {
  std::map<std::string, std::string> p;
  std::ifstream in(file, std::ios::binary);
  std::string line;
  while (std::getline(in, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
      line.pop_back();
    size_t start = line.find_first_not_of(" \t");
    if (start == std::string::npos || line[start] == '#' || line[start] == '!')
      continue;
    size_t eq = std::string::npos;
    for (size_t i = start; i < line.size(); i++) {
      if (line[i] == '\\') {
        i++;
        continue;
      }
      if (line[i] == '=' || line[i] == ':') {
        eq = i;
        break;
      }
    }
    if (eq == std::string::npos)
      continue;
    std::string key = line.substr(start, eq - start), value = line.substr(eq + 1);
    while (!key.empty() && (key.back() == ' ' || key.back() == '\t'))
      key.pop_back();
    value.erase(0, std::min(value.size(), value.find_first_not_of(" \t")));
    p[unescape(key)] = unescape(value);
  }
  return p;
}

int number(const std::map<std::string, std::string> &p, const char *key) {
  auto it = p.find(key);
  return it == p.end() ? 0 : std::atoi(it->second.c_str());
}

int nextId(const std::string &dataDir) {
  int id = 1;
  std::error_code ec;
  for (const auto &e : fs::directory_iterator(fs::u8path(LangPackRoot(dataDir)), ec)) {
    std::string n = e.path().filename().u8string();
    n = n.substr(0, n.find('.'));
    if (!n.empty() && std::all_of(n.begin(), n.end(), [](char c) { return c >= '0' && c <= '9'; }))
      id = std::max(id, std::atoi(n.c_str()) + 1);
  }
  return id;
}

} // namespace

std::string LangPackRoot(const std::string &dataDir) { return dataDir + "/language/packs"; }

bool LangPackInfo(const std::string &dataDir, int id, LangPack *out) {
  const fs::path dir = fs::u8path(LangPackRoot(dataDir) + "/" + std::to_string(id));
  std::error_code ec;
  if (!fs::is_regular_file(dir / "overlay.tsv", ec) || !fs::is_regular_file(dir / "pack.properties", ec))
    return false;
  const auto p = properties(dir / "pack.properties");
  LangPack i;
  i.id = id;
  auto get = [&](const char *k) {
    auto it = p.find(k);
    return it == p.end() ? std::string() : it->second;
  };
  i.name = get("name");
  i.source = get("source");
  i.imported = get("imported");
  i.language = number(p, "language");
  i.replaced = number(p, "replaced");
  i.files = number(p, "files");
  i.bytes = std::strtoull(get("bytes").c_str(), nullptr, 10);
  if (i.language != 0 && (i.language < 2 || i.language > 6))
    return false;
  if (i.name.find_first_not_of(" \t") == std::string::npos)
    i.name = i.source;
  *out = i;
  return true;
}

std::vector<LangPack> LangPacks(const std::string &dataDir) {
  std::vector<int> ids;
  std::error_code ec;
  for (const auto &e : fs::directory_iterator(fs::u8path(LangPackRoot(dataDir)), ec)) {
    const std::string n = e.path().filename().u8string();
    if (!n.empty() && std::all_of(n.begin(), n.end(), [](char c) { return c >= '0' && c <= '9'; }))
      ids.push_back(std::atoi(n.c_str()));
  }
  std::sort(ids.begin(), ids.end());
  std::vector<LangPack> out;
  for (int id : ids) {
    LangPack i;
    if (LangPackInfo(dataDir, id, &i))
      out.push_back(i);
  }
  return out;
}

void LangPackDelete(const std::string &dataDir, int id) {
  std::error_code ec;
  const std::string root = LangPackRoot(dataDir) + "/" + std::to_string(id);
  fs::remove_all(fs::u8path(root + ".work"), ec);
  fs::remove_all(fs::u8path(root + ".old"), ec);
  fs::remove_all(fs::u8path(root), ec);
  re4_desktop_log("language", ("pack " + std::to_string(id) + " deleted").c_str());
}

std::string LangPackImport(const std::string &dataDir, const std::string &source, int *id,
                           const std::function<void(std::uint64_t, std::uint64_t)> &progress,
                           const std::atomic<bool> *cancel) {
  std::error_code ec;
  fs::create_directories(fs::u8path(LangPackRoot(dataDir)), ec);
  const int next = nextId(dataDir);
  const std::string dest = LangPackRoot(dataDir) + "/" + std::to_string(next);
  const fs::path src = fs::u8path(source);
  std::string base = src.filename().u8string();
  std::string name = base;
  if (name.size() > 4) {
    std::string tail = name.substr(name.size() - 4);
    std::transform(tail.begin(), tail.end(), tail.begin(), [](unsigned char c) { return std::tolower(c); });
    if (tail == ".zip")
      name.resize(name.size() - 4);
  }
  re4lang::Result r;
  bool ok;
  if (fs::is_directory(src, ec)) {
    ok = re4lang::ImportFolder(dataDir, dest, source, name, r, progress, cancel);
  } else {
    std::ifstream in(src, std::ios::binary);
    const std::uint64_t size = static_cast<std::uint64_t>(fs::file_size(src, ec));
    if (!in || ec)
      return "10\t" + base + "\tcannot open the ZIP";
    re4lang::ZipRead read = [&in](std::uint64_t at, void *buf, size_t n) {
      in.clear();
      in.seekg(static_cast<std::streamoff>(at));
      in.read(static_cast<char *>(buf), static_cast<std::streamsize>(n));
      return static_cast<size_t>(in.gcount()) == n;
    };
    ok = re4lang::ImportZip(dataDir, dest, read, size, name, base, r, progress, cancel);
  }
  const std::string described = re4lang::Describe(r);
  re4_desktop_log("language", ("import of " + base + ": " + described).c_str());
  if (!ok || r.reason != re4lang::kOk)
    return described.empty() ? std::string("10\t") + base + "\tfailed" : described;
  *id = next;
  return "";
}

} // namespace re4desk
