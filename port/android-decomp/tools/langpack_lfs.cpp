// The PC Ultimate HD Edition's compressed files (".lfs": "RDLX" files of the language packs' PC sources, the Arabic
// one): our own reader for the language-pack tool (port/docs/sprachpakete.md), written from the public description of
// LZX (Microsoft's [MS-PATCH] LZX DELTA document, the plain LZX part) and of the file's layout (a chunk table; each
// chunk an XMemCompress stream of frames). Nothing of a game or of a translation; no code of other tools.
//
//   "RDLX" u32 0xFEEEBAAA, u32 unpacked size, u32 packed size, u32 chunks; per chunk: u16 packed size, u16 unpacked
//   size (0: 0x10000), u32 offset (the data at offset + 0x13). A chunk: frames of [0xFF, u16 BE unpacked size] u16 BE
//   packed size and that many bytes of LZX (a frame without 0xFF unpacks to 32768 bytes); the LZX state (window,
//   repeated offsets, tree lengths, the current block) goes on from frame to frame; window 128 KB.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace langpack {

namespace {

using Bytes = std::vector<uint8_t>;

uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
unsigned le16(const uint8_t* p) { return p[0] | p[1] << 8; }
unsigned be16(const uint8_t* p) { return p[0] << 8 | p[1]; }

// 16-bit little-endian words, read from their highest bit on
struct Bits {
  const uint8_t* p = nullptr;
  const uint8_t* end = nullptr;
  uint32_t buf = 0;
  int left = 0;
  bool over = false;
  void start(const uint8_t* a, const uint8_t* e) {
    p = a;
    end = e;
    buf = 0;
    left = 0;
  }
  void fill() {
    while (left <= 16) {
      unsigned w = 0;
      if (p + 1 < end) {
        w = le16(p);
        p += 2;
      } else {
        if (p < end) p = end;
        over = over || left == 0;
      }
      buf |= uint32_t(w) << (16 - left);
      left += 16;
    }
  }
  unsigned peek(int n) {
    fill();
    return buf >> (32 - n);
  }
  void drop(int n) {
    buf <<= n;
    left -= n;
  }
  unsigned get(int n) {
    if (n == 0) return 0;
    if (n > 16) {
      unsigned hi = get(n - 16);
      return hi << 16 | get(16);
    }
    unsigned v = peek(n);
    drop(n);
    return v;
  }
  void align() {  // the rest of the current 16-bit word
    int r = left & 15;
    if (r) drop(r);
  }
};

// canonical Huffman code from lengths (up to 16 bits), decoded with a table of the first 12 bits and a walk beyond
struct Tree {
  std::vector<uint8_t> len;
  std::vector<uint16_t> fast;            // 12-bit prefix -> symbol | length << 12 (0xFFFF: longer)
  std::vector<uint32_t> codes;           // per symbol: its code
  int maxLen = 0;
  bool empty = true;
  bool build() {
    const int n = int(len.size());
    unsigned count[17] = {}, next[18] = {};
    for (int s = 0; s < n; s++) count[len[s]]++;
    count[0] = 0;
    unsigned code = 0;
    maxLen = 0;
    for (int b = 1; b <= 16; b++) {
      code = (code + count[b - 1]) << 1;
      next[b] = code;
      if (count[b]) maxLen = b;
    }
    empty = maxLen == 0;
    if (empty) return true;
    // the code must not be over-full
    long long room = 1LL << 16;
    for (int s = 0; s < n; s++)
      if (len[s]) room -= 1LL << (16 - len[s]);
    if (room < 0) return false;
    codes.assign(n, 0);
    fast.assign(1 << 12, 0xFFFF);
    for (int s = 0; s < n; s++) {
      int l = len[s];
      if (!l) continue;
      codes[s] = next[l]++;
      if (l <= 12) {
        unsigned first = codes[s] << (12 - l), num = 1u << (12 - l);
        for (unsigned k = 0; k < num; k++) fast[first + k] = uint16_t(s | l << 12);
      }
    }
    return true;
  }
  int read(Bits& b) const {
    if (empty) return -1;
    unsigned v = b.peek(16);
    unsigned f = fast[v >> 4];
    if (f != 0xFFFF) {
      b.drop(f >> 12);
      return int(f & 0xFFF);
    }
    for (int l = 13; l <= maxLen; l++) {
      unsigned c = v >> (16 - l);
      for (size_t s = 0; s < len.size(); s++)
        if (len[s] == l && codes[s] == c) {
          b.drop(l);
          return int(s);
        }
    }
    return -1;
  }
};

const int kWindowBits = 17;
const int kSlots = 34;  // position slots of a 128 KB window
const int kMain = 256 + kSlots * 8;
const int kLengths = 249;

struct Lzx {
  Bytes window = Bytes(size_t(1) << kWindowBits);
  size_t pos = 0;  // bytes written so far
  uint32_t r[3] = {1, 1, 1};
  Tree mainT, lenT, alignT, pre;
  int blockType = 0;
  size_t blockLeft = 0;
  bool headerRead = false;
  uint32_t intelSize = 0;
  uint32_t base[kSlots];
  uint8_t extra[kSlots];

  Lzx() {
    mainT.len.assign(kMain, 0);
    lenT.len.assign(kLengths, 0);
    for (int i = 0, b = 0; i < kSlots; i++) {
      extra[i] = uint8_t(i < 4 ? 0 : std::min((i - 2) / 2, 17));
      base[i] = uint32_t(b);
      b += 1 << extra[i];
    }
  }

  bool readLengths(Bits& b, std::vector<uint8_t>& lens, int from, int to) {
    pre.len.assign(20, 0);
    for (int i = 0; i < 20; i++) pre.len[i] = uint8_t(b.get(4));
    if (!pre.build()) return false;
    for (int i = from; i < to;) {
      int s = pre.read(b);
      if (s < 0) return false;
      if (s <= 16) {
        lens[i] = uint8_t((lens[i] + 17 - s) % 17);
        i++;
      } else if (s == 17 || s == 18) {
        int run = s == 17 ? 4 + int(b.get(4)) : 20 + int(b.get(5));
        while (run-- > 0 && i < to) lens[i++] = 0;
      } else {
        int run = 4 + int(b.get(1));
        int t = pre.read(b);
        if (t < 0 || t > 16) return false;
        uint8_t v = uint8_t((lens[i] + 17 - t) % 17);
        while (run-- > 0 && i < to) lens[i++] = v;
      }
    }
    return true;
  }

  void put(Bytes& out, uint8_t c) {
    window[pos & (window.size() - 1)] = c;
    out.push_back(c);
    pos++;
  }

  // one frame: `want` bytes out of [p, e)
  bool frame(const uint8_t* p, const uint8_t* e, size_t want, Bytes& out, std::string& why) {
    Bits b;
    b.start(p, e);
    if (!headerRead) {
      if (b.get(1)) intelSize = b.get(32);
      headerRead = true;
    }
    size_t done = 0;
    while (done < want) {
      if (blockLeft == 0) {
        if (blockType == 3) b.align();  // (an uncompressed block ends on a 16-bit word: done below)
        blockType = int(b.get(3));
        blockLeft = b.get(24);
        if (blockType == 2) {
          alignT.len.assign(8, 0);
          for (int i = 0; i < 8; i++) alignT.len[i] = uint8_t(b.get(3));
          if (!alignT.build()) return why = "LZX: bad aligned tree", false;
        }
        if (blockType == 1 || blockType == 2) {
          if (!readLengths(b, mainT.len, 0, 256) || !readLengths(b, mainT.len, 256, kMain) || !mainT.build())
            return why = "LZX: bad main tree", false;
          if (!readLengths(b, lenT.len, 0, kLengths) || !lenT.build()) return why = "LZX: bad length tree", false;
        } else if (blockType == 3) {
          // to the next 16-bit word (at least one bit of padding when already there), then R0..R2
          b.fill();
          if ((b.left & 15) == 0) b.drop(16); else b.align();
          // the bit buffer holds read-ahead words: give them back
          const uint8_t* q = b.p - (b.left / 16) * 2;
          b.start(q, e);
          if (q + 12 > e) return why = "LZX: short uncompressed block", false;
          for (int i = 0; i < 3; i++) r[i] = le32(q + 4 * i);
          b.p = q + 12;
        } else {
          return why = "LZX: bad block type " + std::to_string(blockType), false;
        }
      }
      if (blockType == 3) {
        size_t n = std::min(blockLeft, want - done);
        if (b.p + n > e) return why = "LZX: short raw data", false;
        for (size_t i = 0; i < n; i++) put(out, b.p[i]);
        b.p += n;
        blockLeft -= n;
        done += n;
        if (blockLeft == 0 && (n & 1) && b.p < e) b.p++;  // padded to an even length
        continue;
      }
      // verbatim or aligned: symbols until the frame or the block is full
      while (blockLeft > 0 && done < want) {
        int s = mainT.read(b);
        if (s < 0) return why = "LZX: bad main symbol", false;
        if (s < 256) {
          put(out, uint8_t(s));
          blockLeft--;
          done++;
          continue;
        }
        s -= 256;
        int lh = s & 7, slot = s >> 3;
        int len = lh + 2;
        if (lh == 7) {
          int l = lenT.read(b);
          if (l < 0) return why = "LZX: bad length symbol", false;
          len += l;
        }
        uint32_t off;
        if (slot == 0) {
          off = r[0];
        } else if (slot == 1) {
          off = r[1];
          r[1] = r[0];
          r[0] = off;
        } else if (slot == 2) {
          off = r[2];
          r[2] = r[0];
          r[0] = off;
        } else {
          int x = extra[slot];
          uint32_t v;
          if (blockType == 2 && x >= 3) {
            v = (b.get(x - 3) << 3);
            int a = alignT.read(b);
            if (a < 0) return why = "LZX: bad aligned symbol", false;
            v += uint32_t(a);
          } else {
            v = b.get(x);
          }
          off = base[slot] + v - 2;
          r[2] = r[1];
          r[1] = r[0];
          r[0] = off;
        }
        if (off == 0 || off > pos) return why = "LZX: match before the start", false;
        for (int i = 0; i < len; i++) put(out, window[(pos - off) & (window.size() - 1)]);
        blockLeft -= size_t(len) <= blockLeft ? size_t(len) : blockLeft;
        done += size_t(len);
      }
      if (b.over) return why = "LZX: frame data too short", false;
    }
    if (done != want) return why = "LZX: a match runs past the frame", false;
    return true;
  }
};

}  // namespace

// one XMemCompress stream (frames) of `size` bytes
bool XMemDecompress(const uint8_t* p, size_t n, size_t size, Bytes& out, std::string& why) {
  Lzx z;
  const uint8_t* e = p + n;
  size_t start = out.size();
  while (out.size() - start < size) {
    if (p + 2 > e) return why = "LZX: frames end early", false;
    size_t want = 32768, packed;
    if (*p == 0xFF) {
      if (p + 5 > e) return why = "LZX: short frame header", false;
      want = be16(p + 1);
      packed = be16(p + 3);
      p += 5;
    } else {
      packed = be16(p);
      p += 2;
    }
    if (packed == 0 || p + packed > e) return why = "LZX: bad frame size", false;
    want = std::min(want, size - (out.size() - start));
    if (!z.frame(p, p + packed, want, out, why)) return false;
    p += packed;
  }
  // the E8 translation of the window's frames, if the stream asked for it (x86 code only: never for game data)
  if (z.intelSize) return why = "LZX: E8 translation (not data)", false;
  return true;
}

// a whole ".lfs" file
bool DecodeLfs(const Bytes& in, Bytes& out, std::string& why) {
  out.clear();
  if (in.size() < 0x14 || memcmp(in.data(), "RDLX", 4) != 0 || le32(&in[4]) != 0xFEEEBAAAu)
    return why = "not an RDLX (.lfs) file", false;
  uint32_t size = le32(&in[8]), chunks = le32(&in[0x10]);
  if (0x14 + size_t(chunks) * 8 > in.size()) return why = "RDLX: bad chunk table", false;
  out.reserve(size);
  for (uint32_t i = 0; i < chunks; i++) {
    const uint8_t* t = &in[0x14 + i * 8];
    size_t packed = le16(t), unpacked = le16(t + 2) ? le16(t + 2) : 0x10000;
    size_t at = size_t(le32(t + 4)) + 0x13;
    if (at + packed > in.size()) return why = "RDLX: chunk past the end", false;
    if (!XMemDecompress(&in[at], packed, unpacked, out, why)) {
      why = "chunk " + std::to_string(i) + ": " + why;
      return false;
    }
  }
  if (out.size() != size) return why = "RDLX: size differs", false;
  return true;
}

}  // namespace langpack

#ifdef LANGPACK_LFS_MAIN
#include <cstdio>
int main(int argc, char** argv) {
  for (int i = 1; i + 1 < argc; i += 2) {
    FILE* f = fopen(argv[i], "rb");
    if (!f) return 2;
    std::vector<uint8_t> in;
    uint8_t buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) in.insert(in.end(), buf, buf + n);
    fclose(f);
    std::vector<uint8_t> out;
    std::string why;
    if (!langpack::DecodeLfs(in, out, why)) {
      printf("%s: %s\n", argv[i], why.c_str());
      return 1;
    }
    FILE* o = fopen(argv[i + 1], "wb");
    fwrite(out.data(), 1, out.size(), o);
    fclose(o);
    printf("%s: %zu -> %zu bytes\n", argv[i], in.size(), out.size());
  }
  return 0;
}
#endif
