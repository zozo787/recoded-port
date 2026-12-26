#!/usr/bin/env python3
"""Compile every kept EU unit for i686 and link the game into one static executable.

    python tools/host_build.py [--relink] [-j N]

Needs Clang, ld.lld and a 32-bit libgcc (Debian/Ubuntu: lib32gcc-13-dev).
hw_inventory.py lists the assembly bodies, which src/console/ replaces.

What the DS toolchain provides is reproduced here:
- `// redefine-sym old=new` lines rename symbols in the object, as
  eu/tools/_run_mwcc.py does;
- a unit marked `/* shared-bss */` or `/* shared-data */` turns the globals it
  defines in .bss (or .data) into references, as eu/tools/share_bss.py does;
- storage the DS lays out from symbols.txt alone (no compiled unit defines it)
  is generated in one block per module and section, at the DS offsets, so a
  structure and the names of its fields stay the same bytes;
- symbols that exist only as DS addresses or linker output are defined as
  absolute values or as addresses in kh_ds_space;
- a function no compiled unit or host file defines becomes a placeholder that
  reports the call (src/console/runtime.c, kh_placeholder) and returns 0.

Output: build/host32/kh_eu.elf and build/reports/HOST_BUILD.md.
With --relink, game objects are reused; only changed units and console are
recompiled.
"""
import argparse
import collections
import concurrent.futures as cf
import hashlib
import json
import os
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import eu_units  # noqa: E402
import prepare  # noqa: E402

ROOT, GAME = eu_units.ROOT, eu_units.GAME
EU = eu_units.EU
OUT = eu_units.BUILD / "host32"
OBJ = OUT / "obj"
GEN = OUT / "gen"
HOST = ROOT / "src/console"
DOC = eu_units.BUILD / "reports" / "HOST_BUILD.md"
CONFIG = EU / "config" / "arm9"
TARGET = "i686-linux-gnu"

CFLAGS = [
    "--target=" + TARGET, "-c", "-O1", "-g", "-fno-pic", "-fno-pie",
    "-fno-stack-protector", "-fno-strict-aliasing", "-fwrapv",
    "-fno-delete-null-pointer-checks", "-fno-builtin", "-ffreestanding",
    "-fsigned-char", "-fno-short-enums", "-fno-common", "-fms-extensions",
    "-fdeclspec", "-fgnu89-inline", "-fno-asynchronous-unwind-tables", "-mno-sse", "-mstackrealign",
    "-fdata-sections", "-fno-omit-frame-pointer",
    "-w", "-Wno-error", "-Wno-int-conversion", "-Wno-implicit-function-declaration",
    "-Wno-incompatible-function-pointer-types", "-Wno-return-type",
    "-Wno-incompatible-pointer-types", "-DKH_HOST=1", "-include", str(HOST / "kh_hw.h"),
]
REDEFINE = re.compile(r"^// redefine-sym (\w+)=(\w+)\s*$", re.M)
SYMBOL_LINE = re.compile(r"^(\S+)\s+kind:(\w+)(?:\(([^)]*)\))?\s+addr:0x([0-9a-fA-F]+)")


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


# ---------------------------------------------------------------------------
# Units


ARM_CONTROL = re.compile(r"\b(?:__builtin_arm_\w+|__swp|__clz)\s*\(")


def arm_control(unit):
    """Units that read or write ARM processor state (CP15, CPSR, SWP)."""
    paths = [EU / unit]
    text = (EU / unit).read_text(encoding="utf-8", errors="replace")
    shared = eu_units.SHARED_INCLUDE.search(text)
    if shared:
        paths.append(GAME / shared.group(1))
    for p in paths:
        try:
            body = re.sub(r"/\*.*?\*/|//[^\n]*", "", p.read_text(encoding="utf-8", errors="replace"), flags=re.S)
        except OSError:
            continue
        if ARM_CONTROL.search(body):
            return True
    return False


HOST_ASM = re.compile(r"\b(?:asm|__asm|__asm__)\b")


def host_view_has_asm(unit):
    """Whether a unit still holds assembly once the CodeWarrior branch is gone."""
    r = run(["clang", "-E", "-P", "-x", "c", "-DKH_HOST=1", "-include", str(HOST / "kh_hw.h"),
             *eu_units.include_flags(unit), str(EU / unit)], cwd=EU)
    return r.returncode != 0 or bool(HOST_ASM.search(r.stdout))


def not_kept_reason(unit, asm_units):
    lower = unit.lower()
    if "ov104" in lower or "dsprot" in lower:
        return "DS Protect"
    if eu_units.is_asm_file(unit):
        return "assembly file"
    if unit in asm_units:
        return "assembly body"
    if arm_control(unit):
        return "ARM processor control"
    return None


def object_path(unit):
    return OBJ / (unit + ".o")


def source_digest(unit):
    """Digest of the unit and everything it includes (from clang -M at compile time)."""
    dep = object_path(unit).with_suffix(".o.d")
    h = hashlib.sha1()
    paths = [EU / unit]
    if dep.exists():
        text = dep.read_text().replace("\\\n", " ")
        paths = [Path(p) for p in text.split(":", 1)[1].split()]
    for p in paths:
        try:
            h.update(p.read_bytes())
        except OSError:
            h.update(b"missing")
    h.update(" ".join(CFLAGS).encode())
    return h.hexdigest()


def compile_unit(unit):
    out = object_path(unit)
    out.parent.mkdir(parents=True, exist_ok=True)
    lang = ["-x", "c++", "-std=gnu++98", "-fno-exceptions", "-fno-rtti"] if eu_units.is_cxx(unit) \
        else ["-x", "c", "-std=gnu99"]
    flags = [f for f in CFLAGS if not (eu_units.is_cxx(unit) and f == "-fgnu89-inline")]
    cmd = ["clang", *flags, *lang, *eu_units.include_flags(unit),
           "-MD", "-MF", str(out) + ".d", "-o", str(out), str(EU / unit)]
    r = run(cmd, cwd=EU)
    if r.returncode:
        return unit, r.stderr
    text = (EU / unit).read_text(encoding="utf-8", errors="replace")
    # A wrapper's marker lines may sit in the shared source it includes.
    shared = eu_units.SHARED_INCLUDE.search(text)
    if shared and (GAME / shared.group(1)).is_file():
        text += (GAME / shared.group(1)).read_text(encoding="utf-8", errors="replace")
    renames = REDEFINE.findall(text)
    if renames:
        args = ["llvm-objcopy"]
        for old, new in renames:
            args += ["--redefine-sym", "%s=%s" % (old, new)]
        run(args + [str(out)], check=True)
    shared_sections = [s for marker, s in (("/* shared-bss */", ".bss"), ("/* shared-data */", ".data"))
                       if marker in text]
    if shared_sections:
        share_globals(out, shared_sections)
    (out.parent / (out.name + ".digest")).write_text(source_digest(unit))
    return unit, None


def defined_globals(obj, sections):
    """Global symbols an object defines in the given sections (prefix match)."""
    r = run(["llvm-readelf", "-sW", str(obj)], check=True)
    shdr = run(["llvm-readelf", "-SW", str(obj)], check=True).stdout
    names = {}
    for m in re.finditer(r"^\s*\[\s*(\d+)\]\s+(\S+)", shdr, re.M):
        names[int(m.group(1))] = m.group(2)
    out = []
    for line in r.stdout.splitlines():
        parts = line.split()
        if len(parts) < 8 or not parts[0].rstrip(":").isdigit():
            continue
        bind, ndx, name = parts[4], parts[6], parts[7]
        if bind != "GLOBAL" or not ndx.isdigit():
            continue
        sec = names.get(int(ndx), "")
        if any(sec == s or sec.startswith(s + ".") for s in sections):
            out.append(name)
    return out


def share_globals(obj, sections):
    """Make the globals an object defines in .bss/.data references instead.

    The host counterpart of eu/tools/share_bss.py: the module's storage block
    (generated from symbols.txt) defines them once for the whole program.
    Objects whose copies would be removed are only weakened here; the link
    keeps the module block's definition, which is strong.
    """
    names = defined_globals(obj, sections)
    if names:
        args = ["llvm-objcopy"]
        for n in names:
            args += ["--weaken-symbol", n]
        run(args + [str(obj)], check=True)


# ---------------------------------------------------------------------------
# DS symbols


def read_symbols():
    """name -> (module, kind, attrs, address) for every module's symbols.txt."""
    out = {}
    for path in sorted(CONFIG.rglob("symbols.txt")):
        rel = path.parent.relative_to(CONFIG)
        module = "main" if rel == Path(".") else rel.parts[-1]
        for line in path.read_text(encoding="utf-8").splitlines():
            m = SYMBOL_LINE.match(line)
            if m:
                out.setdefault(m.group(1), (module, m.group(2), m.group(3) or "", int(m.group(4), 16)))
    return out


def module_sections():
    """module -> list of (section, start, end) from each delinks.txt header."""
    out = {}
    for path in sorted(CONFIG.rglob("delinks.txt")):
        rel = path.parent.relative_to(CONFIG)
        module = "main" if rel == Path(".") else rel.parts[-1]
        secs = []
        for line in path.read_text(encoding="utf-8").splitlines():
            if not line.startswith("    ."):
                if secs:
                    break
                continue
            m = re.match(r"\s+(\S+)\s+start:0x([0-9a-f]+)\s+end:0x([0-9a-f]+)", line)
            if m:
                secs.append((m.group(1), int(m.group(2), 16), int(m.group(3), 16)))
        out[module] = secs
    return out


def configure_absolute_symbols():
    """ABSOLUTE_SYMBOLS of eu/tools/configure.py, read without importing it."""
    text = (EU / "tools" / "configure.py").read_text(encoding="utf-8")
    block = text[text.index("ABSOLUTE_SYMBOLS = {"):]
    block = block[:block.index("\n}\n")]
    return {m.group(1): int(m.group(2), 0)
            for m in re.finditer(r'"(\w+)":\s*(0x[0-9A-Fa-f]+|\d+)', block)}


def is_ds_address(value):
    return 0x01FF8000 <= value < 0x08000000


# ---------------------------------------------------------------------------
# Link


def nm_defined_undefined(objs):
    defined = collections.defaultdict(list)
    undefined = collections.defaultdict(list)
    weak = set()
    chunks = [objs[i:i + 400] for i in range(0, len(objs), 400)]

    def nm(chunk):
        return run(["llvm-nm", "-A", "--no-sort", *map(str, chunk)], check=True).stdout

    with cf.ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        for text in pool.map(nm, chunks):
            for line in text.splitlines():
                path, _, rest = line.rpartition(": ")
                parts = rest.split()
                if len(parts) == 2:
                    kind, name = parts
                    if kind == "U":
                        undefined[name].append(path)
                elif len(parts) == 3:
                    _, kind, name = parts
                    if kind in "TDBRCVWtdbrvw":
                        if kind in "TDBRC":
                            defined[name].append(path)
                        elif kind in "VW":
                            weak.add(name)
                            defined.setdefault(name, [])
    return defined, undefined, weak


def place_dtcm(dtcm_units, symbols):
    """Move the data TCM's variables to their DS addresses in kh_ds_space.

    The SDK reaches the data TCM both by name and from its base address (the IRQ
    table, the interrupt check word at its top), so its variables must be the
    bytes of kh_ds_space at 0x027E0000. Each global a dtcm unit defines is
    renamed kh_dtcm_init_<name> (its initial value) and <name> is defined at its
    DS address. boot.c copies the initial values there, as the autoload does.
    Returns the generated C table and the linker definitions.
    """
    table, defsyms = [], []
    for unit in dtcm_units:
        obj = object_path(unit)
        r = run(["llvm-nm", "-S", "--defined-only", "--extern-only", str(obj)], check=True)
        renames = []
        for line in r.stdout.splitlines():
            parts = line.split()
            if len(parts) != 4:
                continue
            _, size, kind, name = parts
            if name.startswith("kh_dtcm_init_"):
                name = name[len("kh_dtcm_init_"):]
            else:
                renames += ["--redefine-sym", "%s=kh_dtcm_init_%s" % (name, name)]
            sym = symbols.get(name)
            if sym is None or sym[0] != "dtcm":
                raise SystemExit("dtcm symbol not in dtcm/symbols.txt: " + name)
            defsyms.append("%s = kh_ds_space + 0x%X;" % (name, kh_offset(sym[3])))
            if kind.upper() in ("D", "R"):
                table.append((name, int(size, 16)))
        if renames:
            run(["llvm-objcopy", *renames, str(obj)], check=True)
    return table, defsyms


def asm_equates():
    """`.equ name, value` aliases of the assembly data files the EU link includes."""
    out = {}
    for unit in eu_units.units():
        if not eu_units.is_asm_file(unit):
            continue
        text = (EU / unit).read_text(encoding="utf-8", errors="replace")
        for m in re.finditer(r"^\s*\.equ\s+(\w+)\s*,\s*(0x[0-9a-fA-F]+|\d+)", text, re.M):
            out[m.group(1)] = int(m.group(2), 0)
    return out


def lay_out_bss(objs, symbols):
    """Put every .bss variable symbols.txt places at its DS offset in its module.

    The SDK and the game read across neighbouring .bss variables (a view of one
    structure that runs into the next), which only works if they keep their DS
    order and spacing. Each strong .bss definition named in symbols.txt is made
    weak; generate_ds_glue then defines it inside its module's block.
    """
    chunks = [objs[i:i + 400] for i in range(0, len(objs), 400)]

    def nm(chunk):
        return run(["llvm-nm", "-A", "--defined-only", "--extern-only", *map(str, chunk)],
                   check=True).stdout

    by_object = collections.defaultdict(list)
    with cf.ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        for text in pool.map(nm, chunks):
            for line in text.splitlines():
                path, _, rest = line.rpartition(": ")
                parts = rest.split()
                if len(parts) == 3 and parts[1] == "B":
                    sym = symbols.get(parts[2])
                    if sym and sym[1] == "bss" and sym[0] != "dtcm":
                        by_object[path].append(parts[2])

    def weaken(item):
        path, names = item
        args = ["llvm-objcopy"]
        for n in names:
            args += ["--weaken-symbol", n]
        run(args + [path], check=True)

    with cf.ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        list(pool.map(weaken, by_object.items()))
    return sum(len(v) for v in by_object.values())


def lay_out_data(objs, symbols, sections):
    """Put every .data/.rodata variable symbols.txt places at its DS offset.

    The same reason as lay_out_bss: the game reads one variable as part of a
    larger structure that runs into its DS neighbours (InitTitleScreen reads
    three file-name strings as one table). Initialized data keeps its
    contents, so instead of a generated block, a linker-script fragment puts
    each variable's own input section (-fdata-sections) at its DS offset in an
    output section per module section. A variable whose host size would run
    into the next one stays where the linker puts it. The compiler keeps a
    variable set to zeros in .bss; its DS address says it belongs here (the
    battle camera's seventh path follows the table of the first six).

    Returns the placements, for the check after the link.
    """
    ranges = []  # (start, end, module, section)
    for module, secs in sections.items():
        if module in ("dtcm", "itcm"):
            continue
        for sec, start, end in secs:
            if sec in (".data", ".rodata") and end > start:
                ranges.append((start, end, module, sec))
    ranges.sort()
    import bisect
    starts = [r[0] for r in ranges]

    def range_of(addr, module):
        i = bisect.bisect_right(starts, addr) - 1
        while i >= 0 and ranges[i][0] <= addr:
            start, end, mod, sec = ranges[i]
            if mod == module and addr < end:
                return ranges[i]
            i -= 1
        return None

    chunks = [objs[i:i + 300] for i in range(0, len(objs), 300)]
    line_re = re.compile(r"^([0-9a-f]+)\s+(\S+)\s+O\s+(\.(?:data|rodata|bss)\.\S+)\s+([0-9a-f]+)\s+(\S+)$")

    def dump(chunk):
        return run(["llvm-objdump", "-t", *map(str, chunk)], check=True).stdout

    found = collections.defaultdict(list)  # name -> [(path, section, size)]
    with cf.ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        for text in pool.map(dump, chunks):
            path = None
            for line in text.splitlines():
                if line.endswith(":\tfile format elf32-i386") or line.endswith(": file format elf32-i386"):
                    path = line.split(":")[0]
                    continue
                m = line_re.match(line.strip())
                if m and path and "g" in m.group(2) and "w" not in m.group(2):
                    found[m.group(5)].append((path, m.group(3), int(m.group(4), 16)))

    groups = collections.defaultdict(list)
    for name, defs in found.items():
        sym = symbols.get(name)
        if not sym or sym[1] != "data" or len(defs) != 1:
            continue
        r = range_of(sym[3], sym[0])
        if r:
            groups[r].append((sym[3], name) + defs[0])

    # Read-only output sections follow .rodata and writable ones .data, so
    # that no page holds both.
    blocks = {"rodata": [], "data": []}
    placed = []
    for (start, end, module, sec), items in sorted(groups.items()):
        items.sort()
        base = start & ~31
        out = ".kh_%s_%s" % (module, sec[1:])
        body = []
        writable = False
        for i, (addr, name, path, isec, size) in enumerate(items):
            limit = items[i + 1][0] if i + 1 < len(items) else end
            if size > limit - addr:
                continue
            # KEEP: a neighbour read through an overrunning view has no
            # reference of its own.
            body.append('    . = ADDR(%s) + 0x%x; KEEP("%s"(%s))' % (out, addr - base, path, isec))
            placed.append((name, module + sec, addr - base))
            writable |= isec.startswith((".data.", ".bss."))
        if body:
            blocks["data" if writable else "rodata"] += ["  %s ALIGN(32) : {" % out] + body + ["  }"]
    lines = []
    for after, block in (("rodata", blocks["rodata"]), ("data", blocks["data"])):
        if block:
            lines += ["SECTIONS", "{"] + block + ["}", "INSERT AFTER .%s;" % after, ""]
    GEN.mkdir(parents=True, exist_ok=True)
    (GEN / "data_layout.ld").write_text("\n".join(lines))
    return placed


def check_data_layout(elf, placed):
    """Placements whose address in the linked program is not the DS offset."""
    r = run(["llvm-nm", "--defined-only", str(elf)], check=True)
    addr = {}
    for line in r.stdout.splitlines():
        parts = line.split()
        if len(parts) == 3:
            addr.setdefault(parts[2], int(parts[0], 16))
    shdr = run(["llvm-readelf", "-SW", str(elf)], check=True).stdout
    bases = {}
    for m in re.finditer(r"\]\s+\.kh_(\S+)_(data|rodata)\s+\S+\s+([0-9a-f]+)", shdr):
        bases[m.group(1) + "." + m.group(2)] = int(m.group(3), 16)
    wrong = []
    for name, key, offset in placed:
        if name in addr and key in bases and addr[name] - bases[key] != offset:
            wrong.append(name)
    return wrong


def host_sizes(objs):
    """name -> size of every strong data symbol the game objects define."""
    out = {}
    chunks = [objs[i:i + 400] for i in range(0, len(objs), 400)]

    def nm(chunk):
        return run(["llvm-nm", "-S", "--defined-only", "--extern-only", *map(str, chunk)],
                   check=True).stdout

    with cf.ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        for text in pool.map(nm, chunks):
            for line in text.splitlines():
                parts = line.split()
                if len(parts) == 4 and parts[2] in "DdBbRr":
                    out[parts[3]] = int(parts[1], 16)
    return out


def generate_ds_glue(undefined, defined, weak, symbols, sections, absolutes, dtcm, host_names,
                     sizes, equates):
    """Write gen/ds_glue.c, gen/ds_glue.ld; return a report dict."""
    GEN.mkdir(parents=True, exist_ok=True)
    dtcm_table, dtcm_defsyms = dtcm
    dtcm_names = {d.split(" = ")[0] for d in dtcm_defsyms}
    weak_only = set(n for n in weak if not defined.get(n))
    report = {"absolute": [], "ds_address": [], "storage": collections.Counter(),
              "interior": [], "placeholder": [], "unknown": []}
    defsyms = list(dtcm_defsyms)
    blocks = collections.defaultdict(dict)  # (module, section) -> name -> addr
    placeholders = []
    # Host objects that stand for DS storage, by DS address: aliases inside
    # them become the host object plus the same offset.
    # Overlays share DS addresses, so only objects of the same module count.
    containers = collections.defaultdict(list)
    for n in sizes:
        if n in symbols and symbols[n][1] != "function" and sizes[n] > 0 and n not in dtcm_names:
            containers[symbols[n][0]].append((symbols[n][3], sizes[n], n))
    for lst in containers.values():
        lst.sort()
    starts = {m: [c[0] for c in lst] for m, lst in containers.items()}
    import bisect

    def container_of(module, addr):
        for mod in ([module] if module is not None else list(containers)):
            lst = containers.get(mod, [])
            i = bisect.bisect_right(starts.get(mod, []), addr) - 1
            while i >= 0 and addr - lst[i][0] < 0x10000:
                a, size, name = lst[i]
                if a <= addr < a + size:
                    return name, addr - a
                i -= 1
        return None

    functions_at = {}
    for n, (mod, k, _, a) in symbols.items():
        if k == "function" and defined.get(n):
            functions_at.setdefault((mod, a & ~1), n)
    for name in sorted(set(undefined) | weak_only):
        if name in dtcm_names or name in host_names or name in ("kh_dtcm_autoload", "kh_ds_code_table", "kh_ds_code_count"):
            continue
        is_weak = name in weak_only and name not in undefined
        if name in absolutes and not is_ds_address(absolutes[name]):
            defsyms.append("%s = 0x%X;" % (name, absolutes[name]))
            report["absolute"].append(name)
            continue
        m = re.match(r"^(?:OVERLAY_(\d+)_ID|OverlayId(\d+)(?:_\w+)?)$", name)
        if m:
            defsyms.append("%s = %d;" % (name, int(m.group(1) or m.group(2))))
            report["absolute"].append(name)
            continue
        sym = symbols.get(name)
        if sym is None and name in equates:
            sym = (None, "data", "", equates[name])
        if sym is None and name in absolutes:
            sym = (None, "data", "", absolutes[name])
        if sym is None:
            m = re.match(r"^(?:data|func|eu_data|eu_func)_(?:(ov\d+|itcm|dtcm)_)?([0-9a-fA-F]{8})$", name)
            if m:
                sym = (m.group(1) or "main", "function" if "func" in name else "data", "",
                       int(m.group(2), 16))
        if sym is None:
            if not is_weak:
                report["unknown"].append(name)
                placeholders.append(name)
            continue
        module, kind, attrs, addr = sym
        if kind == "label":
            # A code label: the function that starts there, else a placeholder.
            target = functions_at.get((module, addr & ~1))
            if target:
                defsyms.append("%s = %s;" % (name, target))
                report["interior"].append(name)
                continue
            kind = "function"
        if kind == "function":
            if not is_weak:
                placeholders.append(name)
                report["placeholder"].append(name)
            continue
        if 0x027E0000 <= addr < 0x027E4000:
            # The data TCM is kh_ds_space itself (see place_dtcm).
            defsyms.append("%s = kh_ds_space + 0x%X;" % (name, kh_offset(addr)))
            report["ds_address"].append(name)
            continue
        inside = container_of(module, addr)
        if inside:
            defsyms.append("%s = %s + 0x%X;" % (name, inside[0], inside[1]))
            report["interior"].append(name)
            continue
        section = None
        for mod, secs in sections.items():
            if module is not None and mod != module:
                continue
            for sec, start, end in secs:
                if start <= addr < end or (addr == end and sec == ".bss"):
                    section, module = sec, mod
                    break
            if section:
                break
        if section is None:
            if is_ds_address(addr):
                defsyms.append("%s = kh_ds_space + 0x%X;" % (name, kh_offset(addr)))
                report["ds_address"].append(name)
            continue
        blocks[(module, section)][name] = addr
        report["storage"][module + section] += 1

    lines = ["/* Generated by tools/host_build.py. Do not edit. */",
             "extern int kh_placeholder(const char *name);", "",
             "/* Initial values of the data TCM, copied to their DS addresses at boot. */"]
    for name, size in dtcm_table:
        lines.append("extern unsigned char %s[], kh_dtcm_init_%s[];" % (name, name))
    lines.append("const struct { void *dst; const void *src; unsigned size; } kh_dtcm_autoload[] = {")
    for name, size in dtcm_table:
        lines.append("    { %s, kh_dtcm_init_%s, 0x%X }," % (name, name, size))
    lines += ["    { 0, 0, 0 }", "};", ""]
    for name in sorted(set(placeholders)):
        lines.append("int %s(void) { return kh_placeholder(\"%s\"); }" % (name, name))
    lines.append("")
    for (module, section), names in sorted(blocks.items()):
        # The whole section, so that views running past a variable stay inside.
        bounds = [(a, b) for sec, a, b in sections.get(module, []) if sec == section]
        start = min([bounds[0][0]] if bounds else [] + [min(names.values())])
        start = min(start, min(names.values()))
        end = max([bounds[0][1]] if bounds else [] + [max(names.values())])
        end = max(end, max(names.values()))
        size = end - start + 0x100
        block = "kh_block_%s_%s" % (module, section.strip(".").replace(".", "_"))
        lines.append("unsigned char %s[0x%X] __attribute__((aligned(32)));" % (block, size))
        for name, addr in sorted(names.items(), key=lambda kv: kv[1]):
            defsyms.append("%s = %s + 0x%X;" % (name, block, addr - start))
    # DS code address -> host function, for tables the game reads from the
    # ROM (overlay static initialisers) and calls through.
    code = []
    for name, (module, kind, attrs, addr) in symbols.items():
        if kind == "function" and defined.get(name) and name not in dtcm_names:
            code.append((module_index(module), addr & ~1, name))
    code.sort()
    for _, _, name in code:
        lines.append("extern char %s[];" % name)
    lines.append("const struct { int module; unsigned addr; void *fn; } kh_ds_code_table[] = {")
    for mod, addr, name in code:
        lines.append("    { %d, 0x%08X, %s }," % (mod, addr, name))
    lines += ["};", "const unsigned kh_ds_code_count = %d;" % len(code)]
    (GEN / "ds_glue.c").write_text("\n".join(lines) + "\n")
    (GEN / "ds_glue.ld").write_text("\n".join(defsyms) + "\n")
    return report


DISPATCH = "kh_loaded_"  # prefix of a call that goes to the loaded overlay's function
RELOC_CHOICE = re.compile(r"from:0x([0-9a-f]+) kind:(\S*call\S*) to:0x([0-9a-f]+) .*module:overlays\(([\d,]+)\)")


def dispatch_overlay_calls(objs, defined, undefined, symbols):
    """Send a call that several overlays can answer to the one loaded.

    Overlays share addresses: `bl 0x020c5d30` in overlay 39 reaches overlay
    75, 76, 77... whichever the menu loaded. relocs.txt lists the candidates
    (module:overlays(75,76,77)); the C source can name only one. In the
    caller's object the name becomes kh_loaded_<name>, a stub that asks
    host/overlay.c which overlay holds the address. Returns the stubs,
    name -> address."""
    functions = collections.defaultdict(list)  # module -> sorted (address, name)
    at = collections.defaultdict(dict)
    for name, (module, kind, _, addr) in symbols.items():
        if kind == "function":
            functions[module].append((addr & ~1, name))
            at[module][addr & ~1] = name
    for lst in functions.values():
        lst.sort()
    import bisect
    wanted = collections.defaultdict(set)  # object -> names to send through a stub
    for path in sorted(CONFIG.rglob("relocs.txt")):
        rel = path.parent.relative_to(CONFIG)
        module = "main" if rel == Path(".") else rel.parts[-1]
        for line in path.read_text(encoding="utf-8").splitlines():
            m = RELOC_CHOICE.match(line)
            if not m:
                continue
            target = int(m.group(3), 16) & ~1
            names = [at["ov%03d" % int(o)].get(target) for o in m.group(4).split(",")]
            names = [n for n in names if n]
            if len(names) < 2 or not functions[module]:
                continue
            i = bisect.bisect_right(functions[module], (int(m.group(1), 16), "~")) - 1
            for obj in defined.get(functions[module][i][1], []) if i >= 0 else []:
                wanted[obj].update(names)
    stubs, changed = {}, 0
    for obj in map(str, objs):
        args = []
        for name in sorted(wanted.get(obj, ())):
            stub = DISPATCH + name
            if obj in undefined.get(name, ()):
                args += ["--redefine-sym", "%s=%s" % (name, stub)]
            if args or obj in undefined.get(stub, ()):
                stubs[name] = symbols[name][3] & ~1
        if args:
            run(["llvm-objcopy", *args, obj], check=True)
            changed += 1
    return stubs


def dispatch_stubs(stubs):
    """C source of the stubs dispatch_overlay_calls returned."""
    lines = ["/* Generated by tools/host_build.py. Do not edit. */", "__asm__("]
    for name, addr in sorted(stubs.items()):
        stub = DISPATCH + name
        lines += ['    ".section .text.%s,\\"ax\\",@progbits\\n.globl %s\\n%s:\\n"' % (stub, stub, stub),
                  '    "pushl $%s\\npushl $0x%08x\\njmp kh_overlay_dispatch\\n"' % (name, addr)]
    return "\n".join(lines + ['    ".previous\\n");']) + "\n"


def module_index(module):
    """Overlay number, or -1 for the main module and -2/-3 for ITCM/DTCM."""
    if module.startswith("ov"):
        return int(module[2:])
    return {"main": -1, "itcm": -2, "dtcm": -3}.get(module, -4)


def kh_offset(addr):
    if 0x02000000 <= addr < 0x03000000 and not (0x027E0000 <= addr < 0x027E4000):
        return addr & 0x3FFFFF
    return addr - 0x02000000


def compile_host(extra_c):
    objs = []
    sources = sorted(HOST.glob("*.c")) + list(extra_c)
    for src in sources:
        out = OUT / "host" / (src.stem + ".o")
        out.parent.mkdir(parents=True, exist_ok=True)
        # The shell's own code (the 3D renderer above all) at -O2; -O1 is for
        # compiling the game's twelve thousand units quickly.
        cmd = ["clang", *[("-O2" if f == "-O1" else f) for f in CFLAGS if f not in ("-w",)],
               "-x", "c", "-std=gnu99",
               "-I", str(HOST), "-I", str(GAME / "include"), "-I", str(EU),
               "-Wno-unused-parameter", "-o", str(out), str(src)]
        r = run(cmd)
        if r.returncode:
            raise SystemExit("host file failed: %s\n%s" % (src, r.stderr))
        objs.append(out)
    return objs


def libgcc():
    for cand in sorted(Path("/usr/lib/gcc/x86_64-linux-gnu").glob("*/32/libgcc.a")):
        return cand
    r = run(["gcc", "-m32", "-print-libgcc-file-name"])
    if r.returncode == 0 and Path(r.stdout.strip()).exists():
        return Path(r.stdout.strip())
    raise SystemExit("32-bit libgcc not found (install lib32gcc-13-dev)")


DUP = re.compile(r"duplicate symbol: (\S+)\n((?:>>> .*\n)+)")
DUP_AT = re.compile(r">>> defined at (\S+?):(\d+) \((\S+?):\d+\)\n>>>\s+(\S+?\.o):")


def weaken_inline_duplicates(stderr):
    """Make weak every copy of an `inline` function that several units define.

    With -fgnu89-inline (CodeWarrior's semantics: an inline function also has
    an external definition), a header's inline function is defined by every
    unit that includes it; the DS linker keeps one. A duplicate whose source
    line does not say `inline` is left for the link to report.
    """
    by_object = collections.defaultdict(set)
    for name, block in DUP.findall(stderr + "\n"):
        sites = DUP_AT.findall(block)
        ok = bool(sites)
        for _, line, path, _ in sites:
            try:
                full = Path(path) if Path(path).is_absolute() else EU / path
                lines = full.read_text(encoding="utf-8", errors="replace").splitlines()
                window = " ".join(lines[max(0, int(line) - 3):int(line)])
            except OSError:
                window = ""
            if "inline" not in window:
                ok = False
        if ok:
            for _, _, _, obj in sites:
                by_object[obj].add(name)
    for obj, names in by_object.items():
        args = ["llvm-objcopy"]
        for n in sorted(names):
            args += ["--weaken-symbol", n]
        run(args + [obj], check=True)
    return len({n for v in by_object.values() for n in v})


SRET_THUNK = re.compile(r"^kh_sret_(nopop|pop)_(\w+)$")
DIE = re.compile(r"^0x([0-9a-f]+):( +)DW_TAG_(\w+)")
ATTR = re.compile(r"^\s+DW_AT_(\w+)\s+\((.*)\)\s*$")


def find_sret_mismatches(elf, objects_by_source):
    """Calls whose declaration and definition disagree on returning a structure.

    On ARM a function returning a structure takes the result's address as a
    hidden first argument, exactly like `void f(T *out, ...)`, and the game's
    sources use both forms for the same function. On i386 the callee of a
    structure-returning function pops that hidden pointer (`ret $4`), so
    such a pair leaves the caller's stack four bytes off. The DWARF of the
    first link gives, per unit, the declarations of the functions it calls
    and, per function, its definition. Returns {object: {name: kind}} where
    kind is "nopop" (the callee pops, the caller does not expect it) or "pop".
    """
    r = subprocess.Popen(["llvm-dwarfdump", "--debug-info", str(elf)], stdout=subprocess.PIPE,
                         text=True, errors="replace", bufsize=1 << 20)
    types = {}        # offset -> (tag, referenced type offset or None)
    defs = {}         # symbol -> returns a structure (None if units disagree)
    decls = []        # (unit source, symbol, return type offset or None)
    cu = None
    cur = None

    def flush(d):
        if d is None:
            return
        tag, depth, a = d["tag"], d["depth"], d["attrs"]
        ref = a.get("type")
        if tag in ("structure_type", "union_type", "class_type", "typedef", "const_type",
                   "volatile_type"):
            types[d["off"]] = (tag, ref)
        if tag == "subprogram" and depth == 1 and a.get("external"):
            name = a.get("linkage_name") or a.get("name")
            if not name:
                return
            if a.get("regs"):
                ref = None
            if a.get("declaration"):
                decls.append((cu, name, ref))
            elif a.get("low_pc"):
                defs_pending.append((name, ref))

    defs_pending = []
    for line in r.stdout:
        m = DIE.match(line)
        if m:
            flush(cur)
            cur = {"off": int(m.group(1), 16), "depth": (len(m.group(2)) - 1) // 2,
                   "tag": m.group(3), "attrs": {}}
            continue
        if cur is None:
            continue
        m = ATTR.match(line)
        if not m:
            continue
        key, val = m.group(1), m.group(2)
        if key == "type":
            cur["attrs"]["type"] = int(val.split()[0], 16)
        elif key in ("name", "linkage_name"):
            cur["attrs"][key] = val.strip('"')
            if cur["tag"] == "compile_unit" and key == "name":
                cu = cur["attrs"]["name"]
        elif key == "calling_convention":
            # swiftcall stands for value_in_regs: no hidden pointer.
            cur["attrs"]["regs"] = True
        elif key in ("declaration", "external"):
            cur["attrs"][key] = val == "true"
        elif key == "low_pc":
            cur["attrs"]["low_pc"] = True
    flush(cur)
    r.wait()

    def is_struct(off, depth=0):
        while off is not None and depth < 16:
            t = types.get(off)
            if t is None:
                return False
            if t[0] in ("structure_type", "union_type", "class_type"):
                return True
            off, depth = t[1], depth + 1
        return False

    for name, ref in defs_pending:
        v = is_struct(ref)
        if name in defs and defs[name] != v:
            defs[name] = None
        else:
            defs.setdefault(name, v)
    found = collections.defaultdict(dict)
    for unit, name, ref in decls:
        d = defs.get(name)
        obj = objects_by_source.get(unit)
        if d is None or obj is None:
            continue
        v = is_struct(ref)
        if v != d:
            found[obj][name] = "nopop" if d else "pop"
    return found


def sret_thunks(names):
    """Assembly for kh_sret_<kind>_<name>: the arguments (hidden pointer
    included) are copied to a new frame, the callee is called, and the
    thunk returns with the convention its caller expects."""
    out = ["/* Generated by tools/host_build.py. Do not edit. */", "__asm__("]
    for thunk in sorted(names):
        kind, name = SRET_THUNK.match(thunk).groups()
        out += ['    ".text\\n.globl %s\\n.type %s,@function\\n%s:\\n"' % (thunk, thunk, thunk),
                '    "  push %%ebp\\n  mov %%esp, %%ebp\\n  push %%esi\\n  push %%edi\\n"',
                '    "  sub $128, %%esp\\n  lea 8(%%ebp), %%esi\\n  mov %%esp, %%edi\\n"',
                '    "  mov $32, %%ecx\\n  cld\\n  rep movsl\\n  call %s\\n"' % name]
        if kind == "pop":
            out.append('    "  mov 8(%%ebp), %%eax\\n"')
        out.append('    "  lea -8(%%ebp), %%esp\\n  pop %%edi\\n  pop %%esi\\n  pop %%ebp\\n  ret%s\\n"'
                   % (" $4" if kind == "pop" else ""))
    out.append(");")
    return "\n".join(out).replace("%%", "%") + "\n"


IO_PAGE_OFFSET = 0x02000000   # DS 0x04000000 in kh_ds_space
IO_ALIAS_OFFSET = 0x02400000  # DS 0x04400000: host.h KH_IO_ALIAS
STUB_AREA = 262144            # bytes reserved by host/io.c (kh_io_stubs)
OVERLAY_RESET_ENTRIES = 8192    # entries of kh_overlay_reset_table (host/overlay.c)
OVERLAY_RESET_SAVED = 0x80000  # bytes of kh_overlay_saved (host/overlay.c)
# Instructions with a fixed-address memory operand that the stubs can run on
# the alias: the operand is read, and also written when it is the last (AT&T)
# operand of one that writes. No stack or control flow.
IO_READS = re.compile(r"^(?:cmp|test|bt|imul|mul|div|idiv)[bwl]?$")
IO_ACCESSES = re.compile(r"^(?:mov[bwl]?|movz[bw][wl]|movs[bw][wl]|and[bwl]?|or[bwl]?|xor[bwl]?|"
                         r"add[bwl]?|sub[bwl]?|inc[bwl]?|dec[bwl]?|not[bwl]?|neg[bwl]?|"
                         r"cmp[bwl]?|test[bwl]?|bt[bwl]?|imul[bwl]?)$")


def elf_symbol(elf, name):
    r = run(["llvm-nm", str(elf)], check=True)
    m = re.search(r"^([0-9a-f]+) \w %s$" % re.escape(name), r.stdout, re.M)
    return int(m.group(1), 16) if m else None


def elf_text_sections(data):
    """(vaddr, file offset, size) of the executable sections of an ELF32 file."""
    import struct
    shoff, = struct.unpack_from("<I", data, 0x20)
    shentsize, shnum = struct.unpack_from("<HH", data, 0x2E)
    out = []
    for i in range(shnum):
        _, kind, flags, addr, off, size = struct.unpack_from("<IIIIII", data, shoff + i * shentsize)
        if kind == 1 and flags & 4:
            out.append((addr, off, size))
    return out


def patch_io_accesses(elf):
    """Turn the game's fixed-address accesses to the I/O page into calls
    instead of stops (host/io.c).

    Each instruction whose memory operand is a fixed address in the page
    becomes a call to a generated stub, padded with nops. The stub saves the
    flags and scratch registers, calls kh_io_stub_before(size, address),
    restores them, runs a copy of the instruction with its operand moved to
    the page's alias (KH_IO_ALIAS, mapped at a fixed address), and for a write
    calls kh_io_stub_after the same way. Returns the number of sites."""
    import struct
    base = elf_symbol(elf, "kh_ds_space")
    stubs = elf_symbol(elf, "kh_io_stubs")
    before_fn = elf_symbol(elf, "kh_io_stub_before")
    after_fn = elf_symbol(elf, "kh_io_stub_after")
    if None in (base, stubs, before_fn, after_fn):
        return 0
    lo, hi = base + IO_PAGE_OFFSET, base + IO_PAGE_OFFSET + 0x1000
    alias = base + IO_ALIAS_OFFSET
    data = bytearray(Path(elf).read_bytes())
    sections = elf_text_sections(data)

    def file_off(addr):
        for a, o, n in sections:
            if a <= addr < a + n:
                return o + addr - a
        raise ValueError(hex(addr))

    dis = run(["objdump", "-d", "-w", "--section=.text", str(elf)], check=True).stdout
    line_re = re.compile(r"^\s*([0-9a-f]+):\t((?:[0-9a-f]{2} )+)\s*\t(\S+)\s*(.*)$")
    abs_re = re.compile(r"(?<![\w(%])0x([0-9a-f]+)(?![\w(])")
    code = bytearray()
    sites = 0

    def hook(at, fn, size, ds):
        s = bytearray(b"\x9c\x50\x51\x52")                      # pushfl; push eax, ecx, edx
        s += b"\x68" + struct.pack("<I", ds) + b"\x68" + struct.pack("<I", size)
        s += b"\xe8" + struct.pack("<i", fn - (at + len(s) + 5)) + b"\x83\xc4\x08"
        s += b"\x5a\x59\x58\x9d"                                # pop edx, ecx, eax; popfl
        return s

    for line in dis.splitlines():
        m = line_re.match(line)
        if not m:
            continue
        addr = int(m.group(1), 16)
        if stubs <= addr < stubs + STUB_AREA:
            continue
        mnem, ops = m.group(3), m.group(4).split("#")[0].strip()
        if not IO_ACCESSES.match(mnem):
            continue
        b = bytes(int(x, 16) for x in m.group(2).split())
        operands = [o for o in re.split(r",(?![^(]*\))", ops) if o]
        mem = [i for i, o in enumerate(operands) if abs_re.fullmatch(o.strip())]
        if len(mem) != 1:
            continue
        disp = int(abs_re.fullmatch(operands[mem[0]].strip()).group(1), 16)
        if not lo <= disp < hi:
            continue
        raw = struct.pack("<I", disp)
        if b.count(raw) != 1 or len(b) < 5:
            continue
        size = {"b": 1, "w": 2, "l": 4}.get(mnem[-1], 4)
        if mnem.startswith(("movz", "movs")):
            size = 1 if mnem[4] == "b" else 2
        elif mnem in ("mov", "and", "or", "xor", "add", "sub", "cmp", "test", "imul"):
            reg = [o for o in operands if o.strip().startswith("%")]
            size = 1 if reg and reg[0].strip()[2:3] in ("l", "h") and len(reg[0].strip()) == 3 else \
                   2 if reg and len(reg[0].strip()) == 3 else 4
        if disp + size > hi:
            continue
        writes = mem[0] == len(operands) - 1 and not IO_READS.match(mnem) \
            and not (mnem.startswith("imul") and len(operands) > 1)
        ds = 0x04000000 + disp - lo
        at = stubs + len(code)
        st = hook(at, before_fn, size, ds)
        st += b.replace(raw, struct.pack("<I", alias + disp - lo))
        if writes:
            st += hook(at + len(st), after_fn, size, ds)
        st += b"\xc3"
        if len(code) + len(st) > STUB_AREA:
            print("[host] I/O stub area full; %d site(s) patched" % sites)
            break
        code += st
        o = file_off(addr)
        data[o:o + len(b)] = b"\xe8" + struct.pack("<i", at - (addr + 5)) + b"\x90" * (len(b) - 5)
        sites += 1
    o = file_off(stubs)
    data[o:o + len(code)] = code
    Path(elf).write_bytes(bytes(data))
    return sites


OVERLAY_OBJECT = re.compile(r"/host32/obj/src/(?:overlays/)?(ov\d{3})/")
MAP_OUTPUT = re.compile(r"^([0-9a-f]+) [0-9a-f]+ +([0-9a-f]+) +\d+ (\S+)$")
MAP_INPUT = re.compile(r"^([0-9a-f]+) [0-9a-f]+ +([0-9a-f]+) +\d+ +(\S+):\((\S+)\)$")


def elf_alloc_sections(data):
    """(vaddr, file offset, size) of the allocated sections with file contents."""
    import struct
    shoff, = struct.unpack_from("<I", data, 0x20)
    shentsize, shnum = struct.unpack_from("<HH", data, 0x2E)
    out = []
    for i in range(shnum):
        _, kind, flags, addr, off, size = struct.unpack_from("<IIIIII", data, shoff + i * shentsize)
        if kind == 1 and flags & 2:
            out.append((addr, off, size))
    return out


def patch_overlay_reset(elf, map_path, symbols):
    """Write the table host/overlay.c resets an overlay's variables from.

    On the DS each load of an overlay reads its .data from the ROM and clears
    its .bss. The host's copies of an overlay's variables are in its
    .kh_ovNNN_data section (placed at DS offsets), in the plain .data and .bss
    of its units, and in its storage blocks (kh_block_ovNNN_*). The link map
    gives where each input section went; a variable symbols.txt names counts
    for the module it names, any other for the module of its unit. Each entry
    is (overlay, kind, address, size): kind 0 is restored from a copy taken
    at boot, kind 1 cleared. Returns (entries, bytes of data kept)."""
    import struct
    entries = collections.defaultdict(list)  # (module, kind) -> [(addr, size)]
    out = None
    for line in Path(map_path).read_text().splitlines():
        m = MAP_OUTPUT.match(line)
        if m:
            out = m.group(3)
            continue
        m = MAP_INPUT.match(line)
        if not m or out is None:
            continue
        addr, size, path, sec = int(m.group(1), 16), int(m.group(2), 16), m.group(3), m.group(4)
        if not size:
            continue
        kh = re.match(r"^\.kh_(ov\d{3})_data$", out)
        if out == ".bss":
            kind = 1
        elif out == ".data" or kh:
            kind = 0
        else:
            continue
        block = re.match(r"^\.(?:bss|data)\.kh_block_(ov\d{3})_", sec)
        if block:
            module = block.group(1)
        elif kh:
            module = kh.group(1)
        else:
            name = sec.split(".", 2)[2] if sec.count(".") >= 2 else ""
            sym = symbols.get(name)
            if sym and sym[1] in ("data", "bss"):
                module = sym[0]
            else:
                mo = OVERLAY_OBJECT.search(path)
                module = mo.group(1) if mo else None
        if module and module.startswith("ov"):
            entries[(int(module[2:]), kind)].append((addr, size))
    table = []
    for (module, kind), spans in sorted(entries.items()):
        spans.sort()
        merged = []
        for a, n in spans:
            if merged and a <= merged[-1][0] + merged[-1][1] + 3:
                end = max(merged[-1][0] + merged[-1][1], a + n)
                merged[-1][1] = end - merged[-1][0]
            else:
                merged.append([a, n])
        table += [(module, kind, a, n) for a, n in merged]
    saved = sum(n for _, kind, _, n in table if kind == 0)
    at = elf_symbol(elf, "kh_overlay_reset_table")
    count_at = elf_symbol(elf, "kh_overlay_reset_count")
    if at is None or count_at is None:
        return 0, 0
    data = bytearray(Path(elf).read_bytes())

    def file_off(addr):
        for a, o, n in elf_alloc_sections(data):
            if a <= addr < a + n:
                return o + addr - a
        raise ValueError(hex(addr))

    if len(table) > OVERLAY_RESET_ENTRIES:
        raise SystemExit("overlay reset table full: %d entries" % len(table))
    if saved > OVERLAY_RESET_SAVED:
        raise SystemExit("overlay reset: %d bytes of initial data, room for %d" % (saved, OVERLAY_RESET_SAVED))
    blob = b"".join(struct.pack("<IIII", *e) for e in table)
    o = file_off(at)
    data[o:o + len(blob)] = blob
    o = file_off(count_at)
    data[o:o + 4] = struct.pack("<I", len(table))
    Path(elf).write_bytes(bytes(data))
    return len(table), saved


def link(objs, out, extra=()):
    gc = [] if "--noinhibit-exec" in extra else ["--gc-sections"]
    cmd = ["ld.lld", "-m", "elf_i386", "-static", "--no-pie", "-e", "_start", *extra, *gc, "-z", "noexecstack",
           "--image-base=0x10000000",
           "-o", str(out), *map(str, objs), str(GEN / "ds_glue.ld"), str(libgcc()),
           *([str(GEN / "data_layout.ld")] if (GEN / "data_layout.ld").exists() else []),
           "--error-limit=0"]
    rsp = OUT / "link.rsp"
    rsp.write_text("\n".join(cmd[1:]))
    return run([cmd[0], "@" + str(rsp)])


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    ap.add_argument("--relink", action="store_true")
    ap.add_argument("-j", "--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--compile-only", action="store_true")
    args = ap.parse_args()

    prepare.prepare()
    asm_units = eu_units.assembly_units()
    candidates = sorted(u for u in asm_units if not eu_units.is_asm_file(u))
    with cf.ThreadPoolExecutor(args.jobs) as pool:
        still = dict(zip(candidates, pool.map(host_view_has_asm, candidates)))
    asm_units = {u for u in asm_units if eu_units.is_asm_file(u) or still.get(u)}

    units = eu_units.units()
    left_out = {}
    kept = []
    for u in units:
        why = not_kept_reason(u, asm_units)
        if why:
            left_out[u] = why
        else:
            kept.append(u)

    todo = kept
    if args.relink:
        todo = []
        for u in kept:
            digest = object_path(u).parent / (object_path(u).name + ".digest")
            if not object_path(u).exists() or not digest.exists() or digest.read_text() != source_digest(u):
                todo.append(u)
    print("[host] %d kept units, %d left out; compiling %d" % (len(kept), len(left_out), len(todo)))
    failures = {}
    with cf.ThreadPoolExecutor(args.jobs) as pool:
        for i, (unit, err) in enumerate(pool.map(compile_unit, todo)):
            if err:
                failures[unit] = err
            if (i + 1) % 1000 == 0:
                print("[host]   %d / %d" % (i + 1, len(todo)), flush=True)
    if failures:
        for unit, err in sorted(failures.items())[:20]:
            print("FAIL", unit, err[:600])
        (OUT / "compile_failures.json").write_text(json.dumps(failures, indent=1))
        raise SystemExit("[host] %d unit(s) failed to compile" % len(failures))
    if args.compile_only:
        return 0

    game_objs = [object_path(u) for u in kept]
    host_objs = compile_host([])
    host_defined, host_undefined, _ = nm_defined_undefined(host_objs)
    game_defined, _, _ = nm_defined_undefined(game_objs)
    # The shell wraps a game function X by calling kh_game_X: the game's
    # definition is renamed in its object (which stays in the link).
    for wrapped in sorted(n for n in host_undefined if n.startswith("kh_game_")):
        name = wrapped[len("kh_game_"):]
        for p in game_defined.pop(name, []):
            run(["llvm-objcopy", "--redefine-sym", "%s=%s" % (name, wrapped), p], check=True)
    # A wrapper the shell no longer has: the game's name comes back.
    for wrapped in sorted(n for n in game_defined if n.startswith("kh_game_") and n not in host_undefined):
        name = wrapped[len("kh_game_"):]
        for p in game_defined.pop(wrapped):
            run(["llvm-objcopy", "--redefine-sym", "%s=%s" % (wrapped, name), p], check=True)
            game_defined[name].append(p)
    # A game unit that defines a symbol the host shell defines is left out.
    replaced = set()
    for name, paths in game_defined.items():
        if host_defined.get(name):
            for p in paths:
                replaced.add(p)
    by_obj = {str(object_path(u)): u for u in kept}
    for p in replaced:
        left_out[by_obj[p]] = "replaced by the host shell"
    game_objs = [o for o in game_objs if str(o) not in replaced]

    objs = game_objs + host_objs
    symbols = read_symbols()
    dtcm_units = [u for u in kept if eu_units.module_of(u) == "dtcm"]
    dtcm = place_dtcm(dtcm_units, symbols)
    moved = lay_out_bss(game_objs, symbols)
    if moved:
        print("[host] %d .bss variable(s) placed at their DS offsets" % moved)
    placed = lay_out_data(game_objs, symbols, module_sections())
    print("[host] %d .data/.rodata variable(s) placed at their DS offsets" % len(placed))
    defined, obj_undefined, weak = nm_defined_undefined(objs)
    stubs = dispatch_overlay_calls(game_objs, defined, obj_undefined, symbols)
    print("[host] %d function(s) called through the loaded overlay" % len(stubs))
    (GEN / "overlay_calls.c").write_text(dispatch_stubs(stubs))
    host_names = set(n for n, paths in host_defined.items() if paths)
    # First pass: what does the link itself leave undefined (libgcc included)?
    empty = GEN / "ds_glue.ld"
    GEN.mkdir(parents=True, exist_ok=True)
    empty.write_text("\n".join(dtcm[1]) + "\n")
    r = link(objs, OUT / "pass1.elf", extra=["--noinhibit-exec"])
    for _ in range(4):
        weakened = weaken_inline_duplicates(r.stderr)
        if not weakened:
            break
        print("[host] %d inline function(s) defined in several units made weak" % weakened)
        r = link(objs, OUT / "pass1.elf", extra=["--noinhibit-exec"])
    undefined = set(re.findall(r"undefined symbol: (\S+)", r.stderr))
    # Calls that disagree with the callee on returning a structure go
    # through a thunk (see find_sret_mismatches).
    undefined = {n for n in undefined if not SRET_THUNK.match(n) and not n.startswith(DISPATCH)}
    mismatches = find_sret_mismatches(OUT / "pass1.elf",
                                      {str(EU / u): str(object_path(u)) for u in kept})
    thunks = set()
    renames = collections.defaultdict(list)
    for obj, names in mismatches.items():
        for name, kind in names.items():
            thunks.add("kh_sret_%s_%s" % (kind, name))
            renames[obj].append((name, "kh_sret_%s_%s" % (kind, name)))
    # A thunk an earlier build put in an object and no longer wanted.
    for thunk, paths in obj_undefined.items():
        m = SRET_THUNK.match(thunk)
        if m:
            for obj in paths:
                if mismatches.get(obj, {}).get(m.group(2)) != m.group(1):
                    renames[obj].append((thunk, m.group(2)))
    for obj, pairs in renames.items():
        args = ["llvm-objcopy"]
        for old_name, new_name in sorted(pairs):
            args += ["--redefine-sym", "%s=%s" % (old_name, new_name)]
        run(args + [obj], check=True)
    if mismatches:
        print("[host] %d call(s) through a structure-return thunk in %d unit(s)"
              % (sum(len(v) for v in mismatches.values()), len(mismatches)))
    (GEN / "sret_thunks.c").write_text(sret_thunks(thunks))
    report = generate_ds_glue(undefined, defined, weak, symbols, module_sections(),
                              configure_absolute_symbols(), dtcm, host_names,
                              host_sizes(game_objs), asm_equates())
    glue = compile_host([GEN / "ds_glue.c", GEN / "sret_thunks.c", GEN / "overlay_calls.c"])[-3:]
    elf = OUT / "kh_eu.elf"
    r = link(objs + glue, elf, extra=["-Map=" + str(OUT / "kh_eu.map")])
    (OUT / "link.log").write_text(r.stdout + r.stderr)
    dups = re.findall(r"duplicate symbol: (\S+)", r.stderr)
    undef = re.findall(r"undefined symbol: (\S+)", r.stderr)
    print("[host] link: rc=%d, %d duplicate, %d undefined" % (r.returncode, len(dups), len(undef)))
    write_doc(kept, left_out, report, r.returncode == 0 and elf.exists(), elf)
    if r.returncode:
        print(r.stderr[:3000])
        return 1
    sites = patch_io_accesses(elf)
    print("[host] %d I/O page access(es) turned into calls" % sites)
    ranges, saved = patch_overlay_reset(elf, OUT / "kh_eu.map", symbols)
    print("[host] overlay reset: %d range(s), %d byte(s) of initial data kept" % (ranges, saved))
    wrong = check_data_layout(elf, placed)
    if wrong:
        print("[host] %d placed variable(s) not at their DS offset: %s" % (len(wrong), " ".join(wrong[:10])))
    print("[host] wrote %s (%d bytes of code)" % (elf.relative_to(ROOT), text_size(elf)))
    return 0


def text_size(elf):
    r = run(["llvm-size", "-A", str(elf)])
    m = re.search(r"^\.text\s+(\d+)", r.stdout, re.M)
    return int(m.group(1)) if m else 0


def write_doc(kept, left_out, report, linked, elf):
    reasons = collections.Counter(left_out.values())
    out = ["# EU 32-bit host build", "",
           "Generated by `tools/host_build.py`. Do not edit by hand.", "",
           "%d units compiled for i686 and linked with the host shell (`src/console`): %s." % (
               len(kept) - reasons.get("replaced by the host shell", 0),
               "linked" if linked else "link failed"), "",
           "## Left out", "", "| Reason | Units |", "|---|---:|"]
    for why, n in reasons.most_common():
        out.append("| %s | %d |" % (why, n))
    out += ["", "## Provided for the DS toolchain", "",
            "| How | Symbols |", "|---|---:|",
            "| Absolute value (overlay IDs, linker constants) | %d |" % len(report["absolute"]),
            "| Address in `kh_ds_space` | %d |" % len(report["ds_address"]),
            "| Interior view of a host object (DS offset kept) | %d |" % len(report["interior"]),
            "| Storage laid out from `symbols.txt` | %d |" % sum(report["storage"].values()),
            "| Placeholder function | %d |" % len(report["placeholder"]),
            "| Unknown to `symbols.txt` (placeholder) | %d |" % len(report["unknown"]), ""]
    out += ["### Storage blocks", "", "| Module and section | Symbols |", "|---|---:|"]
    for k, n in sorted(report["storage"].items()):
        out.append("| %s | %d |" % (k, n))
    out += ["", "### Placeholders (the work list)", "",
            "Each reports its call and returns 0 (`KH_KEEP_GOING=1` to continue past it).", ""]
    for name in sorted(report["placeholder"] + [u for u in report["unknown"]]):
        out.append("- `%s`" % name)
    out += ["", "## Units left out", ""]
    for u, why in sorted(left_out.items()):
        if why != "assembly file":
            out.append("- `%s`: %s" % (u, why))
    DOC.parent.mkdir(parents=True, exist_ok=True)
    DOC.write_text("\n".join(out) + "\n", encoding="utf-8")


if __name__ == "__main__":
    sys.exit(main())
