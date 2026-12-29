# What the port corrects in the game's sources

The decompilation gives back the DS program exactly when it is compiled by the
DS's compiler. Another compiler and another machine need a few things said that
went without saying there. Each correction sits beside the original line, which
is kept for the DS (`#if defined(__MWERKS__)`).

| Patch | Files | What it is for |
|---|---:|---|
| `1-compiler` | 17 | What only the DS's compiler accepts: addresses of temporary values, casts on the left of an assignment, one ARM instruction. |
| `2-bit-fields` | 36 | Where a structure goes on after bit-fields: the DS's compiler leaves more room. |
| `3-variable-arguments` | 29 | Functions with a variable number of arguments, which the game reads straight from the DS's stack. |
| `4-shared-addresses` | 24 | On the DS, parts of the game that are never loaded together share addresses. The sources sometimes name the wrong one, or take a number for an address. |
| `5-arguments-and-limits` | 20 | Arguments and results that only happen to be in the right register on the DS, and places where the game reads or writes just beyond a variable. |
| `6-wide-view-and-60-fps` | 5 | The game's tests of what is in view and of how far blocks are drawn, which take in more for 16:9 and 60 FPS. |

They are applied in this order by `tools/prepare.py`, to a copy of the sources in
`build/game`. That tool also marks the DS hardware addresses in the copy
(`tools/hardware.py`): 0x04000008 becomes `KH_HW(0x04000008)`.

## To change one

Edit the file in `build/game` and build, with the target that looks at it again:

```sh
cmake --build build --target convert
cmake --build build
```

Then:

```sh
python3 tools/prepare.py --save NAME
```

A file that a patch already has stays in it; the others go to `patches/NAME.patch`.

## To follow the decompilation

```sh
git -C decomp fetch && git -C decomp checkout <version>
python3 tools/prepare.py     # says which patch no longer applies, if any
python3 tools/bitfield_scan.py
git add decomp
```
