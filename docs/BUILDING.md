# Building Re:coded

Everyone builds their own application, on [Windows](#on-windows-10-or-11), on a
[Mac](#on-a-mac) or on [Linux](#on-linux). It does not need the ROM; playing does.

The first build downloads the decompilation and the tools that are missing, then
compiles the whole game: count about a quarter of an hour, and 2 GB of disk. The next
ones are much shorter.

## On Windows 10 or 11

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

## On a Mac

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

## On Linux

Ubuntu 24.04 builds both applications, but there is none for Linux itself:

```sh
sudo apt install git cmake ninja-build clang lld llvm wabt binaryen python3-venv
git clone https://github.com/zozo787/recoded-port
cd recoded-port
cmake --preset recoded
cmake --build --preset both
```

## Good to know

- **To update** your copy, in a terminal in its folder, then build again:

  ```sh
  git pull --recurse-submodules
  ```

  Without the option, the decompilation would stay at its former version.
- GitHub's "Download ZIP" does not work: it lacks the link to the decompilation.
- The build begins with short [tests](TESTING.md#the-tests-of-every-build) that
  need no ROM. If one fails, it stops and says which.
- Any of the three systems can build both applications: the task "Build Mac and
  Windows", or the preset `both`. Away from a Mac, the Mac's is
  `build/Recoded-mac.zip`, not a `.dmg`.
- The first start, the save and the log: [Mac](../src/mac/README.md),
  [Windows](../src/windows/README.md).
