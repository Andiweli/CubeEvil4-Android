// Arabic and Devanagari for Dear ImGui, which draws one glyph per character from left to right (text.h V()):
//  - Arabic: each letter in its joined form (Unicode's presentation forms B: isolated, final, initial, medial;
//    lam + alef as one ligature), then the line in the order of the screen: the line runs right to left, runs of
//    Latin letters and digits keep their own order, brackets are mirrored. Enough for the menu's sentences (no
//    nested embeddings, no Persian or Urdu letters).
//  - Devanagari: the vowel sign i (U+093F) is written after its consonant cluster but drawn before it.
#include "text.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace re4desk {
namespace text {
namespace {

std::vector<char32_t> decode(const std::string &s) {
  std::vector<char32_t> out;
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    char32_t cp;
    int n;
    if (c < 0x80) { cp = c; n = 1; }
    else if ((c >> 5) == 6) { cp = c & 0x1F; n = 2; }
    else if ((c >> 4) == 14) { cp = c & 0x0F; n = 3; }
    else { cp = c & 0x07; n = 4; }
    for (int k = 1; k < n && i + static_cast<size_t>(k) < s.size(); k++)
      cp = (cp << 6) | (static_cast<unsigned char>(s[i + static_cast<size_t>(k)]) & 0x3F);
    out.push_back(cp);
    i += static_cast<size_t>(n);
  }
  return out;
}

std::string encode(const std::vector<char32_t> &cps) {
  std::string out;
  for (char32_t cp : cps) {
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      out += static_cast<char>(0xC0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += static_cast<char>(0xE0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (cp >> 18));
      out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }
  return out;
}

// U+0621..U+064A: the isolated form in presentation forms B and how the letter joins (0 not at all, 1 only to the
// letter before it (right-joining), 2 both ways (dual)); the forms follow the isolated one: final, initial, medial
struct Letter {
  char16_t isolated;
  std::uint8_t joins;
};
const Letter kLetters[] = {
    {0xFE80, 0}, {0xFE81, 1}, {0xFE83, 1}, {0xFE85, 1}, {0xFE87, 1}, {0xFE89, 2}, {0xFE8D, 1}, {0xFE8F, 2},  // 0621-0628
    {0xFE93, 1}, {0xFE95, 2}, {0xFE99, 2}, {0xFE9D, 2}, {0xFEA1, 2}, {0xFEA5, 2}, {0xFEA9, 1}, {0xFEAB, 1},  // 0629-0630
    {0xFEAD, 1}, {0xFEAF, 1}, {0xFEB1, 2}, {0xFEB5, 2}, {0xFEB9, 2}, {0xFEBD, 2}, {0xFEC1, 2}, {0xFEC5, 2},  // 0631-0638
    {0xFEC9, 2}, {0xFECD, 2}, {0, 0},      {0, 0},      {0, 0},      {0, 0},      {0, 0},      {0, 2},       // 0639-0640
    {0xFED1, 2}, {0xFED5, 2}, {0xFED9, 2}, {0xFEDD, 2}, {0xFEE1, 2}, {0xFEE5, 2}, {0xFEE9, 2}, {0xFEED, 1},  // 0641-0648
    {0xFEEF, 1}, {0xFEF1, 2},                                                                                 // 0649-064A
};

const Letter *letter(char32_t c) {
  if (c < 0x0621 || c > 0x064A)
    return nullptr;
  const Letter *l = &kLetters[c - 0x0621];
  return l->joins || l->isolated ? l : nullptr;
}

bool transparent(char32_t c) { return (c >= 0x064B && c <= 0x065F) || c == 0x0670; }

bool arabic(char32_t c) {
  return (c >= 0x0600 && c <= 0x06FF) || (c >= 0xFB50 && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF);
}

bool strongLtr(char32_t c) {
  if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
    return true;
  return c >= 0x00C0 && c < 0x0590;  // Latin, Greek, Cyrillic
}

char32_t mirror(char32_t c) {
  switch (c) {
  case '(': return ')';
  case ')': return '(';
  case '[': return ']';
  case ']': return '[';
  case '{': return '}';
  case '}': return '{';
  case '<': return '>';
  case '>': return '<';
  case 0x00AB: return 0x00BB;
  case 0x00BB: return 0x00AB;
  default: return c;
  }
}

std::vector<char32_t> joinArabic(const std::vector<char32_t> &in) {
  std::vector<char32_t> out;
  out.reserve(in.size());
  auto prevJoins = [&](size_t i) {  // the letter before (skipping marks) joins towards the next
    while (i > 0) {
      const char32_t c = in[--i];
      if (transparent(c))
        continue;
      const Letter *l = letter(c);
      return l && l->joins == 2;
    }
    return false;
  };
  auto nextJoins = [&](size_t i) {  // the letter after (skipping marks) joins towards the one before it
    for (size_t k = i + 1; k < in.size(); k++) {
      if (transparent(in[k]))
        continue;
      const Letter *l = letter(in[k]);
      return l && l->joins >= 1;
    }
    return false;
  };
  for (size_t i = 0; i < in.size(); i++) {
    const char32_t c = in[i];
    const Letter *l = letter(c);
    if (!l) {
      out.push_back(c);
      continue;
    }
    const bool before = prevJoins(i);
    // lam + alef: one ligature (isolated, or final after a joining letter)
    if (c == 0x0644) {
      size_t k = i + 1;
      while (k < in.size() && transparent(in[k]))
        k++;
      if (k < in.size()) {
        char16_t lig = 0;
        switch (in[k]) {
        case 0x0622: lig = 0xFEF5; break;
        case 0x0623: lig = 0xFEF7; break;
        case 0x0625: lig = 0xFEF9; break;
        case 0x0627: lig = 0xFEFB; break;
        default: break;
        }
        if (lig) {
          out.push_back(static_cast<char32_t>(lig + (before ? 1 : 0)));
          for (size_t m = i + 1; m < k; m++)
            out.push_back(in[m]);
          i = k;
          continue;
        }
      }
    }
    if (c == 0x0640) {  // tatweel stays
      out.push_back(c);
      continue;
    }
    const bool after = l->joins == 2 && nextJoins(i);
    int form = 0;  // isolated
    if (before && after)
      form = 3;
    else if (before)
      form = 1;
    else if (after)
      form = 2;
    if (l->joins == 1 && form > 1)
      form = 1;  // right-joining letters have no initial or medial form
    if (l->joins == 0)
      form = 0;
    out.push_back(static_cast<char32_t>(l->isolated + form));
  }
  return out;
}

} // namespace

std::string ShapeRtl(const std::string &line) {
  const std::vector<char32_t> joined = joinArabic(decode(line));
  // runs: left to right (Latin, digits, and the neutrals between two of them) or right to left (the rest)
  const size_t n = joined.size();
  std::vector<int> cls(n, 0), ltr(n, 0);
  for (size_t i = 0; i < n; i++)
    cls[i] = strongLtr(joined[i]) ? 1 : arabic(joined[i]) ? -1 : 0;
  for (size_t i = 0; i < n; i++) {
    if (cls[i] != 0) {
      ltr[i] = cls[i];
      continue;
    }
    // a neutral between two left-to-right characters (only neutrals between) belongs to them ("1920 × 1344",
    // "Disc 1"); a % or × right after a digit too ("64%")
    int left = 0, right = 0;
    for (size_t k = i; k > 0; k--)
      if (cls[k - 1]) {
        left = cls[k - 1];
        break;
      }
    for (size_t k = i + 1; k < n; k++)
      if (cls[k]) {
        right = cls[k];
        break;
      }
    const bool afterDigit = i > 0 && joined[i - 1] >= '0' && joined[i - 1] <= '9' &&
                            (joined[i] == '%' || joined[i] == 0x00D7);
    ltr[i] = (left == 1 && right == 1) || afterDigit ? 1 : -1;
  }
  // the screen's order: the runs from the end of the line to its start; right-to-left runs reversed
  std::vector<char32_t> out;
  out.reserve(n);
  size_t end = n;
  while (end > 0) {
    size_t start = end - 1;
    const bool l = ltr[start] == 1;
    while (start > 0 && (ltr[start - 1] == 1) == l)
      start--;
    if (l) {
      for (size_t k = start; k < end; k++)
        out.push_back(joined[k]);
    } else {
      for (size_t k = end; k > start; k--)
        out.push_back(mirror(joined[k - 1]));
    }
    end = start;
  }
  return encode(out);
}

std::string ShapeDevanagari(const std::string &line) {
  std::vector<char32_t> cps = decode(line);
  auto consonant = [](char32_t c) { return (c >= 0x0915 && c <= 0x0939) || (c >= 0x0958 && c <= 0x095F); };
  for (size_t i = 1; i < cps.size(); i++) {
    if (cps[i] != 0x093F)
      continue;
    // the cluster before it: consonant (+ nukta) (+ virama + consonant ...)
    size_t start = i - 1;
    if (cps[start] == 0x093C && start > 0)
      start--;
    if (!consonant(cps[start]))
      continue;
    while (start >= 2 && cps[start - 1] == 0x094D && consonant(cps[start - 2]))
      start -= 2;
    const char32_t sign = cps[i];
    for (size_t k = i; k > start; k--)
      cps[k] = cps[k - 1];
    cps[start] = sign;
  }
  return encode(cps);
}

} // namespace text
} // namespace re4desk
