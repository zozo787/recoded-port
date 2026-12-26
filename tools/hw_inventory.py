#!/usr/bin/env python3
"""Inventory of what the EU link needs from the DS: hardware, libraries, assembly.

    python tools/hw_inventory.py [-j N]

Every EU unit is preprocessed the way CodeWarrior sees it (`__MWERKS__`), with
line markers, so each finding is charged to the file that spells it: a game
source, a shared US source or a library source. Writes build/reports/HW_INVENTORY.md
and build/hw_inventory.json (per-file detail, not tracked).

Needs only the checkout and Clang's preprocessor.
"""
import argparse
import collections
import concurrent.futures as cf
import json
import os
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import eu_units  # noqa: E402

ROOT, GAME = eu_units.ROOT, eu_units.GAME
DOC = eu_units.BUILD / "reports" / "HW_INVENTORY.md"
DETAIL = eu_units.BUILD / "hw_inventory.json"
CW_VIEW = ["-E", "-undef", "-nostdinc", "-D__MWERKS__=0x3000", "-D__arm__=1",
           "-D__option(x)=0", "-DKH_HW(a)=(a)", "-w", "-x", "c", "-std=gnu99", "-fms-extensions"]

LINE_MARKER = re.compile(r'^# (\d+) "([^"]*)"')
HEX = re.compile(r"\b0[xX]([0-9a-fA-F]{7,8})[uUlL]*\b")
CALL = re.compile(r"\b([A-Za-z_]\w*)\s*\(")
DEREF = re.compile(r"\*\s*\(\s*(?:const\s+)?(?:volatile\s+)?\w+(?:\s+volatile)?\s*\*\s*\)\s*\(?\s*$")
ASM_FUNC = re.compile(r"\b(?:asm|__asm)\s+(?![({])[\w\s\*]*?\b\w+\s*\([^;{)]*\)\s*\{")
ASM_BLOCK = re.compile(r"\b(?:asm|__asm|__asm__)\s*(?:volatile\s*)?[({]")
FUNC_DEF = re.compile(r"^[A-Za-z_][\w\s\*]*?\b(\w+)\s*\([^;{)]*\)\s*\{", re.M)

# DS address regions a game can touch directly.
REGIONS = [
    (0x04000000, 0x04000000 + 0x1000000, "io"),
    (0x05000000, 0x06000000, "palette"),
    (0x06000000, 0x07000000, "vram"),
    (0x07000000, 0x08000000, "oam"),
    (0x027FF000, 0x02800000, "shared"),
    (0x02FFF000, 0x03000000, "shared"),
]

# 2D registers, by offset within an engine (0x04000000 main, 0x04001000 sub).
IO_NAMES = {
    0x000: "DISPCNT", 0x004: "DISPSTAT", 0x006: "VCOUNT",
    0x008: "BG0CNT", 0x00A: "BG1CNT", 0x00C: "BG2CNT", 0x00E: "BG3CNT",
    0x010: "BG0HOFS", 0x012: "BG0VOFS", 0x014: "BG1HOFS", 0x016: "BG1VOFS",
    0x018: "BG2HOFS", 0x01A: "BG2VOFS", 0x01C: "BG3HOFS", 0x01E: "BG3VOFS",
    0x020: "BG2PA", 0x028: "BG2X", 0x030: "BG3PA", 0x038: "BG3X",
    0x040: "WIN0H", 0x044: "WIN0V", 0x048: "WININ", 0x04A: "WINOUT",
    0x04C: "MOSAIC", 0x050: "BLDCNT", 0x052: "BLDALPHA", 0x054: "BLDY",
    0x060: "DISP3DCNT", 0x064: "DISPCAPCNT", 0x06C: "MASTER_BRIGHT",
}
IO_FIXED = {
    0x040000B0: "DMA0", 0x040000BC: "DMA1", 0x040000C8: "DMA2", 0x040000D4: "DMA3",
    0x04000100: "TM0", 0x04000104: "TM1", 0x04000108: "TM2", 0x0400010C: "TM3",
    0x04000130: "KEYINPUT", 0x04000180: "IPCSYNC", 0x04000184: "IPCFIFOCNT",
    0x04000188: "IPCFIFOSEND", 0x040001A0: "AUXSPICNT", 0x04000204: "EXMEMCNT",
    0x04000208: "IME", 0x04000210: "IE", 0x04000214: "IF",
    0x04000240: "VRAMCNT", 0x04000247: "WRAMCNT", 0x04000280: "DIVCNT",
    0x04000290: "DIV_NUMER", 0x04000298: "DIV_DENOM", 0x040002A0: "DIV_RESULT",
    0x040002A8: "DIVREM_RESULT", 0x040002B0: "SQRTCNT", 0x040002B4: "SQRT_RESULT",
    0x040002B8: "SQRT_PARAM", 0x04000300: "POSTFLG", 0x04000304: "POWCNT1",
    0x04000320: "RDLINES_COUNT", 0x04000330: "EDGE_COLOR", 0x04000340: "ALPHA_TEST_REF",
    0x04000350: "CLEAR_COLOR", 0x04000354: "CLEAR_DEPTH", 0x04000358: "FOG_COLOR",
    0x0400035C: "FOG_OFFSET", 0x04000360: "FOG_TABLE", 0x04000380: "TOON_TABLE",
    0x04000400: "GXFIFO", 0x04000440: "G3 commands", 0x04000600: "GXSTAT",
    0x04000604: "RAM_COUNT", 0x04000610: "DISP_1DOT_DEPTH", 0x04000620: "POS_RESULT",
    0x04000630: "VEC_RESULT", 0x04000640: "CLIPMTX_RESULT", 0x04000680: "VECMTX_RESULT",
    0x04100000: "IPCFIFORECV", 0x04100010: "CARD_DATA",
}

FAMILIES = [
    ("Fixed-point math, heaps and lists, memory copy/fill",
     ("FX_", "FXi_", "VEC_", "MTX_", "CP_", "NNS_Fnd", "NNSi_Fnd", "MI_", "MIi_", "MATH_",
      "STD_", "SVC_", "DGT_", "CRYPTO_"),
     "Low: portable C or host equivalents."),
    ("Display, VRAM and 2D", ("GX_", "GXS_", "GXi_", "G2_", "G2S_", "G2i_", "NNS_G2d",
                               "NNSi_G2d", "NNS_Gfd", "NNSi_Gfd"),
     "High: needs a model of both 2D engines, VRAM banks, palettes and OAM."),
    ("3D", ("NNS_G3d", "NNSi_G3d", "G3_", "G3X_", "G3i_", "G3B_", "G3C_"),
     "High: the geometry engine and rasterizer, fed by the command FIFO."),
    ("OS: threads, alarms, IRQ, arena", ("OS_", "OSi_"),
     "Medium: a host scheduler with the same cooperative semantics and a VBlank tick."),
    ("Sound", ("SND_", "SNDi_", "NNS_Snd", "NNSi_Snd", "PXI_", "PXIi_"),
     "High: sequencing and mixing run on the ARM7; needs a host SSEQ/SBNK/SWAR engine."),
    ("Files and saves", ("FS_", "FSi_", "CARD_", "CARDi_", "CTRDG_"),
     "Low: NitroFS read from the user's ROM, backup to a file."),
    ("Input and platform", ("TP_", "TPi_", "PAD_", "RTC_", "RTCi_", "PM_", "PMi_", "SPI_"),
     "Low."),
    ("Wireless", ("WH_", "WM_", "WMi_", "WFS_", "MB_"), "Stub out, or a separate project."),
    ("MobiClip video", ("Mobi", "MODS_", "MOBI"), "Medium: the decoder kernels are hand-written ARM."),
    ("DS Protect", ("__DSProt", "DSProt", "DSP_"), "Remove."),
]


def family_of(name):
    for title, prefixes, _ in FAMILIES:
        if name.startswith(prefixes):
            return title
    return None


def region_of(value):
    for lo, hi, name in REGIONS:
        if lo <= value < hi:
            return name
    return None


def register_name(value):
    if value in IO_FIXED:
        return IO_FIXED[value]
    if 0x04000000 <= value < 0x04000070 or 0x04001000 <= value < 0x04001070:
        engine = "B " if value & 0x1000 else ""
        off = value & 0xFFF
        base = max((o for o in IO_NAMES if o <= off), default=None)
        if base is not None:
            return engine + IO_NAMES[base]
    if 0x04000440 <= value < 0x040005CC:
        return "G3 commands"
    if 0x04000380 <= value < 0x040003C0:
        return "TOON_TABLE"
    if 0x04000330 <= value < 0x04000340:
        return "EDGE_COLOR"
    if 0x04000360 <= value < 0x04000380:
        return "FOG_TABLE"
    return "0x%08X" % value


def kind_of_file(path):
    """game, library or port: who owns the spelling."""
    if path.startswith(("eu/libs/", "eu/nitro/", "eu/nnsys/", "include/", "eu/portable/")):
        return "library"
    if "/library_" in path or path.startswith("src/arm9/library"):
        return "library"
    if path.startswith(("eu/src/", "src/")):
        return "game"
    return "other"


def classify_asm(unit, text):
    path = unit.lower()
    if "ov104" in path or "dsprot" in path:
        return "DS Protect"
    if "mobiclip" in path or "/ov022/" in path or "mobi" in path:
        return "MobiClip kernels and tables"
    if re.search(r"\b(?:swi|svc)\b", text):
        return "BIOS call wrappers"
    if "/msl/" in path or re.search(r"/(?:_f\w+|_d\w+|_ll_\w+|_u32_div\w*|_s32_div\w*)\.", path):
        return "MSL soft-float and division helpers"
    if path.startswith("libs/"):
        return "NitroSDK routines"
    return "Game routines"


def scan_unit(unit):
    flags = eu_units.include_flags(unit)
    r = subprocess.run(["clang", *CW_VIEW, *flags, str(eu_units.EU / unit)],
                       capture_output=True, text=True, cwd=eu_units.EU)
    result = {"unit": unit, "ok": r.returncode == 0, "files": {}, "asm": None}
    if eu_units.is_asm_file(unit):
        text = (eu_units.EU / unit).read_text(errors="replace")
        result["asm"] = {"kind": classify_asm(unit, text),
                         "bodies": max(1, len(re.findall(r"^\s*(?:\.global|\.globl|EXPORT|arm_func_start)\s", text, re.M)))}
        return result
    if r.returncode:
        result["error"] = r.stderr[:400]
        return result
    current = None
    per_file = result["files"]
    text = r.stdout
    asm_text = []
    for line in text.splitlines():
        m = LINE_MARKER.match(line)
        if m:
            try:
                current = Path(m.group(2)).resolve().relative_to(GAME).as_posix()
            except ValueError:
                current = None
            continue
        if current is None or not line.strip():
            continue
        entry = per_file.setdefault(current, {"hw": collections.Counter(),
                                              "deref": 0, "calls": collections.Counter()})
        for hm in HEX.finditer(line):
            value = int(hm.group(1), 16)
            region = region_of(value)
            if region is None:
                continue
            entry["hw"]["%s %s" % (region, register_name(value) if region == "io" else "0x%08X" % value)] += 1
            if DEREF.search(line[:hm.start()]):
                entry["deref"] += 1
        for cm in CALL.finditer(line):
            name = cm.group(1)
            if family_of(name):
                entry["calls"][name] += 1
        asm_text.append(line)
    body = "\n".join(asm_text)
    if ASM_BLOCK.search(body) or ASM_FUNC.search(body):
        # One body per function definition that holds assembly.
        bodies = len(ASM_FUNC.findall(body))
        for m in FUNC_DEF.finditer(body):
            end = body.find("\n}", m.end())
            if ASM_BLOCK.search(body[m.end():end if end > 0 else None]):
                bodies += 1
        result["asm"] = {"kind": classify_asm(unit, body), "bodies": max(1, bodies)}
    for entry in per_file.values():
        entry["hw"] = dict(entry["hw"])
        entry["calls"] = dict(entry["calls"])
    return result


def literal_spelled(path):
    """True when the file itself writes a hardware address as a number."""
    try:
        text = (GAME / path).read_text(errors="replace")
    except OSError:
        return False
    text = re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)
    return any(region_of(int(m.group(1), 16)) for m in HEX.finditer(text))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    ap.add_argument("-j", "--jobs", type=int, default=os.cpu_count() or 4)
    args = ap.parse_args()

    units = eu_units.units()
    with cf.ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(scan_unit, units))

    files = {}
    callers = collections.defaultdict(collections.Counter)
    asm_kinds = collections.Counter()
    asm_units = collections.defaultdict(list)
    failed = [r["unit"] for r in results if not r["ok"] and not eu_units.is_asm_file(r["unit"])]
    for r in results:
        if r["asm"]:
            asm_kinds[r["asm"]["kind"]] += r["asm"]["bodies"]
            asm_units[r["asm"]["kind"]].append(r["unit"])
        for path, entry in r["files"].items():
            # A header or shared source reached by many units is counted once.
            if path not in files:
                files[path] = entry
            for name, n in entry["calls"].items():
                if kind_of_file(path) == "game":
                    callers[family_of(name)][name] += 0  # names seen
            if kind_of_file(path) == "game":
                for name in entry["calls"]:
                    callers[family_of(name)][name] += 1

    game_files = [p for p in files if kind_of_file(p) == "game" and p.endswith((".c", ".cpp"))]
    hw_game = {p: files[p] for p in game_files if files[p]["hw"]}
    accesses = sum(sum(e["hw"].values()) for e in hw_game.values())
    spelled = [p for p in hw_game if literal_spelled(p)]
    registers = collections.Counter()
    for e in hw_game.values():
        registers.update(e["hw"])
    hw_library = {p: e for p, e in files.items() if kind_of_file(p) == "library" and e["hw"]}

    DETAIL.parent.mkdir(parents=True, exist_ok=True)
    DETAIL.write_text(json.dumps({
        "game_files_with_hw": {p: e["hw"] for p, e in sorted(hw_game.items())},
        "library_files_with_hw": {p: e["hw"] for p, e in sorted(hw_library.items())},
        "calls_by_family": {str(k): dict(v) for k, v in callers.items()},
        "asm_units": asm_units,
        "preprocess_failures": failed,
    }, indent=1, sort_keys=True))

    out = ["# EU hardware and library inventory", "",
           "Generated by `tools/hw_inventory.py`. Do not edit by hand.", "",
           "%d units scanned as CodeWarrior sees them (`__MWERKS__`); %d failed to preprocess."
           % (len(units), len(failed)), "",
           "## Direct hardware access from game code", "",
           "%d of %d game source files reach a hardware address, %d occurrences "
           "(%d behind a pointer cast). %d of them spell the address as a literal "
           "in the file itself rather than through a header macro."
           % (len(hw_game), len(game_files), accesses,
              sum(e["deref"] for e in hw_game.values()), len(spelled)), "",
           "| Register or area | Occurrences | Files |", "|---|---:|---:|"]
    reg_files = collections.Counter()
    for e in hw_game.values():
        reg_files.update(e["hw"].keys())
    for name, n in registers.most_common(60):
        out.append("| %s | %d | %d |" % (name, n, reg_files[name]))
    out += ["", "Files with the most accesses:", "", "| File | Occurrences |", "|---|---:|"]
    for p, e in sorted(hw_game.items(), key=lambda kv: -sum(kv[1]["hw"].values()))[:30]:
        out.append("| `%s` | %d |" % (p, sum(e["hw"].values())))

    out += ["", "## Library calls from game code", "",
            "Distinct game files calling each family, and the most called names.", "",
            "| Family | Port effort | Game files | Distinct functions | Most called |",
            "|---|---|---:|---:|---|"]
    for title, _, effort in FAMILIES:
        names = callers.get(title, {})
        total = sum(names.values())
        top = ", ".join("`%s`" % n for n, _ in collections.Counter(names).most_common(6))
        out.append("| %s | %s | %d | %d | %s |" % (title, effort, total, len(names), top))

    out += ["", "## Assembly to replace", "",
            "%d bodies in %d units." % (sum(asm_kinds.values()),
                                       sum(len(v) for v in asm_units.values())), "",
            "| Kind | Bodies |", "|---|---:|"]
    for kind, n in asm_kinds.most_common():
        out.append("| %s | %d |" % (kind, n))
    out += ["", "## Library sources with hardware access", "",
            "%d library files; they are what a register-level host layer serves." % len(hw_library), ""]
    if failed:
        out += ["## Units that did not preprocess", ""] + ["- `%s`" % f for f in failed[:50]]
    DOC.parent.mkdir(parents=True, exist_ok=True)
    DOC.write_text("\n".join(out) + "\n", encoding="utf-8")
    print("[hw] %d game files with hardware access (%d spelled as literals), %d occurrences; "
          "%d assembly bodies; wrote %s" % (len(hw_game), len(spelled), accesses,
                                            sum(asm_kinds.values()), DOC.relative_to(ROOT)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
