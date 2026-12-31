# Testing the port

Tests need your own ROM of the EU cartridge (`BK9P`). Keep it, and every
screenshot, dump and save, under `build/`, which git ignores.

## Without a window

```sh
cmake --preset recoded
cmake --build --preset linux             # the native program
build/native/linux/kh_eu_headless <rom.nds>
python3 tools/host_build.py              # the 32-bit one, which needs lib32gcc-13-dev
build/host32/kh_eu.elf <rom.nds>
```

Both take the same settings and, with `KH_FAST=2`, give the same pictures. The
save is written next to the ROM: name another with `KH_SAVE`, a copy when it is one you play with.

The same preset makes `build/native/linux/Recoded`, the Mac application's code, which GNUstep
runs on Linux; there, Wine can run the Windows one, `build/native/windows-x86_64/Recoded.exe`.

| Variable | Meaning |
|---|---|
| `KH_LANGUAGE` | 1 English, 2 French, 3 German, 4 Italian, 5 Spanish. In the applications it comes before the choice made in the launcher. |
| `KH_INPUT` | Buttons by frame: `KH_INPUT="2000:START,2006:"` holds Start from frame 2000 to 2005. Names: A B SELECT START RIGHT LEFT UP DOWN R L X Y, joined by `+`; `T<x>.<y>` touches pixel (x, y) of the lower screen with the stylus (`100:T128.96,104:`). Up to 4096 entries. For tests in the field: `G<x>/<z>` walks to a place, `A*` presses A now and then, `Y*` also answers Yes, `F*` fights the nearest enemy; `J<x>/<y>/<z>` puts the player at a place and `H` keeps the player's HP full and strength high, the same way in every build. `Z` resets the console once, as the game does to go back to its title. |
| `KH_3D_SCALE` | 1, 2 or 4: "3D Resolution" in the applications: how finely the 3D is drawn, each way. The screenshots grow with it. At 1, the default, the picture is the DS's. |
| `KH_3D_FINE` | "24-bit Colours". 1: at 2 or 4, colours of 8 bits a channel from the renderer to the window, instead of 5: light and shade make no steps. On in the applications. |
| `KH_3D_CRISP` | "Texture and Text Smoothing". 1: at 2 or 4, slanted lines without steps in the textures and in the texts and pictures in front of the 3D (`crisp.h`). On in the applications, for the screens without 3D too. |
| `KH_3D_SMOOTH` | "60 FPS". 1, at 2 or 4: the game makes 30 frames a second in 3D; a moment halfway between two of them is drawn too, from the shapes of both, so 60 are shown, one refresh later. The shapes are paired as the new frame's camera sees both, so that a block is not taken for its neighbour when the camera turns fast; a jump of the camera gets no moment between (`KH_TRACE=camera`: its moves), and a body that turns on its heels keeps its form. With this or `KH_3D_WIDE`, the game's own tests of what is in view take in more (`kh_view_planes`, `kh_view_half`): what comes in is already there. `KH_TRACE=smooth` counts the shapes found from one frame to the next. On in the applications. |
| `KH_3D_WIDE` | "Upper Screen in 16:9". 1, at 2 or 4: a picture of 16:9 (342 pixels of the DS across, not 256). The view goes on to the left and right, nothing is stretched; what the game shows near a border, in 2D or in flat 3D, moves to the picture's (`kh_spread`); flat 3D with a texture is told by its depth, for the mark on an enemy stays on them. Dialogues, menus and the lower screen keep 256; the application may stretch them. |
| `KH_SHOT_EVERY`, `KH_SHOT_DIR` | Write both screens as `shot_NNNNNN.png` every n frames into a directory that exists. |
| `KH_SHOT_FROM` | The first frame `KH_SHOT_EVERY` counts from. |
| `KH_MEM_DUMP` | `1`: with each screenshot, the main memory too, to compare two builds. |
| `KH_EXIT_FRAME` | End the run after frame n. |
| `KH_GPU` | `0`: the graphics chip is never asked. `1`: it is, at once, also without a window, by Metal or Direct3D 11. `vulkan`: the same, by Vulkan. `warp`: on Windows, Microsoft's software one. With any of them but `0`, Vulkan may also be drawn by the processor (llvmpipe). |
| `KH_VULKAN` | Vulkan's library, when it is not the system's or, on a Mac, the application's. |
| `KH_FAST` | `1`: a halt skips ahead to the next display event, timer interrupt or sound alarm instead of sleeping. `2`: the same without reading the host clock at all, so that two runs with the same input are identical (tests). |
| `KH_AUDIO_WAV` | Write the sound to this file: WAV, 16-bit stereo, 32768 Hz. |
| `KH_AUDIO_CMD` | Pipe the same samples (raw, 16-bit little-endian stereo, 32768 Hz) to this command, for example `aplay -q -f S16_LE -c 2 -r 32768` or `pacat --format=s16le --channels=2 --rate=32768`. |
| `KH_SAVE` | Save file (default: the ROM's path with `.sav`). |
| `KH_UTC_OFFSET` | Minutes added to UTC for the real-time clock. |
| `KH_MOVIES` | `0`: skip movies (their scenes run to their end at once). |
| `KH_CHECKPOINT` | `<frame>:<fifo>`: stop there and serve copies (see `checkpoint.c`; `tools/checkpoint.py` drives it). |
| `KH_GX_DUMP` | `1`: with each screenshot, save what its 3D was drawn from (`gx_<frame>.bin`, with the game's textures: keep it under `build/`). |
| `KH_LOG` | Write what the program says to this file. |
| `KH_KEEP_GOING` | `1`: continue past a placeholder. |
| `KH_TRACE` | Comma list, or `all`: `boot,irq,thread,pxi,dma,rom,fs,overlay,backup,wireless,sound,seq,note,touch,movie,timer,vram,gx,gxcmd,gxfx,gxv,gxc,smooth,camera,loop,io,iosite,disp,dispall,input,redirect,script,pos,objects,prof` (`gxfx`: the 3D effects in use, when they change; `movie`: each picture decoded and each frame blitted; `timer`: the game's writes to the timers; `sound`: the sound commands; `seq`: the sequence players that start and stop; `note`: each note, its instrument and channel, or why it was not played; `touch`: automatic sampling, and each stylus sample with the point the game's calibration reads; `iosite`: the instructions that still stop on the I/O page; `dispall`: the display registers every frame). |

Only in the native programs:

| Variable | Meaning |
|---|---|
| `KH_3D_THREADS` | How many threads draw the 3D. |
| `KH_3D_SLOW` | `1`: draw each pixel by itself, to compare with the fast way. |
| `KH_WINDOW` | `1`: the program without a window does the work one asks for, to time it. |
| `KH_WINDOW_SHOT` | The applications write what the window shows to this file, about once a second. |
| `KH_WINDOW_SOUND` | The applications write the sound to this file instead of playing it. |
| `KH_NO_D2D` | Windows: draw the window without Direct2D. |

`KH_RESTART` is the shell's own: the word the game leaves for itself when it
resets the console, handed to the program that takes over.

Debugging: gdb is slow once the I/O page traps (each access stops it); the
crash report prints the return addresses of the frame-pointer chain, and
`KH_TRACE=prof` the hot spots, both for `addr2line -f -e build/host32/kh_eu.elf`.

Speed: in the Station of Awakening the executable uses about 2.8 ms of CPU per
DS frame (16.7 ms) on a cloud VM, most of it in the 3D renderer. A signal costs
about 9.5 µs there for a 32-bit process, which is why the I/O page is reached
through generated calls and not through its stops (about 300 per frame).

## Tools (`tools`)

| Tool | What it is |
|---|---|
| `prepare.py`, `hardware.py` | Make `build/game`, the sources ready for the port. |
| `wasm_build.py`, `wasm_obj.py` | Convert the game to C for 64-bit machines; `CMakeLists.txt` calls them. |
| `app_common.py` | What the packagers of both applications share: version and icon. |
| `eu_units.py` | The EU unit list (every FILE entry of the 108 `delinks.txt`) and the include paths CodeWarrior uses for each. Shared by the other tools. |
| `hw_inventory.py` | Scans every unit of the EU link, as CodeWarrior sees it, for DS hardware access, library calls and assembly. Needs only the checkout and Clang. |
| `address_literals.py` | Lists the functions and variables the host build still names by their DS address (there must be none). |
| `bitfield_scan.py` | Lists the structures where Clang starts a member inside the unit of the bit-field before it, which CodeWarrior gives whole (`u32 a : 7;` then `u8 b[4];`: `b` at +4 on the DS, +1 under Clang); `--fix` inserts a zero-width bit-field before each in `build/game`. Those there are, are in `patches/2-bit-fields.patch`. |
| `host_build.py` | Compiles every kept EU unit for i686 and links the game into one static executable. Needs Clang, `ld.lld`, LLVM binutils and 32-bit libgcc. |
| `checkpoint.py` | Runs tests from a point far into the game without replaying what is before it: `start` stops the program at a frame, `run` starts copies from there, several at once, each with its own input, screenshots and log. |
| `shader_spirv.py` | Compiles the graphics chip's program for Vulkan into `src/vulkan_program.h`; `--check` says whether it is up to date. |
| `gx_replay.py`, `.c` | Draws 3D frames saved with `KH_GX_DUMP=1` outside the game, without and with the effects, or times them at each scale. |

The reports of `hw_inventory.py` and `host_build.py` (what is left out, how each
symbol of the DS toolchain is provided) are written in `build/reports`.

## The tests of every build

They need no ROM. Every build runs them first, and stops when one fails;
`cmake --build build --target check` runs them alone, `ctest --preset tests` again.

| Test (`tests`) | What it checks |
|---|---|
| `files_test.c` | Which file is a save of the game, whether it is damaged (any bit changed is seen), and what is left when one cannot be written. By hand, `build/tests/files_test build/tests/files <rom.nds> <saves>` also checks that the ROM is known, a changed bit seen, and the saves good. |
| `saved_game_test.c` | What the launcher says of a saved game (place, level, time…), from a small ROM made for it; then from damaged ones, which must stop nothing. |
| `update_test.c` | New versions: GitHub's answer, also cut or altered; its refusals and the page asked then, with a stand-in for GitHub, and what the log says of them; the package's SHA-256; zips, damaged ones too; and on a Mac or Windows, an application replaced by another, or left as it was when the package is wrong. |
| `controls_test.c` | The keys, the mouse's and the controllers' buttons, and the lines of the settings that keep the choices. |
| `picture_test.c` | Where the two screens go in every arrangement of the options and several shapes of window, how they are drawn, and the parts of the settings for them and for the sound, damaged ones too. |
| `raster_test.c` | The 3D renderer: simple frames whose picture is known, then random ones, which must be the same drawn 8 pixels at a time by several threads and pixel by pixel. And who draws: the engine chosen, or the next one when there is no chip that can. |
| `gpu_test.c` | The same frames as `raster_test.c`, drawn by this computer's graphics chip and by the processor. On Windows, by Microsoft's software one (`KH_GPU=warp`). Skipped on Linux, where `raster_test.c` runs the chip's program as C. |
| `vulkan_test.c` | The same by Vulkan: on a Mac by MoltenVK, elsewhere if the computer has it; skipped otherwise. On Ubuntu, `mesa-vulkan-drivers` is enough. The build shows which chip has drawn. |
| `shader_spirv.py --check` (in `tools`) | The program compiled for Vulkan is that of `raster_shader.h` as it is now. |
| `between_test.c` | The pictures drawn between two of the game's at 60 FPS: the camera is where the game would have put it, however fast it turns; blocks that spin, and how far blocks are drawn. And what goes to the borders in 16:9: the code down both sides while a backdoor is looked for, not the mark on an enemy. |
| `front_test.c` | The game's clock and the display's: with displays of 60 to 240 refreshes a second, no picture shown twice nor missed, though some take longer to draw; and the FPS counter, steady then, lower when something is lost. The time is simulated. |
| `journal_test.c` | What the journal notes of a made-up game: late pictures, pieces that go and come back, the story, a game that stops, is paused or hidden, a scene skipped, the menu, what changes round it; nothing of an ordinary one, and never the player's folder. |
| `settings_test.c` | The settings' file: each part comes back whatever the others are, the files of 0.36 are taken once and removed only when the new one is written, and any file can be read. |
| `console_test.c` | Decompression, checksums, division, roots, sorting and copies, against known results. |
| `pads_test.c` | Every controller of `pads.txt`, the guess for the others, Sony's and Nintendo's reports. |
| `words_test.py` | The application's texts: all there in the five languages. |

Once the program is built, `start_test.py` starts the game without a ROM, when this
machine can run it: the game's own code sets up its memory and its threads, then
asks for its first files, in their order. What comes after needs a ROM and is not
tested there.

On GitHub, `.github/workflows/build.yml` does all this on a Mac and on Windows at
each change of the code. It does not keep what it builds.

## Reading the log

What `Recoded.log` holds is in [How the port works](HOW_IT_WORKS.md#the-application). To read it:

- "Seen late" lines, under the account of the ten seconds, are the pictures the screen waited more than 30 ms for:
  how long, what took that time, where the player was, and whether they had just been hit. The first line of the
  account counts them, and also those made late that the player did not see.
- "N of them in view": no picture is late while the window is hidden or the game paused, nor in the second after the
  window comes back. The first line and "seen late" are of the time in view alone; "out of view" says how fast the game
  ran meanwhile and what its pictures took. To compare two logs, take their "in all" lines, at the end of each game.
- "Paused" is the game's own pause, the box that Start opens, as the game itself says it is open. Only the player
  pauses the game: it goes on behind a hidden window and while the settings are open. One of less than two seconds has
  a single line, at its end. A scene skipped has a line of its own: the box was open for that, and its time counts as
  paused. The menu is no pause: see below.
- "The menu opens" and "the menu was open for N s" are of the game's own menu, the one Start opens in the field and the
  one of a save point, with the time spent at each page, as the game itself says. What a player calls a pause is
  often this. It hides nothing: its pictures count, and one that came late there says "in the menu". "In the menu for
  N s", after the player's health, and "the menu opened N times" of the last line leave out the one of the title,
  which loads the save. Meanwhile the player is in room -1, as also during a scene or a change of room.
- "The window has not been in front for 1 s" is noted once that lasts a second, so it began a second before; "in front
  again, after N s" counts from its beginning. Another application has the keys then, and the game goes on, seen.
  Neither is said for the settings of the game nor for a hidden window, which have their own lines.
- "The FPS counter at N at least" is the lowest value of "Show the FPS", shown or not, over the seconds in view from end
  to end and in a mission, then when that was and how many seconds were below 60. It counts what moves: a moment
  between two frames that could not be made is one less, though no picture was late; a change of room gives
  much less for a second. Where "60 FPS" is off, 30 is the full pace.
- "Hidden" on a Mac: reduced, wholly covered, on another desktop, or the display is dark. On Windows: the same, but a
  window that others cover is not known to be hidden.
- The power: "the computer saves it" is Low Power Mode on a Mac, the battery saver on Windows, and explains a game that
  is slower without being hot. "Heat" is known on a Mac only. The rate of the sound output is noted on a Mac only.
- "The sound output asks for nothing any more": the system has stopped taking sound, as when a display with
  loudspeakers is unplugged. Sound gaps are "heard" when the sound was on and the game in view.
- "Nothing ran for N s" comes without "goes to sleep" when the system did not say so, or when it was only too busy.
- "Tiles" is how much lies over how much: the chip's work follows it, more than the number of polygons.
- "Pieces gone" is counted, not seen: the scene lost a fifth of its polygons, then had nine tenths of them back
  within twenty frames. That is a defect, or a change of view, or the game's own doing: when a
  wall comes between Sora and the camera, the camera leaps forward and Sora leaves the picture. The line says how far
  the camera went as they left: a defect is more likely when it hardly moved, but not beside a wall, where the game
  hides Sora just before that leap, at the DS's own settings too. It looks only at the game's frames, not at the
  ones made between two of them for 60 FPS.
- Pictures "shown twice" and "not shown" are counted since the last account and in view, then, on the line of the
  display, since the start and wherever the window was.
- "GitHub's API answered 403": it refused to say what the last release is. With "requests left: 0", its limit an
  hour for one Internet address is reached; the line says in how many seconds it answers again. "GitHub's page" is
  the other way, asked then.
- "Refused" polygons are those there was no room for; there should be none.

## What has been played

With the EU ROM, the game boots, plays its logos, shows the title screen (2D
and 3D layers), formats a new save (EEPROM, 64 KB), and with
Start (`KH_INPUT="2000:START,2006:"`) plays the opening movie (MobiClip, with
its sound and subtitles, in real time) and goes into overlay 1, the field: mission `mi/mi/100`, world `W01`, the
Station of Awakening. A pressed every few hundred frames from frame 4800 runs
the opening lines and the controls tutorial, after which the D-pad walks Sora
round the platform, with the map and information panels on the lower screen.
The Station's choices follow (take the sword, give up the staff: each Yes/No
box opens on No), then the Disney Castle scene, the stained-glass stairs and
the next platform, where the first battle against the Shadows runs with its
tutorials (attack, prizes, lock-on, command deck) up to the first level-up and
the stat matrix (install the chip, leave the menu). The save point saves the
game, and the title screen loads it back. The door leads to the Destiny
Islands: Wakka's block, the chip to install, the backdoor on the shack's roof,
the first system sector (two floors, the link, the terminal and its rewards),
the bridge, the duel with Tidus, the cave and the Darkside (defeat and
Continue too).

The story has been played on from there to the end credits and the save of the
finished game: Traverse Town, Wonderland, Olympus Coliseum, Agrabah, Hollow
Bastion, Riku's data and Castle Oblivion, with their bosses, system sectors,
side-scrolling and rail stages. This was done with scripted input and test aids
(`KH_INPUT`'s jumps and full health), so not every room was walked through. The
15 side quests were finished in the same way, once given what each one asks for;
the optional floors were visited in every world, but not all finished.
The 64-bit build has been compared with the 32-bit one, picture by picture, on
saves from every world.
The sound plays all along: the title theme (a stream), the Station's music (a
sequence) and the menu and step effects. Start opens the field menu (Config,
Tutorials, Sora's stats); the stylus skips the logos as A does.

"Title Screen" in the save menu, the avatar menu and the theatre end with a reset
of the console: the shell starts the game again, with the word it left for itself
at 0x027FFC20 (`kh_restart`: the 32-bit program replaces itself, the native one
makes the module anew and keeps its window).
