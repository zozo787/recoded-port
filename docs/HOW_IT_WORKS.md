# How the port works

From the game's sources to a program of the Mac or of Windows. How to build it:
[BUILDING.md](BUILDING.md). Settings for tests: [TESTING.md](TESTING.md).

There are two ways to the same game, from the same sources and the same shell
(the files of `src/` that stand for the console, listed [below](#what-stands-for-the-console)):

- the **native 64-bit program**, which is the one to play;
- a **32-bit Linux program**, closer to the DS, used to check the other one.

## The game's sources

`tools/prepare.py` makes `build/game` from the decompilation (`decomp/`, never
written to): it copies the sources, marks the DS hardware addresses in them, and
applies `patches/`. What the patches are for, and how to change them:
[patches/README.md](../patches/README.md).

Addresses are marked by `tools/hardware.py`: every literal I/O register, palette,
VRAM, OAM, data TCM and shared-work-area address becomes `KH_HW(0x04000008)`.
`src/kh_hw.h`, included ahead of every source, maps it into `kh_ds_space`, the
memory standing for the DS range 0x02000000-0x07FFFFFF, with main RAM mirrored
every 4 MB as on the DS except the data TCM. A literal behind a pointer cast is
always marked. Otherwise it is left alone when it is a bit-mask, shift or
comparison operand, a `case` label, a word of a data table, or the control word
of a BIOS copy call. A round value such as 0x04000000, as often a flag as an
address, is marked only in address arithmetic, in an address-named macro, or as
the initial value of a pointer or address variable. Main RAM literals are not
marked: they are as often sizes and constants as addresses.

## The native 64-bit program (`src`, `src/mac`, `src/windows`)

The game keeps addresses in 32-bit fields and tables, so a 64-bit program
cannot simply be compiled from it. `tools/wasm_build.py` goes through a 32-bit
machine that every host can carry: the C sources are compiled to WebAssembly,
linked, and translated back to C (`wasm2c`); that C, the files of the table
below and those of the system are then compiled for the host. The result is an
ordinary native program: no browser, no emulated console. One part is still
interpreted: the movie player's few routines written in the DS's machine code,
read from the ROM (`arm.c`, below).

[`CMakeLists.txt`](../CMakeLists.txt) runs it when the port's files or the
decompilation change, compiles the C it writes (`build/native/c`) with the
program around it for each system, then calls the packager of each. For a Mac
and for Windows the compiler is zig's (`cmake/zig.cmake`), on any machine.

It needs clang and wasm-ld, wabt (`wasm2c`), binaryen (`wasm-opt`) and, for
macOS and Windows, zig (`pip install ziglang`); no Apple SDK: the application
opens the system's frameworks when it starts.

| File of `src` | |
|---|---|
| `abi.h` | Structure alignment of the DS compiler, included everywhere. |
| `platform_wasm.c` | The platform layer, inside the module. |
| `runtime_native.c`, `runtime_native.h`, `hooks.h` | Memory, files, clocks, thread stacks (fibers on Windows), the I/O page. |
| `raster_native.c` | The renderer of the shell (`src/raster.c`), compiled for the machine and shared between several threads (`KH_3D_THREADS` sets how many). On a Mac they ask for its frugal cores; as soon as two pictures running take long, for the quick ones, until it is calm again. `KH_3D_SLOW=1` draws each pixel by itself, to compare. |
| `raster_shader.h`, `raster_gpu.h`, `gpu.h` | The same renderer for the graphics chip, at × 2 and × 4: one text that Metal, Direct3D 11, Vulkan and C read, run for each pixel over the polygons that touch its tile, in their order; and what the processor prepares for it. Same rules, same picture, but for a pixel here and there where a division is rounded otherwise. The chip begins a picture as soon as it is known, while the game goes on: the one halfway at the VBlank, then the game's own; if a texture changes meanwhile, it is drawn anew. The processor draws ("Software Rendering") at the DS's size, while the chip gets ready, without a chip that can or when it fails, and when it is chosen; without a Vulkan that can, the system's own way does: the log and Help > Diagnosis say which and why. |
| `mac/gpu_metal.c`, `windows/gpu_direct3d.c` | That chip, by the system's own way: Metal or Direct3D 11. |
| `gpu_vulkan.c`, `vulkan_part.h` | That chip, by Vulkan, on both. On a Mac this is [MoltenVK](https://github.com/KhronosGroup/MoltenVK), which the build downloads and puts in the application. |
| `raster_hlsl.h`, `vulkan_program.h` | What goes round `raster_shader.h` for Direct3D and Vulkan, and the program compiled for Vulkan. After a change in the first or in `raster_shader.h`: `python3 tools/shader_spirv.py`, or a test says that it is missing. |
| `front.c` | Pictures, keys and sound between the game's thread and the window's; how many pictures a second were really shown, by the time the window took them, for "Show the FPS". The window tells it when the display begins a refresh: where that is 60 a second or a multiple, the game's clock follows the display's (0.3 % faster than the DS's 59.83), so that each refresh has its new picture, and two may wait their turn when one took long; elsewhere each goes its own way. |
| `main_headless.c` | No window: scripts and screenshots, as the 32-bit build. `KH_WINDOW=1` adds the work a window asks for, to time it. |
| `controls.c` | Which key of the keyboard, of the mouse and of a controller is which of the console's, and the lines of the settings that keep the choice. |
| `words.c` | What the application says, in the cartridge's five languages. A text is `say("…")` in English everywhere else; a new one needs its line here. |
| `picture.c` | Where the two screens go, how they are enlarged, the controller's pointer, the choices about picture and sound. |
| `files.c`, `files.h` | The player's files: whether the ROM is the cartridge as it was sold (read whole on a thread of its own), which file is a save of the game and whether the game can read all of it (its own SHA-1, on each of its two games' two copies), and a save written so that the old one stays if it fails. |
| `journal.c`, `journal.h`, `told.h` | The journal: what went on, counted and written in `Recoded.log`. The game's side tells of each frame it sends, of its own pause and of its menu (`told.h`, `trace.c`). |
| `saved_game.c`, `saved_game.h` | What a save holds, for the launcher: place, level, time, munny, difficulty. The names of places and what the chips give are read in the player's ROM (`db/&.p2`, `db/db.p2`, `ui/smx_map.z`), as the game does. |
| `settings.c`, `settings.h` | The player's choices, in one file with a part for each kind; it takes those of the files each kind had until 0.36. |
| `update.c`, `update.h` | A new version: the two ways to ask GitHub for the last release and what it answers, the package's SHA-256, and the reading of a zip. Each system's `update_*.c` fetches the package and puts it in the application's place. |
| `app.c`, `app.h` | What the applications do, whatever the system: their commands and options, the player's files, the device that plays, and the settings' window. Before the game that window is the launcher (the ROM, the options, Play); during it, it opens again from the menu. |

The files of each system: [mac](../src/mac/README.md), [windows](../src/windows/README.md).

With the fixed clock (`KH_FAST=2`) the native build and the 32-bit one give the
same trace and the same pictures from the start to the end of the first world
(23600 frames; the 32-bit side compiled with SSE arithmetic, since x87's
80-bit intermediate values round differently).

On the DS an interrupt comes between any two instructions. Here one is taken
when the game halts, looks at a hardware register or talks to the ARM7; so that
no loop waits for ever, `wasm_build.py` also puts a check (`kh_loop`,
`src/time.c`) in every loop of the game that calls something or reads volatile
memory (`KH_TRACE=loop` tells when it was needed).

### When adding to it

- A call from the game's side to the system (`kh_...`) goes in `platform_wasm.c` and in `platform_linux.c`, or
  the 32-bit program stops there. No build tries that program by itself: start it once.
- A file for the native program alone goes in `NATIVE_FILES` (`tools/eu_units.py`) and in the list that
  `CMakeLists.txt` leaves out, or it is converted with the game.
- A change to a file of the game's side converts the whole game again: several minutes.
- `long` has 32 bits on Windows: an address is a `kh_address` (`host.h`).
- The Python tools keep to what Python 3.9 has, macOS's own.

## The application

The application opens on its launcher, where the ROM is chosen once and the
options are set; `--play` goes straight to the game. An option added to `app.c`
is in the launcher and the settings of both systems. "Back to the Launcher" in
the menu starts the program again. The save is
`~/Library/Application Support/Recoded/recoded.sav`, which starts as a copy of
the `.sav` next to the ROM if there is one, with the settings beside it;
`~/Library/Logs/Recoded.log` is the journal. On Windows all are in
`%APPDATA%\Recoded`. The settings are one text file, `settings.txt`, with a part
for each kind: `[game]` (the ROM's place, the language), `[updates]`,
`[picture]`, `[sound]`, `[device]`, `[keys]`. It is read at the start and written
again at each choice; what cannot be understood in it counts as it is at first. The Controls tab sets the keys of the keyboard, the
buttons of the controller and what the mouse does besides the stylus: right
click, wheel click, the wheel each way. Keys go by
their place, one already taken is exchanged, and every key of the console always
keeps one of the keyboard; a notch of the wheel is one short press. A box to
tick takes off the keyboard what the mouse has; a menu at the top goes from the
keyboard and mouse to the controllers connected. The device chosen there is the
only one that plays; while a chosen controller is not connected,
the keyboard and mouse do. Each stick of a controller is the directions, a
pointer on the lower screen, which a button of choice presses, or four more
buttons; the four ways of its cross are buttons too. The pointer's sensitivity
is a slider: `controls_pointer_speed`, in hundredths of the usual 260 pixels of
the DS a second, kept as `pointerSpeed` in `[keys]`. The Sound menu turns the
sound off and sets its volume. The language, chosen
in the launcher, is the system's at first; it is both the
application's and the game's, which reads it when it starts. When the launcher opens, a
thread asks GitHub for the last published release (a draft is not seen). A newer one is
downloaded, compared with the SHA-256 that GitHub gives, and put in the application's place
by changes of name, so that the old one stays if anything fails; the launcher then opens
again, or the next start is the new one if the game was started meanwhile. The settings
keep whether this is on, and the last version put there: each is put there once. "Check for
Updates" does the same when the player asks, and says what came of it even when that is
nothing; with automatic updates off, it only tells of the new version. GitHub's API can
refuse (403: it takes 60 questions an hour from one address): the page of the last release
is then asked, once, and the address it leads to has the version. Without the SHA-256,
nothing is installed from it: the player is given the page. The game follows
the system's time zone; a pause of more than half a second (the computer asleep)
is not caught up with. Help > Diagnosis shows how things are now, for reports.

The journal, `Recoded.log`, is what to join to a report. Each start begins with the
date, the version, the computer and its system, and the settings (not where the ROM is).
While the game runs, every ten seconds (every minute while it is paused or its window
hidden) say: pictures made and shown a second, the longest time between two, how many
came late and the lowest value of the FPS counter; what each took (the 3D, copying,
reading the ROM); for the 3D by the graphics chip, what the processor prepared, how long
the chip was waited for, its own work (Metal and Direct3D say it), the textures made
again and the length of the tiles' lists; the polygons of the scene and those without
room; the moments made between two frames; the display, the sound, the window, the heat
or the power, the memory; the mission, the room, the player's place, where the camera
looks, how far the story of the world is, the number of the objective on the lower
screen and the player's health. Under it are the pictures that came late on the screen,
those one soon after the other in one line, the eight worst lines at most, each with its
time, what took long and whether the player had just been hit; a picture that those
ready in advance made up for is only counted. At once, with the time: pieces of the
scene that go and come back within twenty frames; no picture for two seconds; a new
place, a step of the story, a rift left and whether it was to its end; the settings that
change; a controller, a version, what GitHub answered about it; the save written; what
changes round the game (a pause, the menu and its pages, a scene skipped, the window,
another application in front, full screen, the display, the power, the heat, the sound
output, the settings open, the computer asleep), five times a minute at most for each;
and where the program was if it stops by an error. The last lines of a start that ended
well are the whole game in one ("in all") and "the end". Past 3 MB the file becomes `Recoded-before.log` and another begins.

The player's own folder bears their name: `journal_clean` writes `~` for it, in what
is noted and, at the start, in what the versions before had left in the file. Lines
written another way must have no path; what the system's programs say is noted only
when an update fails, and what GitHub says when it refuses, without the player's Internet
address, which it gives there. Of a display or a sound output it notes the size or the
kind, never the name: people name them after themselves. Controllers keep theirs, which
is the model's. Nothing of the journal is sent anywhere.

## Where the game touches the hardware

`tools/hw_inventory.py` lists it (`build/reports/HW_INVENTORY.md`). In short:

**Direct access from game code is small and concentrated**: about 390 of 10,900
game sources, almost all display setup (DISPCNT, BG control, scroll, blending,
master brightness on both engines, POWCNT1, DISP3DCNT), plus a few geometry
command writers, inlined hardware division and square root, the shared system
area and the boot ROM reader. Nearly all of them spell the address as a literal.

**The library interface is where the work is**: fixed-point math, heaps and memory
copies are easy; display, VRAM and 2D, the 3D engine and sound (whose sequencer
and mixer run on the ARM7, which is not decompiled) are the large pieces; OS
threads and alarms need a host scheduler; files and saves read the ROM; wireless
is stubbed; MobiClip's hand-written ARM kernels need an interpreter; DS Protect is not run (below).

## 32-bit host build

`host_build.py` compiles the kept EU units (about 12,070) with Clang for i686
(`-fgnu89-inline`, CodeWarrior's inline semantics) and links them, with the host
shell and 32-bit libgcc, into one static executable
(`build/host32/kh_eu.elf`, 2.5 MB of x86 code) with no undefined or
duplicate symbol. Left out: 105 assembly bodies and 29 assembly files, 82 DS
Protect units, 42 units of ARM processor control (CP15, CPSR, SWP), and the units
whose symbols the host shell defines.

What the DS toolchain provides is reproduced: `// redefine-sym` renames;
`/* shared-bss */` and `/* shared-data */` globals made weak, with the module's
storage defining them; an inline function defined by several units made weak,
as the DS linker keeps one; `.equ` aliases of the assembly data files and the
linker-absolute symbols of `eu/tools/configure.py`. A DS address inside a
compiled object of the same module becomes that object plus the same offset
(overlays share addresses); a code label at a function's address names that
function;
storage the DS lays out from `symbols.txt` alone is generated in one block per
module and section, at the DS offsets; overlay IDs are absolute
values. The data TCM lives at its DS address in `kh_ds_space`: the SDK reaches
it both by name and from its base (the IRQ table, the interrupt check word); its
initialised variables are copied there at boot, as the autoload does. On ARM a function returning a structure takes the
result's address as a hidden first argument, so the sources declare some of
them as `void f(T *out, ...)`; on i386 that callee pops the hidden pointer
itself, so after the first link the DWARF is read and a call whose declaration
disagrees with the definition goes through a generated thunk
(`gen/sret_thunks.c`, 40 calls). The
executable is linked above 0x10000000 so that no host pointer falls in the DS
range. Overlays share addresses, so a call from one overlay can reach several
others, whichever is loaded; the C source names one. `relocs.txt` lists the
candidates (`module:overlays(29,33)`), and `host_build.py` sends such calls (83
functions) through a stub that asks `overlay.c` which overlay is there. A few
functions remain placeholders that report the call (and stop, unless
`KH_KEEP_GOING=1`): the exception handler, reboot and ROM reload, a DS Protect detector, the
MobiClip lookup table's own symbol (the decoder reads it from the overlay
image), and three calls to addresses where no overlay has a function
(`module:none` in `relocs.txt`).

## What stands for the console

What a DS provides around the game, without a C library (the game brings its
own MSL):

| File of `src` | Role |
|---|---|
| `platform_linux.c` | The only file that talks to the OS: `_start` (on a stack below 2 GB: the game tells pointers from file IDs by bit 31), Linux i386 system calls, files, clocks (through the vDSO), a 1 ms tick, the trapped I/O page (plain loads and stores emulated in the handler), shared-memory mappings, division faults, calls to raw DS code addresses, a pipe to an audio player, crash report with the frame-pointer chain, `KH_TRACE=prof` sampling. The native program has another in its place. |
| `boot.c` | Fills the shared work area (card header from the ROM, owner settings, buttons, lock IDs), does what the crt0 entry does (data TCM autoload, palette and OAM reset, IRQ vector, constructors), gives the arenas host bounds, and calls `main()`. |
| `cpu.c` | CPSR interrupt bit and mode, `OS_IrqHandler` and `OS_IrqHandler_ThreadSwitch` (interrupts are taken, and the ARM7 runs on, when the game halts, enables them, sends a word to the ARM7 or reads the VBlank counter), `OSi_AlarmHandler`, thread contexts in x86 assembly with a host stack per thread, CP15 no-ops, lock IDs. |
| `io.c` | The ARM9 I/O page: each game access runs with hooks around it (divider, square root, geometry ports, VRAMCNT, line counter and timers). After the link, `host_build.py` rewrites the game's fixed-address accesses (about 1,760 instructions: mov, cmp, test, imul, and, or...) into calls to generated stubs that run the instruction on the page's alias (`KH_IO_ALIAS`, a fixed address) between the hooks; any other access stops on the page's protection. `CP_SaveContext`/`CPi_RestoreContext`. |
| `time.c` | VCOUNT, DISPSTAT, VBlank at 59.83 Hz and the V-count match, the four timers and their interrupts (a write to a timer's registers takes effect at once), all from the host clock; the start of each frame drives input and video. |
| `arm7.c` | The ARM7 behind the PXI FIFO: replies go through the receive interrupt to the callbacks the game registered. Touch panel (one sample or automatic sampling, the stylus from `KH_INPUT` turned into raw values through the owner's calibration) and real-time clock (host time) answered; sound in `sound.c`, save in `backup.c`. |
| `sound.c` | The ARM7 sound driver, in frames of 5.2 ms on the DS clock: the command lists and shared work, the eight alarms the stream player refills its buffers on, sixteen channels as the hardware plays them (PCM8, PCM16, IMA-ADPCM, PSG, noise; loop or one-shot), and the sequence players: SSEQ data with its bank and wave archives (drum sets, key splits, ADSR envelopes, modulation, portamento, variables, priorities). Mixed at 32768 Hz into `KH_AUDIO_WAV` and/or `KH_AUDIO_CMD`. |
| `wireless.c` | The radio behind the wireless library: it works and hears nobody, which is enough to enter the avatar menu's Tag Mode, wait in it and leave it. |
| `backup.c` | The cartridge save over the FS tag, kept in `<rom>.sav` (or `KH_SAVE`). A file that cannot be read stops the game rather than being replaced by an empty save; one that cannot be written makes the game say that saving failed. |
| `dsprot.c` | DS Protect's six checks: the game asks them whether it runs from its own cartridge, and their code only means something to a console. They give the answer a real cartridge gets; the library itself is not in the program. |
| `movie.c` | Movies (MobiClip): the game's player is C and runs as compiled; its hand-written ARM kernels (video decoder, deblocking, YUV-to-RGB rows, the two audio decoders) run in `arm.c` from the overlay image loaded from the ROM, tables included. `KH_MOVIES=0` skips movies. |
| `arm.c` | An ARMv5TE interpreter (ARM state: data processing, multiplies including the DSP ones, CLZ, loads and stores of every width, LDM/STM, branches) for position-independent ARM blocks called with up to four arguments on a private stack. |
| `vram.c` | The nine VRAM banks: each lives where VRAMCNT puts it, or aside when the CPU cannot reach it, and is copied when it moves; texture and extended palettes read by slot. |
| `video.c` | Both 2D engines (text, affine and extended backgrounds, objects, windows, blending, master brightness) with the 3D layer as BG0 (scrolled to the side by BG0HOFS, as on the DS), drawn at the start of a frame. What an engine's 2D layers are made of (registers, palettes, objects, VRAM) is compared with the last time: when nothing has changed, only the 3D is put in again; PNG captures. |
| `gx3d.c` | The geometry engine (FIFO and ports, matrix stacks, lighting, polygon assembly and clipping, box/position/vector tests). As on the hardware, a frame the game sends waits for the next VBlank and is drawn at the refresh after it, with the textures and palettes the VBlank interrupt has loaded by then. No edge marking or fog: the game uses neither (the SDK functions that set them up are not in the cartridge, and nothing else writes their registers). |
| `raster.c`, `raster.h` | The renderer (into a buffer shown once the frame is finished): Z or W buffer, the seven texture formats, alpha test and blending, toon and highlight, shadow volumes, anti-aliasing: the pixels a polygon's side crosses are mixed with what is behind by the part covered. It draws at the DS's size or 2 or 4 times as finely each way (`KH_3D_SCALE`): the shapes gain, the textures keep their texels and the 2D layers their pixels, unless `KH_3D_CRISP` says otherwise: which corners of its texels a texture's slanted lines cut is then kept from one frame to the next, as long as its bytes and palette are the same. Compiled natively it draws 8 pixels at a time, with the same operations in the same order as one by one (`KH_3D_SLOW=1`), so with the same picture. |
| `crisp.h` | Pixel pictures drawn larger without steps along their slanted lines: the corner beyond the line takes the neighbour's colour. No blur, no new colour; straight strokes and right angles stay. Used by the textures, the 2D layers in front of the 3D and the application's window. |
| `input.c` | Buttons from a script (`KH_INPUT`). |
| `dma.c` | `MIi_DmaSetParameters`, `MI_WaitDma`, `MI_StopDma`: transfers done at once (into the geometry FIFO word by word); repeating HBlank and display transfers stay armed. |
| `card.c`, `rom.c` | `CARDi_ReadRom` reads the user's ROM file; asynchronous completions come back from the interrupt side. `KH_TRACE=fs` lists the files opened. |
| `overlay.c` | Overlay info and start: decompression, the overlay's variables back to their initial values (as a DS load from the ROM does; `host_build.py` writes where they are into the executable from the link map), static initialisers by DS address, the table of loaded overlays, for calls to DS code addresses and calls several overlays can answer. |
| `sha1.c` | The SDK's SHA-1 block function (hand-written ARM there), from the standard: the save data's check. |
| `checkpoint.c` | `KH_CHECKPOINT`: stop at a frame and start copies of the program from there, for tests (`tools/checkpoint.py`). |
| `lib.c` | The assembly routines: MI copies and fills, ITCM memory routines, `CpuSet`, backward and streaming LZ, BIOS decompression, waits and division, MSL integer and float helpers, matrices, `MSL_Sqrt`, sort. |
| `trace.c` | `KH_TRACE=script`: the script VM's cursor and wait function. `KH_TRACE=pos`: the player's position in the field; `objects`: its objects, enemies, characters and trigger zones. |
| `runtime.c`, `format.c`, `kh_hw.h`, `host.h` | `kh_ds_space`, the placeholder hook, tracing, `memcpy` and friends, `printf`-style texts; the host `KH_HW`; shared declarations. |

## Known gaps

Sound capture, surround and the
ARM9's own PSG and noise set-up (unused so far); the exact rounding of the
DS's 3D rasteriser (this one works in floating point, so single pixels on the
sides of polygons can differ); repeating HBlank DMA; interrupts reach a loop
that polls memory only when it halts, talks to the ARM7 or reads the VBlank counter.
