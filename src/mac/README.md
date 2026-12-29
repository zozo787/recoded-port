# The Mac application

For macOS 11 or later, on Apple Silicon and Intel.

## Build

First, the tools: [Building](../../docs/BUILDING.md#macos). Then, in VS Code:
Terminal > Run Task > Build Mac. Or in a terminal, from the root of the repository:

```sh
cmake --preset recoded
cmake --build --preset mac
```

This makes `build/Recoded-mac.dmg`, with one application for both processors, or
`build/Recoded-mac.zip` when it is not built on a Mac. No Apple SDK is needed.

## Play

1. Open the `.dmg`, from the [latest release](https://github.com/zozo787/recoded-port/releases/latest)
   or built as above, drag the application to Applications, and start it from there
   (from the `.zip`: extract it first).
   It is not signed: downloaded, or built on another computer, macOS refuses it the first
   time. Go to System Settings > Privacy & Security and choose "Open Anyway".
2. In the launcher, choose your own ROM of the European game, then Play.

The save (`recoded.sav`) and the settings (`settings.txt`) are in
`~/Library/Application Support/Recoded`. The log, to join to a report, is
`~/Library/Logs/Recoded.log`.

## Files

| File | |
|---|---|
| `main_macos.c` | Windows, menus, keyboard, mouse, controllers and sound, as `../app.h` asks for them. On Linux it runs under GNUstep, to try it. |
| `gpu_metal.c` | The 3D drawn by the graphics chip with Metal, as `../gpu.h` asks. |
| `update_macos.c` | Fetches a new version (`curl`) and puts it in the application's place (`hdiutil`, `ditto`), as `../update.h` asks. |
| `mac_app.py` | Puts the application together, and its `.dmg` or `.zip`. |
