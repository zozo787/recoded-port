"""The EU translation units and how a host compiler reaches their headers.

Shared by the tools. The unit list is what `eu/tools/configure.py` compiles:
every FILE entry of the 108 module `delinks.txt` files. Include paths follow
`eu/tools/_run_mwcc.py`: a wrapper around a shared US source (`#include
"src/....c"`) is compiled from the repository root with its `include/`; every
other unit is compiled from `eu/`.
"""
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
GAME = BUILD / "game"  # the game's sources, as prepare.py makes them
EU = GAME / "eu"
SHARED = ROOT / "src"  # the port's files for every system; those of one are in mac/ and windows/
# The files of the native program, around the converted game. The others stand
# for the console and are compiled with the game.
NATIVE_FILES = {"app.c", "controls.c", "files.c", "front.c", "gpu_vulkan.c", "journal.c", "main_headless.c", "picture.c", "platform_wasm.c",
                "raster_native.c", "runtime_native.c", "saved_game.c", "settings.c", "update.c", "words.c"}
SHARED_INCLUDE = re.compile(r'#include "(src/[^"]+\.(?:c|cpp|cp|cc))"')


def console_files():
    """The files of src/ that stand for the console, sorted."""
    return sorted(p for p in SHARED.glob("*.c") if p.name not in NATIVE_FILES)


def units():
    """Source paths relative to eu/, sorted."""
    out = set()
    for delinks in (EU / "config" / "arm9").rglob("delinks.txt"):
        for line in delinks.read_text(encoding="utf-8").splitlines():
            if line.endswith(":") and "/" in line and not line.startswith(" "):
                out.add(line[:-1])
    return sorted(out)


def assembly_units():
    """Units with assembly, from hw_inventory.py's scan, which is run when there is none yet."""
    scan = BUILD / "hw_inventory.json"
    if not scan.exists():
        print("scanning the sources first (hw_inventory.py)", flush=True)
        subprocess.run([sys.executable, str(Path(__file__).with_name("hw_inventory.py"))], check=True)
    return {u for v in json.loads(scan.read_text())["asm_units"].values() for u in v}


def module_of(unit):
    """Module name of a unit (main, itcm, dtcm, ovNNN) from its delinks file."""
    return _module_map().get(unit)


_MODULES = None


def _module_map():
    global _MODULES
    if _MODULES is None:
        _MODULES = {}
        root = EU / "config" / "arm9"
        for delinks in root.rglob("delinks.txt"):
            rel = delinks.parent.relative_to(root)
            name = "main" if rel == Path(".") else rel.parts[-1]
            for line in delinks.read_text(encoding="utf-8").splitlines():
                if line.endswith(":") and "/" in line and not line.startswith(" "):
                    _MODULES[line[:-1]] = name
    return _MODULES


def is_wrapper(unit):
    path = EU / unit
    match = SHARED_INCLUDE.search(path.read_text(encoding="utf-8", errors="replace"))
    return bool(match) and (GAME / match.group(1)).is_file()


def include_flags(unit):
    """-I flags for a unit, in the order CodeWarrior searches."""
    if is_wrapper(unit):
        return ["-I", str(GAME), "-I", str(GAME / "include")]
    return ["-I", str(EU), "-I", str(GAME / "include"), "-I", str(GAME)]


def is_cxx(unit):
    return Path(unit).suffix.lower() in (".cpp", ".cp", ".cc")


def is_asm_file(unit):
    return Path(unit).suffix.lower() in (".s", ".asm")
