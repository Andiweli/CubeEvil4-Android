// The desktop version's texts (text.h).
#include "text.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "strings_gen.inc"

namespace re4desk {
namespace text {
namespace {

int gChosen = -1;
int gLanguage = 0;
std::mutex gCacheLock;
std::unordered_map<std::string, std::unique_ptr<std::string>> gCache;

int languageOf(const char *code) {
  for (int i = 0; i < re4str::kLanguages; i++)
    if (!std::strcmp(kCodes[i], code))
      return i;
  return 0;
}

bool hasDevanagari(const char *s) {
  for (const unsigned char *p = reinterpret_cast<const unsigned char *>(s); *p; p++)
    if (p[0] == 0xE0 && (p[1] == 0xA4 || p[1] == 0xA5))
      return true;
  return false;
}

bool hasArabic(const char *s) {
  for (const unsigned char *p = reinterpret_cast<const unsigned char *>(s); *p; p++)
    if (*p == 0xD8 || *p == 0xD9 || *p == 0xDA || *p == 0xDB)
      return true;
  return false;
}

} // namespace

int WindowsLanguage() {
#ifdef _WIN32
  const LANGID id = GetUserDefaultUILanguage();
  switch (PRIMARYLANGID(id)) {
  case LANG_ARABIC: return languageOf("ar");
  case LANG_GERMAN: return languageOf("de");
  case LANG_SPANISH: return languageOf("es");
  case LANG_FRENCH: return languageOf("fr");
  case LANG_HINDI: return languageOf("hi");
  case LANG_INDONESIAN: return languageOf("id");
  case LANG_ITALIAN: return languageOf("it");
  case LANG_PORTUGUESE: return languageOf("pt");
  case LANG_RUSSIAN: return languageOf("ru");
  case LANG_CHINESE: return languageOf("zh");
  default: return 0;
  }
#else
  return 0;
#endif
}

void SetLanguage(int index) {
  gChosen = index >= 0 && index < re4str::kLanguages ? index : -1;
  gLanguage = gChosen >= 0 ? gChosen : WindowsLanguage();
  std::lock_guard<std::mutex> lock(gCacheLock);
  gCache.clear();
}

int Language() { return gLanguage; }
bool RightToLeft() { return !std::strcmp(kCodes[gLanguage], "ar"); }
const char *Code(int index) { return index >= 0 && index < re4str::kLanguages ? kCodes[index] : "en"; }

const char *Endonym(int index) {
  static const char *const names[] = {"English", "\xD8\xA7\xD9\x84\xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A\xD8\xA9", "Deutsch",
                                      "Espa\xC3\xB1ol", "Fran\xC3\xA7" "ais",
                                      "\xE0\xA4\xB9\xE0\xA4\xBF\xE0\xA4\xA8\xE0\xA5\x8D\xE0\xA4\xA6\xE0\xA5\x80",
                                      "Bahasa Indonesia", "Italiano", "Portugu\xC3\xAAs",
                                      "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9",
                                      "\xE4\xB8\xAD\xE6\x96\x87"};
  static_assert(sizeof(names) / sizeof(names[0]) == re4str::kLanguages, "one name per language");
  return index >= 0 && index < re4str::kLanguages ? names[index] : "English";
}

const char *T(re4str::Id id) {
  if (id < 0 || id >= re4str::kCount)
    return "";
  const char *s = kTable[gLanguage][id];
  if (!s)
    s = kTable[0][id];
  return s ? s : "";
}

std::string F(re4str::Id id, std::initializer_list<std::string> args) {
  const std::string pattern = T(id);
  const std::vector<std::string> list(args);
  std::string out;
  size_t next = 0;
  for (size_t i = 0; i < pattern.size(); i++) {
    if (pattern[i] != '%' || i + 1 >= pattern.size()) {
      out += pattern[i];
      continue;
    }
    if (pattern[i + 1] == '%') {
      out += '%';
      i++;
      continue;
    }
    // %N$s / %N$d, or %s / %d in order
    size_t j = i + 1, n = 0;
    while (j < pattern.size() && pattern[j] >= '0' && pattern[j] <= '9')
      n = n * 10 + static_cast<size_t>(pattern[j++] - '0');
    size_t index = next;
    if (j < pattern.size() && pattern[j] == '$' && n > 0) {
      index = n - 1;
      j++;
    } else {
      j = i + 1;
      next++;
    }
    while (j < pattern.size() && std::strchr("-#+ 0,(.123456789", pattern[j]))
      j++;
    if (j < pattern.size())
      out += index < list.size() ? list[index] : std::string();
    i = j;
  }
  return out;
}

const char *V(const char *logical) {
  if (!logical || !*logical)
    return "";
  const bool rtl = hasArabic(logical), deva = hasDevanagari(logical);
  if (!rtl && !deva)
    return logical;
  std::lock_guard<std::mutex> lock(gCacheLock);
  auto it = gCache.find(logical);
  if (it != gCache.end())
    return it->second->c_str();
  // line by line (the help texts are wrapped before they get here, ui.cpp)
  std::string out, line;
  const std::string s = logical;
  size_t start = 0;
  while (true) {
    const size_t nl = s.find('\n', start);
    line = s.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
    if (deva)
      line = ShapeDevanagari(line);
    if (rtl)
      line = ShapeRtl(line);
    out += line;
    if (nl == std::string::npos)
      break;
    out += '\n';
    start = nl + 1;
  }
  if (gCache.size() > 4000)
    gCache.clear();
  auto &slot = gCache[logical];
  slot = std::make_unique<std::string>(out);
  return slot->c_str();
}

} // namespace text
} // namespace re4desk
