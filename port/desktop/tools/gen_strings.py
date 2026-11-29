#!/usr/bin/env python3
"""The desktop version's texts in the 11 languages of the Android app (decision of the project owner, 29.11.2026:
English the source, the language follows Windows, the Android app's texts reused, the PC's own in all 11).

Reads the app menu's texts (port/android-decomp/app/src/main/res/values*/strings_ingame.xml) and the desktop's own
(port/desktop/res/strings/values*/strings_desktop.xml), checks the desktop's translations against their English file
in the way of port/android-decomp/tools/check_translations.py (every text there and no other, the same placeholders
and line breaks, \\' for apostrophes, Arabic starting right to left), and writes a C++ table:

    gen_strings.py ANDROID_RES DESKTOP_RES OUT_DIR      -> OUT_DIR/strings_gen.h, OUT_DIR/strings_gen.inc
    gen_strings.py --check ANDROID_RES DESKTOP_RES      -> the checks only

The texts go in unescaped (\\n a line break, \\' an apostrophe, \\uXXXX the character); the direction marks
U+200E/U+200F are left out (the desktop's text drawing places Arabic itself, src/text_shape.cpp). Plurals: "name" is
the "other" form, "name__one" the "one" form. A text a language lacks is null in the table (English is shown).
Exit code 1 on any error.
"""

import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

# the app's languages (Android's folder names) in the table's order; English first
LANGUAGES = ["", "ar", "de", "es", "fr", "hi", "in", "it", "pt", "ru", "zh"]
CODES = ["en", "ar", "de", "es", "fr", "hi", "id", "it", "pt", "ru", "zh"]
RTL = {"ar"}
PLACEHOLDER = re.compile(r"%(?:\d+\$)?[-#+ 0,(]*\d*(?:\.\d+)?[a-zA-Z%]")
LRM, RLM = "‎", "‏"


def unescape(text):
    out = []
    i = 0
    while i < len(text):
        c = text[i]
        if c == "\\" and i + 1 < len(text):
            n = text[i + 1]
            if n == "n":
                out.append("\n")
            elif n == "t":
                out.append("\t")
            elif n == "u" and i + 5 < len(text):
                out.append(chr(int(text[i + 2:i + 6], 16)))
                i += 4
            else:
                out.append(n)
            i += 2
            continue
        out.append(c)
        i += 1
    s = "".join(out)
    # Android drops surrounding double quotes of a quoted text
    if len(s) >= 2 and s[0] == '"' and s[-1] == '"':
        s = s[1:-1]
    return s


def read(path):
    """name -> raw text (plurals: name and name__one)"""
    texts = {}
    if not path.exists():
        return texts
    root = ET.parse(path).getroot()
    for e in root:
        name = e.get("name")
        if e.tag == "string":
            texts[name] = "".join(e.itertext())
        elif e.tag == "plurals":
            for item in e:
                q = item.get("quantity")
                if q == "other":
                    texts[name] = "".join(item.itertext())
                elif q == "one":
                    texts[name + "__one"] = "".join(item.itertext())
    return texts


def check_language(lang, english, texts, errors):
    missing = sorted(set(english) - set(texts))
    extra = sorted(set(texts) - set(english))
    for n in missing:
        errors.append(f"{lang}: {n} missing")
    for n in extra:
        errors.append(f"{lang}: {n} not in the English file")
    for name, text in texts.items():
        if name not in english:
            continue
        en = english[name]
        if sorted(PLACEHOLDER.findall(en)) != sorted(PLACEHOLDER.findall(text)):
            errors.append(f"{lang}: {name}: placeholders {PLACEHOLDER.findall(text)} instead of {PLACEHOLDER.findall(en)}")
        if en.count("\\n") != text.count("\\n"):
            errors.append(f"{lang}: {name}: {text.count(chr(92) + 'n')} line breaks instead of {en.count(chr(92) + 'n')}")
        if re.search(r"(?<!\\)'", text):
            errors.append(f"{lang}: {name}: an apostrophe without \\")
        if text[:1] in ("@", "?"):
            errors.append(f"{lang}: {name}: starts with {text[:1]}")
        if lang in RTL:
            bare = PLACEHOLDER.sub("", text)
            first = next((c for c in bare if c.isalpha() or c == RLM), "")
            if first and first != RLM and not ("؀" <= first <= "ۿ"):
                errors.append(f"{lang}: {name}: does not start right to left (&#x200F; before Latin letters)")


def main(argv):
    check_only = argv[:1] == ["--check"]
    if check_only:
        argv = argv[1:]
    if len(argv) < (2 if check_only else 3):
        print(__doc__)
        return 2
    android, desktop = Path(argv[0]), Path(argv[1])
    errors = []
    table = []  # per language: name -> text
    desk_en = read(desktop / "values/strings_desktop.xml")
    and_en = read(android / "values/strings_ingame.xml")
    clash = sorted(set(desk_en) & set(and_en))
    if clash:
        errors.append(f"names in both files: {clash}")
    for n in desk_en:
        if not n.startswith("desk_"):
            errors.append(f"en: {n}: the desktop's own texts start with desk_")
    names = list(and_en) + list(desk_en)
    for folder in LANGUAGES:
        suffix = "-" + folder if folder else ""
        lang = folder or "en"
        a = read(android / f"values{suffix}/strings_ingame.xml")
        d = read(desktop / f"values{suffix}/strings_desktop.xml")
        if folder:
            if not d:
                errors.append(f"{lang}: no strings_desktop.xml")
            check_language(lang, desk_en, d, errors)
        merged = dict(a)
        merged.update(d)
        table.append(merged)
    for e in errors:
        print("error:", e)
    print(f"{len(desk_en)} desktop texts, {len(and_en)} app texts, {len(LANGUAGES)} languages: "
          + ("ok" if not errors else f"{len(errors)} errors"))
    if errors:
        return 1
    if check_only:
        return 0
    out = Path(argv[2])
    out.mkdir(parents=True, exist_ok=True)

    def c_string(s):
        s = s.replace(LRM, "").replace(RLM, "")
        b = s.encode("utf-8")
        parts = []
        for byte in b:
            ch = chr(byte)
            if ch == "\\":
                parts.append("\\\\")
            elif ch == '"':
                parts.append('\\"')
            elif ch == "\n":
                parts.append("\\n")
            elif 32 <= byte < 127:
                parts.append(ch)
            else:
                parts.append("\\%03o" % byte)
        return '"' + "".join(parts) + '"'

    h = ["// generated by port/desktop/tools/gen_strings.py from the app's and the desktop's strings (do not edit)",
         "#pragma once", "namespace re4str {", "enum Id : int {"]
    h += [f"  {n}," for n in names]
    h += ["  kCount", "};", f"constexpr int kLanguages = {len(LANGUAGES)};", "}  // namespace re4str", ""]
    (out / "strings_gen.h").write_text("\n".join(h), encoding="utf-8", newline="\n")
    inc = ["// generated by port/desktop/tools/gen_strings.py (do not edit)",
           "static const char *const kCodes[re4str::kLanguages] = {" + ", ".join(f'"{c}"' for c in CODES) + "};",
           "static const char *const kTable[re4str::kLanguages][re4str::kCount] = {"]
    for i, texts in enumerate(table):
        inc.append(f"  {{  // {CODES[i]}")
        for n in names:
            inc.append("    " + (c_string(unescape(texts[n])) if n in texts else "nullptr") + ",")
        inc.append("  },")
    inc.append("};")
    (out / "strings_gen.inc").write_text("\n".join(inc) + "\n", encoding="utf-8", newline="\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
