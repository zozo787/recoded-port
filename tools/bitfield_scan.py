#!/usr/bin/env python3
"""List the structures whose host layout puts a member inside a bit-field's unit.

CodeWarrior gives a bit-field the whole unit of its declared type: after
`u32 flags : 7; u32 locked : 1;` the next ordinary member starts 4 bytes on.
Clang on i386 starts it at the next free byte, so everything after it moves
(UpdateFieldBgm reached the session's BGM state 2 bytes early and overwrote
a pointer). This compiles every unit the host build keeps with clang's
record-layout dump and reports each structure where an ordinary member
starts inside the unit of the bit-field before it, with where it is defined.

Usage: python3 tools/bitfield_scan.py [-j N] [--fix]

--fix inserts, before each such member, a zero-width bit-field of the unit's
type under #if !defined(__MWERKS__): CodeWarrior's token stream stays the
same, and clang starts the member where CodeWarrior does.
"""
import argparse
import collections
import concurrent.futures as cf
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import eu_units  # noqa: E402
import host_build as hb  # noqa: E402

SIZES = {"char": 1, "signed char": 1, "unsigned char": 1, "_Bool": 1, "bool": 1,
         "short": 2, "unsigned short": 2, "int": 4, "unsigned int": 4, "long": 4,
         "unsigned long": 4, "long long": 8, "unsigned long long": 8}

AST = re.compile(r"^\*\*\* Dumping AST Record Layout\n((?:.*\|.*\n)+)", re.M)
MEMBER = re.compile(r"^\s*(\d+)(?::(\d+)-(\d+))? \|   (\S.*?) (\w+)$")
IRGEN = re.compile(r"^\*\*\* Dumping IRgen Record Layout\nRecord: (RecordDecl .*)\n((?:[|`].*\n)*)", re.M)
DECL = re.compile(r"RecordDecl 0x[0-9a-f]+ <([^,>]+?)(?:, [^>]*)?> \S+ (struct|union|class)(?: (\w+))? definition")
FIELD = re.compile(r"^[|`]-FieldDecl 0x[0-9a-f]+ <[^>]*> \S+(?: referenced)?(?: (\w+))? '([^']*)'(?::'([^']*)')?")
WIDTH = re.compile(r"^\| *[|`] *[|`]?-value: Int (\d+)|^[| ]  [|`]-value: Int (\d+)")


def canonical_size(spelled, canonical):
    t = (canonical or spelled).replace("const ", "").replace("volatile ", "").strip()
    if t.startswith("enum "):
        return 4
    return SIZES.get(t)


LOC = re.compile(r"([^\s<>:,']+\.(?:c|h|cpp|hpp|inc)):(\d+):\d+|line:(\d+):\d+")


def records(text):
    """key -> [(name, type size or None, spelled type, file, line)] from the IRgen dumps."""
    out = {}
    for m in IRGEN.finditer(text):
        d = DECL.search(m.group(1))
        if not d or d.group(2) == "union":
            continue
        loc, kind, name = d.groups()
        key = "%s %s" % (kind, name) if name else "%s (unnamed %s at %s)" % (kind, kind, loc)
        where = [None, None]

        def follow(line):
            # Clang prints a location relative to the one before it.
            for f, l1, l2 in LOC.findall(line):
                if f:
                    where[0], where[1] = f, int(l1)
                else:
                    where[1] = int(l2)

        follow(m.group(1).split(" definition")[0])
        fields = []
        for line in m.group(2).splitlines():
            f = FIELD.match(line)
            begin = line.split(">", 1)[0] if f else line
            follow(begin)
            if f:
                fields.append((f.group(1) or "?", canonical_size(f.group(2), f.group(3)), f.group(2),
                               where[0], where[1]))
            if f:
                follow(line.split(">", 1)[1] if ">" in line else "")
        out[key] = fields
    return out


def scan_unit(unit):
    lang = ["-x", "c++", "-std=gnu++98", "-fno-exceptions", "-fno-rtti"] if eu_units.is_cxx(unit) \
        else ["-x", "c", "-std=gnu99"]
    flags = [f for f in hb.CFLAGS if not (eu_units.is_cxx(unit) and f == "-fgnu89-inline")]
    cmd = ["clang", *flags, *lang, *eu_units.include_flags(unit), "-o", "/dev/null",
           "-Xclang", "-fdump-record-layouts", str(hb.EU / unit)]
    r = subprocess.run(cmd, cwd=hb.EU, capture_output=True, text=True)
    text = r.stdout
    offsets = {}
    for m in AST.finditer(text):
        lines = m.group(1).splitlines()
        head = lines[0].split("|", 1)[1].strip()
        members = []
        for line in lines[1:]:
            mm = MEMBER.match(line)
            if mm:
                members.append((mm.group(5), int(mm.group(1)), mm.group(2) is not None))
        offsets.setdefault(tuple(n for n, _, _ in members), (head, members))
    found = []
    for key, fields in records(text).items():
        # Anonymous structures carry their typedef's name in one dump and
        # their place in the other: pair them by their members' names.
        head, members = offsets.get(tuple(f[0] for f in fields), (None, None))
        if not members:
            continue
        if key.startswith("struct (unnamed"):
            key = "%s (%s)" % (head, key.split(" at ", 1)[1].rstrip(")").replace(str(hb.GAME) + "/", ""))
        unit_end = None
        unit_type = None
        for (name, size, spelled, path, line), (mname, at, is_bits) in zip(fields, members):
            if is_bits:
                if size:
                    unit_end = (at // size) * size + size
                    unit_type = spelled
                continue
            if unit_end is not None and at < unit_end:
                found.append((key, name, at, unit_end, unit_type, path, line))
            unit_end = None
    return unit, found


FIX = """#if !defined(__MWERKS__)
{indent}{type} : 0; /* host: CodeWarrior gives the bit-fields above their whole {type} */
#endif
"""


def fix(sites):
    """Insert the host-only zero-width bit-field before each member."""
    by_file = collections.defaultdict(dict)
    for path, line, type_ in sites:
        by_file[path][line] = type_
    done = 0
    for path, lines in sorted(by_file.items()):
        text = open(path, encoding="utf-8").read().split("\n")
        for line in sorted(lines, reverse=True):
            member = text[line - 1]
            if line >= 2 and text[line - 2].strip() == "#endif" and ": 0;" in text[line - 3]:
                continue
            indent = member[:len(member) - len(member.lstrip())]
            block = FIX.format(indent=indent, type=lines[line]).rstrip("\n").split("\n")
            text[line - 1:line - 1] = block
            done += 1
        open(path, "w", encoding="utf-8").write("\n".join(text))
    return done


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    ap.add_argument("-j", "--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--fix", action="store_true",
                    help="insert a host-only zero-width bit-field before each member found")
    args = ap.parse_args()
    units = eu_units.units()
    hits = collections.defaultdict(set)
    sites = set()
    with cf.ThreadPoolExecutor(args.jobs) as pool:
        for unit, found in pool.map(scan_unit, units):
            for key, name, at, want, type_, path, line in found:
                hits[(key, name, at, want)].add(unit)
                if path and line:
                    sites.add((path, line, type_))
    for (key, name, at, want), us in sorted(hits.items()):
        print("%s: '%s' at 0x%x, CodeWarrior 0x%x (%d unit(s), e.g. %s)"
              % (key, name, at, want, len(us), sorted(us)[0]))
    print("%d structure member(s)" % len(hits))
    if args.fix:
        print("%d place(s) fixed" % fix(sites))


if __name__ == "__main__":
    main()
