#!/usr/bin/env python3
"""Make build/game: the sources of the decompilation, ready for this port.

    python3 tools/prepare.py                 make it, or bring it up to date
    python3 tools/prepare.py --save NAME     keep what was edited in build/game: files
                                             a patch already has stay in it, the others
                                             go to patches/NAME.patch
    python3 tools/prepare.py --reset         forget what was edited there

The decompilation (decomp/, a git submodule) is never written to. Its sources
are copied, their hardware addresses marked (hardware.py), and the patches of
patches/ applied in the order of their names.
"""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
from pathlib import Path

import eu_units
import hardware

ROOT, GAME = eu_units.ROOT, eu_units.GAME
DECOMP = ROOT / "decomp"
PATCHES = ROOT / "patches"
STAMP = eu_units.BUILD / "game.stamp"
PARTS = ("eu", "include", "src")
SOURCES = {".c", ".cpp", ".h", ".inc"}
FILE = re.compile(r"^diff --git a/(\S+) ", re.M)


def git(*args, cwd=ROOT, **more):
    # build/game is no repository: git must not take this one's root for it.
    env = {**os.environ, "GIT_CEILING_DIRECTORIES": str(eu_units.BUILD)}
    return subprocess.run(["git", *args], cwd=cwd, env=env, capture_output=True, **more)


def files_of(folder):
    return sorted(p for part in PARTS for p in (folder / part).rglob("*") if p.is_file())


def digest(paths, folder):
    h = hashlib.sha1()
    for p in paths:
        h.update(p.relative_to(folder).as_posix().encode() + b"\0" + hashlib.sha1(p.read_bytes()).digest())
    return h.hexdigest()


def marked(path):
    """A file of the decompilation as it is before the patches."""
    data = path.read_bytes().replace(b"\r\n", b"\n")  # git may have written them so on Windows
    if path.suffix not in SOURCES:
        return data
    text, n = hardware.mark(path.relative_to(DECOMP).as_posix(), data.decode("utf-8", "surrogateescape"))
    return text.encode("utf-8", "surrogateescape") if n else data


def recipe():
    """What build/game is made from."""
    revision = git("rev-parse", "HEAD", cwd=DECOMP, text=True, check=True).stdout.strip()
    made_by = [*sorted(PATCHES.glob("*.patch")), Path(hardware.__file__), Path(__file__).resolve()]
    return revision + " " + digest(made_by, ROOT)


def fetch():
    if not (DECOMP / "eu").is_dir():
        print("[prepare] fetching the decompilation", flush=True)
        subprocess.run(["git", "submodule", "update", "--init", "--depth", "1", "decomp"], cwd=ROOT, check=True)
    if git("status", "--porcelain", "--", *PARTS, cwd=DECOMP, text=True, check=True).stdout:
        raise SystemExit("prepare.py: decomp/ has changes of its own; edit build/game instead, then use --save")


def prepare(reset=False):
    fetch()
    wanted = recipe()
    if STAMP.exists() and GAME.exists() and not reset:
        made, tree = STAMP.read_text().rsplit(" ", 1)
        edited = digest(files_of(GAME), GAME) != tree
        if made == wanted:
            if edited:
                print("[prepare] build/game has edits, not in patches/ yet (--save)", flush=True)
            return
        if edited:
            raise SystemExit("prepare.py: build/game was edited, and has to be made again: --save NAME or --reset first")
    STAMP.unlink(missing_ok=True)
    new = eu_units.BUILD / "game.new"
    shutil.rmtree(new, ignore_errors=True)
    count = 0
    for path in files_of(DECOMP):
        to = new / path.relative_to(DECOMP)
        to.parent.mkdir(parents=True, exist_ok=True)
        to.write_bytes(marked(path))
        count += 1
    patches = sorted(PATCHES.glob("*.patch"))
    for patch in patches:
        r = git("-c", "core.autocrlf=false", "apply", "--whitespace=nowarn", str(patch), cwd=new, text=True)
        if r.returncode:
            raise SystemExit("prepare.py: %s does not apply:\n%s" % (patch.name, r.stderr[-3000:]))
    shutil.rmtree(GAME, ignore_errors=True)
    new.rename(GAME)
    STAMP.write_text("%s %s" % (wanted, digest(files_of(GAME), GAME)))
    print("[prepare] build/game: %d files, %d patches" % (count, len(patches)), flush=True)


def save(name):
    if not re.fullmatch(r"[\w-]+", name):
        raise SystemExit("prepare.py: a name of letters, digits and dashes")
    base = eu_units.BUILD / "game.base"
    shutil.rmtree(base, ignore_errors=True)
    owner = {f: p for p in sorted(PATCHES.glob("*.patch")) for f in FILE.findall(p.read_text(encoding="utf-8", errors="surrogateescape"))}
    parts = {p: [] for p in owner.values()}
    for path in files_of(GAME):
        rel = path.relative_to(GAME)
        before = marked(DECOMP / rel) if (DECOMP / rel).is_file() else None
        if before is None:
            raise SystemExit("prepare.py: %s is not in the decompilation" % rel)
        if before == path.read_bytes():
            continue
        for side, data in (("a", before), ("b", path.read_bytes())):
            to = base / side / rel
            to.parent.mkdir(parents=True, exist_ok=True)
            to.write_bytes(data)
        r = git("-c", "core.autocrlf=false", "diff", "--no-index", "--no-prefix", "-U1", "--no-color", "a/%s" % rel, "b/%s" % rel, cwd=base)
        text = re.sub(rb"(?m)^index .*\n", b"", r.stdout, count=1)
        parts.setdefault(owner.get(rel.as_posix(), PATCHES / (name + ".patch")), []).append(text)
    for patch, texts in parts.items():
        if texts:
            patch.write_bytes(b"".join(texts))
        else:
            patch.unlink()
        print("[prepare] %s: %d file(s)" % (patch.name, len(texts)))
    shutil.rmtree(base, ignore_errors=True)
    STAMP.write_text("%s %s" % (recipe(), digest(files_of(GAME), GAME)))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--save", metavar="NAME")
    ap.add_argument("--reset", action="store_true")
    args = ap.parse_args()
    if args.save:
        save(args.save)
    else:
        prepare(args.reset)


if __name__ == "__main__":
    main()
