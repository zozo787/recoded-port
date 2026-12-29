# The Windows application

For Windows 10 or 11, on x86-64 processors.

## Build

First, the tools: [Building](../../docs/BUILDING.md#windows). Then, in VS Code:
Terminal > Run Task > Build Windows. Or in a terminal, from the root of the repository:

```sh
cmake --preset recoded
cmake --build --preset windows
```

This makes `build/Recoded-windows.zip`, with one program, its notice in
French and English, and the licences.

## Play

1. Extract the zip, from the [latest release](https://github.com/zozo787/recoded-port/releases/latest)
   or built as above, and start `Recoded.exe`. It is not signed: if Windows stops
   it, choose "More info", then "Run anyway".
2. In the launcher, choose your own ROM of the European game, then Play.

The save (`recoded.sav`), the settings (`settings.txt`) and the log to join to a
report (`Recoded.log`) are in `%APPDATA%\Recoded`.

## Files

| File | |
|---|---|
| `main_windows.c` | Windows, menus, keyboard, mouse and sound, as `../app.h` asks for them. The picture goes through Direct2D, or the processor when there is none. |
| `gpu_direct3d.c` | The 3D drawn by the graphics chip with Direct3D 11, as `../gpu.h` asks. |
| `update_windows.c` | Fetches a new version (WinHTTP) and puts it in the program's place, as `../update.h` asks. |
| `pads_windows.c`, `pads.h` | Controllers: XInput for the Xbox's and those that answer as one, the others by the reports they send. |
| `pad_reports.c`, `pad_reports.h` | Those reports turned into buttons and sticks, Sony's and Nintendo's own ones too. |
| `pads.txt` | The list of known controllers, from SDL_GameControllerDB (zlib licence, in the file). |
| `recoded.rc`, `recoded.manifest` | What the program carries: icon, version, list of controllers. |
| `windows_app.py` | Compiles `recoded.rc` and puts the zip together. |
