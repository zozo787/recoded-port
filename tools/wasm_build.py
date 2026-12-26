#!/usr/bin/env python3
"""Build the game as a native 64-bit program (build.py calls this).

The sources assume 32-bit addresses throughout. Instead of rewriting them,
this compiles them for a 32-bit machine that every 64-bit one can host:

  sources -> LLVM IR -> WebAssembly objects -> one module -> C (wasm2c)
          -> native code, linked with common

The game's memory is one block, and its addresses are offsets in it. Nothing
of WebAssembly is left at run time.

WebAssembly checks that a call has the shape of the function it reaches, which
the decompiled sources often do not (a missing or extra argument, a result
declared void). The differences are found by comparing every unit's IR with
the definitions, and bridged by generated adapters. Names, wrappers, storage
and the placing of variables at their DS offsets follow host_build.py, whose
functions this reuses.

Usage: python3 tools/wasm_build.py [--target linux|macos-arm64|macos-x86_64|windows-x86_64] [-j N]
Needs clang and lld (18), wabt (wasm2c), binaryen (wasm-opt); for macOS from
another system, zig (python -m ziglang).
"""
import argparse
import collections
import concurrent.futures as cf
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import eu_units  # noqa: E402
import host_build as hb  # noqa: E402
import prepare  # noqa: E402
import wasm_obj as wo  # noqa: E402

ROOT, GAME, EU = eu_units.ROOT, eu_units.GAME, eu_units.EU
OUT = eu_units.BUILD / "native"
IR, OBJ, GEN, C = OUT / "ir", OUT / "obj", OUT / "gen", OUT / "c"
NATIVE = ROOT / "src/common"
MAC, WINDOWS = ROOT / "src/mac", ROOT / "src/windows"
HOST = ROOT / "src/console"
TARGET = "--target=wasm32-unknown-unknown"
I386_ONLY = {"--target=" + hb.TARGET, "-mno-sse", "-mstackrealign", "-fno-pic", "-fno-pie", "-g", "-c",
             "-fno-omit-frame-pointer"}
CFLAGS = [TARGET, "-mbulk-memory", "-include", str(NATIVE / "abi.h")] + [f for f in hb.CFLAGS if f not in I386_ONLY]
FLAGS_KEY = hashlib.sha1(("5" + repr(CFLAGS) + (NATIVE / "abi.h").read_text()).encode()).hexdigest()
hb.OUT, hb.OBJ, hb.GEN, hb.CFLAGS = OUT, OBJ, GEN, CFLAGS
BASE = 0x10000000       # above every DS address, as the Linux build
STACK = 4 << 20

LINE = re.compile(r"^(define|declare)\b[^@]*@([\w.$]+)\(", re.M)
WASM_TYPE = {0x7F: "int", 0x7E: "long long", 0x7D: "float", 0x7C: "double"}
LETTER = {0x7F: "i", 0x7E: "l", 0x7D: "f", 0x7C: "d"}


def run(cmd, **kw):
    r = subprocess.run(cmd, capture_output=True, text=True, **kw)
    if r.returncode:
        raise SystemExit("%s\n%s" % (" ".join(map(str, cmd))[:300], (r.stderr or r.stdout)[-3000:]))
    return r


# ---------------------------------------------------------------------------
# Units to IR, and what each one says of the functions it defines and calls


def argument_list(text, at):
    """The arguments between the parenthesis at text[at - 1] and its match."""
    depth, start, out = 0, at, []
    i = at
    while True:
        ch = text[i]
        if ch in "([{<":
            depth += 1
        elif ch in ")]}>":
            if ch == ")" and depth == 0:
                break
            depth -= 1
        elif ch == "," and depth == 0:
            out.append(text[start:i].strip())
            start = i + 1
        i += 1
    last = text[start:i].strip()
    return out + ([last] if last else [])


BODY = re.compile(r"^define\b[^\n]*@([\w.$]+)\([^\n]*\{\n(.*?)^\}", re.M | re.S)
CALL = re.compile(r"^  (?:(%[\w.]+) = )?((?:tail |notail )?call )((?:swiftcc |fastcc )?)((?:\w+ )*?)(void|i\d+|ptr|float|double|\{[^}]*\})"
                  r"((?: \([^@%\n]*\))?) ([@%][\w.$]+)\(", re.M)
TAKEN = re.compile(r"@([\w.$]+)(?![\w.$(])")


def results(text):
    """What the unit says of results: the functions it defines without one,
    those whose result it uses, those whose address it takes."""
    void = [m.group(2) for m in LINE.finditer(text) if m.group(1) == "define" and re.search(r"\bvoid @", m.group(0))
            and " sret(" not in text[m.end():text.index("\n", m.end())]]
    used = set()
    for m in BODY.finditer(text):
        body = m.group(2)
        for c in CALL.finditer(body):
            if c.group(1) and c.group(7)[0] == "@" and re.search(re.escape(c.group(1)) + r"(?![\w.])", body[c.end():]):
                used.add(c.group(7)[1:])
    return void, sorted(used), sorted(set(TAKEN.findall(text)))


def giving(text, names, others):
    """The unit's IR with the functions in names, defined without a result,
    returning what the DS leaves in r0: the result of the last function
    called. others: the functions such a call gets a result from although the
    unit declares them without one."""
    changed = set()

    def function(m):
        if m.group(1) not in names:
            return m.group(0)
        n = [0]

        def call(c):
            value, tail, cc, attrs, kind, shape, target = c.groups()
            line = m.group(2)[c.start():m.group(2).index("\n", c.start())]
            if target.startswith("@llvm.") or " sret(" in line or kind in ("float", "double"):
                return line
            n[0] += 1
            v = "%%kh.r%d" % n[0]
            if kind == "void":
                if target[0] == "@" and target[1:] not in others:
                    return line
                changed.add(target[1:])
                return ("  %s = %s\n  store i32 %s, ptr %%kh.ret, align 4" % (v, line.strip().replace("void", "i32", 1), v))
            if kind == "ptr" or kind == "i32":
                return "%s\n  store %s %s, ptr %%kh.ret, align 4" % (line, kind, value)
            if kind[0] == "{":
                return "%s\n  %s = extractvalue %s %s, 0\n  store i32 %s, ptr %%kh.ret, align 4" % (line, v, kind, value, v)
            if kind == "i64":
                return "%s\n  %s = trunc i64 %s to i32\n  store i32 %s, ptr %%kh.ret, align 4" % (line, v, value, v)
            how = "sext" if "signext" in attrs else "zext"
            return "%s\n  %s = %s %s %s to i32\n  store i32 %s, ptr %%kh.ret, align 4" % (line, v, how, kind, value, v)

        body = re.sub(CALL.pattern + r"[^\n]*", call, m.group(2), flags=re.M)
        body = re.sub(r"^  ret void\b", "  %kh.last# = load i32, ptr %kh.ret, align 4\n  ret i32 %kh.last#", body, flags=re.M)
        k = [0]

        def number(_):
            k[0] += 1
            return str((k[0] - 1) // 2)
        body = re.sub(r"(?<=%kh\.last)#", number, body)
        head = m.group(0)[:m.start(2) - m.start()]
        return (re.sub(r"\bvoid @", "i32 @", head, count=1)
                + "  %kh.ret = alloca i32, align 4\n  store i32 0, ptr %kh.ret, align 4\n" + body + "}")
    text = BODY.sub(function, text)
    for g in changed:
        text = re.sub(r"^(declare [^@\n]*)\bvoid @%s\(" % re.escape(g), r"\1i32 @%s(" % g, text, flags=re.M)
    return text


def scan(text):
    """name -> (defined, how the arguments go: '' or 'v' variadic / 'k' without
    prototype, named arguments, returns through memory (or several values, which
    WebAssembly returns so: OS_RestoreInterrupts), arguments by copy)."""
    out = {}
    for m in LINE.finditer(text):
        args = argument_list(text, m.end())
        open_end = bool(args) and args[-1] == "..."
        if open_end:
            args.pop()
        out[m.group(2)] = (m.group(1) == "define", ("v" if args else "k") if open_end else "", len(args),
                           any(" sret(" in " " + a for a in args[:1]) or "swiftcc {" in m.group(0),
                           [i for i, a in enumerate(args) if "byval(" in a])
    return out


def to_ir(unit):
    out = IR / (unit + ".ll")
    note = out.with_name(out.name + ".json")
    digest = FLAGS_KEY + hb.source_digest(unit) if (hb.object_path(unit).with_suffix(".o.d")).exists() else ""
    if out.exists() and note.exists():
        saved = json.loads(note.read_text())
        if saved["digest"] == digest:
            return unit, saved["info"], None
    out.parent.mkdir(parents=True, exist_ok=True)
    hb.object_path(unit).parent.mkdir(parents=True, exist_ok=True)
    cxx = eu_units.is_cxx(unit)
    lang = ["-x", "c++", "-std=gnu++98", "-fno-exceptions", "-fno-rtti"] if cxx else ["-x", "c", "-std=gnu99"]
    flags = [f for f in CFLAGS if not (cxx and f == "-fgnu89-inline")]
    r = subprocess.run(["clang", *flags, *lang, *eu_units.include_flags(unit), "-MD", "-MF",
                        str(hb.object_path(unit).with_suffix(".o.d")), "-MT", "x", "-S", "-emit-llvm", "-o", str(out),
                        str(EU / unit)], cwd=EU, capture_output=True, text=True)
    if r.returncode:
        return unit, None, r.stderr
    text = out.read_text()
    info = {"calls": scan(text), "results": results(text)}
    note.write_text(json.dumps({"digest": FLAGS_KEY + hb.source_digest(unit), "info": info}))
    return unit, info, None


def marked_text(unit):
    """The unit's source with the shared one it includes: both may hold marks."""
    text = (EU / unit).read_text(encoding="utf-8", errors="replace")
    shared = eu_units.SHARED_INCLUDE.search(text)
    if shared and (GAME / shared.group(1)).is_file():
        text += (GAME / shared.group(1)).read_text(encoding="utf-8", errors="replace")
    return text


HARDWARE = re.compile(r"^(  (?:%[\w.]+ = )?(?:load|store)) (?!volatile)([^\n]*?, ptr inttoptr \(i32 add "
                      r"\(i32 ptrtoint \(ptr @kh_ds_space to i32\), i32 (\d+)\) to ptr\))", re.M)


def in_order(text):
    """Accesses to the hardware registers stay in order: the sources do not
    say volatile everywhere, and the divider's result would be read after the
    next division is started."""
    return HARDWARE.sub(lambda m: "%s volatile %s" % (m.group(1), m.group(2))
                        if 0x02000000 <= int(m.group(3)) < 0x02001000 else m.group(0), text)


LABEL = re.compile(r"^([-\w.$]+|\"[^\"]+\"):")
TARGETS = re.compile(r"label %([-\w.$]+|\"[^\"]+\")")


def loop_checks(text):
    """Loops that may wait for something an interrupt does get a call of
    kh_loop (../src/console/time.c), which lets one in when nothing else has for
    long: on the DS it comes between any two instructions. Those that neither
    call anything nor read volatile memory do not wait."""
    out, at, found = [], 0, False
    for f in re.finditer(r"^define [^\n]*\{\n(.*?)^\}", text, re.M | re.S):
        blocks, names, name = {None: []}, [None], None
        for line in f.group(1).split("\n"):
            m = LABEL.match(line)
            if m:
                name = m.group(1)
                blocks[name] = []
                names.append(name)
            blocks[name].append(line)
        follows, where = {}, {}
        for n, lines in blocks.items():  # the last instruction, which a switch spreads over lines
            k = next((i for i, l in enumerate(lines) if re.match(r"  (?:br|switch|indirectbr) ", l)), None)
            where[n] = k
            follows[n] = [] if k is None else TARGETS.findall("\n".join(lines[k:]))
        latches, state, stack = [], {None: 1}, [(None, iter(follows[None]))]
        while stack:
            n, rest = stack[-1]
            t = next(rest, None)
            if t is None:
                state[n] = 2
                stack.pop()
            elif state.get(t) == 1:
                latches.append((n, t))
            elif t not in state and t in blocks:
                state[t] = 1
                stack.append((t, iter(follows[t])))
        if not latches:
            continue
        before = collections.defaultdict(list)
        for n, targets in follows.items():
            for t in targets:
                before[t].append(n)
        waits = {n for n, lines in blocks.items()
                 if any(re.search(r"\bload volatile\b|\bcall (?![^\n]*@llvm\.)", l) for l in lines)}
        for latch in {n for n, _ in latches}:
            body = {t for n, t in latches if n == latch}
            todo = [latch]
            while todo:
                n = todo.pop()
                if n not in body:
                    body.add(n)
                    todo += before[n]
            if (body | {latch}) & waits:
                blocks[latch].insert(where[latch], "  call void @kh_loop()")
                found = True
        out += [text[at:f.start(1)], "\n".join(l for n in names for l in blocks[n])]
        at = f.end(1)
    return "".join(out) + text[at:] + ("\ndeclare void @kh_loop()\n" if found else "")


def patched(text, names, functions, variadic, pairs, give, others):
    """The unit's IR with what only the whole program tells put right."""
    text = loop_checks(in_order(text))
    for old, new in pairs:  # its redefine-sym marks; it may know both names
        if re.search(r"^(?:@%s =|declare [^\n]*@%s\()" % (re.escape(new), re.escape(new)), text, re.M):
            text = re.sub(r"^(?:@%s = external|declare [^\n]*@%s\().*\n" % (re.escape(old), re.escape(old)), "", text, flags=re.M)
        text = re.sub(r"@%s\b" % re.escape(old), "@" + new, text)
    if give:
        text = giving(text, give, others)
    for n in names:
        if n in functions:  # a function's address, declared as data
            # With the shape it is called with: a call of another shape would lose its arguments.
            shape = "declare void @%s()" % n
            for c in CALL.finditer(text):
                if c.group(7) == "@" + n:
                    types = [re.sub(r" noundef.*| %.*| [-\d].*| @.*| null$", "", a) for a in argument_list(text, c.end())]
                    types = [t.split(" ")[0] for t in types]
                    shape = "declare %s @%s(%s)" % (c.group(5), n, ", ".join(types))
                    break
            text = re.sub(r"^@%s = external .*$" % re.escape(n), shape, text, flags=re.M)
        elif re.search(r"^declare [^\n]*@%s\(" % re.escape(n), text, re.M) and "global" in functions.get(n, "global"):
            text = re.sub(r"^declare [^\n]*@%s\([^\n]*$" % re.escape(n), "@%s = external global i8" % n, text, flags=re.M)
    for n, count in variadic:  # called without a prototype, or as with fixed arguments: say where the variable part starts
        def shape(m):
            args = argument_list(text_now[0], m.end())
            types = [a.split(" ", 1)[0] for a in args[:count]]
            return "%s(%s) @%s(" % (m.group(1), ", ".join(types + ["..."]), n)
        text_now = [text]
        text = re.sub(r"(\bcall [^\n=@(]*?)(?:\([^\n@]*\) )?@%s\(" % re.escape(n), shape, text)
        # The declaration too, or the compiler puts an adapter between the two, which loses the variable part.
        m = re.search(r"^declare [^\n@]*@%s\(" % re.escape(n), text, re.M)
        fixed = argument_list(text, m.end()) if m else ["..."]
        if fixed and fixed[-1] != "...":
            text = "%s%s, ...)%s" % (text[:m.end()], ", ".join(fixed[:count]), text[text.index(")" , m.end() + len(", ".join(fixed)) - 1) + 1:])
    return text


def to_object(job):
    unit, names, functions, variadic, pairs, give, others = job
    out = hb.object_path(unit)
    ir = IR / (unit + ".ll")
    key = hashlib.sha1(repr((sorted(names), sorted(variadic), sorted(pairs), give, others and sorted(others), giving.__code__.co_code, patched.__code__.co_code, HARDWARE.pattern, loop_checks.__code__.co_code)).encode() + ir.read_bytes()).hexdigest()
    note = out.with_name(out.name + ".key")
    if out.exists() and note.exists() and note.read_text() == key:
        return unit, None
    text = patched(ir.read_text(), names, functions, variadic, pairs, give, others)
    r = subprocess.run(["clang", TARGET, "-mbulk-memory", "-O1", "-w", "-fdata-sections", "-Xclang",
                        "-disable-llvm-passes", "-x", "ir", "-c", "-o", str(out), "-"],
                       input=text, capture_output=True, text=True)
    if r.returncode:
        return unit, r.stderr
    note.write_text(key)
    return unit, None


# ---------------------------------------------------------------------------
# The whole program


class Program:
    """The objects by path, with the queries host_build.py makes of llvm-nm."""

    def __init__(self, paths):
        with cf.ProcessPoolExecutor() as pool:
            objs = pool.map(read_object, map(str, paths), chunksize=200)
            self.objects = dict(zip(map(str, paths), objs))

    def symbols(self, kinds=(wo.FUNCTION, wo.DATA)):
        for path, o in self.objects.items():
            for s in o.symbols:
                if s.kind in kinds and s.visible and s.name:
                    yield path, o, s

    def tables(self):
        defined, undefined, weak = collections.defaultdict(list), collections.defaultdict(list), set()
        for path, o, s in self.symbols():
            if s.undefined:
                undefined[s.name].append(path)
            elif s.flags & wo.WEAK:
                weak.add(s.name)
                defined.setdefault(s.name, [])
            else:
                defined[s.name].append(path)
        return defined, undefined, weak

    def rename(self, path, pairs):
        o = self.objects[str(path)]
        for s in o.symbols:
            if s.kind in (wo.FUNCTION, wo.DATA) and s.name in pairs:
                o.rename(s, pairs[s.name])


def read_object(path):
    return wo.Object(Path(path).read_bytes())


def compile_shell(sources, out_dir):
    out_dir.mkdir(parents=True, exist_ok=True)

    def one(src):
        out = out_dir / (src.stem + ".o")
        ir = out.with_suffix(".ll")
        run(["clang", *["-O2" if f == "-O1" else f for f in CFLAGS if f != "-w"], "-S", "-emit-llvm", "-x", "c", "-std=gnu99",
             "-I", str(HOST), "-I", str(GAME / "include"), "-I", str(EU), "-Wno-unused-parameter",
             "-Wno-main-return-type", "-o", str(ir), str(src)])
        run(["clang", TARGET, "-mbulk-memory", "-O2", "-w", "-fdata-sections", "-Xclang", "-disable-llvm-passes",
             "-x", "ir", "-c", "-o", str(out), str(ir)])
        return out
    with cf.ThreadPoolExecutor() as pool:
        return list(pool.map(one, sources))


def segment_name(o, s):
    return o.segments[s.index][0]


def lay_out(program, game, symbols, sections):
    """Variables at their DS offsets, as host_build.lay_out_data does with a
    linker script. Here each placed variable gets an output segment of its
    own; an object that comes first in the link creates them in order, with
    the gaps between them."""
    ranges = [(start, end, module, sec) for module, secs in sections.items() if module not in ("dtcm", "itcm")
              for sec, start, end in secs if sec in (".data", ".rodata") and end > start]
    found = collections.defaultdict(list)
    users = collections.Counter()
    for path in game:
        o = program.objects[path]
        for s in o.symbols:
            if s.kind == wo.DATA and not s.undefined:
                users[path, s.index] += 1
                if s.visible and not s.flags & wo.WEAK and segment_name(o, s).startswith((".data.", ".rodata.", ".bss.")):
                    found[s.name].append((path, s))
    groups = collections.defaultdict(list)
    for name, defs in found.items():
        sym = symbols.get(name)
        if not sym or sym[1] != "data" or len(defs) != 1:
            continue
        path, s = defs[0]
        if s.offset or users[path, s.index] != 1:
            continue
        for r in ranges:
            if r[2] == sym[0] and r[0] <= sym[3] < r[1]:
                groups[r].append((sym[3], name, path, s))
                break
    gaps, placed = [], 0
    for (start, end, module, sec), items in sorted(groups.items()):
        items.sort(key=lambda x: x[:2])
        at = start & ~31
        first = True
        for i, (addr, name, path, s) in enumerate(items):
            limit = items[i + 1][0] if i + 1 < len(items) else end
            o = program.objects[path]
            if s.size > limit - addr or addr < at:
                continue
            # The compiler gives arrays 16 bytes for speed; CodeWarrior did not.
            o.segments[s.index][1] = min(o.segments[s.index][1], (addr & -addr).bit_length() - 1)
            label = "kh.%s%s.%08x" % (module, sec, addr)
            gaps.append((label + ".gap", 5 if first else 0, addr - at))
            gaps.append((label, o.segments[s.index][1], 0))
            o.segments[s.index][0] = label
            first = False
            at = addr + s.size
            placed += 1
    return gaps, placed


def adapters(program, info, defs):
    """C functions between a call and a definition of another shape; the
    caller's object is made to name them."""
    defined = {}
    for path, o, s in program.symbols((wo.FUNCTION,)):
        if not s.undefined and (s.name not in defined or not s.flags & wo.WEAK):
            defined[s.name] = o.signature(s)
    need, both, same_shape = {}, [], []
    for path, o in program.objects.items():
        said = info.get(path, {})
        for i, s in enumerate(o.symbols):
            if s.kind != wo.FUNCTION or not s.undefined or s.name not in defined:
                continue
            have, want = o.signature(s), defined[s.name]
            u, d = said.get(s.name), defs.get(s.name)
            by_copy = tuple(u[4]) if u else ()
            memory = bool(u and u[3])
            differs = d and (tuple(d[4]) != by_copy or bool(d[3]) != memory)
            if have == want and not (differs and tuple(d[4]) != by_copy):
                continue
            if have == want:
                same_shape.append("%s in %s" % (s.name, path.rsplit("/", 1)[-1]))
            if i not in o.calls:
                o.set_signature(s, want)
                continue
            if i in o.addresses:
                both.append(s.name)
            mark = ("m" if memory and differs else "") + "".join("c%d" % k for k in by_copy if differs)
            tag = "".join(LETTER[t] for t in have[1] or b"") or "v"
            name = "kh_a_%s%s%s_%s" % (tag, "".join(LETTER[t] for t in have[0]), "_" + mark if mark else "", s.name)
            need[name] = (s.name, have, want, memory and differs, by_copy if differs else (), d)
            o.rename(s, name)
    if same_shape:
        print("[native] by copy on one side only: " + ", ".join(same_shape))
    return need, both


def adapter_source(need, dispatched):
    ctype = lambda t: WASM_TYPE[t]
    result = lambda sig: ctype(sig[1][0]) if sig[1] else "void"
    lines = ["/* Generated by tools/wasm_build.py. Do not edit. */",
             "extern void *kh_overlay_resolve(unsigned ds, void *named);"]
    odd = []
    for f, want in sorted({(n[0], n[2]) for n in need.values()} | set(dispatched.values())):
        lines.append("extern %s %s(%s);" % (result(want), f, ", ".join(map(ctype, want[0])) or "void"))
    for name, (f, have, want, memory, copies, d) in sorted(need.items()):
        params = ", ".join("%s a%d" % (ctype(t), i) for i, t in enumerate(have[0])) or "void"
        # On the DS (and i386) the arguments are a row of words, a structure's
        # among them, the address of a structure to return being the first.
        wide = lambda t: 2 if t in (0x7E, 0x7C) else 1
        takes = tuple(d[4]) if d else ()
        differ = copies != takes
        given = sum(wide(t) for i, t in enumerate(have[0]) if not (differ and i in copies))
        wanted = sum(wide(t) for i, t in enumerate(want[0]) if not (differ and i in takes))
        words, setup = [], []
        for i, t in enumerate(have[0]):
            if differ and i in copies:
                words += ["((int *)a%d)[%d]" % (i, w) for w in range(max(wanted - given, 1))]
            elif wide(t) == 2:
                setup.append("union { %s v; int w[2]; } u%d = { a%d };" % (ctype(t), i, i))
                words += ["u%d.w[0]" % i, "u%d.w[1]" % i]
            elif t == 0x7D:
                setup.append("union { float v; int w[1]; } u%d = { a%d };" % (i, i))
                words.append("u%d.w[0]" % i)
            else:
                words.append("a%d" % i)
        if len(copies) > 1 and differ or len(takes) > 1 and differ:
            odd.append(name)
        store = ""
        if memory and not (d and d[3]):  # several values, of which the function gives the first
            store = "*(int *)%s = " % words.pop(0)
        args = []
        for i, t in enumerate(want[0]):
            take = lambda: words.pop(0) if words else "0"
            if differ and i in takes:
                n = max(given - wanted, 1)
                setup.append("int s%d[%d] = { %s };" % (i, n, ", ".join(take() for _ in range(n))))
                args.append("(int)s%d" % i)
            elif t == 0x7F:
                args.append(take())
            else:
                setup.append("union { int w[2]; %s v; } v%d = { { %s } };" % (ctype(t), i, ", ".join(take() for _ in range(wide(t)))))
                args.append("v%d.v" % i)
        call = "%s(%s)" % (f, ", ".join(args))
        if store:
            call = store + call + ";"
        elif not have[1]:
            call += ";"
        elif not want[1]:
            call += "; return 0;"
        else:
            call = "return (%s)%s;" % (result(have), call)
        lines.append("%s %s(%s) { %s }" % (result(have), name, params, " ".join(setup + [call])))
    for name, (f, want) in sorted(dispatched.items()):
        ds = DS_ADDRESS[f]
        params = ", ".join("%s a%d" % (ctype(t), i) for i, t in enumerate(want[0])) or "void"
        types = ", ".join(map(ctype, want[0])) or "void"
        lines.append("%s %s(%s) { %s((%s (*)(%s))kh_overlay_resolve(0x%08xu, (void *)%s))(%s); }"
                     % (result(want), name, params, "return " if want[1] else "", result(want), types, ds, f,
                        ", ".join("a%d" % i for i in range(len(want[0])))))
    return "\n".join(lines) + "\n", odd


DS_ADDRESS = {}
ALIAS = re.compile(r"^(\w+) = (?:(\w+) \+ 0x([0-9A-F]+)|0x([0-9A-F]+)|(\d+)|(\w+));$", re.I)


def add_aliases(program, text, first):
    """The linker definitions host_build.py writes, as symbols of the objects."""
    data, function = {}, {}
    for path, o, s in program.symbols():
        if not s.undefined:
            (data if s.kind == wo.DATA else function).setdefault(s.name, (o, s))
    missing = []
    # lld adds the address of segment 0 even to a constant. The first object's
    # is at BASE, being the first in the link.
    holder = first
    lines = [l for l in text.splitlines() if l.strip()]
    for line in lines:
        m = ALIAS.match(line)
        if not m:
            raise SystemExit("cannot read: " + line)
        name, base, off, hexed, number, same = m.groups()
        if hexed or number:
            holder.add_absolute(name, ((int(hexed, 16) if hexed else int(number)) - BASE) & (1 << 64) - 1)
        elif same or base in function:
            f = function.get(same or base)
            if f:
                f[0].add_function_alias(name, f[1])
            else:
                missing.append(line)
        elif base in data:
            data[base][0].add_data_alias(name, data[base][1], int(off, 16))
            data.setdefault(name, (data[base][0], next(x for x in reversed(data[base][0].symbols) if x.name == name)))
        else:
            missing.append(line)
    return missing


def build_module(args):
    asm_units = eu_units.assembly_units()
    candidates = sorted(u for u in asm_units if not eu_units.is_asm_file(u))
    with cf.ThreadPoolExecutor(args.jobs) as pool:
        still = dict(zip(candidates, pool.map(hb.host_view_has_asm, candidates)))
    asm_units = {u for u in asm_units if eu_units.is_asm_file(u) or still.get(u)}
    kept = [u for u in eu_units.units() if not hb.not_kept_reason(u, asm_units)]
    print("[native] %d units" % len(kept), flush=True)
    info, voids = {}, {}
    marks = {u: marked_text(u) for u in kept}
    wanted, addressed = set(), set()
    with cf.ThreadPoolExecutor(args.jobs) as pool:
        for unit, said, err in pool.map(to_ir, kept):
            if err:
                raise SystemExit("%s\n%s" % (unit, err[:2000]))
            info[unit] = said["calls"]
            void, used, taken = said["results"]
            pairs = dict(hb.REDEFINE.findall(marks[unit]))
            voids[unit] = void
            for n in used:
                wanted.add(pairs.get(n, n))
            addressed.update(pairs.get(n, n) for n in taken)
    symbols = hb.read_symbols()
    defs = {}
    for unit in kept:
        for n, i in info[unit].items():
            if i[0]:
                defs[n] = i
    # A call through a pointer passes words; WebAssembly wants the address of a structure instead.
    for n in sorted(addressed):
        if n in defs and defs[n][4]:
            print("[native] %s: takes a structure by copy and its address is used" % n)
    # What one unit takes for data and another for a function: symbols.txt
    # and the definitions decide.
    shell = compile_shell(sorted(p for p in HOST.glob("*.c") if p.name not in ("platform_linux.c", "raster.c"))
                          + [NATIVE / "platform_wasm.c"], OUT / "shell")
    functions = {n: "function" for n, s in symbols.items() if s[1] == "function"}
    functions.update({s.name: "function" for p in shell for s in read_object(str(p)).symbols
                      if s.kind == wo.FUNCTION and s.visible and not s.undefined})
    functions.update({n: "function" for n in defs})
    # A label of symbols.txt at the start of a function is a second name of it
    # (hb.generate_ds_glue makes it one).
    starts = {}
    for n, (module, kind, _, addr) in symbols.items():
        if kind == "function" and n in defs:
            starts.setdefault((module, addr & ~1), n)
    second = {n: starts[module, addr & ~1] for n, (module, kind, _, addr) in symbols.items()
              if kind == "label" and n not in functions and (module, addr & ~1) in starts}
    functions.update({n: "function" for n in second})
    defs.update({n: defs[f] for n, f in second.items()})
    wanted |= {second[n] for n in wanted if n in second}
    addressed |= {second[n] for n in addressed if n in second}
    data = {n for n, s in symbols.items() if s[1] in ("data", "bss")} - set(functions)
    data |= set(hb.configure_absolute_symbols()) - set(defs) - set(functions)
    variadic = {n: i[2] for n, i in defs.items() if i[1] == "v"}
    external = re.compile(r"^@([\w.$]+) = external ", re.M)
    # Functions defined without a result whose callers use one, or may
    # through a pointer, and those they end by calling.
    give = {}
    owner = {}
    for unit in kept:
        pairs = dict(hb.REDEFINE.findall(marks[unit]))
        for n in voids[unit]:
            owner[pairs.get(n, n)] = (unit, n)
    result = {n for n in defs if second.get(n, n) not in owner} | {
        s.name for p in shell for s in read_object(str(p)).symbols if s.kind == wo.FUNCTION and s.visible and not s.undefined}
    todo = [n for n in owner if n in wanted or n in addressed]
    reach = set(todo)
    while todo:
        unit, n = owner[todo.pop()]
        give.setdefault(unit, set()).add(n)
        pairs = dict(hb.REDEFINE.findall(marks[unit]))
        body = next(m.group(2) for m in BODY.finditer((IR / (unit + ".ll")).read_text()) if m.group(1) == n)
        for c in CALL.finditer(body):
            g = pairs.get(c.group(7)[1:], c.group(7)[1:])
            g = second.get(g, g)
            if c.group(7)[0] == "@" and g in owner and g not in reach:
                reach.add(g)
                todo.append(g)
    print("[native] %d functions declared without a result give the one of their last call (%d are asked for it)"
          % (len(reach), len(wanted & set(owner))), flush=True)
    asked = result | reach | {n for n, f in second.items() if f in reach}
    print("[native] %d functions have a second name" % len(second), flush=True)
    jobs, others = [], []
    for unit in kept:
        names, var = set(), set()
        for n in external.findall((IR / (unit + ".ll")).read_text()):
            if n in functions and n not in data:
                names.add(n)
        for n, i in info[unit].items():
            if not i[0]:
                if n in data:
                    names.add(n)
                if n in variadic and i[1] != "v":
                    var.add((n, variadic[n]))
                if i[1] == "v" and n in defs and defs[n][1] != "v":
                    others.append((unit, n))
        jobs.append((unit, sorted(names), {n: "function" for n in names if n in functions and n not in data}, sorted(var),
                     hb.REDEFINE.findall(marks[unit]), sorted(give.get(unit, ())),
                     {n for n in names | set(info[unit])  # also those it declares as data
                      if dict(hb.REDEFINE.findall(marks[unit])).get(n, n) in asked}
                     if unit in give else None))
    print("[native] IR ready; %d units name a function as data or the reverse, %d call a variadic function without "
          "saying so, %d the reverse" % (sum(bool(j[1]) for j in jobs), sum(bool(j[3]) for j in jobs), len(others)), flush=True)
    for unit, n in others:
        print("[native]   variadic here only: %s in %s" % (n, unit))
    with cf.ThreadPoolExecutor(args.jobs) as pool:
        for unit, err in pool.map(to_object, jobs):
            if err:
                raise SystemExit("%s\n%s" % (unit, err[:2000]))
    print("[native] objects ready", flush=True)

    unit_of = {str(hb.object_path(u)): u for u in kept}
    program = Program([*unit_of, *map(str, shell)])
    shell = list(map(str, shell))
    said = {}
    for path, unit in unit_of.items():
        o = program.objects[path]
        text = marks[unit]
        pairs = dict(hb.REDEFINE.findall(text))
        said[path] = {pairs.get(n, n): i for n, i in info[unit].items()}
        weaken = [s for marker, s in (("/* shared-bss */", ".bss"), ("/* shared-data */", ".data")) if marker in text]
        for s in o.symbols:
            if weaken and s.kind == wo.DATA and s.visible and not s.undefined and segment_name(o, s).startswith(tuple(weaken)):
                s.flags |= wo.WEAK
    defs = {n: i for m in said.values() for n, i in m.items() if i[0]}
    defs.update({n: defs[f] for n, f in second.items() if f in defs})
    # Wrapped and replaced functions.
    host_defined = {s.name for p in shell for s in program.objects[p].symbols if s.visible and not s.undefined}
    host_wants = {s.name for p in shell for s in program.objects[p].symbols if s.undefined and s.name}
    wrapped = {n[8:]: n for n in host_wants if n.startswith("kh_game_")}
    replaced = set()
    for path in unit_of:
        o = program.objects[path]
        for s in o.symbols:
            if s.visible and not s.undefined and s.name in wrapped:
                defs[wrapped[s.name]] = defs.get(s.name)
                o.rename(s, wrapped[s.name])
            if s.visible and not s.undefined and not s.flags & wo.WEAK and s.name in host_defined:
                replaced.add(path)
    for path in replaced:
        del program.objects[path]
    for n in host_defined:
        defs.pop(n, None)
    for p in shell:
        said[p] = scan(Path(p).with_suffix(".ll").read_text())
        defs.update({n: i for n, i in said[p].items() if i[0]})
    game = [p for p in unit_of if p not in replaced]
    # The data TCM.
    table, dtcm_syms = [], []
    for path in game:
        if eu_units.module_of(unit_of[path]) != "dtcm":
            continue
        o = program.objects[path]
        for s in o.symbols:
            if s.kind == wo.DATA and s.visible and not s.undefined:
                dtcm_syms.append("%s = kh_ds_space + 0x%X;" % (s.name, hb.kh_offset(symbols[s.name][3])))
                if not segment_name(o, s).startswith(".bss"):
                    table.append((s.name, s.size))
                o.rename(s, "kh_dtcm_init_" + s.name)
    # Uninitialised storage comes from one block per module, as in the Linux build.
    seen = set()
    for path in game:
        o = program.objects[path]
        for s in o.symbols:
            if not s.visible or s.undefined or s.kind not in (wo.DATA, wo.FUNCTION):
                continue
            sym = symbols.get(s.name)
            if s.kind == wo.DATA and segment_name(o, s).startswith(".bss") and sym and sym[1] == "bss" and sym[0] != "dtcm":
                s.flags |= wo.WEAK
            if not s.flags & wo.WEAK:  # an inline function several units define
                if s.name in seen:
                    s.flags |= wo.WEAK
                seen.add(s.name)
    sections = hb.module_sections()
    gaps, placed = lay_out(program, game, symbols, sections)
    defined, undefined, weak = program.tables()
    renames = {}

    def objcopy(cmd, **kw):
        renames.setdefault(cmd[-1], {}).update(x.split("=") for x in cmd[2:-1:2])
    hb.run = objcopy
    stubs = hb.dispatch_overlay_calls(game, defined, undefined, symbols)
    DS_ADDRESS.update(stubs)
    for path, pairs in renames.items():
        program.rename(path, pairs)
        for old, new in pairs.items():
            if old in said[path]:
                said[path][new] = said[path][old]
    dispatched = {}
    signature = {s.name: o.signature(s) for _, o, s in program.symbols((wo.FUNCTION,)) if not s.undefined}
    # A stub takes what its callers give, not what the function they name takes:
    # the overlay loaded may hold another function, which reads more of it.
    given = {}
    for _, o, s in program.symbols((wo.FUNCTION,)):
        if s.undefined and s.name.startswith(hb.DISPATCH):
            given.setdefault(s.name, set()).add(o.signature(s))
    for n in stubs:
        takes, gives = signature[n]
        for t, g in sorted(given.get(hb.DISPATCH + n, ())):
            takes = t if len(t) > len(takes) and t[:len(takes)] == takes else takes
            gives = gives or g
        if (takes, gives) != signature[n]:
            print("[native] %s: %d argument(s) handed on, where %s takes %d"
                  % (hb.DISPATCH + n, len(takes), n, len(signature[n][0])))
        dispatched[hb.DISPATCH + n] = (n, (takes, gives))
        defs[hb.DISPATCH + n] = defs.get(n)
    defined, undefined, weak = program.tables()
    missing = {n for n in undefined if n not in defined and n not in weak
               and not n.startswith((hb.DISPATCH, "khn_"))}
    sizes = {s.name: s.size for p in game for s in program.objects[p].symbols
             if s.kind == wo.DATA and s.visible and not s.undefined and not s.flags & wo.WEAK}
    GEN.mkdir(parents=True, exist_ok=True)
    report = hb.generate_ds_glue(missing, defined, weak, symbols, sections, hb.configure_absolute_symbols(),
                                 (table, dtcm_syms), host_defined, sizes, hb.asm_equates())
    glue = (GEN / "ds_glue.c").read_text()
    at = glue.index("extern char ") if "extern char " in glue else len(glue)
    glue = glue[:at] + re.sub(r"^extern char (\w+)\[\];", r"extern void \1(void);", glue[at:], flags=re.M)
    (GEN / "ds_glue.c").write_text(glue)
    for p in compile_shell([GEN / "ds_glue.c"], OUT / "shell"):
        program.objects[str(p)] = read_object(str(p))
    first = wo.Object(wo.fillers([(".rodata.kh_base", 4, 16)] + gaps))
    lost = add_aliases(program, (GEN / "ds_glue.ld").read_text(), first)
    print("[native] %d variables at their DS offsets, %d placeholders, %d names not placed"
          % (placed, len(report["placeholder"]) + len(report["unknown"]), len(lost)), report["unknown"][:5], lost[:5])
    # The dispatch stubs are defined by the generated source: say so before
    # comparing the shapes of the calls.
    for n, (f, want) in dispatched.items():
        signature[n] = want
    probe = wo.Object(b"\0asm\1\0\0\0")
    probe.types = sorted({w for _, w in dispatched.values()})
    probe.functions = [probe.types.index(w) for _, w in dispatched.values()]
    probe.symbols = [wo.Symbol(wo.FUNCTION, 0, n, i) for i, n in enumerate(dispatched)]
    program.objects["probe"] = probe
    need, both = adapters(program, said, defs)
    del program.objects["probe"]
    source, odd = adapter_source(need, dispatched)
    (GEN / "adapters.c").write_text(source)
    print("[native] %d adapters for %d functions; to look at: %s; address taken through one: %d"
          % (len(need), len({n[0] for n in need.values()}), " ".join(odd) or "none", len(both)))
    run(["clang", TARGET, "-O2", "-w", "-ffreestanding", "-fno-builtin", "-c", "-o", str(OUT / "shell/adapters.o"),
         str(GEN / "adapters.c")])
    # Link.
    link = OUT / "link"
    shutil.rmtree(link, ignore_errors=True)
    link.mkdir()
    (link / "0.o").write_bytes(first.bytes())
    files = [str(link / "0.o")]
    for i, (path, o) in enumerate(program.objects.items()):
        p = link / ("%d.o" % (i + 1))
        p.write_bytes(o.bytes())
        files.append(str(p))
    files.append(str(OUT / "shell/adapters.o"))
    (OUT / "objects.json").write_text(json.dumps([None] + [unit_of.get(p) for p in program.objects]))
    (OUT / "link.rsp").write_text("\n".join(files))
    exports = ["__stack_pointer", "kh_io_before", "kh_io_after_write", "kh_code_redirect", "kh_crash_context"]
    r = subprocess.run(["wasm-ld", "--no-entry", "--no-gc-sections", "--error-limit=0", "--global-base=%d" % BASE,
                        "-z", "stack-size=%d" % STACK, "--stack-first", "--export-table", "-Map=" + str(OUT / "game.map"),
                        *["--export=" + e for e in exports], "-o", str(OUT / "game.wasm"), "@" + str(OUT / "link.rsp")],
                       capture_output=True, text=True)
    (OUT / "link.log").write_text(r.stdout + r.stderr)
    errors = [l for l in r.stderr.splitlines() if "error:" in l]
    if r.returncode or "signature mismatch" in r.stderr:
        print("\n".join(sorted(set(errors or r.stderr.splitlines()))[:20]))
        raise SystemExit("[native] link failed: %d error(s), see %s" % (len(errors), OUT / "link.log"))
    check_layout((OUT / "game.map").read_text())
    print("[native] linked: %d KB" % ((OUT / "game.wasm").stat().st_size >> 10), flush=True)


def check_layout(text):
    """Every variable placed must be as far from the first of its section as on the DS."""
    wrong, n = [], 0
    first_of = {}
    for m in re.finditer(r"^ *([0-9a-f]+) +[0-9a-f]+ +[0-9a-f]+ kh\.(\S+)\.([0-9a-f]{8})(\.gap)?$", text, re.M):
        at, section, ds = int(m.group(1), 16), m.group(2), int(m.group(3), 16)
        if m.group(4):
            continue
        n += 1
        first = first_of.setdefault(section, (at, ds))
        if at - first[0] != ds - first[1]:
            wrong.append((section, hex(ds)))
    if wrong:
        raise SystemExit("%d variable(s) not at their DS offsets: %s" % (len(wrong), wrong[:5]))
    return n


MAP_LINE = re.compile(r"^ *([0-9a-f]+) +[0-9a-f]+ +([0-9a-f]+) ( *)(\S.*)$")
MAP_CHUNK = re.compile(r"^.*/(\d+)\.o:\((.*)\)$")


def overlay_reset_table(objects, symbols):
    """What host_build.patch_overlay_reset writes into the program: each
    overlay's variables, (overlay, 0 restored or 1 cleared, address, size)."""
    entries = collections.defaultdict(list)
    out = None
    for line in (OUT / "game.map").read_text().splitlines():
        m = MAP_LINE.match(line)
        if not m:
            continue
        addr, size, indent, what = int(m.group(1), 16), int(m.group(2), 16), len(m.group(3)), m.group(4)
        if not indent:
            out = what
            continue
        c = MAP_CHUNK.match(what)
        if not c or not size or out is None:
            continue
        placed = re.match(r"^kh\.(ov\d{3})\.data\.", out)
        if not (placed or out in (".data", ".bss")):
            continue
        name = c.group(2).split(".", 2)[-1] if not placed else ""
        block = re.match(r"^kh_block_(ov\d{3})_", name)
        sym = symbols.get(name)
        if placed or block:
            module = (placed or block).group(1)
        elif sym and sym[1] in ("data", "bss"):
            module = sym[0]
        else:
            module = eu_units.module_of(objects[int(c.group(1))]) if objects[int(c.group(1))] else ""
        if module and module.startswith("ov"):
            entries[int(module[2:]), int(out == ".bss")].append((addr, size))
    table = []
    for (module, kind), spans in sorted(entries.items()):
        merged = []
        for a, n in sorted(spans):
            if merged and a <= merged[-1][0] + merged[-1][1] + 3:
                merged[-1][1] = max(merged[-1][0] + merged[-1][1], a + n) - merged[-1][0]
            else:
                merged.append([a, n])
        table += [(module, kind, a, n) for a, n in merged]
    saved = sum(e[3] for e in table if not e[1])
    if len(table) > hb.OVERLAY_RESET_ENTRIES or saved > hb.OVERLAY_RESET_SAVED:
        raise SystemExit("overlay reset table full: %d entries, %d bytes" % (len(table), saved))
    print("[native] overlay reset table: %d entries, %d bytes of initial data" % (len(table), saved))
    return table


def address_of(name):
    m = re.search(r"^\s*([0-9a-f]+)\s+[0-9a-f]+\s+[0-9a-f]+\s+%s$" % name, (OUT / "game.map").read_text(), re.M)
    return int(m.group(1), 16)


def to_c():
    """The module as C: every function in the table made to take the same
    arguments first (fpcast-emu), since the game calls through pointers of
    other shapes too."""
    module = OUT / "game.wasm"
    note = C / "module.sha1"
    digest = hashlib.sha1(module.read_bytes() + Path(__file__).read_bytes()).hexdigest()
    if note.exists() and note.read_text() == digest:
        return
    run(["wasm-opt", "-all", "-g", "--fpcast-emu", "--pass-arg=max-func-params@17", str(module), "-o", str(OUT / "game_fp.wasm")])
    shutil.rmtree(C, ignore_errors=True)
    C.mkdir(parents=True)
    run(["wasm2c", "-n", "game", "--num-outputs=16", str(OUT / "game_fp.wasm"), "-o", str(C / "game.c")])
    head = C / "game-impl.h"
    text = head.read_text()
    space = address_of("kh_ds_space")
    if space % 0x10000:
        raise SystemExit("kh_ds_space is not on a page of every host: %x" % space)
    (C / "khn_layout.h").write_text("/* Generated by tools/wasm_build.py. */\n#define KHN_IO 0x%08Xu\n" % (space + 0x02000000))
    table = overlay_reset_table(json.loads((OUT / "objects.json").read_text()), hb.read_symbols())
    (C / "khn_reset.h").write_text(
        "/* Generated by tools/wasm_build.py. */\n#define KHN_RESET_TABLE 0x%08Xu\n#define KHN_RESET_COUNT 0x%08Xu\n"
        "static const u32 khn_reset[][4] = {\n%s};\n" % (address_of("kh_overlay_reset_table"), address_of("kh_overlay_reset_count"),
                                                     "".join("    {%d, %d, 0x%08X, 0x%X},\n" % e for e in table)))
    head.write_text(text + '\n#include "khn_layout.h"\n#include "hooks.h"\n')
    note.write_text(digest)
    # A call of another shape than the function goes through an adapter of the compiler, which loses arguments.
    lost = set(re.findall(r"w2c_game_0x2EL(\w+?)(?:_|0x5F)bitcast", head.read_text())) - {"MTX_Copy44To43_"}
    print("[native] calls of another shape, to look at: %s" % (", ".join(sorted(lost)) or "none"), flush=True)
    print("[native] C: %d MB in %d files" % (sum(p.stat().st_size for p in C.glob("*.c")) >> 20, len(list(C.glob("game_*.c")))), flush=True)


WINDOWS_LIBRARIES = ("user32", "gdi32", "comdlg32", "comctl32", "winmm", "ole32", "shell32", "hid", "setupapi", "uuid", "dxguid")


def to_native(args):
    """The generated C and common, for the machine asked for."""
    support = next(p for p in (Path("/usr/share/wabt/wasm2c"), Path("/usr/local/share/wabt/wasm2c"),
                               Path("/opt/homebrew/share/wabt/wasm2c")) if p.exists())
    out = OUT / args.target
    out.mkdir(parents=True, exist_ok=True)
    if not (support / "wasm-rt.h").exists():  # Debian puts the headers among the system's
        copied = OUT / "wasm-rt"
        copied.mkdir(exist_ok=True)
        for p in [*Path("/usr/include").glob("wasm-rt*.h"), *support.iterdir()]:
            shutil.copy(p, copied / p.name)
        support = copied
    if args.target == "linux":
        cc = ["clang"]
    else:
        zig = os.environ.get("KH_ZIG", sys.executable + " -m ziglang").split()
        cc = [*zig, "cc", "-target", {"macos-arm64": "aarch64-macos.11.0", "macos-x86_64": "x86_64-macos.11.0",
                                       "windows-x86_64": "x86_64-windows-gnu"}[args.target]]
    flags = ["-O2", "-w", "-fno-strict-aliasing", "-fwrapv", "-I", str(C), "-I", str(NATIVE), "-I", str(support),
             "-DWASM_RT_TRAP_HANDLER=khn_trap", "-DWASM_RT_USE_STACK_DEPTH_COUNT=0",
             "-ffile-prefix-map=%s=." % ROOT]  # no folder of the builder's in the program
    sources = sorted(C.glob("game_*.c")) + [support / "wasm-rt-impl.c", NATIVE / "runtime.c",
                                             NATIVE / "front.c", NATIVE / "raster_native.c", NATIVE / "controls.c",
                                             NATIVE / "picture.c"]
    fronts = {"kh_eu_headless": NATIVE / "main_headless.c", "Recoded": MAC / "main_macos.c"}
    applications = [NATIVE / "app.c"]  # their common part
    windows = args.target.startswith("windows")
    if windows:
        fronts["Recoded"] = WINDOWS / "main_windows.c"
        sources += [WINDOWS / "pads_windows.c", WINDOWS / "pad_reports.c"]
        flags.append("-DWASM_RT_SKIP_SIGNAL_RECOVERY=1")  # runtime.c looks at the game's faults, and at no others

    headers = b"".join(p.read_bytes() for d in (C, NATIVE, WINDOWS, support) for p in sorted(d.glob("*.h")))
    headers += b"".join((HOST / n).read_bytes() for n in ("raster.c", "raster.h", "crisp.h"))  # included there

    def one(src):
        o = out / (src.stem + ".o")
        note = o.with_suffix(".key")
        key = hashlib.sha1(repr([cc, flags]).encode() + headers + src.read_bytes()).hexdigest()
        if not (o.exists() and note.exists() and note.read_text() == key):
            run([*cc, *flags, "-c", "-o", str(o), str(src)])
            note.write_text(key)
        return str(o)
    with cf.ThreadPoolExecutor(args.jobs) as pool:
        objs = list(pool.map(one, [*sources, *fronts.values(), *applications]))
    if windows:
        sys.path.insert(0, str(WINDOWS))
        import windows_app
        resources = windows_app.resources(zig, out)
    for (name, _), front in zip(fronts.items(), objs[len(sources):]):
        exe = out / (name + ".exe" if windows else name)
        more = {"linux": ["-rdynamic"], "macos-arm64": ["-Wl,-S"], "macos-x86_64": ["-Wl,-S"],
                    "windows-x86_64": ["-lpthread", *("-l" + n for n in WINDOWS_LIBRARIES)]}.get(args.target, [])
        if name == "Recoded":
            more = [*objs[len(sources) + len(fronts):], *more]
        if windows and name == "Recoded":
            more += [str(resources), "-Wl,--subsystem,windows"]
        run([*cc, "-o", str(exe), *objs[:len(sources)], front, "-lm", *more])
        print("[native] %s (%d MB)" % (exe, exe.stat().st_size >> 20))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    ap.add_argument("--target", default="linux", choices=("linux", "macos-arm64", "macos-x86_64", "windows-x86_64"))
    ap.add_argument("-j", "--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--native-only", action="store_true", help="the module is up to date: only what follows")
    args = ap.parse_args()
    if not args.native_only:
        prepare.prepare()
        build_module(args)
        to_c()
    to_native(args)


if __name__ == "__main__":
    main()
