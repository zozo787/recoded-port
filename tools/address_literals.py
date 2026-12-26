#!/usr/bin/env python3
"""List what the host build still spells as a number in the DS's code and data range.

    python3 tools/address_literals.py

A function or variable named by its DS address (`return 0x2066ce1;`) is right on
the DS only: on a host it has to be named, behind a host branch. Reads the
dependency lists of the 32-bit build, skips the CodeWarrior branches and data
tables, and leaves out flags (few bits set) and what is known to be right.
"""
from __future__ import annotations

import os
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GAME = ROOT / "build/game"
OBJECTS = ROOT / "build/host32/obj"
LITERAL = re.compile(r"(?<!\w)0[xX]0?2[0-3][0-9a-fA-F]{5}(?![0-9a-fA-F])")
CONDITION = re.compile(r"\s*#\s*(\w+)(.*)")
# Arena bounds and ranges (the host shell gives its own), PXI words, DS Protect's entries.
KNOWN = re.compile(r"/libs/nitro/|HW_MAIN_MEM|HW_ITCM|/library_nitro_spi/|func_020099d4|initializeMovieStreamWrapper")


def without_comments(text):
    return re.sub(r"/\*.*?\*/|//[^\n]*", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)


def host_lines(text):
    """The lines a host compiles, as far as __MWERKS__ decides."""
    skip = 0
    for number, line in enumerate(without_comments(text).split("\n"), 1):
        m = CONDITION.match(line)
        word = m.group(1) if m else ""
        if skip:
            if word in ("if", "ifdef", "ifndef"):
                skip += 1
            elif word == "endif":
                skip -= 1
            elif word in ("else", "elif") and skip == 1:
                skip = 0
        elif word in ("if", "ifdef") and re.match(r"\s*(defined\s*\(?\s*)?__MWERKS__", m.group(2)):
            skip = 1
        else:
            yield number, line


def main():
    used = set()
    for deps in OBJECTS.rglob("*.d"):
        for word in deps.read_text().replace("\\\n", " ").split()[1:]:
            path = Path(os.path.normpath(GAME / "eu" / word))
            if path.suffix in (".c", ".h", ".cpp") and "/data/" not in str(path) and ROOT / "src/console" not in path.parents:
                used.add(path)
    found = 0
    for path in sorted(used):
        if not path.exists():
            continue
        name = str(path.relative_to(GAME))
        for number, line in host_lines(path.read_text(errors="replace")):
            for m in LITERAL.finditer(line):
                if bin(int(m.group(0), 16)).count("1") > 4 and not KNOWN.search("/" + name + " " + line):
                    print("%s:%d: %s" % (name, number, line.strip()))
                    found += 1
    print("[literals] %d files read, %d to look at" % (len(used), found))


if __name__ == "__main__":
    main()
