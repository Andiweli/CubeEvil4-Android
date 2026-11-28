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
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace langbuild {

using re4lang::Bytes;

uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

std::string lower(std::string s) {
  for (auto& c : s) c = char(tolower((unsigned char) c));
  return s;
}

// ---- a disc: an image (ISO/GCM; RVZ unpacked first) or an extracted folder ------------------------------------
class Disc {
 public:
  ~Disc() {
    if (f_) fclose(f_);
    if (!temp_.empty()) unlink(temp_.c_str());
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
    std::function<void(const std::string&)> walk = [&](const std::string& rel) {
      std::string dir = path + "/files" + (rel.empty() ? "" : "/" + rel);
      std::unique_ptr<FILE, int (*)(FILE*)> list(popen(("ls -1A '" + dir + "'").c_str(), "r"), pclose);
      if (!list) return;
      char line[1024];
      std::vector<std::string> names;
      while (fgets(line, sizeof(line), list.get())) {
        std::string n(line);
        while (!n.empty() && (n.back() == '\n' || n.back() == '\r')) n.pop_back();
        if (!n.empty()) names.push_back(n);
      }
      for (const auto& n : names) {
        std::string r = rel.empty() ? n : rel + "/" + n;
        struct stat st;
        if (stat((path + "/files/" + r).c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) walk(r);
        else files_[r] = {0, uint32_t(st.st_size), r};
      }
    };
    walk("");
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
  std::string name, out, tempDir = "/tmp";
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
  std::string cleanup = "rm -rf '" + temp + "'";
  if (system(cleanup.c_str()) != 0) fprintf(stderr, "could not remove %s\n", temp.c_str());
  if (!ok) {
    fprintf(stderr, "writing %s failed\n", out.c_str());
    return 1;
  }
  printf("%s: %.1f MB; %d disc files of the full pack (%.1f MB) as %d patches, language %d\n", out.c_str(),
         z.size() / 1048576.0, files, r.bytes / 1048576.0, count, r.language);
  return 0;
}

}  // namespace langbuild

// langpack_tool build-patch --name NAME --out PACK.zip --eu-root FOLDER --pack FULLPACK (tools/langpack_tool.cpp)
int BuildPatch(int argc, char** argv) {
  std::string name, out, euRoot, pack, temp = "/tmp";
  for (int i = 0; i + 1 < argc; i += 2) {
    std::string a = argv[i];
    if (a == "--name") name = argv[i + 1];
    else if (a == "--out") out = argv[i + 1];
    else if (a == "--eu-root") euRoot = argv[i + 1];
    else if (a == "--pack") pack = argv[i + 1];
    else if (a == "--temp") temp = argv[i + 1];
    else {
      fprintf(stderr, "unknown argument %s\n", a.c_str());
      return 2;
    }
  }
  if (name.empty() || out.empty() || euRoot.empty() || pack.empty()) {
    fprintf(stderr,
            "usage: langpack_tool build-patch --name NAME --out PACK.zip --eu-root FOLDER --pack FULLPACK [--temp DIR]\n"
            "  FOLDER: the European discs extracted (disc0/disc1 or disc1/disc2, each with sys/ and files/)\n"
            "  FULLPACK: a pack of whole replacement files (folder or ZIP), as the app imports it\n");
    return 2;
  }
  return langbuild::buildPatch(name, out, euRoot, pack, temp);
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
