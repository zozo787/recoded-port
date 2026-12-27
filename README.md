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
compiled code. Everyone builds their own. To play, you also need your own ROM of the
European game; building does not need it.

The first build downloads the decompilation and the tools that are missing, then
compiles the whole game: count about a quarter of an hour, and 2 GB of disk. The next
ones are much shorter.

### On Windows 10 or 11

Everything is done in Visual Studio Code.

1. Install [Visual Studio Code](https://code.visualstudio.com/) and open it.
2. In the menu Terminal > New Terminal, install the tools with these two commands
   (answer Y if Windows asks to accept their terms):

   ```sh
   winget install Git.Git Python.Python.3.13 Kitware.CMake Ninja-build.Ninja
   ```

   ```sh
   winget install LLVM.LLVM --version 18.1.8
   ```

3. Close Visual Studio Code and open it again, so that it finds them.
4. Press F1, choose **Git: Clone** and give it
   `https://github.com/zozo787/recoded-port`. Open the folder when it proposes to,
   and trust it. The extensions it recommends are not needed to build.
5. In the menu Terminal > Run Task, choose **Build Windows**.
6. When it ends, the application is in the folder of the repository:
   `build\Recoded-windows.zip`. Extract it, start `Recoded.exe` and choose your ROM.

### On a Mac

On Apple Silicon with macOS 15 or later:

1. Install [Homebrew](https://brew.sh). It brings Apple's command line tools too,
   with git and Python.
2. In the Terminal, install the tools, then take the repository:

   ```sh
   brew install cmake ninja llvm@18 binaryen
   ```

   ```sh
   git clone https://github.com/zozo787/recoded-port
   cd recoded-port
   ```

3. Build:

   ```sh
   cmake --preset recoded
   cmake --build --preset mac
   ```

   Or open the folder in Visual Studio Code and choose **Build Mac** in the menu
   Terminal > Run Task.
4. Open `build/Recoded-mac.dmg`, drag the application to Applications, start it
   from there and choose your ROM.

The application itself is made for any Mac with macOS 11 or later, Intel ones too.
But to build on an Intel Mac or an older macOS, Homebrew has to compile LLVM first,
which takes very long: better build on another computer.

### On Linux

Ubuntu 24.04 builds both applications, but there is none for Linux itself:

```sh
sudo apt install git cmake ninja-build clang lld llvm wabt binaryen python3-venv
git clone https://github.com/zozo787/recoded-port
cd recoded-port
cmake --preset recoded
cmake --build --preset both
```

### Good to know

- **To update** your copy, in a terminal in its folder, then build again:

  ```sh
  git pull --recurse-submodules
  ```

  Without the option, the decompilation would stay at its former version.
- GitHub's "Download ZIP" does not work: it lacks the link to the decompilation.
- The build begins with short [tests](docs/TESTING.md#the-tests-of-every-build) that
  need no ROM. If one fails, it stops and says which.
- Any of the three systems can build both applications: the task "Build Mac and
  Windows", or the preset `both`. Away from a Mac, the Mac's is
  `build/Recoded-mac.zip`, not a `.dmg`.
- The first start, the save and the log: [Mac](src/mac/README.md),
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
