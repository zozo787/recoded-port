<div align="center">

<img src="src/icon/256.png" width="144" alt="">

# Re:coded

**Kingdom Hearts Re:coded, as a native program for Mac and Windows**

[![Build](https://github.com/zozo787/recoded-port/actions/workflows/build.yml/badge.svg)](https://github.com/zozo787/recoded-port/actions/workflows/build.yml)

[**Download**](https://github.com/zozo787/recoded-port/releases/latest) · [Features](#features) · [Getting started](#getting-started) · [Controls](#controls) · [FAQ](#faq) · [Known issues](#known-issues) · [Building](docs/BUILDING.md) · [Contributing](CONTRIBUTING.md)

</div>

Re:coded runs the Nintendo DS game on a computer without an emulator: the game's
own code, from its
[decompilation](https://github.com/ricky074game/kh-recoded-decomp), is compiled for
the computer's processor. Around it, this port brings sharper 3D, 60 FPS,
widescreen, and a launcher to set it all.

> [!IMPORTANT]
> **No game data is included.** You need your own copy of the European game
> (`BK9P`), as a `.nds` file.

**Status: working, still in development.** The story can be played from beginning to
end. Expect bugs, and keep a copy of your save.

## Features

- **Sharper 3D**: 3D Resolution at the DS's own, × 2 or × 4, with 24-bit Colours,
  drawn by the graphics chip: Metal on a Mac, Direct3D 11 on Windows, or Vulkan on both
- **60 FPS** in 3D, where the DS game makes 30; the rate can be shown in a corner
- **Texture and Text Smoothing**: slanted lines without steps, and without blur
- **Widescreen**: 16:9 for each screen; in 3D the view is wider, not stretched
- **Your arrangement of the two screens**: one above the other, side by side, the
  lower one in a corner or hidden, full screen
- **Controllers**: Xbox, PlayStation, Nintendo Switch and many others
- **Every key and button to choose**, with the mouse or a stick as the stylus
- **Five languages**, for the game and the launcher: English, French, German, Italian, Spanish
- **Sound, movies and saves** as on the DS; a save already made can be taken along
- **Automatic updates**, from version 0.33: the launcher installs new versions by itself

Each improvement is an option of its own. With the 3D Resolution on "Native (DS)", the
picture is the DS's; colours, smoothing and 60 FPS come with × 2 and × 4.

## Getting started

| | Mac | Windows |
|---|---|---|
| System | macOS 11 or later | Windows 10 or 11 |
| Processor | Apple Silicon or Intel | 64-bit Intel or AMD |
| Game | Your own ROM of the European version | The same |

1. **[Download the latest release](https://github.com/zozo787/recoded-port/releases/latest)**:
   the `.dmg` for a Mac, the `.zip` for Windows. Or build it yourself:
   [Building](docs/BUILDING.md).
2. **Install it.** On a Mac, open the `.dmg` and drag the application to Applications.
   On Windows, extract the `.zip`.
3. **Start it.** The first time, [the system may refuse](#the-system-refuses-to-open-the-application).
   The launcher opens: choose your ROM, once.
4. **Set what you like** in the tabs, then click **Play**.

The settings open again during the game, from the menu. If the game is slow, lower
the 3D Resolution first.

## Controls

These are the keys at first, by their place on a US keyboard. All of them change in the
Controls tab, where the controller is chosen too.

| Nintendo DS | Keyboard | Controller, by place |
|---|---|---|
| A, B | X, Z | Right, lower button |
| X, Y | S, A | Upper, left button |
| L, R | Q, W | Shoulders and triggers |
| Start | Return | Menu |
| Select | Tab, Backspace or right Shift | Options |
| D-pad | Arrows | D-pad or left stick |
| Stylus | Left click on the lower screen | Right stick to aim (its sensitivity can be set), its click to touch |

| Shortcut | Mac | Windows |
|---|---|---|
| Settings | ⌘ , | Ctrl + , |
| Full screen | ⌃ ⌘ F | F11 |
| Screens side by side | ⌘ L | Ctrl + L |
| Upper screen in 16:9 | ⌘ E | Ctrl + E |
| Sound on or off | ⌘ U | Ctrl + U |

## FAQ

### Is it an emulator?

No. The game's C sources are compiled into the program, and this repository replaces
the console around them: display, 3D, sound, files, saves. Only a few routines of the
movie player, which exist in the DS's machine code alone, are read from the ROM and
interpreted. [How it works](docs/HOW_IT_WORKS.md) tells the rest.

### Does the download contain the game?

Not the game to play: it holds the game's compiled code, but no ROM, picture, sound or
text of it. Without your own ROM, the game does not start.

### Does the American or Japanese version work?

No, only the European one (`BK9P`).

### Can I go on with my save?

Yes, with a `.sav` of 64 KB from the European cartridge or an emulator (not a save
state). From version 0.30, click **Import…** in the launcher, under the View tab.
**Export…**, beside it, makes a copy of your save to keep or to take elsewhere.

With 0.29, put the `.sav` next to the ROM, with the same name, before you first click
Play: the port starts from a copy of it.

### Where are my save and my settings?

In `~/Library/Application Support/Recoded` on a Mac, in `%APPDATA%\Recoded` on
Windows. "Folder of the Save", in the File menu, opens it. The save is `recoded.sav`; from
version 0.37 all the settings are in `settings.txt`, which can be read and changed by hand.

### Something goes wrong: what should I send?

The log file, `Recoded.log`: `~/Library/Logs/Recoded.log` on a Mac, in `%APPDATA%\Recoded`
on Windows. From version 0.37 it tells, with the time, what the computer is, the settings,
how the game ran and where in it you were, but not where your ROM is; from version 0.38 no
line names your personal folder. It stays on your computer: nothing sends it but you. Say
about when the problem was; for something seen on the screen, a short video helps.

### How do updates work? Does it use the Internet?

From version 0.33, the launcher asks GitHub for the last release when it opens. If it is
newer, the launcher downloads it, checks that it is the file GitHub announces, puts it in
the place of the application and opens again. Your save and your settings stay. If this
fails, nothing changes and a **Download…** button leads to the release.

From version 0.39, **Check for Updates** under the View tab looks again when you want, and
says whether there is a newer version.

This is the only use of the Internet, and nothing about you or your game is sent. To turn
it off, untick **Automatic Updates** under the View tab: only that button then asks GitHub,
and it installs nothing.

### The system refuses to open the application

It is not signed, so the system asks the first time:

- **Mac**: System Settings > Privacy & Security > "Open Anyway".
- **Windows**: "More info", then "Run anyway".

### And on Linux?

Linux can build both applications, but there is none for Linux itself.

## Known issues

- Tag Mode (wireless) opens, but never finds another player.
- The story was played to the end credits by automatic tests, which skip some rooms. They
  also finished the 15 side quests, once given what each one asks for, and visited the
  optional floors of every world without finishing them all.
- Few Windows PCs and controllers have been tried so far.

A full play-through with the side quests is still to come. If something goes wrong, the
log file and Help > Diagnosis say what the program was doing:
[what to send](#something-goes-wrong-what-should-i-send). What has been played, and how it
is tested: [Testing](docs/TESTING.md).

## Contributing

Corrections, and tests on other machines, are welcome: [CONTRIBUTING.md](CONTRIBUTING.md)
says how to begin and what is where.

This project is made with the help of AI, for its code, its tests and its
documentation.

## Credits and licence

This port would not exist without
[kh-recoded-decomp](https://github.com/ricky074game/kh-recoded-decomp), the
decompilation by [ricky074game](https://github.com/ricky074game),
[Yokimitsuro](https://github.com/Yokimitsuro) and its contributors. It and the other
projects used are listed in [CREDITS.md](CREDITS.md).

The code written for this port is under the [MIT licence](LICENSE), which gives no right
to the game itself, nor to its logo in the icon. This is an independent fan project,
not made, approved or supported by Square Enix, Disney or Nintendo.
