# Credits

## The decompilation

[kh-recoded-decomp](https://github.com/ricky074game/kh-recoded-decomp), by
[ricky074game](https://github.com/ricky074game),
[Yokimitsuro](https://github.com/Yokimitsuro) and its contributors: the C sources
this port compiles, linked in `decomp/`. MIT licence, and CC0 for its `eu/`
directory. The patches of `patches/` quote a few of its lines, under the same
licence: [licenses/kh-recoded-decomp-MIT.txt](licenses/kh-recoded-decomp-MIT.txt).

It brings together ricky074game's work on the American version and
[Yokimitsuro's](https://github.com/Yokimitsuro/khrecoded-decomp) on the European
one, and shares code with
[khdays-decomp](https://github.com/Yokimitsuro/khdays-decomp), the decompilation of
*Kingdom Hearts 358/2 Days* (CC0).

## In the applications

- [SDL_GameControllerDB](https://github.com/mdqinc/SDL_GameControllerDB):
  `src/windows/pads.txt`, the list of known controllers, comes from it, altered. zlib
  licence; the notice is in the file and in the Windows package.
- [MoltenVK](https://github.com/KhronosGroup/MoltenVK), by The Brenwill Workshop and
  Khronos: Vulkan on a Mac, as they build it, in the Mac application. Apache License 2.0;
  its text is in the application. It contains
  [cereal](https://github.com/USCiLab/cereal):
  [licenses/cereal-BSD-3.txt](licenses/cereal-BSD-3.txt).
- [WABT](https://github.com/WebAssembly/wabt): the runtime of its `wasm2c` is
  compiled into the programs. Apache License 2.0:
  [licenses/wabt-Apache-2.0.txt](licenses/wabt-Apache-2.0.txt).
- [Zig](https://ziglang.org), which adds a few routines to the programs:
  [licenses/zig-MIT.txt](licenses/zig-MIT.txt). To the Windows one, it also adds the
  runtime of [mingw-w64](https://www.mingw-w64.org):
  [licenses/mingw-w64.txt](licenses/mingw-w64.txt).

Both packages hold all these licences: in the application's `Contents/Resources/Licences`
on a Mac, in the folder `Licences` on Windows.

## To build

[LLVM](https://llvm.org) (clang, lld), WABT, [Binaryen](https://github.com/WebAssembly/binaryen)
and Zig.

## The game

*Kingdom Hearts Re:coded* belongs to its owners, Disney and Square Enix. This
project is independent of them and of Nintendo, and contains none of the game's
data. The icon of the applications, `src/icon/`, shows the game's logo, which is
theirs too: it only says which game this is, and the MIT licence does not cover it.
