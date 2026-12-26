#!/usr/bin/env python3
"""Build the applications.

    python3 tools/build.py mac            build/Recoded-mac.zip
    python3 tools/build.py windows        build/Recoded-windows.zip
    python3 tools/build.py linux          build/native/linux/kh_eu_headless, for tests
    python3 tools/build.py mac windows    both

The first time takes a while: the decompilation is fetched and its 12,000 files
compiled. After that only what changed is.
"""
import argparse
import os
import shutil
import subprocess
import sys

import eu_units

ROOT = eu_units.ROOT
NEEDED = {"clang": "clang", "wasm-ld": "lld", "llvm-objcopy": "llvm", "wasm2c": "wabt", "wasm-opt": "binaryen"}
STEPS = {
    "linux": ([("--target", "linux")], None),
    "windows": ([("--target", "windows-x86_64")], "src/windows/windows_app.py"),
    "mac": ([("--target", "macos-arm64"), ("--target", "macos-x86_64")], "src/mac/mac_app.py"),
}


def run(*command):
    if subprocess.run([sys.executable, *command], cwd=ROOT).returncode:
        raise SystemExit("build.py: stopped at %s" % " ".join(command))


def check(systems):
    missing = sorted(package for program, package in NEEDED.items() if not shutil.which(program))
    if missing:
        raise SystemExit("build.py: install %s first (see README.md)" % ", ".join(missing))
    if set(systems) - {"linux"}:
        zig = os.environ.get("KH_ZIG", sys.executable + " -m ziglang").split()
        if not shutil.which(zig[0]) or subprocess.run([*zig, "version"], capture_output=True).returncode:
            raise SystemExit("build.py: the Mac and Windows builds need zig: pip install ziglang")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("system", nargs="+", choices=sorted(STEPS))
    ap.add_argument("-j", "--jobs", default=str(os.cpu_count() or 4))
    args = ap.parse_args()
    systems = list(dict.fromkeys(args.system))
    check(systems)
    made = []  # the converted game, which every system shares
    for system in systems:
        targets, package = STEPS[system]
        for target in targets:
            run("tools/wasm_build.py", *target, "-j", args.jobs, *made)
            made = ["--native-only"]
        if package:
            run(package)


if __name__ == "__main__":
    main()
