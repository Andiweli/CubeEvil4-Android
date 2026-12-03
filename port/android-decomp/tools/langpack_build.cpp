// The language pack builder of the PC tool (langpack_tool build-delta; port/docs/sprachpakete.md "Sprachpakete pro
// Sprache"): a language-only ZIP ("format=delta 1") made from the owner's own discs, which the app's import puts into
// the player's own European discs (language_pack.cpp SpliceFile). It holds only the language's parts:
//   text/<disc>/<path>@<where>   the Japanese slot of a message table that differs from the European disc's
//   part/<disc>/<path>@<where>   a font part inside an archive (FNT) that differs
//   font/<disc>/<path>           a font file (*.fnt) that differs
//   menu/<disc>/<name>           a menu file of ss/Jpn (the European discs have none; the core reads it in place of
//                                ss/Esp, dvd.cpp lookup)
// <disc> 1 or 2, 0 when both discs carry the same entry. Lines a translation has none for (the European discs have a
// few more than the Japanese release) are written empty: their control codes, no letters.
//
// Inputs: the translated discs (a release built on the Japanese one, e.g. the Korean translation; or the Japanese
// release itself), the European discs (G4BP08), optionally the release the translation is built on (to place lines
// where the European discs have more or fewer). Each disc as ISO/GCM, RVZ (unpacked to a temporary ISO) or an
// extracted folder (sys/ and files/). Nothing of the discs goes anywhere but into the ZIP.
#include "language_pack.h"
#include "disc_rvz.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <sys/stat.h>
#ifdef _WIN32
#include "ports/win_posix.h"
#else
#include <unistd.h>
#endif
#include <vector>

namespace langpack {
bool DecodeLfs(const std::vector<uint8_t>& in, std::vector<uint8_t>& out, std::string& why);  // langpack_lfs.cpp
}

namespace langbuild {

using re4lang::Bytes;

uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

// where an RVZ is unpacked for a while and a full pack is imported (the system's temporary folder)
std::string tempFolder() {
  std::error_code ec;
  std::string t = std::filesystem::temp_directory_path(ec).generic_u8string();
  while (t.size() > 1 && t.back() == '/') t.pop_back();
  return ec || t.empty() ? std::string(".") : t;
}

// the letters of a font (langpack_cyrillic.bin, langpack_arabic.bin): next to the program (the Windows tool's folder),
// else in tools/ (the repository)
std::string lettersFile(const char* name = "langpack_cyrillic.bin") {
  std::error_code ec;
#ifdef _WIN32
  wchar_t self[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, self, MAX_PATH);
  std::filesystem::path exe(self);
#else
  std::filesystem::path exe = std::filesystem::read_symlink("/proc/self/exe", ec);
#endif
  std::filesystem::path beside = exe.parent_path() / name;
  if (!ec && std::filesystem::exists(beside, ec)) return beside.generic_u8string();
  return std::string("tools/") + name;
}

std::string lower(std::string s) {
  for (auto& c : s) c = char(tolower((unsigned char) c));
  return s;
}

// ---- a disc: an image (ISO/GCM; RVZ unpacked first) or an extracted folder ------------------------------------
class Disc {
 public:
  ~Disc() {
    if (f_) fclose(f_);
    if (!temp_.empty()) std::remove(temp_.c_str());
  }

  bool open(const std::string& path, const std::string& tempDir, std::string& why) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) {
      why = "cannot open " + path;
      return false;
    }
    if (S_ISDIR(st.st_mode)) return openFolder(path, why);
    std::string image = path;
    if (re4::IsRvz(path.c_str())) {
      temp_ = tempDir + "/langpack-" + std::to_string(getpid()) + "-" + std::to_string(serial()++) + ".iso";
      fprintf(stderr, "unpacking %s ...\n", path.c_str());
      if (!re4::RvzToIso(path.c_str(), temp_.c_str(), [](uint64_t, uint64_t) { return true; }, &why)) return false;
      image = temp_;
    }
    f_ = fopen(image.c_str(), "rb");
    if (!f_) {
      why = "cannot open " + image;
      return false;
    }
    uint8_t head[0x440];
    if (!readAt(0, head, sizeof(head))) {
      why = path + " is no disc image";
      return false;
    }
    id_.assign((const char*) head, 6);
    number_ = head[6] + 1;
    uint32_t fstAt = be32(head + 0x424), fstSize = be32(head + 0x428);
    if (fstSize < 12 || fstSize > (16u << 20)) {
      why = path + " has no file table";
      return false;
    }
    Bytes fst(fstSize);
    if (!readAt(fstAt, fst.data(), fst.size())) {
      why = path + ": its file table cannot be read";
      return false;
    }
    uint32_t count = be32(fst.data() + 8);
    if (size_t(count) * 12 > fst.size()) {
      why = path + ": file table damaged";
      return false;
    }
    const char* names = (const char*) fst.data() + count * 12;
    size_t namesSize = fst.size() - count * 12;
    std::function<void(uint32_t, uint32_t, const std::string&)> walk = [&](uint32_t first, uint32_t end,
                                                                              const std::string& prefix) {
      for (uint32_t i = first; i < end && i < count;) {
        const uint8_t* e = fst.data() + i * 12;
        uint32_t nameAt = be32(e) & 0xFFFFFF;
        std::string name = nameAt < namesSize ? std::string(names + nameAt, strnlen(names + nameAt, namesSize - nameAt))
                                              : std::string("?");
        if (e[0]) {
          uint32_t next = be32(e + 8);
          walk(i + 1, next, prefix + name + "/");
          i = next > i ? next : i + 1;
        } else {
          files_[prefix + name] = {be32(e + 4), be32(e + 8), std::string()};
          i++;
        }
      }
    };
    walk(1, count, "");
    return true;
  }

  const std::string& id() const { return id_; }
  // the disc as an extracted folder (sys/boot.bin and files/), what the import reads
  bool extractTo(const std::string& root, std::string& why) const {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(fs::u8path(root + "/sys"), ec);
    Bytes boot(0x440);
    if (folder_.empty()) {
      if (!readAt(0, boot.data(), boot.size())) {
        why = "cannot read the disc's header";
        return false;
      }
    } else {
      FILE* b = fopen((folder_ + "/sys/boot.bin").c_str(), "rb");
      size_t got = b ? fread(boot.data(), 1, boot.size(), b) : 0;
      if (b) fclose(b);
      boot.resize(got);
    }
    FILE* f = fopen((root + "/sys/boot.bin").c_str(), "wb");
    bool written = f && fwrite(boot.data(), 1, boot.size(), f) == boot.size();
    if (f) fclose(f);
    if (!written) {
      why = "cannot write " + root;
      return false;
    }
    for (const auto& e : files_) {
      Bytes data;
      std::string out = root + "/files/" + e.first;
      fs::create_directories(fs::u8path(out).parent_path(), ec);
      if (!read(e.first, data)) {
        why = "cannot read " + e.first;
        return false;
      }
      FILE* o = fopen(out.c_str(), "wb");
      bool ok = o && (data.empty() || fwrite(data.data(), 1, data.size(), o) == data.size());
      if (o) fclose(o);
      if (!ok) {
        why = "cannot write " + out;
        return false;
      }
    }
    return true;
  }
  int number() const { return number_; }
  // every file below files/, its own spelling
  std::vector<std::string> list() const {
    std::vector<std::string> out;
    for (const auto& f : files_) out.push_back(f.first);
    return out;
  }
  bool has(const std::string& rel) const { return find(rel) != nullptr; }
  bool read(const std::string& rel, Bytes& out) const {
    const Entry* e = find(rel);
    if (!e) return false;
    if (!folder_.empty()) {
      FILE* f = fopen((folder_ + "/files/" + e->path).c_str(), "rb");
      if (!f) return false;
      out.resize(e->size);
      bool ok = e->size == 0 || fread(out.data(), 1, e->size, f) == e->size;
      fclose(f);
      return ok;
    }
    out.resize(e->size);
    return readAt(e->offset, out.data(), e->size);
  }

 private:
  struct Entry {
    uint32_t offset = 0, size = 0;
    std::string path;  // a folder's file
  };
  static int& serial() {
    static int n;
    return n;
  }
  const Entry* find(const std::string& rel) const {
    auto it = lowerIndex_.find(lower(rel));
    if (it == lowerIndex_.end()) {
      // the index is made on first use
      if (lowerIndex_.empty()) {
        for (const auto& f : files_) lowerIndex_[lower(f.first)] = f.first;
        it = lowerIndex_.find(lower(rel));
      }
      if (it == lowerIndex_.end()) return nullptr;
    }
    auto f = files_.find(it->second);
    return f == files_.end() ? nullptr : &f->second;
  }
  bool readAt(uint64_t at, void* buf, size_t n) const {
    if (!f_ || fseeko(f_, off_t(at), SEEK_SET) != 0) return false;
    return n == 0 || fread(buf, 1, n, f_) == n;
  }
  bool openFolder(const std::string& path, std::string& why) {
    folder_ = path;
    FILE* b = fopen((path + "/sys/boot.bin").c_str(), "rb");
    uint8_t head[8] = {};
    if (!b || fread(head, 1, 8, b) != 8) {
      if (b) fclose(b);
      why = path + " has no sys/boot.bin";
      return false;
    }
    fclose(b);
    id_.assign((const char*) head, 6);
    number_ = head[6] + 1;
    // every file below files/ (links followed: an extracted disc may link its folders)
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path root = fs::u8path(path + "/files");
    for (fs::recursive_directory_iterator it(root, fs::directory_options::follow_directory_symlink, ec), end;
         !ec && it != end; it.increment(ec)) {
      if (!it->is_regular_file(ec)) continue;
      std::string r = it->path().lexically_relative(root).generic_u8string();  // (not through the links)
      files_[r] = {0, uint32_t(it->file_size(ec)), r};
    }
    return true;
  }

  FILE* f_ = nullptr;
  std::string temp_, folder_, id_;
  int number_ = 1;
  std::map<std::string, Entry> files_;
  mutable std::map<std::string, std::string> lowerIndex_;
};

// ---- DEFLATE (fixed Huffman codes, LZ77 with hash chains) and a ZIP writer ----------------------------------------
class BitWriter {
 public:
  Bytes out;
  void put(uint32_t bits, int n) {  // LSB first
    acc_ |= uint64_t(bits) << fill_;
    fill_ += n;
    while (fill_ >= 8) {
      out.push_back(uint8_t(acc_));
      acc_ >>= 8;
      fill_ -= 8;
    }
  }
  void putHuffman(uint32_t code, int n) {  // a Huffman code goes MSB first
    uint32_t r = 0;
    for (int i = 0; i < n; i++) r |= ((code >> i) & 1u) << (n - 1 - i);
    put(r, n);
  }
  void flush() {
    if (fill_) put(0, 8 - fill_);
  }

 private:
  uint64_t acc_ = 0;
  int fill_ = 0;
};

void literal(BitWriter& w, unsigned v) {
  if (v < 144) w.putHuffman(0x30 + v, 8);
  else if (v < 256) w.putHuffman(0x190 + v - 144, 9);
  else if (v < 280) w.putHuffman(v - 256, 7);
  else w.putHuffman(0xC0 + v - 280, 8);
}

void match(BitWriter& w, unsigned length, unsigned distance) {
  static const unsigned lbase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83,
                                     99, 115, 131, 163, 195, 227, 258};
  static const unsigned lextra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  static const unsigned dbase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
                                     1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
  static const unsigned dextra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11,
                                      12, 12, 13, 13};
  int l = 28;
  while (lbase[l] > length) l--;
  literal(w, 257 + l);
  if (lextra[l]) w.put(length - lbase[l], int(lextra[l]));
  int d = 29;
  while (dbase[d] > distance) d--;
  w.putHuffman(unsigned(d), 5);
  if (dextra[d]) w.put(distance - dbase[d], int(dextra[d]));
}

Bytes deflate(const Bytes& in) {
  BitWriter w;
  w.put(1, 1);  // the last block
  w.put(1, 2);  // fixed Huffman codes
  const size_t window = 32768, maxChain = 48;
  std::vector<int32_t> head(1 << 15, -1), prev(in.size(), -1);
  auto hash = [&in](size_t i) { return ((in[i] << 10) ^ (in[i + 1] << 5) ^ in[i + 2]) & 0x7FFF; };
  for (size_t i = 0; i < in.size();) {
    unsigned bestLen = 0, bestDist = 0;
    if (i + 3 <= in.size()) {
      int32_t cand = head[hash(i)];
      for (size_t chain = 0; cand >= 0 && i - size_t(cand) <= window && chain < maxChain; chain++) {
        size_t len = 0, limit = std::min<size_t>(258, in.size() - i);
        while (len < limit && in[size_t(cand) + len] == in[i + len]) len++;
        if (len > bestLen) {
          bestLen = unsigned(len);
          bestDist = unsigned(i - size_t(cand));
          if (len == limit) break;
        }
        cand = prev[size_t(cand)];
      }
    }
    size_t step = 1;
    if (bestLen >= 3) {
      match(w, bestLen, bestDist);
      step = bestLen;
    } else {
      literal(w, in[i]);
    }
    for (size_t k = 0; k < step; k++, i++) {
      if (i + 3 <= in.size()) {
        unsigned h = hash(i);
        prev[i] = head[h];
        head[h] = int32_t(i);
      }
    }
  }
  literal(w, 256);
  w.flush();
  return w.out;
}

class ZipWriter {
 public:
  explicit ZipWriter(FILE* f) : f_(f) {}
  bool add(const std::string& name, const Bytes& data) {
    Bytes packed = deflate(data);
    Bytes check;
    bool deflated = packed.size() < data.size() && re4lang::Inflate(packed.data(), packed.size(), check, data.size()) &&
                    check == data;
    const Bytes& body = deflated ? packed : data;
    Item it{name, re4lang::Crc32(data.data(), data.size()), uint32_t(body.size()), uint32_t(data.size()),
            uint32_t(offset_), uint16_t(deflated ? 8 : 0)};
    Bytes h;
    le32(h, 0x04034B50);
    le16(h, 20);
    le16(h, 0x0800);  // names in UTF-8
    le16(h, it.method);
    le16(h, 0);
    le16(h, 0x21);  // 1980-01-01
    le32(h, it.crc);
    le32(h, it.packed);
    le32(h, it.size);
    le16(h, uint16_t(name.size()));
    le16(h, 0);
    h.insert(h.end(), name.begin(), name.end());
    if (!write(h) || !write(body)) return false;
    items_.push_back(it);
    return true;
  }
  bool finish() {
    Bytes c;
    for (const Item& it : items_) {
      le32(c, 0x02014B50);
      le16(c, 20);
      le16(c, 20);
      le16(c, 0x0800);
      le16(c, it.method);
      le16(c, 0);
      le16(c, 0x21);
      le32(c, it.crc);
      le32(c, it.packed);
      le32(c, it.size);
      le16(c, uint16_t(it.name.size()));
      le16(c, 0);
      le16(c, 0);
      le16(c, 0);
      le16(c, 0);
      le32(c, 0);
      le32(c, it.at);
      c.insert(c.end(), it.name.begin(), it.name.end());
    }
    uint64_t at = offset_;
    Bytes e;
    le32(e, 0x06054B50);
    le16(e, 0);
    le16(e, 0);
    le16(e, uint16_t(items_.size()));
    le16(e, uint16_t(items_.size()));
    le32(e, uint32_t(c.size()));
    le32(e, uint32_t(at));
    le16(e, 0);
    return write(c) && write(e);
  }
  uint64_t size() const { return offset_; }

 private:
  struct Item {
    std::string name;
    uint32_t crc, packed, size, at;
    uint16_t method;
  };
  static void le16(Bytes& b, uint16_t v) {
    b.push_back(uint8_t(v));
    b.push_back(uint8_t(v >> 8));
  }
  static void le32(Bytes& b, uint32_t v) {
    le16(b, uint16_t(v));
    le16(b, uint16_t(v >> 16));
  }
  bool write(const Bytes& b) {
    if (!b.empty() && fwrite(b.data(), 1, b.size(), f_) != b.size()) return false;
    offset_ += b.size();
    return true;
  }
  FILE* f_;
  uint64_t offset_ = 0;
  std::vector<Item> items_;
};

// ---- placing the translation's lines where the European discs have more or fewer ---------------------------------
// The longest common subsequence of the base release's lines (a) and the European ones (b): for each line of b the
// line of a it equals, -1 none.
std::vector<int> align(const std::vector<Bytes>& a, const std::vector<Bytes>& b) {
  size_t n = a.size(), m = b.size();
  std::vector<std::vector<uint16_t>> l(n + 1, std::vector<uint16_t>(m + 1, 0));
  for (size_t i = n; i-- > 0;)
    for (size_t j = m; j-- > 0;)
      l[i][j] = a[i] == b[j] ? uint16_t(l[i + 1][j + 1] + 1) : std::max(l[i + 1][j], l[i][j + 1]);
  std::vector<int> out(m, -1);
  for (size_t i = 0, j = 0; i < n && j < m;) {
    if (a[i] == b[j]) {
      out[j] = int(i);
      i++;
      j++;
    } else if (l[i + 1][j] >= l[i][j + 1]) {
      i++;
    } else {
      j++;
    }
  }
  return out;
}

struct Options {
  std::string name, out, tempDir = tempFolder();
  std::vector<std::string> translated, eu, base;
  bool menusOnly = false;
};

int build(const Options& o) {
  std::string why;
  auto openAll = [&](const std::vector<std::string>& paths, std::vector<std::unique_ptr<Disc>>& out) {
    for (const auto& p : paths) {
      auto d = std::make_unique<Disc>();
      if (!d->open(p, o.tempDir, why)) return false;
      out.push_back(std::move(d));
    }
    return true;
  };
  std::vector<std::unique_ptr<Disc>> tr, eu, base;
  if (!openAll(o.translated, tr) || !openAll(o.eu, eu) || !openAll(o.base, base)) {
    fprintf(stderr, "%s\n", why.c_str());
    return 1;
  }
  for (const auto& d : eu) {
    if (d->id() != "G4BP08") {
      fprintf(stderr, "the European discs (G4BP08) are needed; %s is given\n", d->id().c_str());
      return 1;
    }
  }
  auto byNumber = [](std::vector<std::unique_ptr<Disc>>& v, int n) -> Disc* {
    for (auto& d : v)
      if (d->number() == n) return d.get();
    return nullptr;
  };
  // entries: kind/rest -> disc number -> bytes
  std::map<std::string, std::map<int, Bytes>> entries;
  int emptyLines = 0, skippedTables = 0;
  for (int n = 1; n <= 2; n++) {
    Disc* t = byNumber(tr, n);
    Disc* e = byNumber(eu, n);
    Disc* b = byNumber(base, n);
    if (!t || !e) continue;
    for (const std::string& rel : t->list()) {
      std::string low = lower(rel);
      Bytes mine, theirs;
      if (low.compare(0, 7, "ss/jpn/") == 0) {
        std::string name = rel.substr(7);
        if (e->has("ss/Esp/" + name) && t->read(rel, mine)) entries["menu/" + name][n] = mine;
        continue;
      }
      if (o.menusOnly || !e->has(rel)) continue;
      bool font = low.compare(0, 5, "font/") == 0 && low.size() > 4 && low.compare(low.size() - 4, 4, ".fnt") == 0;
      bool tables = (low.compare(0, 2, "st") == 0 && low.find(".das") != std::string::npos) ||
                    low.compare(0, 4, "evd/") == 0 || (low.compare(0, 4, "etc/") == 0 && low.find(".das") != std::string::npos) ||
                    (low.compare(0, 3, "op/") == 0 && low.find(".das") != std::string::npos);
      if (!font && !tables) continue;
      if (!t->read(rel, mine) || !e->read(rel, theirs)) {
        fprintf(stderr, "cannot read %s\n", rel.c_str());
        return 1;
      }
      if (mine == theirs) continue;
      if (font) {
        entries["font/" + rel][n] = mine;
        continue;
      }
      std::map<std::string, re4lang::SlotTable> mt, et, bt;
      std::map<std::string, Bytes> mf, ef, bf;
      if (!re4lang::JapaneseSlots(rel, mine, mt, mf) || !re4lang::JapaneseSlots(rel, theirs, et, ef)) continue;
      Bytes baseFile;
      if (b && b->read(rel, baseFile)) re4lang::JapaneseSlots(rel, baseFile, bt, bf);
      for (const auto& m : mt) {
        auto x = et.find(m.first);
        if (x == et.end() || m.second.msgs == x->second.msgs) continue;
        re4lang::SlotTable slot = x->second;  // the European table's shape, the translation's lines
        if (m.second.msgs.size() == x->second.msgs.size()) {
          slot.msgs = m.second.msgs;
        } else {
          auto y = bt.find(m.first);
          if (y == bt.end() || y->second.msgs.size() != m.second.msgs.size()) {
            fprintf(stderr, "  %s %s: %zu lines, the European disc %zu: not taken (give --base)\n", rel.c_str(),
                    m.first.c_str(), m.second.msgs.size(), x->second.msgs.size());
            skippedTables++;
            continue;
          }
          std::vector<int> at = align(y->second.msgs, x->second.msgs);
          for (size_t k = 0; k < slot.msgs.size(); k++) {
            if (at[k] >= 0) {
              slot.msgs[k] = m.second.msgs[size_t(at[k])];
            } else {
              slot.msgs[k] = re4lang::EmptyMessage(x->second.msgs[k]);
              emptyLines++;
            }
          }
        }
        entries["text/" + rel + "@" + m.first][n] = re4lang::SlotBlock(slot);
      }
      for (const auto& f : mf) {
        auto x = ef.find(f.first);
        if (x != ef.end() && x->second != f.second) entries["part/" + rel + "@" + f.first][n] = f.second;
      }
    }
  }
  FILE* f = fopen(o.out.c_str(), "wb");
  if (!f) {
    fprintf(stderr, "cannot write %s\n", o.out.c_str());
    return 1;
  }
  ZipWriter z(f);
  std::string props = "# CubeEvil4 language pack, language parts only (port/docs/sprachpakete.md)\nformat=delta 1\n";
  props += "name=" + o.name + "\nlanguage=0\nbase=G4BP08\n";
  bool ok = z.add("pack.properties", Bytes(props.begin(), props.end()));
  std::map<std::string, int> counts;
  for (const auto& en : entries) {
    size_t slash = en.first.find('/');
    std::string kind = en.first.substr(0, slash), rest = en.first.substr(slash + 1);
    const auto& discs = en.second;
    bool both = discs.size() == 2 && discs.begin()->second == discs.rbegin()->second;
    for (const auto& d : discs) {
      std::string name = kind + "/" + std::to_string(both ? 0 : d.first) + "/" + rest;
      ok = ok && z.add(name, d.second);
      counts[kind]++;
      if (both) break;
    }
  }
  ok = ok && z.finish();
  fclose(f);
  if (!ok) {
    fprintf(stderr, "writing %s failed\n", o.out.c_str());
    return 1;
  }
  printf("%s: %.1f MB; %d message tables, %d font files, %d font parts, %d menu files; %d lines empty, %d tables "
         "not taken\n",
         o.out.c_str(), z.size() / 1048576.0, counts["text"], counts["font"], counts["part"], counts["menu"],
         emptyLines, skippedTables);
  return 0;
}

// ---- build-patch: a whole-file pack (PT-BR ...) as exact byte patches ------------------------------------------
// The full pack is imported once with the app's own import (into a temporary folder), so exactly the files a full
// import keeps are patched, each against the European disc's file (rooms: the unpacked bodies).
int buildPatch(const std::string& name, const std::string& out, const std::string& euRoot, const std::string& pack,
               const std::string& tempDir) {
  std::string temp = tempDir + "/langpack-full-" + std::to_string(getpid());
  re4lang::Result r;
  auto progress = [](uint64_t, uint64_t) {};
  struct stat st;
  bool ok;
  if (stat(pack.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
    ok = re4lang::ImportFolder(euRoot, temp, pack, name, r, progress);
  } else {
    FILE* z = fopen(pack.c_str(), "rb");
    if (!z) {
      fprintf(stderr, "cannot open %s\n", pack.c_str());
      return 1;
    }
    fseeko(z, 0, SEEK_END);
    uint64_t size = uint64_t(ftello(z));
    re4lang::ZipRead read = [z](uint64_t at, void* buf, size_t n) {
      return fseeko(z, off_t(at), SEEK_SET) == 0 && fread(buf, 1, n, z) == n;
    };
    std::string base = pack.substr(pack.find_last_of('/') + 1);
    ok = re4lang::ImportZip(euRoot, temp, read, size, name, base, r, progress);
    fclose(z);
  }
  if (!ok) {
    fprintf(stderr, "the full pack is refused by the import: %s\n", re4lang::Describe(r).c_str());
    return 1;
  }
  // its overlay: "F\tdisc\tpath\tsize\tfile"
  FILE* list = fopen((temp + "/overlay.tsv").c_str(), "r");
  if (!list) {
    fprintf(stderr, "no overlay.tsv\n");
    return 1;
  }
  int first = 0;
  {
    struct stat d0;
    first = stat((euRoot + "/disc0").c_str(), &d0) == 0 ? 0 : 1;
  }
  auto readAll = [](const std::string& p, Bytes& b) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    b.clear();
    uint8_t buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;) b.insert(b.end(), buf, buf + n);
    fclose(f);
    return true;
  };
  std::map<std::string, std::map<int, Bytes>> entries;  // "patch/<rel>@<where>" -> disc -> patch
  char line[2048];
  int files = 0;
  while (fgets(line, sizeof(line), list)) {
    std::string l(line);
    while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
    if (l.compare(0, 2, "F\t") != 0) continue;
    std::vector<std::string> f;
    for (size_t at = 0; at <= l.size();) {
      size_t tab = l.find('\t', at);
      f.push_back(l.substr(at, tab == std::string::npos ? std::string::npos : tab - at));
      at = tab == std::string::npos ? l.size() + 1 : tab + 1;
    }
    if (f.size() < 5) continue;
    int disc = atoi(f[1].c_str());
    Bytes mine, theirs;
    std::string euFile = euRoot + "/disc" + std::to_string(disc - 1 + first) + "/files/" + f[2];
    if (!readAll(euFile, mine) || !readAll(temp + "/" + f[4], theirs)) {
      fprintf(stderr, "cannot read %s\n", f[2].c_str());
      fclose(list);
      return 1;
    }
    std::map<std::string, Bytes> patches;
    re4lang::FilePatches(mine, theirs, patches);
    for (const auto& p : patches) entries["patch/" + f[2] + "@" + p.first][disc] = p.second;
    files++;
  }
  fclose(list);
  FILE* zf = fopen(out.c_str(), "wb");
  if (!zf) {
    fprintf(stderr, "cannot write %s\n", out.c_str());
    return 1;
  }
  ZipWriter z(zf);
  std::string props = "# CubeEvil4 language pack, language parts only (port/docs/sprachpakete.md)\nformat=delta 1\n";
  props += "name=" + name + "\nlanguage=" + std::to_string(r.language) + "\nbase=G4BP08\n";
  ok = z.add("pack.properties", Bytes(props.begin(), props.end()));
  int count = 0;
  for (const auto& en : entries) {
    size_t slash = en.first.find('/');
    std::string kind = en.first.substr(0, slash), rest = en.first.substr(slash + 1);
    const auto& discs = en.second;
    bool both = discs.size() == 2 && discs.begin()->second == discs.rbegin()->second;
    for (const auto& d : discs) {
      ok = ok && z.add(kind + "/" + std::to_string(both ? 0 : d.first) + "/" + rest, d.second);
      count++;
      if (both) break;
    }
  }
  ok = ok && z.finish();
  fclose(zf);
  std::error_code gone;
  std::filesystem::remove_all(std::filesystem::u8path(temp), gone);
  if (gone) fprintf(stderr, "could not remove %s\n", temp.c_str());
  if (!ok) {
    fprintf(stderr, "writing %s failed\n", out.c_str());
    return 1;
  }
  printf("%s: %.1f MB; %d disc files of the full pack (%.1f MB) as %d patches, language %d\n", out.c_str(),
         z.size() / 1048576.0, files, r.bytes / 1048576.0, count, r.language);
  return 0;
}

// ---- build-pc: a translation of the PC version (UHD tables, little-endian) for a Western slot -------------------
// The Russian fan translation (BurSoft "Resident Evil 4 HD RU"): its tables hold the GameCube's own codes (Latin as
// on the GameCube, Cyrillic in cells the font gets from langpack_cyrillic.bin), Russian in the French slot.

// A PC table: its slots (6 to 8), or its one block. Messages as the GameCube's (big-endian) bytes.
// A slot's table is {a word, count, offsets (the first right after them), messages}. Two things of the Arabic HD
// Project's tables (1.2.3, user report "opening movie not Arabic"):
// - the header's count is the number of slots; its offset list may be longer (8 words for 6 slots): the words after
//   the slots are no slots (read as slots they made r104s01.mdt "not a message table");
// - a slot may sit a few bytes after its offset in the header (etc/movie.udas: 8 bytes from the French slot on, the
//   header's French slot holds zeros, read as 0 lines): then the table found there, before the next slot's offset.
bool pcTable(const Bytes& b, std::vector<std::vector<Bytes>>& slots) {
  auto le = [&b](size_t o) -> uint32_t {
    return o + 4 <= b.size() ? uint32_t(b[o]) | uint32_t(b[o + 1]) << 8 | uint32_t(b[o + 2]) << 16 | uint32_t(b[o + 3]) << 24
                             : 0xFFFFFFFFu;
  };
  slots.clear();
  uint32_t n = le(0), first = le(4);
  std::vector<uint32_t> offs;
  if (n >= 6 && n <= 8 && (first == 0x1C || first == 0x20 || first == 0x24)) {
    for (uint32_t i = 0; i < std::min(n, (first - 4) / 4); i++) offs.push_back(le(4 + 4 * i));
  } else {
    offs.push_back(0);
  }
  // the lines of a table at o: its count when its first offset follows its offset list, 0 none, ~0 no table
  auto lines = [&le](uint32_t o) -> uint32_t {
    uint32_t c = le(o + 4);
    return c == 0 ? 0u : c <= 5000 && le(o + 8) == 8 + 4 * c ? c : ~0u;
  };
  std::vector<uint32_t> heads(offs);
  heads.push_back(uint32_t(b.size()));
  std::sort(heads.begin(), heads.end());
  for (uint32_t& o : offs) {
    auto after = std::upper_bound(heads.begin(), heads.end(), o);
    uint32_t next = after == heads.end() ? uint32_t(b.size()) : *after;
    uint32_t c = lines(o);
    for (uint32_t shift = 4; (c == 0 || c == ~0u) && shift <= 32 && o + shift + 8 <= next; shift += 4) {
      uint32_t moved = lines(o + shift);
      if (moved != 0 && moved != ~0u) {
        fprintf(stderr, "PC table: a slot %u bytes after its offset %#x (%u lines)\n", shift, o, moved);
        o += shift;
        break;
      }
    }
  }
  std::vector<uint32_t> ends(offs);
  ends.push_back(uint32_t(b.size()));
  std::sort(ends.begin(), ends.end());
  for (uint32_t o : offs) {
    std::vector<Bytes> msgs;
    uint32_t end = *std::upper_bound(ends.begin(), ends.end(), o == b.size() ? o - 1 : o);
    uint32_t cnt = le(o + 4);
    if (o + 8 > end || cnt > 5000 || o + 8 + size_t(cnt) * 4 > b.size()) {
      slots.push_back(msgs);
      continue;
    }
    for (uint32_t j = 0; j < cnt; j++) {
      uint32_t s = o + le(o + 8 + 4 * j), e = j + 1 < cnt ? o + le(o + 12 + 4 * j) : end;
      if (s > e || e > b.size()) return false;
      Bytes m;
      for (uint32_t k = s; k + 1 < e; k += 2) {
        m.push_back(b[k + 1]);
        m.push_back(b[k]);
      }
      msgs.push_back(m);  // as it is: what follows its end code is never read
    }
    slots.push_back(msgs);
  }
  return true;
}

Bytes trimmed(Bytes m) {
  while (m.size() >= 2 && m[m.size() - 1] == 0 && m[m.size() - 2] == 0) m.resize(m.size() - 2);
  return m;
}

// The player's font (font/common_p.fnt) with the letters of langpack_cyrillic.bin in their cells.
bool cyrillicFont(const Bytes& font, const Bytes& letters, Bytes& out) {
  auto be16 = [](const Bytes& b, size_t o) { return uint32_t(b[o]) << 8 | b[o + 1]; };
  if (letters.size() < 6 || memcmp(letters.data(), "C4CY", 4) != 0 || font.size() < 0x100) return false;
  out = font;
  uint32_t tpl = be32(font.data()), wid = be32(font.data() + 4);
  uint32_t tab = be32(font.data() + tpl + 8), img = be32(font.data() + tpl + tab);
  uint32_t h = be16(font, tpl + img), w = be16(font, tpl + img + 2), fmt = be32(font.data() + tpl + img + 4);
  uint32_t data = tpl + be32(font.data() + tpl + img + 8);
  if (fmt != 8 || w % 32 || h % 32 || data + w * h / 2 > font.size()) return false;
  uint32_t count = be16(letters, 4);
  size_t at = 6;
  for (uint32_t n = 0; n < count; n++, at += 3 + 512) {
    if (at + 515 > letters.size()) return false;
    uint32_t cell = letters[at], left = letters[at + 1], right = letters[at + 2];
    uint32_t cx = cell % (w / 32) * 32, cy = cell / (w / 32) * 32;
    if (cy + 32 > h || wid + 2 * cell + 1 >= font.size()) return false;
    for (uint32_t y = 0; y < 32; y++) {
      for (uint32_t x = 0; x < 32; x++) {
        uint8_t v = letters[at + 3 + (y * 32 + x) / 2];
        uint8_t idx = x % 2 ? v & 15 : v >> 4;
        uint32_t px = cx + x, py = cy + y;
        // C4 tiles of 8x8 pixels, row by row; two pixels a byte, the left one high
        size_t tile = (py / 8) * (w / 8) + px / 8, byte = data + tile * 32 + (py % 8) * 4 + (px % 8) / 2;
        out[byte] = uint8_t(px % 2 ? (out[byte] & 0xF0) | idx : (out[byte] & 0x0F) | idx << 4);
      }
    }
    out[wid + 2 * cell] = uint8_t(left);
    out[wid + 2 * cell + 1] = uint8_t(right);
  }
  return true;
}

const int kCodeArgs[19] = {0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 1, 0, 1, 0, 1, 1};  // mes.cpp CommandArg

// a message (the GameCube's byte order) sets colour c somewhere (code 6, mes.cpp)
bool usesColour(const Bytes& m, uint16_t c) {
  for (size_t i = 0; i + 1 < m.size();) {
    uint16_t w = uint16_t(m[i] << 8 | m[i + 1]);
    if (w < 19) {
      if (w == 6 && i + 3 < m.size() && uint16_t(m[i + 2] << 8 | m[i + 3]) == c) return true;
      if (w == 1) return false;
      i += 2 * size_t(1 + kCodeArgs[w]);
    } else {
      i += 2;
    }
  }
  return false;
}

// (1.2.3) a translation's line (the GameCube's byte order) with its colour 1 made 0: the PC translations switch back
// to the normal colour with 1 (after a name in colour 7), on the GameCube the radio's pale green; `count` the codes
Bytes colourOneNormal(const Bytes& m, int& count) {
  Bytes b = m;
  for (size_t i = 0; i + 1 < b.size();) {
    uint16_t w = uint16_t(b[i] << 8 | b[i + 1]);
    if (w < 19) {
      if (w == 6 && i + 3 < b.size() && b[i + 2] == 0 && b[i + 3] == 1) {
        b[i + 3] = 0;
        count++;
      }
      if (w == 1) break;
      i += 2 * size_t(1 + kCodeArgs[w]);
    } else {
      i += 2;
    }
  }
  return b;
}

int buildPc(const std::string& name, const std::string& out, const std::vector<std::string>& euPaths,
            const std::string& pcRoot, const std::string& letters, const std::string& tempDir) {
  namespace fs = std::filesystem;
  const int kSlot = 2, kEnglish = 1;  // French (the Russian's), English
  std::string why;
  std::vector<std::unique_ptr<Disc>> eu;
  for (const auto& p : euPaths) {
    auto d = std::make_unique<Disc>();
    if (!d->open(p, tempDir, why)) {
      fprintf(stderr, "%s\n", why.c_str());
      return 1;
    }
    if (d->id() != "G4BP08") {
      fprintf(stderr, "the European discs (G4BP08) are needed; %s is given\n", d->id().c_str());
      return 1;
    }
    eu.push_back(std::move(d));
  }
  // the PC tables by the GameCube file and place they belong to
  std::map<std::pair<std::string, std::string>, std::vector<std::vector<Bytes>>> pc;
  int unreadable = 0;
  for (const auto& e : fs::recursive_directory_iterator(pcRoot)) {
    if (!e.is_regular_file()) continue;
    std::string rel = e.path().lexically_relative(pcRoot).generic_string(), file = e.path().filename().string();
    std::string low = lower(rel), lf = lower(file);
    if (lf.size() < 4 || lf.compare(lf.size() - 4, 4, ".mdt") != 0) continue;
    std::vector<std::string> p;
    for (size_t at = 0; at <= rel.size();) {
      size_t s = rel.find('/', at);
      p.push_back(rel.substr(at, s == std::string::npos ? std::string::npos : s - at));
      at = s == std::string::npos ? rel.size() + 1 : s + 1;
    }
    std::string target, where;
    auto partOf = [&file]() {
      size_t u = file.find_last_of('_'), dot = file.find_last_of('.');
      return u == std::string::npos || dot < u ? -1 : atoi(file.substr(u + 1, dot - u - 1).c_str());
    };
    if (p.size() >= 6 && lower(p[0]) == "patch" && (lower(p[2]).compare(0, 2, "st") == 0 || lower(p[2]) == "etc")) {
      std::string arc = p[3].substr(0, p[3].rfind('.')) + ".das";
      target = (lower(p[2]) == "etc" ? std::string("etc") : p[2]) + "/" + arc;
      where = "d0p" + std::to_string(partOf());
    } else if (p.size() >= 6 && lower(p[0]) == "patch" && lower(p[2]) == "ss" && lower(p[3]) == "fra") {
      target = "ss/Fra/" + p[4];
      where = "p" + std::to_string(partOf());
    } else if (low.find("bin32/re4_tweaks/sideload/event/") != std::string::npos) {
      target = "Evd/" + file.substr(0, file.find('.')) + ".evd";
      where = "evd";
    } else if (low.find("bin32/re4_tweaks/sideload/op/") != std::string::npos) {
      std::string base = file.substr(0, file.find('.'));
      target = "op/" + base.substr(0, base.find('_')) + ".das";
      where = "d0p" + std::to_string(partOf());
    } else {
      continue;
    }
    Bytes b;
    FILE* f = fopen(e.path().string().c_str(), "rb");
    if (!f) continue;
    uint8_t buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;) b.insert(b.end(), buf, buf + n);
    fclose(f);
    std::vector<std::vector<Bytes>> slots;
    if (!pcTable(b, slots) || slots.empty()) {
      unreadable++;
      continue;
    }
    pc[{lower(target), where}] = std::move(slots);
  }
  Bytes glyphs;
  {
    FILE* f = fopen(letters.c_str(), "rb");
    if (!f) {
      fprintf(stderr, "cannot read %s\n", letters.c_str());
      return 1;
    }
    uint8_t buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;) glyphs.insert(glyphs.end(), buf, buf + n);
    fclose(f);
  }
  std::map<std::string, std::map<int, Bytes>> entries;
  int tables = 0, lines = 0, english = 0, menus = 0, skipped = 0, colourOne = 0;
  for (auto& d : eu) {
    int n = d->number();
    for (const std::string& rel : d->list()) {
      std::string low = lower(rel);
      // (1.2.3) the typewriter's save and load screen (ss/Cmn/save_f.dat: the French slot's word pictures): the English
      // one, as the menus (until 1.2.2 "Chapitre / Sauv. / Temps / Tour")
      if (low == "ss/cmn/save_f.dat") {
        std::string eng = rel.substr(0, rel.size() - 5) + "e.dat";
        if (d->has(eng)) entries["base/" + rel][n] = Bytes(eng.begin(), eng.end());
        continue;
      }
      bool menu = low.compare(0, 7, "ss/fra/") == 0;
      bool text = (low.compare(0, 2, "st") == 0 && low.find(".das") != std::string::npos) ||
                  low.compare(0, 4, "evd/") == 0 ||
                  (low.compare(0, 4, "etc/") == 0 && low.find(".das") != std::string::npos) ||
                  (low.compare(0, 3, "op/") == 0 && low.find(".das") != std::string::npos);
      if (low == "font/common_p.fnt") {
        Bytes f, made;
        if (!d->read(rel, f) || !cyrillicFont(f, glyphs, made)) {
          fprintf(stderr, "the font cannot take the letters\n");
          return 1;
        }
        entries["patch/" + rel + "@file"][n] = re4lang::MakePatch(f, made);
        continue;
      }
      if (!menu && !text) continue;
      // menus: the English one of the same name is the base (its pictures); its tables get the Russian lines
      std::string source = rel;
      if (menu) {
        std::string eng = "ss/Eng/" + rel.substr(7);
        if (!d->has(eng)) continue;
        entries["base/" + rel][n] = Bytes(eng.begin(), eng.end());
        menus++;
        source = eng;
      }
      Bytes file;
      if (!d->read(source, file)) continue;
      std::map<std::string, std::vector<re4lang::SlotTable>> gc;
      if (!re4lang::MessageTables(source, file, gc)) continue;
      for (auto& t : gc) {
        auto it = pc.find({lower(rel), t.first});
        bool six = t.second.size() == 6;
        std::vector<Bytes> made;
        std::vector<bool> theirs;  // the line is the translation's
        const std::vector<Bytes>& own = six ? t.second[kSlot].msgs : t.second[0].msgs;
        const std::vector<Bytes>* en = six ? &t.second[kEnglish].msgs : nullptr;
        if (it != pc.end()) {
          const auto& slots = it->second;
          const std::vector<Bytes>& ru = slots.size() > 2 ? slots[2] : slots[0];
          const std::vector<Bytes>* pcEn = slots.size() > 2 ? &slots[1] : nullptr;
          if (ru.size() == own.size()) {
            made = ru;
            theirs.assign(made.size(), true);
          } else if (ru.size() > own.size() && (!six || !pcEn)) {
            made.assign(ru.begin(), ru.begin() + long(own.size()));  // the PC version's extra lines come last
            theirs.assign(made.size(), true);
          } else if (six && pcEn && pcEn->size() == ru.size() && en->size() == own.size()) {
            std::vector<Bytes> a, b;
            for (const auto& m : *pcEn) a.push_back(trimmed(m));
            for (const auto& m : *en) b.push_back(trimmed(m));
            std::vector<int> at = align(a, b);  // for each European line the PC line it equals
            made = *en;
            theirs.assign(made.size(), false);
            for (size_t k = 0; k < made.size(); k++) {
              if (at[k] >= 0) made[k] = ru[size_t(at[k])], theirs[k] = true;
              else english++;
            }
          } else {
            skipped++;
          }
          if (!made.empty()) lines += int(made.size());
        } else if (six && en->size() == own.size() && *en != own) {
          made = *en;  // no Russian table: the English lines, not French (its accented letters became Cyrillic)
          english += int(made.size());
        }
        if (made.empty()) continue;
        for (size_t k = 0; k < made.size(); k++) {  // a line without bytes: the English one (or the table's own)
          if (made[k].empty()) made[k] = en && k < en->size() && !(*en)[k].empty() ? (*en)[k] : own[k];
          // (1.2.3) the translation's colour 1 the normal colour where the European line sets no colour 1 (the radio's)
          else if (k < theirs.size() && theirs[k] && !(k < own.size() && usesColour(own[k], 1)) &&
                   !(en && k < en->size() && usesColour((*en)[k], 1)))
            made[k] = colourOneNormal(made[k], colourOne);
        }
        re4lang::SlotTable slot = six ? t.second[kSlot] : t.second[0];
        slot.msgs = made;
        entries["text/" + rel + "@" + t.first][n] = re4lang::SlotBlock(slot);
        tables++;
      }
    }
  }
  FILE* zf = fopen(out.c_str(), "wb");
  if (!zf) {
    fprintf(stderr, "cannot write %s\n", out.c_str());
    return 1;
  }
  ZipWriter z(zf);
  std::string props = "# CubeEvil4 language pack, language parts only (port/docs/sprachpakete.md)\nformat=delta 1\n";
  props += "name=" + name + "\nlanguage=4\nbase=G4BP08\n";  // the French slot (game language 4)
  bool ok = z.add("pack.properties", Bytes(props.begin(), props.end()));
  for (const auto& en : entries) {
    size_t slash = en.first.find('/');
    std::string kind = en.first.substr(0, slash), rest = en.first.substr(slash + 1);
    const auto& discs = en.second;
    bool both = discs.size() == 2 && discs.begin()->second == discs.rbegin()->second;
    for (const auto& dd : discs) {
      ok = ok && z.add(kind + "/" + std::to_string(both ? 0 : dd.first) + "/" + rest, dd.second);
      if (both) break;
    }
  }
  ok = ok && z.finish();
  fclose(zf);
  if (!ok) {
    fprintf(stderr, "writing %s failed\n", out.c_str());
    return 1;
  }
  printf("%s: %.1f MB; %d tables (%d lines, %d English), %d menu files on English pictures, %d tables not taken, %d PC "
         "tables unreadable, %d colour-1 codes made the normal colour\n",
         out.c_str(), z.size() / 1048576.0, tables, lines, english, menus, skipped, unreadable, colourOne);
  return 0;
}

// ---- build-pc --arabic: the Arabic translation of the PC version (UHD and its HD Project) for the French slot --------
// The project owner's wish of 29.11.2026 ("Ja soll gebaut werden"). The translation comes as the PC version's own files
// (BIO4/..., most of them ".lfs": langpack_lfs.cpp), whole room archives, cutscenes and menus, and as re4_tweaks'
// sideloaded tables (Bin32/re4_tweaks/sideload/event/<room>/<scene>/etc/*.mdt, which the PC reads in place of a
// cutscene's own, and op/unpacked/opNN_PP.MDT); given as a folder or as the ZIP the mod keeps them in
// (MainData.kdata). Its tables hold its own font's cells in the order they are seen (left to right). The pack stores
// every line in reading order for the core's right-to-left pen (patch 0267, runtime/text_rtl.cpp): the line reversed
// (colours stay with their letters; a line with choices keeps their order, each choice reversed by itself, its cursor
// first), every word joined anew from its letters for the cells of langpack_arabic.bin (0xC0..0x13F). A line the
// translation left in French (the same as the European disc's French line, or with the letter e in more than 6 % of
// its glyphs) becomes the English one.
namespace arabic {

// the translation's font cells: the letters they show (U+0621..U+064A; a lam-alef as two letters), read from its font
// picture (HD Project 1.1: 4096x1536, 128-pixel cells; the Ultimate HD mod: 2048x768, the same layout), each checked
// by its dots and by reading decoded lines (29.11.2026)
const struct {
  uint16_t cell, a, b;
} kCells[] = {
#include "langpack_arabic_cells.inc"
};

// the translation's other cells that become ours: its full stop, comma, question mark, quotes
const struct {
  uint16_t cell, ours;
} kMarks[] = {{0x45, 0x15}, {0xA3, 0x1D}, {0xAD, 0x1D}, {0xA8, 0x22}, {0xA9, 0x21}};
const uint16_t kComma = 0x060C, kQuestion = 0x061F;  // its Latin "," and "?" and its own comma (0xA5) in Arabic lines

const int kFirst = 0xC0;  // langpack_arabic.bin: U+FE80..U+FEFC from cell 0xC0, then U+060C U+061B U+061F
int cellOf(uint16_t form) {
  if (form >= 0xFE80 && form <= 0xFEFC) return kFirst + (form - 0xFE80);
  if (form == 0x060C) return kFirst + 125;
  if (form == 0x061B) return kFirst + 126;
  if (form == 0x061F) return kFirst + 127;
  return -1;
}

// the letters U+0621..U+064A with their presentation forms (from U+FE80: isolated, final, initial, medial)
struct Forms {
  uint16_t first = 0;
  int count = 0;
};
Forms formsOf(uint16_t c) {
  static const int counts[] = {1, 2, 2, 2, 2, 4, 2, 4, 2, 4, 4, 4, 4, 4, 2, 2, 2, 2, 4, 4, 4, 4, 4, 4, 4, 4,  // 0621..063A
                               4, 4, 4, 4, 4, 4, 4, 2, 2, 4};                                                 // 0641..064A
  uint16_t pf = 0xFE80;
  for (int i = 0; i < 36; i++) {
    uint16_t letter = uint16_t(i < 26 ? 0x0621 + i : 0x0641 + (i - 26));
    if (letter == c) return Forms{pf, counts[i]};
    pf = uint16_t(pf + counts[i]);
  }
  return Forms();
}
bool letter(uint16_t c) { return formsOf(c).count > 0; }
bool dual(uint16_t c) { return formsOf(c).count == 4; }
bool joinsBefore(uint16_t c) { return letter(c) && c != 0x0621; }

// one item of a line in reading order: a letter (Unicode), a mark to draw (our cell) or a control code
struct Item {
  int kind = 0;  // 0 letter, 1 cell, 2 code
  uint16_t value = 0;
  std::vector<uint16_t> words;  // a code with its arguments
};

// the letters in their joined forms -> our cells (reading order: the one before is to the right)
std::vector<uint16_t> shaped(const std::vector<Item>& items) {
  std::vector<uint16_t> out;
  auto letterAt = [&items](size_t i) -> uint16_t { return i < items.size() && items[i].kind == 0 ? items[i].value : 0; };
  for (size_t i = 0; i < items.size(); i++) {
    const Item& it = items[i];
    if (it.kind == 2) {
      out.insert(out.end(), it.words.begin(), it.words.end());
      continue;
    }
    if (it.kind == 1) {
      out.push_back(uint16_t(it.value + 0x80));
      continue;
    }
    uint16_t c = it.value, before = i > 0 ? letterAt(i - 1) : 0;
    bool joinPrev = before && dual(before) && joinsBefore(c);
    int cell = -1;
    if (!letter(c)) {
      cell = cellOf(c);
    } else if (c == 0x0644 && i + 1 < items.size() && letterAt(i + 1) &&
               (letterAt(i + 1) == 0x0622 || letterAt(i + 1) == 0x0623 || letterAt(i + 1) == 0x0625 ||
                letterAt(i + 1) == 0x0627)) {
      uint16_t alef = letterAt(i + 1);
      uint16_t lig = alef == 0x0622 ? 0xFEF5 : alef == 0x0623 ? 0xFEF7 : alef == 0x0625 ? 0xFEF9 : 0xFEFB;
      cell = cellOf(uint16_t(lig + (joinPrev ? 1 : 0)));
      i++;
    } else {
      uint16_t next = letterAt(i + 1);
      bool joinNext = dual(c) && next && joinsBefore(next);
      Forms f = formsOf(c);
      int k = joinPrev && joinNext ? 3 : joinPrev ? 1 : joinNext ? 2 : 0;
      if (k >= f.count) k = k == 3 ? 1 : 0;
      cell = cellOf(uint16_t(f.first + k));
    }
    if (cell >= 0) out.push_back(uint16_t(cell + 0x80));
  }
  return out;
}

const int kArgs[19] = {0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 1, 0, 1, 0, 1, 1};  // mes.cpp CommandArg
bool lineEnd(uint16_t c) { return c == 0 || c == 1 || c == 3 || c == 4 || c == 8 || c == 9 || c == 0xE || c == 0xF; }

struct Token {
  bool code = false;
  uint16_t value = 0;            // the code, or the translation's cell
  std::vector<uint16_t> words;   // a code with its arguments
  int colour = -1;               // the colour its letters have (-1: the message's own)
};

struct Stats {
  int letters = 0, marks = 0, unknown = 0, leftToRight = 0;  // leftToRight: lines without an Arabic letter
  int colourOne = 0;  // the translation's colour 1 made the normal colour (Converter::message keepOne)
  std::map<uint16_t, int> unknownCells;
};

class Converter {
 public:
  std::map<uint16_t, uint16_t> icons;  // the translation's other cells -> the GameCube's (from the English lines)
  Stats stats;

  // one of the translation's messages (the GameCube's byte order) in reading order for our cells. keepOne: the
  // GameCube's own message uses colour 1 (the radio's pale green); else the translation's colour 1 is its "back to
  // the normal colour" (after a name in colour 7): 0 here (1.2.3: the opening movie's lines turned pale green after
  // the first name)
  Bytes message(const Bytes& m, bool keepOne = true) {
    std::vector<Token> toks;
    for (size_t i = 0; i + 1 < m.size();) {
      Token t;
      uint16_t c = uint16_t(m[i] << 8 | m[i + 1]);
      if (c < 19) {
        t.code = true;
        t.value = c;
        for (int k = 0; k <= kArgs[c] && i + 1 < m.size(); k++, i += 2) t.words.push_back(uint16_t(m[i] << 8 | m[i + 1]));
        if (c == 6 && !keepOne && t.words.size() > 1 && t.words[1] == 1) {
          t.words[1] = 0;
          stats.colourOne++;
        }
      } else if (c >= 0xFF00) {  // not a glyph (0xFFFF): as it is
        t.code = true;
        t.value = 0xFFFF;
        t.words = {c};
        i += 2;
      } else {
        t.value = uint16_t(c - 0x80);
        i += 2;
      }
      toks.push_back(t);
      if (t.code && t.value == 1) break;
    }
    std::vector<uint16_t> out;
    std::vector<Token> line;
    int colour = -1;
    for (const Token& t : toks) {
      if (t.code && lineEnd(t.value)) {
        flush(line, colour, out);
        out.insert(out.end(), t.words.begin(), t.words.end());
      } else {
        line.push_back(t);
      }
    }
    flush(line, colour, out);
    Bytes b;
    for (uint16_t w : out) {
      b.push_back(uint8_t(w >> 8));
      b.push_back(uint8_t(w));
    }
    return b;
  }

 private:
  // the translation's cell -> letters (reading order) or one of our cells
  void items(uint16_t cell, std::vector<Item>& out) {
    for (const auto& c : kCells) {
      if (c.cell == cell) {
        Item a;
        a.value = c.a;
        out.push_back(a);
        if (c.b) {
          Item b;
          b.value = c.b;
          out.push_back(b);
        }
        stats.letters++;
        return;
      }
    }
    Item it;
    it.kind = 1;
    stats.marks++;
    if (cell == 0x14 || cell == 0xA5) {
      it.kind = 0, it.value = kComma;
    } else if (cell == 0x1B) {
      it.kind = 0, it.value = kQuestion;
    } else if (cell < 0x23) {
      it.value = cell;  // space, digits, signs: the same cells as the GameCube's
    } else {
      bool found = false;
      for (const auto& k : kMarks) {
        if (k.cell == cell) it.value = k.ours, found = true;
      }
      auto ic = icons.find(cell);
      if (!found && ic != icons.end()) it.value = ic->second, found = true;
      if (!found) {
        stats.unknown++;
        stats.unknownCells[cell]++;
        return;  // a picture the GameCube's font does not have: left out
      }
    }
    out.push_back(it);
  }

  // a run of tokens (letters and codes inside a line) in reading order; colours stay with their letters
  void reversed(const std::vector<Token>& run, int& colour, std::vector<Item>& out) {
    std::vector<Token> marked;
    int c = colour;
    for (const Token& t : run) {
      if (t.code && t.value == 6) {
        c = t.words.size() > 1 ? t.words[1] : 0;
        continue;
      }
      Token m = t;
      m.colour = c;
      marked.push_back(m);
    }
    int now = colour, end = c;
    for (size_t k = marked.size(); k-- > 0;) {
      const Token& t = marked[k];
      if (t.colour != now) {
        Item col;
        col.kind = 2;
        col.words = {6, uint16_t(t.colour < 0 ? 0 : t.colour)};
        out.push_back(col);
        now = t.colour;
      }
      if (t.code) {
        Item code;
        code.kind = 2;
        code.words = t.words;
        out.push_back(code);
      } else {
        std::vector<Item> its;
        items(t.value, its);
        out.insert(out.end(), its.begin(), its.end());
      }
    }
    if (now != end) {
      Item col;
      col.kind = 2;
      col.words = {6, uint16_t(end < 0 ? 0 : end)};
      out.push_back(col);
    }
    colour = end;
  }

  void flush(std::vector<Token>& line, int& colour, std::vector<uint16_t>& out) {
    if (line.empty()) return;
    int colourBefore = colour;
    std::vector<Item> items;
    bool choices = false;
    for (const Token& t : line) choices = choices || (t.code && t.value == 7);
    if (!choices) {
      reversed(line, colour, items);
    } else {
      // each choice by itself, in the game's order (its cursor first, at the right of its words)
      std::vector<Token> run;
      for (const Token& t : line) {
        if (t.code && t.value == 7) {
          reversed(run, colour, items);
          run.clear();
          Item c;
          c.kind = 2;
          c.words = t.words;
          items.push_back(c);
        } else {
          run.push_back(t);
        }
      }
      reversed(run, colour, items);
    }
    std::vector<uint16_t> s = shaped(items);
    // a line without one of our Arabic cells is drawn left to right by the core (runtime/text_rtl.cpp decides per
    // line): it keeps the translation's own order, else its digits and Latin letters come out mirrored (the opening
    // movie's "1998..." showed as "...8991"). Only a line of glyphs (and colours): a code may insert a name or a
    // number (an item's Arabic name), which the core measures with the line
    bool rtl = false;
    for (uint16_t w : s) rtl = rtl || (w >= 0x80 + kFirst && w < 0x80 + kFirst + 0x80);
    for (const Token& t : line) rtl = rtl || (t.code && t.value != 6);
    if (!rtl) {
      colour = colourBefore;
      std::vector<Item> plain;
      for (const Token& t : line) {
        if (t.code) {
          Item code;
          code.kind = 2;
          code.words = t.words;
          plain.push_back(code);
          if (t.value == 6) colour = t.words.size() > 1 ? t.words[1] : 0;
        } else {
          this->items(t.value, plain);
        }
      }
      s = shaped(plain);
      stats.leftToRight++;
    }
    out.insert(out.end(), s.begin(), s.end());
    line.clear();
  }
};

// the share of the letter e (cell 0x45) among a message's glyphs: French left untranslated
bool frenchLeft(const Bytes& m) {
  int glyphs = 0, e = 0;
  for (size_t i = 0; i + 1 < m.size();) {
    uint16_t c = uint16_t(m[i] << 8 | m[i + 1]);
    if (c < 19) {
      i += 2 + 2 * size_t(kArgs[c]);
      continue;
    }
    if (c != 0x80) glyphs++;
    if (c == 0xC5) e++;
    i += 2;
  }
  return glyphs >= 6 && e * 100 > glyphs * 6;
}

}  // namespace arabic

// The player's font (font/common_p.fnt) with the rows of langpack_arabic.bin added below its cells: the sheet as tall
// as the highest cell needs, the width table after it (the game reserves the font's memory at the size of
// common_j.fnt, which holds such a sheet).
bool arabicFont(const Bytes& font, const Bytes& letters, Bytes& out) {
  auto be16 = [](const Bytes& b, size_t o) { return uint32_t(b[o]) << 8 | b[o + 1]; };
  if (letters.size() < 6 || memcmp(letters.data(), "C4AR", 4) != 0 || font.size() < 0x100) return false;
  uint32_t tpl = be32(font.data()), wid = be32(font.data() + 4);
  uint32_t tab = be32(font.data() + tpl + 8), img = be32(font.data() + tpl + tab);
  uint32_t h = be16(font, tpl + img), w = be16(font, tpl + img + 2), fmt = be32(font.data() + tpl + img + 4);
  uint32_t data = tpl + be32(font.data() + tpl + img + 8);
  if (fmt != 8 || w % 32 || h % 32 || data + w * h / 2 != wid || wid + 2 * (w / 32) * (h / 32) > font.size()) return false;
  uint32_t count = be16(letters, 4), top = 0;
  for (uint32_t n = 0, at = 6; n < count; n++, at += 4 + 512) {
    if (at + 516 > letters.size()) return false;
    top = std::max(top, be16(letters, at) + 1);
  }
  uint32_t cols = w / 32, rows = std::max(h / 32, (top + cols - 1) / cols), nh = rows * 32;
  // the image with its new rows (C4 tiles of 8x8 pixels, row by row: new rows go at the end), then the widths
  out.assign(font.begin(), font.begin() + data + w * h / 2);
  out.resize(data + w * nh / 2, 0);
  Bytes widths(font.begin() + wid, font.begin() + wid + 2 * cols * (h / 32));
  widths.resize(2 * cols * rows, 0);
  for (uint32_t n = 0, at = 6; n < count; n++, at += 4 + 512) {
    uint32_t cell = be16(letters, at), left = letters[at + 2], right = letters[at + 3];
    uint32_t cx = cell % cols * 32, cy = cell / cols * 32;
    for (uint32_t y = 0; y < 32; y++) {
      for (uint32_t x = 0; x < 32; x++) {
        uint8_t v = letters[at + 4 + (y * 32 + x) / 2];
        uint8_t idx = x % 2 ? v & 15 : v >> 4;
        uint32_t px = cx + x, py = cy + y;
        size_t t = (py / 8) * (w / 8) + px / 8, byte = data + t * 32 + (py % 8) * 4 + (px % 8) / 2;
        out[byte] = uint8_t(px % 2 ? (out[byte] & 0xF0) | idx : (out[byte] & 0x0F) | idx << 4);
      }
    }
    widths[2 * cell] = uint8_t(left);
    widths[2 * cell + 1] = uint8_t(right);
  }
  uint32_t newWid = uint32_t(out.size());
  out.insert(out.end(), widths.begin(), widths.end());
  while (out.size() % 32) out.push_back(0);
  out[4] = uint8_t(newWid >> 24), out[5] = uint8_t(newWid >> 16), out[6] = uint8_t(newWid >> 8), out[7] = uint8_t(newWid);
  out[tpl + img] = uint8_t(nh >> 8), out[tpl + img + 1] = uint8_t(nh);
  return true;
}

// The PC translation's files: a folder, or a ZIP of them (the mod's MainData.kdata is one)
class PcSource {
 public:
  ~PcSource() {
    if (zip_) fclose(zip_);
  }
  bool open(const std::string& path, std::string& why) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path p = fs::u8path(path);
    if (fs::is_directory(p, ec)) {
      root_ = path;
      for (const auto& e : fs::recursive_directory_iterator(p, ec)) {
        if (e.is_regular_file()) names_.push_back(e.path().lexically_relative(p).generic_u8string());
      }
      return true;
    }
#ifdef _WIN32
    zip_ = _wfopen(p.wstring().c_str(), L"rb");
#else
    zip_ = fopen(path.c_str(), "rb");
#endif
    if (!zip_) return why = "cannot read " + path, false;
    fseeko(zip_, 0, SEEK_END);
    zipSize_ = uint64_t(ftello(zip_));
    if (!re4lang::ZipList(reader(), zipSize_, entries_, why)) return why = path + ": " + why, false;
    for (size_t i = 0; i < entries_.size(); i++) {
      if (!entries_[i].name.empty() && entries_[i].name.back() != '/') {
        names_.push_back(entries_[i].name);
        index_[entries_[i].name] = i;
      }
    }
    return true;
  }
  const std::vector<std::string>& names() const { return names_; }
  bool read(const std::string& name, Bytes& out, std::string& why) {
    if (!zip_) {
      out.clear();
      FILE* f = fopen((std::filesystem::u8path(root_) / std::filesystem::u8path(name)).string().c_str(), "rb");
      if (!f) return why = "cannot read " + name, false;
      uint8_t buf[65536];
      for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;) out.insert(out.end(), buf, buf + n);
      fclose(f);
      return true;
    }
    auto it = index_.find(name);
    return it != index_.end() && re4lang::ZipExtract(reader(), entries_[it->second], out, why);
  }

 private:
  re4lang::ZipRead reader() {
    return [this](uint64_t at, void* buf, size_t n) {
      return fseeko(zip_, (long long) at, SEEK_SET) == 0 && fread(buf, 1, n, zip_) == n;
    };
  }
  std::string root_;
  FILE* zip_ = nullptr;
  uint64_t zipSize_ = 0;
  std::vector<re4lang::ZipEntry> entries_;
  std::map<std::string, size_t> index_;
  std::vector<std::string> names_;
};

uint32_t le32At(const Bytes& b, size_t o) {
  return o + 4 <= b.size() ? uint32_t(b[o]) | uint32_t(b[o + 1]) << 8 | uint32_t(b[o + 2]) << 16 | uint32_t(b[o + 3]) << 24
                           : 0xFFFFFFFFu;
}

// The message tables of one of the PC's files by place, as the GameCube's names them: "d<b>p<p>" in an archive
// (.udas/.das: records at 0x20, the parts of each block), "p<p>" in a menu file (.dat), "evd" in a cutscene
void pcPlaces(const Bytes& f, const std::string& kind, std::map<std::string, Bytes>& out) {
  auto parts = [&out](const Bytes& b, size_t base, size_t end, const std::string& prefix) {
    uint32_t n = le32At(b, base);
    if (n == 0 || n > 4096 || base + 0x10 + size_t(n) * 8 > end) return;
    std::vector<size_t> starts{end};
    for (uint32_t i = 0; i < n; i++) {
      uint32_t o = le32At(b, base + 0x10 + i * 4);
      if (o && base + o < end) starts.push_back(base + o);
    }
    std::sort(starts.begin(), starts.end());
    for (uint32_t i = 0; i < n; i++) {
      size_t tag = base + 0x10 + size_t(n) * 4 + i * 4;
      uint32_t o = le32At(b, base + 0x10 + i * 4);
      if (memcmp(&b[tag], "MDT", 3) != 0 || !o || base + o >= end) continue;
      size_t s = base + o, e = *std::upper_bound(starts.begin(), starts.end(), s);
      out[prefix + "p" + std::to_string(i)] = Bytes(b.begin() + long(s), b.begin() + long(e));
    }
  };
  if (kind == "dat") {
    parts(f, 0, f.size(), "");
  } else if (kind == "das") {
    int index = 0;
    for (size_t o = 0x20; o + 0x20 <= 0x400 && o + 0x20 <= f.size(); o += 0x20) {
      uint32_t t = le32At(f, o), size = le32At(f, o + 4), off = le32At(f, o + 12);
      if (t == 0xFFFFFFFFu) break;
      if (t == 0xFFFFFFFEu) continue;
      if (t == 0 && off < f.size() && size <= f.size() - off) parts(f, off, off + size, "d" + std::to_string(index));
      index++;
    }
  } else if (kind == "evd") {
    uint32_t n = le32At(f, 0x48), bins = le32At(f, 0x4C);
    if (n > 4096 || bins > f.size() || size_t(n) * 0x40 > f.size() - bins) return;
    std::vector<size_t> starts{f.size()};
    for (uint32_t i = 0; i < n; i++) starts.push_back(le32At(f, bins + i * 0x40 + 0x30));
    std::sort(starts.begin(), starts.end());
    for (uint32_t i = 0; i < n; i++) {
      size_t e = bins + i * 0x40;
      std::string name((const char*) f.data() + e, strnlen((const char*) f.data() + e, 0x30));
      if (lower(name).find(".mdt") == std::string::npos) continue;
      size_t o = le32At(f, e + 0x30);
      if (o < f.size()) out["evd"] = Bytes(f.begin() + long(o), f.begin() + long(*std::upper_bound(starts.begin(), starts.end(), o)));
      return;
    }
  }
}

int buildArabic(const std::string& name, const std::string& out, const std::vector<std::string>& euPaths,
                const std::string& pcPath, const std::string& letters, const std::string& tempDir) {
  const int kSlot = 2, kEnglish = 1;  // French (the Arabic's), English
  std::string why;
  std::vector<std::unique_ptr<Disc>> eu;
  for (const auto& p : euPaths) {
    auto d = std::make_unique<Disc>();
    if (!d->open(p, tempDir, why)) {
      fprintf(stderr, "%s\n", why.c_str());
      return 1;
    }
    if (d->id() != "G4BP08") {
      fprintf(stderr, "the European discs (G4BP08) are needed; %s is given\n", d->id().c_str());
      return 1;
    }
    eu.push_back(std::move(d));
  }
  PcSource src;
  if (!src.open(pcPath, why)) {
    fprintf(stderr, "%s\n", why.c_str());
    return 1;
  }
  // the PC tables by the GameCube file and place; the sideloaded cutscene tables win over the cutscenes' own
  std::map<std::pair<std::string, std::string>, std::vector<std::vector<Bytes>>> pc;
  std::set<std::pair<std::string, std::string>> sideloaded;
  int files = 0, unreadable = 0;
  for (const std::string& n : src.names()) {
    std::string low = lower(n);
    for (std::string bad : {"\\"}) {
      for (size_t at; (at = low.find(bad)) != std::string::npos;) low.replace(at, 1, "/");
    }
    bool lfs = low.size() > 4 && low.compare(low.size() - 4, 4, ".lfs") == 0;
    std::string plain = lfs ? low.substr(0, low.size() - 4) : low;
    size_t b4 = plain.find("bio4/"), side = plain.find("re4_tweaks/sideload/");
    std::string target, kind, file = plain.substr(plain.find_last_of('/') + 1);
    std::string stem = file.substr(0, file.find('.'));
    bool sl = false;
    std::string where;
    if (side != std::string::npos && plain.find("/event/") != std::string::npos && file.size() > 4 &&
        file.compare(file.size() - 4, 4, ".mdt") == 0) {
      target = "evd/" + stem + ".evd", where = "evd", sl = true;
    } else if (side != std::string::npos && plain.find("/op/") != std::string::npos && file.size() > 4 &&
               file.compare(file.size() - 4, 4, ".mdt") == 0 && stem.find('_') != std::string::npos) {
      target = "op/" + stem.substr(0, stem.find('_')) + ".das";
      where = "d0p" + std::to_string(atoi(stem.substr(stem.find('_') + 1).c_str())), sl = true;
    } else if (b4 != std::string::npos) {
      std::string rel = plain.substr(b4 + 5);
      std::string dir = rel.substr(0, rel.find('/'));
      if (dir.size() == 3 && dir.compare(0, 2, "st") == 0 && file.size() > 5 && file.find(".udas") != std::string::npos) {
        target = dir + "/" + stem + ".das", kind = "das";
      } else if ((dir == "etc" || dir == "op") && file.find(".udas") != std::string::npos) {
        target = dir + "/" + stem + ".das", kind = "das";
      } else if (dir == "evd" && file.size() > 4 && file.compare(file.size() - 4, 4, ".evd") == 0) {
        target = "evd/" + file, kind = "evd";
      } else if (rel.compare(0, 7, "ss/fra/") == 0 && file.size() > 4 && file.compare(file.size() - 4, 4, ".dat") == 0) {
        target = "ss/fra/" + file, kind = "dat";
      }
    }
    if (target.empty()) continue;
    Bytes raw, f;
    if (!src.read(n, raw, why)) {
      fprintf(stderr, "%s: %s\n", n.c_str(), why.c_str());
      unreadable++;
      continue;
    }
    if (lfs) {
      if (!langpack::DecodeLfs(raw, f, why)) {
        fprintf(stderr, "%s: %s\n", n.c_str(), why.c_str());
        unreadable++;
        continue;
      }
    } else {
      f.swap(raw);
    }
    files++;
    std::map<std::string, Bytes> places;
    if (sl) places[where] = f;
    else pcPlaces(f, kind, places);
    for (auto& pl : places) {
      std::pair<std::string, std::string> key{target, pl.first};
      if (!sl && sideloaded.count(key)) continue;
      std::vector<std::vector<Bytes>> slots;
      if (!pcTable(pl.second, slots) || (slots.size() < 3 && !((kind == "dat" || sl) && slots.size() == 1))) {
        if (sl) {
          unreadable++;
          fprintf(stderr, "%s: not a message table of the PC version\n", n.c_str());
        }
        continue;
      }
      pc[key] = std::move(slots);
      if (sl) sideloaded.insert(key);
    }
  }
  Bytes glyphs;
  {
    FILE* f = fopen(letters.c_str(), "rb");
    if (!f) {
      fprintf(stderr, "cannot read %s\n", letters.c_str());
      return 1;
    }
    uint8_t buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;) glyphs.insert(glyphs.end(), buf, buf + n);
    fclose(f);
  }
  // the PC's other cells (buttons, signs) as the GameCube's: the same English lines side by side, cell by cell
  arabic::Converter conv;
  {
    std::map<uint16_t, std::map<uint16_t, int>> seen;
    for (auto& d : eu) {
      for (const std::string& rel : d->list()) {
        std::string low = lower(rel);
        bool text = (low.compare(0, 2, "st") == 0 || low.compare(0, 4, "etc/") == 0 || low.compare(0, 3, "op/") == 0) &&
                    low.find(".das") != std::string::npos;
        if (!text && low.compare(0, 7, "ss/eng/") != 0) continue;
        std::string place = low.compare(0, 7, "ss/eng/") == 0 ? "ss/fra/" + low.substr(7) : low;
        Bytes file;
        std::map<std::string, std::vector<re4lang::SlotTable>> gc;
        if (!d->read(rel, file) || !re4lang::MessageTables(rel, file, gc)) continue;
        for (auto& t : gc) {
          auto it = pc.find({place, t.first});
          if (it == pc.end() || t.second.size() != 6 || it->second.size() < 2) continue;
          const auto& a = it->second[kEnglish];
          const auto& g = t.second[kEnglish].msgs;
          for (size_t k = 0; k < a.size() && k < g.size(); k++) {
            Bytes x = trimmed(a[k]), y = trimmed(g[k]);
            if (x.size() != y.size()) continue;
            for (size_t i = 0; i + 1 < x.size(); i += 2) {
              uint16_t p = uint16_t(x[i] << 8 | x[i + 1]), q = uint16_t(y[i] << 8 | y[i + 1]);
              if (p != q && p >= 0x80 + 0x23 && q >= 0x80) seen[uint16_t(p - 0x80)][uint16_t(q - 0x80)]++;
            }
          }
        }
      }
    }
    for (const auto& s : seen) {
      auto best = std::max_element(s.second.begin(), s.second.end(),
                                   [](const std::pair<const uint16_t, int>& l, const std::pair<const uint16_t, int>& r) {
                                     return l.second < r.second;
                                   });
      if (best->second >= 2) conv.icons[s.first] = best->first;
    }
  }
  std::map<std::string, std::map<int, Bytes>> entries;
  int tables = 0, lines = 0, english = 0, menus = 0, skipped = 0;
  for (auto& d : eu) {
    int n = d->number();
    for (const std::string& rel : d->list()) {
      std::string low = lower(rel);
      bool menu = low.compare(0, 7, "ss/fra/") == 0;
      bool text = (low.compare(0, 2, "st") == 0 && low.find(".das") != std::string::npos) ||
                  low.compare(0, 4, "evd/") == 0 ||
                  (low.compare(0, 4, "etc/") == 0 && low.find(".das") != std::string::npos) ||
                  (low.compare(0, 3, "op/") == 0 && low.find(".das") != std::string::npos);
      if (low == "font/common_p.fnt") {
        Bytes f, made;
        if (!d->read(rel, f) || !arabicFont(f, glyphs, made)) {
          fprintf(stderr, "the font cannot take the letters\n");
          return 1;
        }
        entries["patch/" + rel + "@file"][n] = re4lang::MakePatch(f, made);
        continue;
      }
      // the typewriter's save and load screen (ss/Cmn/save_f.dat: the French slot's word pictures, no text tables;
      // 1.2.2 showed "Chapitre / Sauv. / Temps / Tour"): the English one, as the menus
      if (low == "ss/cmn/save_f.dat") {
        std::string eng = rel.substr(0, rel.size() - 5) + "e.dat";
        if (d->has(eng)) entries["base/" + rel][n] = Bytes(eng.begin(), eng.end());
        continue;
      }
      if (!menu && !text) continue;
      // menus: the English one of the same name is the base (its pictures); its tables get the Arabic lines
      std::string source = rel;
      if (menu) {
        std::string eng = "ss/Eng/" + rel.substr(7);
        if (!d->has(eng)) continue;
        entries["base/" + rel][n] = Bytes(eng.begin(), eng.end());
        menus++;
        source = eng;
      }
      Bytes file, french;
      if (!d->read(source, file)) continue;
      std::map<std::string, std::vector<re4lang::SlotTable>> gc, fr;
      if (!re4lang::MessageTables(source, file, gc)) continue;
      if (menu && d->read(rel, french)) re4lang::MessageTables(rel, french, fr);
      for (auto& t : gc) {
        auto it = pc.find({low, t.first});
        bool six = t.second.size() == 6;
        const std::vector<Bytes>& own = six ? t.second[kSlot].msgs : t.second[0].msgs;
        const std::vector<Bytes>* en = six ? &t.second[kEnglish].msgs : nullptr;
        // the European disc's French lines (a menu's own file; else the same table's French slot)
        const std::vector<Bytes>* frLines = six ? &t.second[kSlot].msgs : nullptr;
        auto frt = fr.find(t.first);
        if (menu && frt != fr.end()) frLines = frt->second.size() == 6 ? &frt->second[kSlot].msgs : &frt->second[0].msgs;
        std::vector<Bytes> made;
        std::vector<bool> theirs;
        if (it != pc.end()) {
          const auto& slots = it->second;
          const std::vector<Bytes>& ar = slots.size() > 2 ? slots[kSlot] : slots[0];  // a menu file: its one language
          const std::vector<Bytes>* pcEn = slots.size() > 2 ? &slots[kEnglish] : nullptr;
          if (ar.size() == own.size()) {
            made = ar;
            theirs.assign(made.size(), true);
          } else if (ar.size() > own.size() && !six) {
            made.assign(ar.begin(), ar.begin() + long(own.size()));
            theirs.assign(made.size(), true);
          } else if (six && pcEn && pcEn->size() == ar.size() && en->size() == own.size()) {
            std::vector<Bytes> a, b;
            for (const auto& m : *pcEn) a.push_back(trimmed(m));
            for (const auto& m : *en) b.push_back(trimmed(m));
            std::vector<int> at = align(a, b);
            made = *en;
            theirs.assign(made.size(), false);
            for (size_t k = 0; k < made.size(); k++) {
              if (at[k] >= 0) made[k] = ar[size_t(at[k])], theirs[k] = true;
            }
          } else {
            skipped++;
            fprintf(stderr, "%s@%s: the PC table has %zu lines, the European one %zu: English\n", rel.c_str(),
                    t.first.c_str(), ar.size(), own.size());
          }
        }
        if (made.empty()) {
          if (six && en->size() == own.size() && *en != own) {
            made = *en;  // no Arabic table: the English lines (not French: its accented letters are other cells now)
            theirs.assign(made.size(), false);
          } else if (six && !own.empty() && en->size() != own.size()) {
            // no Arabic lines and no English ones either (etc/movie.das: the European discs have no English subtitles
            // for the opening movie): empty lines, their control codes only, rather than the disc's French ones
            for (const Bytes& m : own) made.push_back(re4lang::EmptyMessage(m));
            entries["text/" + rel + "@" + t.first][n] = re4lang::SlotBlock([&] {
              re4lang::SlotTable s = t.second[kSlot];
              s.msgs = made;
              return s;
            }());
            fprintf(stderr, "%s@%s: no Arabic and no English lines: empty lines\n", rel.c_str(), t.first.c_str());
            tables++;
            continue;
          } else {
            continue;
          }
        }
        for (size_t k = 0; k < made.size(); k++) {
          bool french = theirs[k] && (arabic::frenchLeft(made[k]) ||
                                      (frLines && k < frLines->size() && trimmed(made[k]) == trimmed((*frLines)[k])));
          if (theirs[k] && !french && !trimmed(made[k]).empty()) {
            // the GameCube's own line (French slot, else English) with colour 1: the radio's colour, kept
            const bool one = usesColour(own[k], 1) || (en && k < en->size() && usesColour((*en)[k], 1));
            made[k] = conv.message(made[k], one);
            lines++;
          } else {
            made[k] = en && k < en->size() && !(*en)[k].empty() ? (*en)[k] : own[k];
            english++;
          }
          if (made[k].empty()) made[k] = en && k < en->size() && !(*en)[k].empty() ? (*en)[k] : own[k];
        }
        re4lang::SlotTable slot = six ? t.second[kSlot] : t.second[0];
        slot.msgs = made;
        entries["text/" + rel + "@" + t.first][n] = re4lang::SlotBlock(slot);
        tables++;
      }
    }
  }
  FILE* zf = fopen(out.c_str(), "wb");
  if (!zf) {
    fprintf(stderr, "cannot write %s\n", out.c_str());
    return 1;
  }
  ZipWriter z(zf);
  std::string props = "# CubeEvil4 language pack, language parts only (port/docs/sprachpakete.md)\nformat=delta 1\n";
  props += "name=" + name + "\nlanguage=4\nbase=G4BP08\ndirection=rtl\n";  // the French slot, right to left
  bool ok = z.add("pack.properties", Bytes(props.begin(), props.end()));
  for (const auto& en : entries) {
    size_t slash = en.first.find('/');
    std::string kind = en.first.substr(0, slash), rest = en.first.substr(slash + 1);
    const auto& discs = en.second;
    bool both = discs.size() == 2 && discs.begin()->second == discs.rbegin()->second;
    for (const auto& dd : discs) {
      ok = ok && z.add(kind + "/" + std::to_string(both ? 0 : dd.first) + "/" + rest, dd.second);
      if (both) break;
    }
  }
  ok = ok && z.finish();
  fclose(zf);
  if (!ok) {
    fprintf(stderr, "writing %s failed\n", out.c_str());
    return 1;
  }
  std::string unknown;
  for (const auto& u : conv.stats.unknownCells) {
    char b[24];
    snprintf(b, sizeof(b), " %x:%d", u.first, u.second);
    unknown += b;
  }
  printf("%s: %.1f MB; %d PC files, %d tables (%d Arabic lines, %d English), %d menu files on English pictures, %d "
         "tables not taken, %d PC files unreadable, %d button cells from the English lines, %d lines without an Arabic "
         "letter kept left to right, %d colour-1 codes made the normal colour; pictures left out:%s\n",
         out.c_str(), z.size() / 1048576.0, files, tables, lines, english, menus, skipped, unreadable,
         int(conv.icons.size()), conv.stats.leftToRight, conv.stats.colourOne, unknown.empty() ? " none" : unknown.c_str());
  return 0;
}

}  // namespace langbuild

// langpack_tool build-pc [--arabic] --name NAME --out PACK.zip --eu DISC1 [DISC2] --pc SOURCE [--letters FILE]
int BuildPc(int argc, char** argv) {
  std::string name, out, pcRoot, letters, temp = langbuild::tempFolder();
  std::vector<std::string> eu;
  bool euList = false, arabic = false;
  for (int i = 0; i < argc; i++) {
    std::string a = argv[i];
    bool more = i + 1 < argc;
    if (a == "--name" && more) name = argv[++i], euList = false;
    else if (a == "--out" && more) out = argv[++i], euList = false;
    else if (a == "--arabic") arabic = true, euList = false;
    else if (a == "--pc" && more) pcRoot = argv[++i], euList = false;
    else if (a == "--letters" && more) letters = argv[++i], euList = false;
    else if (a == "--temp" && more) temp = argv[++i], euList = false;
    else if (a == "--eu") euList = true;
    else if (euList && a.compare(0, 2, "--") != 0) eu.push_back(a);
    else {
      fprintf(stderr, "unknown argument %s\n", a.c_str());
      return 2;
    }
  }
  if (name.empty() || out.empty() || pcRoot.empty() || eu.empty()) {
    fprintf(stderr,
            "usage: langpack_tool build-pc [--arabic] --name NAME --out PACK.zip --eu DISC1 [DISC2] --pc SOURCE\n"
            "                              [--letters FILE]\n"
            "  SOURCE: the PC translation (Russian: the folder resident-evil-4-hd-ru with PATCH/BIO4/...,\n"
            "          ADD/Bin32/re4_tweaks/sideload/...; Arabic, --arabic: the HD Project mod's MainData.kdata or a\n"
            "          folder with its BIO4/ and Bin32/)\n"
            "  FILE: the letters for the font (default: langpack_cyrillic.bin, with --arabic langpack_arabic.bin, next\n"
            "        to this program, else tools/)\n");
    return 2;
  }
  if (arabic) {
    return langbuild::buildArabic(name, out, eu, pcRoot,
                                  letters.empty() ? langbuild::lettersFile("langpack_arabic.bin") : letters, temp);
  }
  return langbuild::buildPc(name, out, eu, pcRoot, letters.empty() ? langbuild::lettersFile() : letters, temp);
}

// langpack_tool build-patch --name NAME --out PACK.zip --eu-root FOLDER --pack FULLPACK (tools/langpack_tool.cpp)
int BuildPatch(int argc, char** argv) {
  std::string name, out, euRoot, pack, temp = langbuild::tempFolder();
  std::vector<std::string> eu;
  bool euList = false;
  for (int i = 0; i < argc; i++) {
    std::string a = argv[i];
    bool more = i + 1 < argc;
    if (a == "--name" && more) name = argv[++i], euList = false;
    else if (a == "--out" && more) out = argv[++i], euList = false;
    else if (a == "--eu-root" && more) euRoot = argv[++i], euList = false;
    else if (a == "--pack" && more) pack = argv[++i], euList = false;
    else if (a == "--temp" && more) temp = argv[++i], euList = false;
    else if (a == "--eu") euList = true;
    else if (euList && a.compare(0, 2, "--") != 0) eu.push_back(a);
    else {
      fprintf(stderr, "unknown argument %s\n", a.c_str());
      return 2;
    }
  }
  if (name.empty() || out.empty() || (euRoot.empty() && eu.empty()) || pack.empty()) {
    fprintf(stderr,
            "usage: langpack_tool build-patch --name NAME --out PACK.zip (--eu DISC1 DISC2 | --eu-root FOLDER)\n"
            "                                 --pack FULLPACK [--temp DIR]\n"
            "  DISC: ISO/GCM/RVZ of the European discs (extracted into DIR for a while, about 3 GB)\n"
            "  FOLDER: the European discs already extracted (disc0/disc1 or disc1/disc2, each with sys/ and files/)\n"
            "  FULLPACK: a pack of whole replacement files (folder or ZIP), as the app imports it\n");
    return 2;
  }
  std::string extracted;
  if (euRoot.empty()) {
    extracted = temp + "/langpack-eu-" + std::to_string(getpid());
    for (const auto& path : eu) {
      langbuild::Disc d;
      std::string why;
      fprintf(stderr, "extracting %s ...\n", path.c_str());
      if (!d.open(path, temp, why) || !d.extractTo(extracted + "/disc" + std::to_string(d.number() - 1), why)) {
        fprintf(stderr, "%s\n", why.c_str());
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::u8path(extracted), ec);
        return 1;
      }
    }
    euRoot = extracted;
  }
  int rc = langbuild::buildPatch(name, out, euRoot, pack, temp);
  if (!extracted.empty()) {
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::u8path(extracted), ec);
  }
  return rc;
}

// langpack_tool build-delta ... (tools/langpack_tool.cpp)
int BuildDelta(int argc, char** argv) {
  langbuild::Options o;
  std::vector<std::string>* list = nullptr;
  for (int i = 0; i < argc; i++) {
    std::string a = argv[i];
    if (a == "--name" && i + 1 < argc) o.name = argv[++i], list = nullptr;
    else if (a == "--out" && i + 1 < argc) o.out = argv[++i], list = nullptr;
    else if (a == "--temp" && i + 1 < argc) o.tempDir = argv[++i], list = nullptr;
    else if (a == "--menus-only") o.menusOnly = true, list = nullptr;
    else if (a == "--translated") list = &o.translated;
    else if (a == "--eu") list = &o.eu;
    else if (a == "--base") list = &o.base;
    else if (list && a.compare(0, 2, "--") != 0) list->push_back(a);
    else {
      fprintf(stderr, "unknown argument %s\n", a.c_str());
      return 2;
    }
  }
  if (o.name.empty() || o.out.empty() || o.translated.empty() || o.eu.empty()) {
    fprintf(stderr,
            "usage: langpack_tool build-delta --name NAME --out PACK.zip --translated DISC1 [DISC2] --eu DISC1 [DISC2]\n"
            "       [--base DISC1 [DISC2]] [--menus-only] [--temp DIR]\n"
            "  discs: ISO/GCM, RVZ or an extracted folder (sys/, files/)\n");
    return 2;
  }
  return langbuild::build(o);
}
