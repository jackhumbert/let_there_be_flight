"""Fail if the plugin reaches into the game by a fixed address. Game functions and globals resolve by their RED4ext
address hash (REGISTER_FLIGHT_HOOK_HASH, UniversalRelocFunc, Utils::TryResolve), so a patch that moves them changes
nothing here and a patch that drops one fails softly; a fixed image offset silently points at the wrong code after
the next patch. Run by .github/workflows/build.yaml.

  python tools/maintenance/check_addresses.py       # exit 1 and list the lines that match
  python tools/maintenance/check_addresses.py FILE   # those files only

Struct field and vtable byte offsets are layouts, not addresses, and are not matched. Addresses in comments (the
function a layout was read from, "0x1421AD480 in 2.5") are documentation and are skipped.
"""
import os
import re
import subprocess
import sys

CHECKED = ("src/red4ext/",)
SUFFIXES = (".cpp", ".hpp", ".h")
PATTERNS = [
    # the game's image base used in arithmetic: base + offset
    re.compile(r"GetModuleHandle[AW]?\(\s*(?:nullptr|NULL|0)\s*\)\)?\s*\+|\+\s*reinterpret_cast<uintptr_t>\(\s*GetModuleHandle[AW]?\(\s*(?:nullptr|NULL|0)\s*\)"),
    re.compile(r"\bGetImageBase\(\)\s*\+|\+\s*\w*::GetImageBase\(\)"),
    # a raw address handed to a relocation helper
    re.compile(r"\bReloc(?:Ptr|Func|VTable)\s*<[^;]*>\s*\w*\s*[({]\s*0x[0-9A-Fa-f]"),
    # an absolute address in the default image (0x14xxxxxxx)
    re.compile(r"\b0x14[0-9A-Fa-f]{7}\b"),
    # a named image offset: constexpr ... kSomethingOffset/Addr/Rva = 0x<6+ digits>
    re.compile(r"\b\w*(?:Addr|Address|Rva|ImageOffset)\w*\s*=\s*0x[0-9A-Fa-f]{6,}"),
    re.compile(r"\bk\w*Offset\s*=\s*0x[0-9A-Fa-f]{6,}"),
]


def code_of(line, in_block):
    """The part of a line outside comments, and whether a block comment is still open after it."""
    out = []
    i = 0
    while i < len(line):
        if in_block:
            end = line.find("*/", i)
            if end < 0:
                return "".join(out), True
            i = end + 2
            in_block = False
        elif line.startswith("//", i):
            break
        elif line.startswith("/*", i):
            in_block = True
            i += 2
        else:
            out.append(line[i])
            i += 1
    return "".join(out), in_block


def main():
    files = sys.argv[1:] or subprocess.run(["git", "ls-files", "-z", *CHECKED], capture_output=True,
                                           check=True).stdout.decode("utf-8").split("\0")
    hits = []
    for path in files:
        if not path.endswith(SUFFIXES) or "/ThirdParty/" in path or not os.path.isfile(path):
            continue
        in_block = False
        with open(path, encoding="utf-8", errors="replace") as f:
            for n, line in enumerate(f, 1):
                code, in_block = code_of(line, in_block)
                if any(p.search(code) for p in PATTERNS):
                    hits.append(f"{path}:{n}: {line.strip()}")
    if hits:
        print("Fixed game addresses (resolve by RED4ext address hash instead):")
        print("\n".join(hits))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
