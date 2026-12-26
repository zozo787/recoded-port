#!/usr/bin/env python3
"""Test of what the application says (../src/words.c): every text given to say()
is there in the five languages, with the same %s, %d and line breaks, and none
is there for nothing.

    python3 tests/words_test.py
"""
import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "src"
TEXT = r'"(?:[^"\\]|\\.)*"'
# Those that are the same in all are not in the table, and named here.
SAME = {"60 FPS"}


def main():
    wrong = []
    table = (SRC / "words.c").read_text(encoding="utf-8").split("words[][LANGUAGES] = {", 1)[1].split("\n};", 1)[0]
    table = re.sub(r"/\*.*?\*/", "", table)
    rows = [re.findall(TEXT, row) for row in re.findall(rf"\{{((?:\s*{TEXT},?)+)\s*\}}", table)]
    for row in rows:
        if len(row) != 5 or '""' in row:
            wrong.append(f"not in five languages: {row[0]}")
        for text in row[1:]:
            for what in (r"%[^% ]", r"\\n"):
                if re.findall(what, text) != re.findall(what, row[0]):
                    wrong.append(f"not the same {what} as {row[0]}: {text}")
    known = [row[0] for row in rows]
    wrong += [f"there twice: {text}" for text in sorted(set(known)) if known.count(text) > 1]

    sources = "".join(p.read_text(encoding="utf-8") for p in sorted(SRC.rglob("*.c")) if p.name != "words.c")
    said = set(re.findall(rf"\bsay\(({TEXT})\)", sources)) | set(re.findall(rf"\{{DO_[^{{}}]*, ({TEXT})\}}", sources))
    wrong += [f"not in words.c: {text}" for text in sorted(said) if text not in known and text[1:-1] not in SAME]
    written = set(re.findall(TEXT, sources))
    wrong += [f"nothing says it: {text}" for text in known if text not in written]
    print("\n".join(wrong) or f"{len(rows)} texts in five languages, {len(said)} of them said by name")
    return bool(wrong)


if __name__ == "__main__":
    sys.exit(main())
