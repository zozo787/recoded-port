# Contributing

Corrections and tests on other machines are welcome. For a larger change, open an
issue first, so that nobody works for nothing.

## Rules

- **Nothing of the game in the repository**, in an issue or in a pull request: no
  ROM, picture, sound, text or save data of it, and no link to any. No SDK file or
  compiler either. The icon, `src/icon/`, is the only exception.
- **No built application** either: it holds the game's compiled code. Releases are the
  only place for them.
- **No GPL or LGPL code.** Say where code that is not yours comes from, and add it
  to [CREDITS.md](CREDITS.md) with its licence.
- **Mac and Windows together.** Both have the same options, commands and version
  number. What they can share goes in `src/`; `src/mac/` and `src/windows/` have
  only what each needs.
- **The DS game stays reachable.** An improvement is an option of its own, and with
  the 3D resolution on "Native (DS)" the picture is the DS's.

## To begin

Build as in [Building](docs/BUILDING.md), in VS Code or in a terminal.
Then:

| To change | See |
|---|---|
| The launcher, the options, the controls, the console's parts | `src/`, described in [HOW_IT_WORKS](docs/HOW_IT_WORKS.md) |
| The game's own code | [patches/README.md](patches/README.md): the change is made in `build/game`, then kept as a patch |
| The decompilation itself | [its own repository](https://github.com/ricky074game/kh-recoded-decomp), not here; `decomp/` is never modified |

Keep to the style of the files around: C with four spaces, English, and comments
that say why.

## What is where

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
| `docs/` | [Building](docs/BUILDING.md), [how it works](docs/HOW_IT_WORKS.md), [testing](docs/TESTING.md); [CLAUDE](docs/CLAUDE.md): where the work stands and the maintainer's standing rules, to read first when resuming it |

The game's C sources are not here. They come from the decompilation, linked as a git
submodule at one exact version and never modified: when the port is built, they are
copied, and the small corrections of `patches/` applied to the copy.

## Before a pull request

1. Build both applications: `cmake --build --preset both`. This runs the tests that
   need no ROM ([TESTING](docs/TESTING.md#the-tests-of-every-build)).
2. If the change can be tested so, add it to one of them in `tests/`.
3. Try the change in the game, with your own ROM. [TESTING](docs/TESTING.md) has
   what helps: running without a window, pictures at chosen frames.
4. Say in the pull request what changes for the player, on which system you tried
   it, and what you could not try.

By contributing, you agree that your code is under the [MIT licence](LICENSE), as
the rest.

## To prepare a release

For those who can write to the repository:

1. Change `KH_VERSION` in `src/app.h`, and say what is new in [CHANGELOG.md](CHANGELOG.md)
   under the same number: everything since the last published release, for it is the release's text.
2. Push, and wait until the Build workflow has passed on both systems.
3. On GitHub, Actions > Release > Run workflow. It builds and tests both applications
   and puts them in a draft, which only you see.
4. Try both, then publish the draft: from then on, the launcher of the earlier versions installs it.
