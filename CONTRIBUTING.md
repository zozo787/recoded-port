# Contributing

Corrections and tests on other machines are welcome. For a larger change, open an
issue first, so that nobody works for nothing.

## Rules

- **Nothing of the game in the repository**, in an issue or in a pull request: no
  ROM, picture, sound, text or save data of it, and no link to any. No SDK file or
  compiler either. The icon, `src/icon/`, is the only exception.
- **No built application**: it holds the game's compiled code.
- **No GPL or LGPL code.** Say where code that is not yours comes from, and add it
  to [CREDITS.md](CREDITS.md) with its licence.
- **Mac and Windows together.** Both have the same options, commands and version
  number. What they can share goes in `src/`; `src/mac/` and `src/windows/` have
  only what each needs.
- **The DS game stays reachable.** An improvement is an option of its own, and with
  the 3D resolution on "Native (DS)" the picture is the DS's.

## To begin

Build as in the [README](README.md#build-and-play), in VS Code or in a terminal.
Then:

| To change | See |
|---|---|
| The launcher, the options, the controls, the console's parts | `src/`, described in [HOW_IT_WORKS](docs/HOW_IT_WORKS.md) |
| The game's own code | [patches/README.md](patches/README.md): the change is made in `build/game`, then kept as a patch |
| The decompilation itself | [its own repository](https://github.com/ricky074game/kh-recoded-decomp), not here; `decomp/` is never modified |

Keep to the style of the files around: C with four spaces, English, and comments
that say why.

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
