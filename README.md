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
> to end, but expect bugs, and keep a copy of your save.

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
- 16:9 for each screen, screens side by side, full screen
- The game and the launcher in English, French, German, Italian or Spanish
- Keyboard, mouse as the stylus, and controllers, with every key to choose

Each is an option of its own. With the 3D resolution on "Native (DS)", the
picture is the DS's.

## Build and play

There is no application to download here: once built, it holds the game's
compiled code. Everyone builds their own, in three steps.

**1. What the build needs.** It is made with [CMake](https://cmake.org), and makes
the Mac and the Windows application from the same system. On Ubuntu 24.04:

```sh
sudo apt install git cmake ninja-build clang lld llvm wabt binaryen python3-venv
```

On macOS 13 or later (it should do the same there, but nobody has tried yet):

```sh
brew install cmake ninja llvm@18 binaryen
```

On Windows 10 or 11 (tried with the Windows versions of these programs, but not yet
on a real PC), install:

- [Visual Studio Code](https://code.visualstudio.com/)
- [Git](https://git-scm.com/download/win)
- [Python](https://www.python.org/downloads/) 3
- [CMake](https://cmake.org/download/), with "Add CMake to the PATH"
- [Ninja](https://github.com/ninja-build/ninja/releases/latest/download/ninja-win.zip):
  put its `ninja.exe` in `C:\Program Files\CMake\bin`
- [LLVM 18.1.8](https://github.com/llvm/llvm-project/releases/download/llvmorg-18.1.8/LLVM-18.1.8-win64.exe)

**2. The sources,** with git (not GitHub's "Download ZIP", which lacks the link to
the decompilation). In VS Code: Clone Git Repository, with the address of this
page. In a terminal:

```sh
git clone https://github.com/zozo787/recoded-port
cd recoded-port
```

**3. The build,** in VS Code or in a terminal.

With VS Code: open the folder of the repository, then Terminal > Run Build
Task. This builds both; Terminal > Run Task has each alone. The extensions it
proposes, CMake Tools and C/C++, give the same in the status bar.

In a terminal:

```sh
cmake --preset recoded
cmake --build --preset both     # or mac, or windows
```

The first time, this downloads the decompilation and what else is missing (zig,
wabt 1.0.34 when the system has another, and binaryen on Windows), then compiles
the whole game: it takes several minutes. How to start the result: [Mac](src/mac/README.md),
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
| `src/icon/` | The icon of both applications. For one of your own: a picture at `build/icon.png` (this needs the Python module Pillow) |
| `decomp/` | The decompilation (submodule) |
| [`patches/`](patches/README.md) | What this port corrects in the game's sources |
| `CMakeLists.txt`, `CMakePresets.json`, `cmake/` | The build |
| `tools/`, `tests/` | The conversion of the game's sources, and checks |
| `docs/` | [How it works](docs/HOW_IT_WORKS.md), [testing](docs/TESTING.md) |

A change to one application is made in the other too: both have the same
version number, options and commands. To take part: [CONTRIBUTING.md](CONTRIBUTING.md).

## Rules

- No ROM, game asset, SDK binary or compiler in this repository. The one
  exception is the applications' icon, `src/icon/`, which shows the game's logo.
- No GPL or LGPL code.

## Credits and licence

This port would not exist without the decompilation. It and the other projects
used are listed in [CREDITS.md](CREDITS.md). The code written for this port is
under the [MIT licence](LICENSE), which gives no right to the game itself, nor
to its logo in the icon.
