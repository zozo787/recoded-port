# Re:coded on Mac and Windows

The EU version (`BK9P`) of the game as a native program for macOS and Windows,
compiled from the C sources of its
[decompilation](https://github.com/ricky074game/kh-recoded-decomp). It is not an
emulator: the game's own code runs on the computer's processor, and this
repository replaces the console around it.

**No game data is included.** The program reads everything from your own copy of
the European cartridge, as a `.nds` file, when it starts.

This is an independent fan project, not made, approved or supported by Square
Enix, Disney or Nintendo. No rights are granted to the game or its trademarks.

**This project is made with the help of AI**, for its code, its tests and its
documentation.

> **Status: working, still in development.** The game can be played from beginning
> to end, but expect bugs, and keep a copy of your save. Current version: 0.28.

## Where it stands

| | |
|---|---|
| Story | Played to the end credits, by scripted tests that skip some rooms |
| Sound, movies, saves | Working |
| Side quests and optional floors | Visited in every world by automatic tests, not all finished |
| Mac | Played on a real Mac |
| Windows | Tried on a real PC: the game and its settings work |
| Tag Mode (wireless) | Opens, but never finds another player |
| Other versions of the game | Not supported: only the European one (`BK9P`) |

To come: a full play-through with the side quests, and tests on more Windows PCs
and controllers. If something goes wrong, Help > Diagnosis and the log file
([Mac](src/mac/README.md), [Windows](src/windows/README.md)) say what the program
was doing.

## What it adds to the DS game

- 3D Resolution: the DS's own, × 2 or × 4
- 24-bit Colours, Texture and Text Smoothing, 60 FPS
- 16:9 for the upper screen, screens side by side, full screen
- Keyboard, mouse as the stylus, and controllers, with every key to choose

Each is an option of its own. With the 3D resolution on "Native (DS)", the
picture is the DS's.

## Build and play

The build runs on Linux and needs Python 3, clang with `wasm-ld`, wabt, binaryen
and zig:

```sh
sudo apt install clang lld llvm wabt binaryen
pip install ziglang pillow
```

Then, for the Mac, for Windows or for both:

```sh
python3 tools/build.py mac windows
```

The first time, this downloads the decompilation and compiles all of it, which
takes a while. How to start the result: [Mac](src/mac/README.md),
[Windows](src/windows/README.md).

## Where the game's code is

Not here. The C sources of the game come from the decompilation by
[ricky074game](https://github.com/ricky074game) and
[Yokimitsuro](https://github.com/Yokimitsuro),
[kh-recoded-decomp](https://github.com/ricky074game/kh-recoded-decomp), linked as a
git submodule at one exact version and never modified. When the port is built,
its sources are copied and the small corrections of [`patches/`](patches/README.md)
applied to the copy.

| Directory | |
|---|---|
| `src/` | What Mac and Windows share: launcher, options, controls, picture, and what stands for the console (display, 3D, sound, files, saves) |
| [`src/mac/`](src/mac/README.md) | Only what the Mac needs |
| [`src/windows/`](src/windows/README.md) | Only what Windows needs |
| `decomp/` | The decompilation (submodule) |
| [`patches/`](patches/README.md) | What this port corrects in the game's sources |
| `tools/`, `tests/` | Build and checks |
| `docs/` | [How it works](docs/HOW_IT_WORKS.md), [testing](docs/TESTING.md) |

A change to one application is made in the other too: both have the same
version number, options and commands.

## Rules

- No ROM, game asset, SDK binary or compiler in this repository.
- No GPL or LGPL code.

## Credits and licence

This port would not exist without the decompilation. It and the other projects
used are listed in [CREDITS.md](CREDITS.md). The code written for this port is
under the [MIT licence](LICENSE), which gives no right to the game itself.
