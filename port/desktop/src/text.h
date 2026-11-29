// The desktop version's texts in the app's 11 languages (decision of the project owner, 29.11.2026: English the
// source, the menu's language follows Windows unless the options choose one; tools/gen_strings.py makes the table
// from the Android app's strings_ingame.xml and the desktop's strings_desktop.xml).
//
// T() and F() give the logical text (as written); V() what Dear ImGui draws, which shapes nothing itself: Arabic in
// its joined letter forms and in the order of the screen (right to left, Latin words and numbers left to right),
// Devanagari's short i before its consonant.
#pragma once

#include "strings_gen.h"

#include <initializer_list>
#include <string>

namespace re4desk {
namespace text {

// -1: the language of Windows (English when the app has none of it), else 0..kLanguages-1 (0 English)
void SetLanguage(int index);
int Language();
int WindowsLanguage();
bool RightToLeft();
const char *Code(int index);
// the language's own name ("Deutsch", "العربية" ...), logical
const char *Endonym(int index);

const char *T(re4str::Id id);
// the text with its placeholders (%1$s, %2$d ...) filled in order
std::string F(re4str::Id id, std::initializer_list<std::string> args);
// what to draw (shaped and ordered for Arabic; the same pointer for the other languages); kept until the language
// changes
const char *V(const char *logical);
inline const char *V(const std::string &logical) { return V(logical.c_str()); }
inline const char *VT(re4str::Id id) { return V(T(id)); }

// Arabic shaping and visual order of one line (text_shape.cpp; tests)
std::string ShapeRtl(const std::string &line);
std::string ShapeDevanagari(const std::string &line);

} // namespace text
} // namespace re4desk
