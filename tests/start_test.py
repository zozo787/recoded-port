#!/usr/bin/env python3
"""Test of the game itself, as far as it goes without a ROM: its own code, compiled
for this machine, sets up its memory, its threads and its interrupts, then asks
for its first files, in their order. It has none, and must say so and stop.

    python3 tests/start_test.py PROGRAM     (kh_eu_headless)
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

FIRST = ["ttl/ttl.p2", "ttl/ttl_en.p2", "mv/MV.p2", "ba/ch/sp.z"]


def start(program, folder, *rom):
    env = {k: v for k, v in os.environ.items() if not k.startswith("KH_")}
    r = subprocess.run([program, *rom], cwd=folder, env={**env, "KH_LANGUAGE": "1", "KH_FAST": "2"}, stdin=subprocess.DEVNULL,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
    text = r.stdout.decode("utf-8", "replace")
    asked = [line.split()[2].rstrip(":") for line in text.splitlines() if line.startswith("[fs] open")]
    return r.returncode, text, asked


def main():
    program, wrong = str(Path(sys.argv[1]).resolve()), []

    def check(what, right, text):
        if not right:
            wrong.append(what)
            print("FAILED: %s\n%s" % (what, text[:3000]))

    with tempfile.TemporaryDirectory() as folder:
        for turn in range(3):  # the same each time
            code, text, asked = start(program, folder)
            check("without a ROM, it says which one it needs", "BK9P" in text, text)
            check("without a ROM, the game asks for its first files", asked[:4] == FIRST, text)
            check("without a ROM, it stops", code != 0, text)
        made_up = bytearray(1 << 20)
        for name, maker, warned in (("us.nds", b"BK9E", True), ("eu.nds", b"BK9P", False)):
            made_up[12:16] = maker
            Path(folder, name).write_bytes(made_up)
            code, text, asked = start(program, folder, name)
            check("%s: says whether it is the right game" % name, ("not BK9P" in text) == warned, text)
            check("%s: the game asks for its first files" % name, asked[:4] == FIRST, text)
        code, text, asked = start(program, folder, "none.nds")
        check("a ROM that is not there: says so", code != 0 and "cannot read the ROM" in text and not asked, text)
    print("the game starts and asks for its files" if not wrong else "%d wrong" % len(wrong))
    return bool(wrong)


if __name__ == "__main__":
    sys.exit(main())
