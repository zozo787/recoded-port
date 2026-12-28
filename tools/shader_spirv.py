#!/usr/bin/env python3
"""Compile the graphics chip's program for Vulkan: src/vulkan_program.h, from
src/raster_shader.h and src/raster_hlsl.h. To run after a change in either:

    python3 tools/shader_spirv.py

It needs glslangValidator, spirv-opt and spirv-val (on Ubuntu: glslang-tools and
spirv-tools; on a Mac: brew install glslang spirv-tools), which building the
port does not: so what it writes is in git. With --check, it only says whether
that is up to date.
"""
import hashlib
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

SRC = Path(__file__).resolve().parents[1] / "src"
OUT = SRC / "vulkan_program.h"
SOURCES = [SRC / "raster_shader.h", SRC / "raster_hlsl.h"]
ENTRIES = ("make", "cut", "draw")
PASSES = ["--strip-debug", "--eliminate-dead-functions", "--convert-local-access-chains", "--eliminate-local-single-block",
          "--eliminate-local-single-store", "--eliminate-local-multi-store", "--eliminate-dead-code-aggressive",
          "--simplify-instructions", "--redundancy-elimination", "--eliminate-dead-code-aggressive", "--compact-ids"]


def mark():
    return hashlib.sha256("".join(p.read_text(encoding="utf-8") for p in SOURCES).encode()).hexdigest()


def hlsl():
    """The string the C compiler would make of raster_hlsl.h."""
    shader = SOURCES[0].read_text(encoding="utf-8")
    shader = shader[shader.index("KH_SHADER(\n") + 11:shader.rindex(")")]
    text = re.sub(r"/\*.*?\*/", "", SOURCES[1].read_text(encoding="utf-8"), flags=re.S)
    parts = []
    for line in text.splitlines():
        if line.startswith("#include"):
            parts.append(shader)
        else:
            parts += [s.encode().decode("unicode_escape") for s in re.findall(r'"((?:[^"\\]|\\.)*)"', line)]
    return "".join(parts)


def words(entry, folder):
    source, raw, made = (folder / f"{entry}.{end}" for end in ("hlsl", "raw.spv", "spv"))
    source.write_text(hlsl().replace("register(u0)", "register(u6)"), encoding="utf-8")
    # Bindings 0 to 7: the settings, the six lists read, the one written. Its
    # functions stay functions: written out wherever they are called, they take 20 times more.
    for command in (["glslangValidator", "-V", "-D", "-Od", "-S", "comp", "-e", entry, "--target-env", "vulkan1.0",
                     "--shift-ssbo-binding", "1", "-o", raw, source],
                    ["spirv-opt", "--target-env=vulkan1.0", *PASSES, raw, "-o", made],
                    ["spirv-val", "--target-env", "vulkan1.0", made]):
        r = subprocess.run([str(c) for c in command], capture_output=True, text=True)
        if r.returncode:
            raise SystemExit(f"{command[0]}, {entry}:\n{r.stdout}{r.stderr}")
    data = made.read_bytes()
    return struct.unpack(f"<{len(data) // 4}I", data)


def main():
    if "--check" in sys.argv:
        good = OUT.exists() and mark() in OUT.read_text(encoding="utf-8")
        print("src/vulkan_program.h is " + ("up to date" if good else "not up to date: python3 tools/shader_spirv.py"))
        return not good
    text = ["/* The graphics chip's program for Vulkan, made by tools/shader_spirv.py from raster_shader.h\n"
            f"   and raster_hlsl.h: not to be changed by hand.\n   {mark()} */\n"]
    with tempfile.TemporaryDirectory() as folder:
        for entry in ENTRIES:
            code = words(entry, Path(folder))
            print(f"{entry}: {len(code) * 4} bytes")
            text.append(f"static const unsigned spirv_{entry}[] = {{\n")
            text += ["    " + ", ".join(f"0x{w:x}" for w in code[i:i + 12]) + ",\n" for i in range(0, len(code), 12)]
            text.append("};\n")
    OUT.write_text("".join(text), encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
