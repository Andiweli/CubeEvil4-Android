#!/usr/bin/env python3
"""Windows build (desktop port): an import library whose every export is DATA.

On ELF a function has one address in the whole process. On Windows, code in one DLL that takes the
address of a function of another gets the address of a local import stub ("thunk") instead, so the
game's comparisons of function pointers across libraries fail (EspTransTbl[id] == EspCommonTrans in
runtime/potato.cpp, with the table filled in a module) and a pointer kept in libre4_main can point
into a module's stub that goes away with the module. Linked against this import library, lld finds
no stub for the functions and imports them like data ("auto-import"): every reference, calls
included, is patched to the function's real address when the library loads (MinGW runtime
pseudo-relocations; all core libraries lie in 0x80000000..0xFFFFFFFF, so 32-bit relative
references reach). The result is what ELF has: one address per function.

    win_data_implib.py DEF DLLNAME OUT.a DLLTOOL

DEF: the export list lld writes for the DLL (--output-def).
"""
import re
import subprocess
import sys
from pathlib import Path


def main() -> int:
    def_path, dll_name, out, dlltool = sys.argv[1:5]
    lines = Path(def_path).read_text().splitlines()
    exports, inside = [], False
    for line in lines:
        s = line.strip()
        if not s or s.startswith(";"):
            continue
        if s.upper().startswith("EXPORTS"):
            inside = True
            continue
        if s.upper().startswith(("LIBRARY", "NAME")):
            continue
        if inside:
            name = re.split(r"\s+", s)[0]
            exports.append(name)
    if not exports:
        sys.exit(f"win_data_implib: no exports in {def_path}")
    data_def = Path(out).with_suffix(".data.def")
    data_def.write_text(f"LIBRARY {dll_name}\nEXPORTS\n" + "".join(f"    {n} DATA\n" for n in exports))
    subprocess.run([dlltool, "-m", "i386:x86-64", "-d", str(data_def), "-D", dll_name, "-l", out], check=True)
    print(f"win_data_implib: {dll_name}: {len(exports)} exports as data")
    return 0


if __name__ == "__main__":
    sys.exit(main())
