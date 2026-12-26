#!/usr/bin/env python3
"""Draw saved 3D frames outside the game, to work on the renderer.

  gx_replay.py OUT.png DUMP...    each frame, without (top) and with (bottom)
                                  anti-aliasing and shadows
  gx_replay.py --time DUMP...     time per frame, in ms, at each scale

The dumps (gx_<frame>.bin) come from a run with KH_GX_DUMP=1, beside its
screenshots. They hold the game's textures: keep them under build/.
Builds tools/gx_replay.c with the shell's own src/console/raster.c.
"""
import re
import struct
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EXE = ROOT / "build/gx_replay"
W, H = 256, 192


def draw(dump, *options):
    out = EXE.with_suffix(".ppm")
    r = subprocess.run([str(EXE), *options, str(dump), str(out)], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("%s: %s" % (dump, r.stderr.strip()))
    return out.read_bytes()[-W * H * 3:], r.stdout


def png(path, width, rows):
    raw = b"".join(b"\0" + r for r in rows)
    chunk = lambda kind, d: struct.pack(">I", len(d)) + kind + d + struct.pack(">I", zlib.crc32(kind + d))
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, len(rows), 8, 2, 0, 0, 0))
                           + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    EXE.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["clang", "-O2", "-w", "-no-pie", "-DKH_HOST=1", "-I", str(ROOT / "src/console"), "-o", str(EXE),
                    str(ROOT / "tools/gx_replay.c")], check=True)
    dumps = sys.argv[2:]
    if sys.argv[1] == "--time":
        for d in dumps:
            print("%s  plain %s  with effects %s  x2 %s  x4 %s" % (d, *(
                re.search(r"[\d.]+", draw(d, *o, "-r", "20")[1]).group()
                for o in (("-a", "-s"), (), ("-x", "2"), ("-x", "4")))))
        return
    halves = [[draw(d, *o)[0] for d in dumps] for o in (("-a", "-s"), ())]
    png(sys.argv[1], W * len(dumps),
        [b"".join(p[y * W * 3:(y + 1) * W * 3] for p in half) for half in halves for y in range(H)])


if __name__ == "__main__":
    main()
