# Building Re:coded

To play, the [latest release](https://github.com/zozo787/recoded-port/releases/latest) is enough.
This is to build it yourself, or to change it.

Windows, macOS and Linux can each build both applications. The ROM is not needed to
build, only to play.

## 1. Install the tools

### Windows

For Windows 10 or 11:

- [Git](https://git-scm.com/downloads/win)
- [CMake](https://cmake.org/download/) 3.21 or later
- [Ninja](https://github.com/ninja-build/ninja/releases)
- [Python 3](https://www.python.org/downloads/)
- [LLVM 18.1.8](https://github.com/llvm/llvm-project/releases/tag/llvmorg-18.1.8)
  (`LLVM-18.1.8-win64.exe`)

Git, CMake and Ninja must be on the `PATH`. Visual Studio is not needed. To install
them all from a terminal instead, which also sets the `PATH`:

```sh
winget install Git.Git Kitware.CMake Ninja-build.Ninja Python.Python.3.13
winget install LLVM.LLVM --version 18.1.8
```

Then open a new terminal, which finds them.

### macOS

For Apple Silicon with macOS 15 or later, with [Homebrew](https://brew.sh):

```sh
brew install cmake ninja llvm@18 binaryen
```

On an Intel Mac or an older macOS, Homebrew has to compile LLVM first, which takes
very long: better build on another computer. The application itself is made for any
Mac with macOS 11 or later, Intel ones too.

### Linux

For Ubuntu 24.04:

```sh
sudo apt install git cmake ninja-build clang lld llvm wabt binaryen python3-venv
```

## 2. Clone the repository

```sh
git clone https://github.com/zozo787/recoded-port
cd recoded-port
```

The decompilation, a submodule, comes by itself with the first build. GitHub's
"Download ZIP" does not work: it lacks the link to it.

## 3. Build

```sh
cmake --preset recoded
cmake --build --preset windows
```

| Preset | What it makes |
|---|---|
| `windows` | `build/Recoded-windows.zip`: extract it and start `Recoded.exe` |
| `mac` | `build/Recoded-mac.dmg`: drag the application to Applications (a `.zip` when not built on a Mac) |
| `both` | The two |

The first build downloads what is missing and compiles the whole game: count about a
quarter of an hour, and 2 GB of disk. The next ones are much shorter. It begins with
short [tests](TESTING.md#the-tests-of-every-build), and stops if one fails.

**In Visual Studio Code**, open the folder, then Terminal > Run Task > **Build Windows**
or **Build Mac** does the same.

The first start, the save and the log: [Mac](../src/mac/README.md#play),
[Windows](../src/windows/README.md#play).

## To update

```sh
git pull --recurse-submodules
```

Then build again. Without the option, the decompilation would stay at its former
version.
