// The disc import of the desktop shell (disc_import.h): port of the Android app's GameCubeDisc.java and
// DiscInstaller.java (same checks, same folder layout, same files), plus the app's RVZ reader (disc_rvz.cpp).
#include "disc_import.h"

#include "disc_rvz.h"
#include "re4/port/sha256.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <system_error>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace re4desk {
namespace {

const char *const kDebug = "debug", *const kEuropean = "eu", *const kUs = "us", *const kJapanese = "jp",
                  *const kKorean = "kr";
const std::uint64_t kDebugFstOffset = 0x28FE00;
// the Korean translation's main.dol: at these offsets "li r30, 1" / "li r31, 1" (retail-jp-plan.md)
const std::uint32_t kKoreanDol[2][2] = {{0x14b7c, 0x3bc00001}, {0x29cd4, 0x3be00001}};

fs::path pathOf(const std::string &utf8) { return fs::u8path(utf8); }

std::string gameIdOf(const std::string &release) {
  return release == kEuropean ? "G4BP08" : (release == kJapanese || release == kKorean) ? "G4BJ08" : "G4BE08";
}

std::uint64_t dolSizeOf(const std::string &release) {
  return release == kEuropean ? 2187552 : release == kUs ? 2168544
         : (release == kJapanese || release == kKorean) ? 2182944 : 2554432;
}

std::string catalogName(const std::string &release) {
  return release == kEuropean ? "references-eu.tsv" : release == kUs ? "references-us.tsv"
         : release == kJapanese ? "references-jp.tsv" : release == kKorean ? "references-kr.tsv" : "references.tsv";
}

std::uint32_t be32(const std::uint8_t *p) {
  return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
}

// --- SHA-1 (the reference catalogs name the original code slices by it) --------------------------------------------
class Sha1 {
public:
  void update(const std::uint8_t *data, std::size_t n) {
    bytes_ += n;
    while (n) {
      const std::size_t take = std::min<std::size_t>(64 - used_, n);
      std::memcpy(block_ + used_, data, take);
      used_ += take;
      data += take;
      n -= take;
      if (used_ == 64) {
        compress(block_);
        used_ = 0;
      }
    }
  }
  std::string finish() {
    const std::uint64_t bits = bytes_ * 8;
    const std::uint8_t one = 0x80, zero = 0;
    update(&one, 1);
    while (used_ != 56)
      update(&zero, 1);
    std::uint8_t len[8];
    for (int i = 0; i < 8; i++)
      len[i] = static_cast<std::uint8_t>(bits >> (56 - 8 * i));
    update(len, 8);
    char out[41];
    for (int i = 0; i < 5; i++)
      std::snprintf(out + 8 * i, 9, "%08x", h_[i]);
    return out;
  }

private:
  static std::uint32_t rol(std::uint32_t v, int s) { return (v << s) | (v >> (32 - s)); }
  void compress(const std::uint8_t *b) {
    std::uint32_t w[80];
    for (int i = 0; i < 16; i++)
      w[i] = be32(b + 4 * i);
    for (int i = 16; i < 80; i++)
      w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    std::uint32_t a = h_[0], bb = h_[1], c = h_[2], d = h_[3], e = h_[4];
    for (int i = 0; i < 80; i++) {
      std::uint32_t f, k;
      if (i < 20) {
        f = (bb & c) | (~bb & d);
        k = 0x5A827999;
      } else if (i < 40) {
        f = bb ^ c ^ d;
        k = 0x6ED9EBA1;
      } else if (i < 60) {
        f = (bb & c) | (bb & d) | (c & d);
        k = 0x8F1BBCDC;
      } else {
        f = bb ^ c ^ d;
        k = 0xCA62C1D6;
      }
      const std::uint32_t t = rol(a, 5) + f + e + k + w[i];
      e = d;
      d = c;
      c = rol(bb, 30);
      bb = a;
      a = t;
    }
    h_[0] += a;
    h_[1] += bb;
    h_[2] += c;
    h_[3] += d;
    h_[4] += e;
  }
  std::uint32_t h_[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
  std::uint8_t block_[64] = {};
  std::size_t used_ = 0;
  std::uint64_t bytes_ = 0;
};

// --- a raw disc image ---------------------------------------------------------------------------------------------

struct Entry {
  std::string path;  // "files/..." or "sys/main.dol"
  std::uint64_t offset = 0, size = 0;
};

struct Failure {
  std::string text;
};

class Image {
public:
  explicit Image(const std::string &path) {
#ifdef _WIN32
    file_ = _wfopen(pathOf(path).wstring().c_str(), L"rb");
#else
    file_ = std::fopen(path.c_str(), "rb");
#endif
    if (!file_)
      throw Failure{"The disc image cannot be opened"};
    _fseeki64(file_, 0, SEEK_END);
    length_ = static_cast<std::uint64_t>(_ftelli64(file_));
  }
  ~Image() {
    if (file_)
      std::fclose(file_);
  }
  std::uint64_t length() const { return length_; }
  void read(std::uint64_t offset, void *out, std::size_t size) {
    range(offset, size);
    _fseeki64(file_, static_cast<long long>(offset), SEEK_SET);
    if (std::fread(out, 1, size, file_) != size)
      throw Failure{"The disc image cannot be read"};
  }
  std::vector<std::uint8_t> read(std::uint64_t offset, std::size_t size) {
    std::vector<std::uint8_t> b(size);
    read(offset, b.data(), size);
    return b;
  }
  void range(std::uint64_t offset, std::uint64_t size) const {
    if (offset > length_ || size > length_ - offset)
      throw Failure{"The disc image is shorter than its file table says (incomplete copy?)"};
  }

private:
  std::FILE *file_ = nullptr;
  std::uint64_t length_ = 0;
};

// a disc component of the file system table, checked as the app does (no '/', '\', ':', control characters, '.', '..')
std::string safeComponent(const std::uint8_t *name, std::size_t n) {
  std::string s(reinterpret_cast<const char *>(name), n);
  bool ascii = true;
  for (unsigned char c : s) {
    if (c < 32 || c == '/' || c == '\\' || c == ':')
      throw Failure{"The disc's file table has an unsafe name"};
    if (c >= 0x80)
      ascii = false;
  }
  if (s.empty() || s == "." || s == "..")
    throw Failure{"The disc's file table has an unsafe name"};
#ifdef _WIN32
  if (!ascii) {
    // Shift-JIS, as the app reads the names (Charset Shift_JIS)
    wchar_t wide[512];
    const int w = MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), wide, 512);
    char utf8[1536];
    const int u = w > 0 ? WideCharToMultiByte(CP_UTF8, 0, wide, w, utf8, sizeof(utf8), nullptr, nullptr) : 0;
    if (u <= 0)
      throw Failure{"The disc's file table has an unsafe name"};
    s.assign(utf8, static_cast<std::size_t>(u));
  }
#else
  (void)ascii;
#endif
  return s;
}

struct Disc {
  std::unique_ptr<Image> image;
  DiscFacts facts;
  std::uint64_t fstOffset = 0, fstSize = 0;
  std::vector<Entry> files;
  std::map<std::string, std::size_t> byPath;  // lower case
  int validated = 0;

  explicit Disc(const std::string &path) : image(new Image(path)) {
    std::uint8_t header[0x440];
    image->read(0, header, sizeof(header));
    if (be32(header + 0x1c) != 0xc2339f3d)
      throw Failure{"This is not a GameCube disc image (ISO, GCM or RVZ)"};
    const std::string id(reinterpret_cast<const char *>(header), 6);
    const std::uint64_t dol = be32(header + 0x420);
    if (id == "G4BP08")
      facts.release = kEuropean;
    else if (id == "G4BJ08")
      facts.release = koreanDol(dol) ? kKorean : kJapanese;
    else if (id == "G4BE08")
      facts.release = be32(header + 0x424) == kDebugFstOffset ? kDebug : kUs;
    else
      throw Failure{"Wrong disc: the debug build or the US release (G4BE08), the European (G4BP08) or the Japanese "
                    "release (G4BJ08) is needed"};
    facts.gameId = id;
    facts.disc = header[6] + 1;
    if (facts.disc < 1 || facts.disc > 2 || header[7] != 0)
      throw Failure{"Unsupported disc or revision"};
    fstOffset = be32(header + 0x424);
    fstSize = be32(header + 0x428);
    if (fstSize < 12 || fstSize > 32 * 1024 * 1024)
      throw Failure{"The disc's file table is broken"};
    const std::vector<std::uint8_t> fst = image->read(fstOffset, static_cast<std::size_t>(fstSize));
    const std::uint32_t n = be32(&fst[8]);
    if (fst[0] != 1 || n < 1 || n > 100000 || std::uint64_t(n) * 12 > fst.size())
      throw Failure{"The disc's file table is broken"};
    const std::size_t names = std::size_t(n) * 12;
    std::vector<std::uint32_t> ends{n}, indexes{0};
    std::vector<std::string> paths{""};
    for (std::uint32_t i = 1; i < n; i++) {
      while (i >= ends.back()) {
        ends.pop_back();
        paths.pop_back();
        indexes.pop_back();
      }
      const std::size_t o = std::size_t(i) * 12;
      const std::size_t nameOffset = names + (be32(&fst[o]) & 0xffffff);
      if (nameOffset >= fst.size())
        throw Failure{"The disc's file table is broken"};
      std::size_t end = nameOffset;
      while (end < fst.size() && fst[end])
        end++;
      if (end == fst.size() || end - nameOffset > 255)
        throw Failure{"The disc's file table is broken"};
      const std::string name = safeComponent(&fst[nameOffset], end - nameOffset);
      const std::string path = paths.back().empty() ? name : paths.back() + "/" + name;
      const std::uint32_t a = be32(&fst[o + 4]), b = be32(&fst[o + 8]);
      if (fst[o] == 1) {
        if (a != indexes.back() || b <= i || b > ends.back())
          throw Failure{"The disc's file table is broken"};
        ends.push_back(b);
        indexes.push_back(i);
        paths.push_back(path);
      } else if (fst[o] == 0) {
        image->range(a, b);
        add(Entry{"files/" + path, a, b});
      } else {
        throw Failure{"The disc's file table is broken"};
      }
    }
    const std::vector<std::uint8_t> dh = image->read(dol, 0x100);
    std::uint64_t dolSize = 0x100;
    for (int i = 0; i < 18; i++) {
      const std::uint64_t offset = be32(&dh[i * 4]), size = be32(&dh[0x90 + i * 4]);
      if (size > 0)
        dolSize = std::max(dolSize, offset + size);
    }
    image->range(dol, dolSize);
    add(Entry{"sys/main.dol", dol, dolSize});
  }

  bool koreanDol(std::uint64_t dol) {
    for (const auto &w : kKoreanDol) {
      if (dol + w[0] + 4 > image->length())
        return false;
      std::uint8_t b[4];
      image->read(dol + w[0], b, 4);
      if (be32(b) != w[1])
        return false;
    }
    return true;
  }

  void add(const Entry &e) {
    std::string key = e.path;
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (!byPath.emplace(key, files.size()).second)
      throw Failure{"The disc's file table names a file twice"};
    files.push_back(e);
  }

  const Entry &find(const std::string &path) {
    std::string key = path;
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    auto it = byPath.find(key);
    if (it == byPath.end())
      throw Failure{"A file is missing on the disc: " + path};
    return files[it->second];
  }

  // the original code slices of the catalog, by SHA-1 (DiscInstaller: the release must be the one it claims)
  void validate(const std::string &catalogDir, const ImportProgress &progress) {
    std::FILE *f = nullptr;
#ifdef _WIN32
    f = _wfopen((pathOf(catalogDir) / catalogName(facts.release)).wstring().c_str(), L"rb");
#endif
    if (!f)
      throw Failure{"The reference list " + catalogName(facts.release) + " is missing beside CubeEvil4.exe"};
    struct Ref {
      int disc;
      std::string path;
      std::uint64_t offset, size;
      std::string sha1;
    };
    std::vector<Ref> refs;
    char line[1024];
    while (std::fgets(line, sizeof(line), f)) {
      if (line[0] == '#' || line[0] == '\n' || line[0] == '\r')
        continue;
      char path[512], sha[64];
      int disc;
      unsigned long long offset, size;
      if (std::sscanf(line, "%d\t%511[^\t]\t%llu\t%llu\t%63s", &disc, path, &offset, &size, sha) == 5)
        refs.push_back(Ref{disc, path, offset, size, sha});
    }
    std::fclose(f);
    std::uint64_t total = 0, done = 0;
    for (const Ref &r : refs)
      total += r.disc == facts.disc;
    if (!total)
      throw Failure{"The reference list is incomplete"};
    std::vector<std::uint8_t> buffer(1 << 16);
    const std::string phase = facts.release == kDebug ? "Verify debug build" : "Verify " + ReleaseTitle(facts.release);
    for (const Ref &r : refs) {
      if (r.disc != facts.disc)
        continue;
      const Entry &e = find(r.path);
      if (r.size == 0 || r.offset > e.size || r.size > e.size - r.offset)
        throw Failure{"An original module is cut short on the disc: " + r.path};
      Sha1 sha;
      std::uint64_t left = r.size, at = e.offset + r.offset;
      while (left) {
        const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(left, buffer.size()));
        image->read(at, buffer.data(), n);
        sha.update(buffer.data(), n);
        at += n;
        left -= n;
      }
      if (sha.finish() != r.sha1)
        throw Failure{ReleaseTitle(facts.release) + ": this file differs from the original: " + r.path +
                      " (a modified or damaged image?)"};
      if (progress && !progress(phase, ++done, total))
        throw Failure{"Cancelled"};
    }
    validated = static_cast<int>(total);
  }

  std::uint64_t extractionSize() const {
    std::uint64_t n = 0x440 + fstSize;
    for (const Entry &e : files)
      n += e.size;
    return n;
  }

  static void writeFile(const fs::path &p, const std::uint8_t *data, std::size_t n) {
#ifdef _WIN32
    std::FILE *w = _wfopen(p.wstring().c_str(), L"wb");
#else
    std::FILE *w = std::fopen(p.string().c_str(), "wb");
#endif
    if (!w || std::fwrite(data, 1, n, w) != n || std::fflush(w) != 0) {
      if (w)
        std::fclose(w);
      throw Failure{"Writing failed (is the drive full?)"};
    }
    std::fclose(w);
  }

  static std::string storedSha256(const fs::path &p, std::uint64_t size, std::vector<std::uint8_t> &buffer) {
    std::error_code ec;
    if (fs::file_size(p, ec) != size || ec)
      return "";
#ifdef _WIN32
    std::FILE *r = _wfopen(p.wstring().c_str(), L"rb");
#else
    std::FILE *r = std::fopen(p.string().c_str(), "rb");
#endif
    if (!r)
      return "";
    re4::port::Sha256 sha;
    std::uint64_t n = 0;
    std::size_t k;
    while ((k = std::fread(buffer.data(), 1, buffer.size(), r)) > 0) {
      sha.update(buffer.data(), k);
      n += k;
    }
    std::fclose(r);
    return n == size ? sha.finish() : "";
  }

  void extract(const fs::path &destination, const ImportProgress &progress) {
    std::error_code ec;
    if (fs::exists(destination, ec))
      throw Failure{"The import's work folder exists already"};
    fs::create_directories(destination, ec);
    if (ec)
      throw Failure{"The data folder cannot be made"};
    std::string manifest = "# sha256\tbytes\tpath\n";
    std::vector<std::uint8_t> buffer(1 << 20);
    const std::uint64_t total = extractionSize();
    std::uint64_t done = 0;
    const std::string phase = "Disc " + std::to_string(facts.disc) + ": Extracting";
    for (const Entry &e : files) {
      const fs::path f = destination / fs::u8path(e.path);
      fs::create_directories(f.parent_path(), ec);
      std::string hash;
      // read back what the drive stored, as the app does (a file stored wrongly is written once more)
      for (int attempt = 0; attempt < 2 && hash.empty(); attempt++) {
        re4::port::Sha256 sha;
#ifdef _WIN32
        std::FILE *w = _wfopen(f.wstring().c_str(), L"wb");
#else
        std::FILE *w = std::fopen(f.string().c_str(), "wb");
#endif
        if (!w)
          throw Failure{"Writing failed: " + e.path};
        std::uint64_t left = e.size, at = e.offset;
        while (left) {
          const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(left, buffer.size()));
          image->read(at, buffer.data(), n);
          if (std::fwrite(buffer.data(), 1, n, w) != n) {
            std::fclose(w);
            throw Failure{"Writing failed (is the drive full?)"};
          }
          sha.update(buffer.data(), n);
          at += n;
          left -= n;
          if (attempt == 0)
            done += n;
          if (progress && !progress(phase, done, total)) {
            std::fclose(w);
            throw Failure{"Cancelled"};
          }
        }
        std::fclose(w);
        const std::string wrote = sha.finish();
        if (wrote == storedSha256(f, e.size, buffer))
          hash = wrote;
      }
      if (hash.empty())
        throw Failure{"The drive did not store " + e.path + " correctly; please free some space and import again"};
      manifest += hash + "\t" + std::to_string(e.size) + "\t" + e.path + "\n";
    }
    // the disc header and the file system table, as Dolphin's "Extract Entire Disc" writes them (dvd.cpp mounts them)
    const std::vector<std::uint8_t> boot = image->read(0, 0x440), fst = image->read(fstOffset, fstSize);
    fs::create_directories(destination / "sys", ec);
    writeFile(destination / "sys" / "boot.bin", boot.data(), boot.size());
    writeFile(destination / "sys" / "fst.bin", fst.data(), fst.size());
    manifest += re4::port::sha256(boot.data(), boot.size()) + "\t" + std::to_string(boot.size()) + "\tsys/boot.bin\n";
    manifest += re4::port::sha256(fst.data(), fst.size()) + "\t" + std::to_string(fst.size()) + "\tsys/fst.bin\n";
    writeFile(destination / "manifest.tsv", reinterpret_cast<const std::uint8_t *>(manifest.data()), manifest.size());
    const std::string ready = "format=1\nlanguage=eng\ndisc=" + std::to_string(facts.disc) + "\nid=" + gameIdOf(facts.release) +
                              "\nrelease=" + facts.release + "\nreferences=" + std::to_string(validated) + "\n";
    writeFile(destination / "ready.properties", reinterpret_cast<const std::uint8_t *>(ready.data()), ready.size());
  }
};

std::map<std::string, std::string> properties(const fs::path &disc) {
  std::map<std::string, std::string> p;
#ifdef _WIN32
  std::FILE *f = _wfopen((disc / "ready.properties").wstring().c_str(), L"rb");
#else
  std::FILE *f = std::fopen((disc / "ready.properties").string().c_str(), "rb");
#endif
  if (!f)
    return p;
  char line[256];
  while (std::fgets(line, sizeof(line), f)) {
    std::string s(line);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
      s.pop_back();
    const auto eq = s.find('=');
    if (eq != std::string::npos)
      p[s.substr(0, eq)] = s.substr(eq + 1);
  }
  std::fclose(f);
  return p;
}

// DiscInstaller.coreReady: a complete import of disc `number`; its release in *release
bool discReady(const fs::path &disc, int number, std::string *release) {
  auto p = properties(disc);
  if (p.empty())
    return false;
  const std::string r = p.count("release") ? p["release"] : kDebug;
  if (r != kDebug && r != kEuropean && r != kUs && r != kJapanese && r != kKorean)
    return false;
  std::error_code ec;
  const std::string refs = p["references"];
  const bool refsOk = r == kDebug ? refs == std::to_string(number == 1 ? 111 : 5) : !refs.empty() && refs != "0";
  const bool ok = p["format"] == "1" && p["id"] == gameIdOf(r) && p["disc"] == std::to_string(number) && refsOk &&
                  fs::file_size(disc / "sys" / "main.dol", ec) == dolSizeOf(r) && fs::is_regular_file(disc / "manifest.tsv", ec) &&
                  fs::is_regular_file(disc / "sys" / "fst.bin", ec) && fs::file_size(disc / "sys" / "boot.bin", ec) == 0x440;
  if (ok && release)
    *release = r;
  return ok;
}

void removeAll(const fs::path &p) {
  std::error_code ec;
  fs::remove_all(p, ec);
}

} // namespace

std::string ReleaseTitle(const std::string &release) {
  return release == kEuropean ? "European release" : release == kUs ? "US release"
         : release == kJapanese ? "Japanese release" : release == kKorean ? "Korean translation" : "Debug build";
}

bool InspectDisc(const std::string &image, DiscFacts *facts, std::string *error) {
  try {
    if (re4::IsRvz(image.c_str())) {
      re4::RvzInfo info;
      if (!re4::RvzInfoOf(image.c_str(), &info, error))
        return false;
      // the RVZ header keeps the disc's first 0x80 bytes (after its first header, 0x48 bytes, and 0x10 bytes of
      // the second): game id and disc number. Debug and US, Japanese and Korean only part after the unpacking.
      std::uint8_t header[0x80] = {};
#ifdef _WIN32
      std::FILE *file = _wfopen(pathOf(image).wstring().c_str(), L"rb");
#else
      std::FILE *file = std::fopen(image.c_str(), "rb");
#endif
      const bool read = file && std::fseek(file, 0x58, SEEK_SET) == 0 && std::fread(header, 1, sizeof(header), file) == sizeof(header);
      if (file)
        std::fclose(file);
      if (!read || be32(header + 0x1c) != 0xc2339f3d) {
        *error = "This is not a GameCube disc image (ISO, GCM or RVZ)";
        return false;
      }
      const std::string id(reinterpret_cast<const char *>(header), 6);
      if (id != "G4BP08" && id != "G4BE08" && id != "G4BJ08") {
        *error = "Wrong disc: the debug build or the US release (G4BE08), the European (G4BP08) or the Japanese "
                 "release (G4BJ08) is needed";
        return false;
      }
      if (header[6] > 1 || header[7] != 0) {
        *error = "Unsupported disc or revision";
        return false;
      }
      facts->release = id == "G4BP08" ? kEuropean : "";
      facts->disc = header[6] + 1;
      facts->gameId = id;
      return true;
    }
    Disc d(image);
    *facts = d.facts;
    return true;
  } catch (const Failure &f) {
    *error = f.text;
    return false;
  }
}

bool ImportDisc(const std::string &imagePath, const std::string &dataRoot, int expectedDisc, const std::string &catalogDir,
                const ImportProgress &progress, DiscFacts *facts, std::string *error) {
  const fs::path root = pathOf(dataRoot);
  const fs::path work = root / (".work-disc" + std::to_string(expectedDisc));
  const fs::path target = root / ("disc" + std::to_string(expectedDisc));
  const fs::path old = root / (".old-disc" + std::to_string(expectedDisc));
  const fs::path incoming = root / ".incoming";
  std::error_code ec;
  fs::create_directories(root, ec);
  if (ec) {
    *error = "The data folder cannot be made: " + dataRoot;
    return false;
  }
  std::string image = imagePath;
  try {
    // an earlier import left half done (the app's DiscInstaller.recover)
    if (fs::exists(old, ec)) {
      if (discReady(target, expectedDisc, nullptr)) {
        removeAll(old);
      } else {
        removeAll(target);
        fs::rename(old, target, ec);
      }
    }
    removeAll(work);
    removeAll(incoming);
    if (re4::IsRvz(imagePath.c_str())) {
      // RVZ: unpacked to a plain image first (RvzImage.unpack)
      fs::create_directories(incoming, ec);
      const fs::path iso = incoming / ("disc" + std::to_string(expectedDisc) + ".iso");
      std::string rvzError;
      const bool ok = re4::RvzToIso(
          imagePath.c_str(), iso.u8string().c_str(),
          [&](std::uint64_t done, std::uint64_t total) {
            return !progress || progress("Disc " + std::to_string(expectedDisc) + ": Unpacking RVZ", done, total);
          },
          &rvzError);
      if (!ok)
        throw Failure{rvzError.empty() ? "The RVZ image cannot be unpacked" : rvzError};
      image = iso.u8string();
    }
    {
      Disc disc(image);
      if (disc.facts.disc != expectedDisc)
        throw Failure{"This is Disc " + std::to_string(disc.facts.disc) + "; please choose Disc " +
                      std::to_string(expectedDisc)};
      // the other disc, when imported, must be of the same release (the core reads both)
      std::string otherRelease;
      const int other = expectedDisc == 1 ? 2 : 1;
      if (discReady(root / ("disc" + std::to_string(other)), other, &otherRelease) && otherRelease != disc.facts.release)
        throw Failure{"Disc " + std::to_string(other) + " is the " + ReleaseTitle(otherRelease) + ", this one the " +
                      ReleaseTitle(disc.facts.release) + "; both discs must be of one release"};
      disc.validate(catalogDir, progress);
      const fs::space_info space = fs::space(root, ec);
      if (!ec && space.available < disc.extractionSize() + 64ull * 1024 * 1024)
        throw Failure{"Not enough free space on the drive for the extracted data"};
      disc.extract(work, progress);
      if (facts)
        *facts = disc.facts;
    }
    removeAll(incoming);
    bool movedOld = false;
    if (fs::exists(target, ec)) {
      fs::rename(target, old, ec);
      if (ec)
        throw Failure{"The earlier import cannot be put aside"};
      movedOld = true;
    }
    fs::rename(work, target, ec);
    if (ec) {
      if (movedOld)
        fs::rename(old, target, ec);
      throw Failure{"The import cannot be put in place"};
    }
    removeAll(old);
    if (progress)
      progress("Complete import", 1, 1);
    return true;
  } catch (const Failure &f) {
    removeAll(work);
    removeAll(incoming);
    *error = f.text;
    return false;
  } catch (const std::exception &e) {
    removeAll(work);
    removeAll(incoming);
    *error = e.what();
    return false;
  }
}

bool DiscsReady(const std::string &dataRoot, std::string *release) {
  const fs::path root = pathOf(dataRoot);
  std::string one, two;
  if (!discReady(root / "disc1", 1, &one) || !discReady(root / "disc2", 2, &two) || one != two)
    return false;
  if (release)
    *release = one;
  return true;
}

} // namespace re4desk
