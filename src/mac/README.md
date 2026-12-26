# The Mac application

For macOS 11 or later, on Apple Silicon and Intel.

## Build

From the root of the repository, after the preparation in
the [main README](../../README.md):

```sh
cmake -G Ninja -B build
cmake --build build --target mac
```

This makes `build/Recoded-mac.zip`, with one application for both
processors. No Apple SDK is needed.

## Play

1. Open the application. It is not signed: macOS refuses it the first time. Go to
   System Settings > Privacy & Security and choose "Open Anyway".
2. In the launcher, choose your own ROM of the European game, then Play.

The save and the settings are in `~/Library/Application Support/Recoded`, and
what the program says is in `~/Library/Logs/Recoded.log`.

## Files

| File | |
|---|---|
| `main_macos.c` | Windows, menus, keyboard, mouse, controllers and sound, as `../app.h` asks for them. On Linux it runs under GNUstep, to try it. |
| `mac_app.py` | Puts the application and its zip together. |
