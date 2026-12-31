# Versions

Each release takes its text from here: the part under its number. One line for each paragraph: GitHub would keep the line ends.

## 0.41

- In 16:9, while a backdoor is looked for, the lines of code that run down both sides of the upper screen start from the edges of the picture, as in 4:3: they stood a little inside it
- **"Sensitivity"**, for the controller's pointer on the lower screen, in the Controls tab: from 25% to 300% of its usual pace, which is in the middle of the slider and stays the choice at first. It counts at once, during the game too, and "As Delivered" puts it back. The mouse, which goes straight to its place, does not need it
- The log says when the game's menu opens, how long it stays open and which of its pages were seen (Stat Matrix, Command Matrix, Gear Matrix, Config, saves…), and how many times it was opened in the whole game. A pause in a scene keeps its own line
- The log says when another application comes in front of the game, and for how long
- In the 3D Engine list, "Automatic" is gone: Metal on a Mac or Direct3D 11 on Windows, Vulkan, or Software Rendering. Who had "Automatic" now has Metal or Direct3D 11, the usual choice. The port no longer goes over to Software Rendering by itself on a computer where that is quicker: choose it there. Without a graphics chip that can, or if it fails, the 3D is still drawn, by Software Rendering; without Vulkan, by Metal or Direct3D 11

If you have 0.33 or later, the launcher installs this version by itself. If it does not, GitHub may have refused its question: open it again later, or take Help > Latest Version…

Known issues: those of 0.38. Keep a copy of your save.

## 0.40

- **"Show the FPS" is steady when the picture is**: it could go from 59 to 61 though the screen had missed nothing, for it looked at when pictures were made and not at when they were shown. What is really lost still shows
- The log no longer takes a scene skipped with Start for a pause, and gives the lowest value of the FPS counter, when that was and for how long it was below 60, every ten seconds and for the whole game

If you have 0.33 or later, the launcher installs this version by itself. If it does not, GitHub may have refused its question: open it again later, or take Help > Latest Version…

Known issues: those of 0.38. Keep a copy of your save.

## 0.39

- **"Check for Updates"**, in the launcher under the View tab: it looks for a new version at once, as often as you like, and always says what came of it. It works with Automatic Updates unticked too, and then only tells you that a version is out
- A new version is found even when GitHub refuses the launcher's question. A log showed four such refusals in a few minutes (error 403), three of them while 0.38 was out, and the launcher said nothing. It now asks GitHub's ordinary page as well; that page gives the version only, not what is needed to check the file, so the launcher shows the **Download…** button instead of installing. Why GitHub refused is not known for certain: it takes a limited number of questions an hour from one Internet address
- The log says what GitHub answered to each search, how many questions it still takes and why it refuses, without your Internet address
- The log tells what goes on round the game: a pause, the window hidden or resized, full screen, another display, the battery and power saving, the sound output that stops or changes, the computer asleep. Pictures are no longer counted as late while the window is hidden or the game paused, and a last line sums up the whole game

If you have 0.33 or later, the launcher installs this version by itself. If it does not, GitHub may have refused its question: open it again later, or take Help > Latest Version…

Known issues: those of 0.38. Keep a copy of your save.

## 0.38

- In fights, the graphics chip has about a third less to do for each picture, with Metal, Direct3D 11 and Vulkan: fewer falls in FPS during combos and when Sora is hit, with the same picture
- When a picture takes long, those after it are no longer skipped: the picture jumped in bursts, in fights and after a change of room
- With 60 FPS or 16:9, some blocks that the game draws only once Sora is near are drawn from further away: they appeared under the player's eyes
- With 60 FPS, the last phase of the first boss hardly loses any of its 60 pictures a second while his blocks spin around him
- In the 3D Engine list, "Processor" is now called "Software Rendering"; the log and Help > Diagnosis say when it draws, and why
- The log no longer names your personal folder, even when an update fails, and what older versions left there is cleaned. It also says how far the story is, how a rift ended, Sora's health, which setting changed, where the camera looks and what the graphics chip spent its time on; late pictures are grouped, and only those seen on the screen are listed

If you have 0.33 or later, the launcher installs this version by itself.

Known issues: the story was played to the end credits by automatic tests, which skip some rooms, and the 15 side quests were finished by them once given what each one asks for; Tag Mode never finds another player; few Windows PCs and controllers have been tried. Keep a copy of your save.

## 0.37

- At × 4, fewer pictures are missed: the graphics chip begins each one while the game goes on, instead of making it wait, with Metal, Direct3D 11 and Vulkan
- Smoother with 60 FPS: the game follows the display's own rhythm, so that no picture is shown twice nor skipped. This is for displays of 60 pictures a second or a multiple, on a Mac from macOS 14
- Less work for the processor: the menus, the texts and the lower screen are drawn again only when something in them changes
- The last line of the 3D, at the very bottom of the upper screen, was empty and flickered: it is drawn
- The log file now tells all that is useful to find a problem from afar: the computer and its system, the settings, every ten seconds what the pictures, the processor, the sound, the memory and the heat were, where in the game it was, and at once each late picture, each piece of the scene that went and came back, each controller, save or change of setting. It goes on from one start to the next, and nothing is sent: it stays on your computer
- The settings are in a single file, `settings.txt`, that can be read and changed. Those you have are taken from the seven files of before, which are then removed

If you have 0.33 or later, the launcher installs this version by itself.

Known issues: those of 0.29. Keep a copy of your save.

## 0.36

What is new since 0.33:

- **The graphics chip draws the 3D** at × 2 and × 4, with Metal on a Mac and Direct3D 11 on Windows: the same picture, and far less work for the processor
- **"3D Engine"**, beside the 3D Resolution and in the View menu, to choose what draws: Metal or Direct3D 11, Vulkan on both systems, or the processor. The choice can change while the game runs. "Automatic", as at first, is Metal or Direct3D 11, or the processor on a computer where that is quicker
- **"Show the FPS"**, under the View tab and in the View menu: how many pictures a second are really shown, in a corner of the upper screen
- With 60 FPS, blocks no longer jump into the picture for a moment when the camera turns fast
- On a Mac, when the processor draws, fewer pictures are missed in fights at × 2 and × 4
- To compare the engines, Help > Diagnosis says what each one that was used takes for a picture

Vulkan comes with the graphics chip's driver on Windows. macOS has none: the application brings MoltenVK, which gives Vulkan's work to Metal and asks for macOS 12 or later.

If you have 0.33, the launcher installs this version by itself.

Known issues: those of 0.29. Keep a copy of your save.

## 0.35

- The 3D at × 2 and × 4 is drawn by the graphics chip, with Metal on a Mac and Direct3D 11 on Windows: the same picture, and far less work for the processor. "3D by the Graphics Chip", under the View tab, turns it off; without a chip that can, the processor draws as before

Known issues: those of 0.29. Keep a copy of your save.

## 0.34

- With 60 FPS, blocks no longer jump into the picture for a moment when the camera turns fast
- On a Mac, fewer pictures are missed in fights at × 2 and × 4: the quick cores of the processor help as soon as they are needed, and rest when it is calm
- "Show the FPS", under the View tab and in the View menu: how many pictures a second are really shown, in a corner of the upper screen

Known issues: those of 0.29. Keep a copy of your save.

## 0.33

What is new since 0.29:

- **Automatic updates**, on Mac and Windows: when it opens, the launcher installs the last release if it is newer, and opens again. The save and the settings stay, and a box under the View tab turns it off
- **Import and Export of the save**: go on with the one of a cartridge or an emulator, or keep a copy of yours
- **The launcher shows what your save holds**: place, level, time, munny, difficulty, and whether the story is finished
- The save and the ROM are checked: the launcher says whether they are intact
- Figures in 3D set to one side are in their place: Sora in the main menu, the shopkeepers, and the enemies of the reports
- "Original Settings…" puts everything back as it was at first

If you have 0.29, download this version by hand, one last time: the next ones install themselves.

Known issues: those of 0.29. Keep a copy of your save.

## 0.32

- The figures in 3D that the game sets to one side are in their place: Sora in the main menu, the shopkeepers, and the enemies of the reports, of which only a piece was seen

Known issues: those of 0.29. Keep a copy of your save.

## 0.31

- The launcher shows what your save holds, for its two games: place, level, time, munny, difficulty, and whether the story is finished. Import shows it too before it replaces yours
- "Original Settings…" puts the picture, the window, the sound, the keys and the controllers back as they were at first

Known issues: those of 0.29. Keep a copy of your save.

## 0.30

- Import and Export of the save, in the launcher: go on with the one of a cartridge or an emulator, or keep a copy of yours
- The save is checked, as the game does it: the launcher says whether yours is intact, and Import warns of a damaged one
- The ROM is checked while it loads: the launcher says under its name whether it is intact
- "Latest Version…" in the Help menu opens the page to download it from

Known issues: those of 0.29. Keep a copy of your save.

## 0.29

The first release: working, still in development.

- 3D Resolution × 2 or × 4, 24-bit Colours, Texture and Text Smoothing, 60 FPS
- 16:9 for each screen, with menus, scores and speech in place; screens side by side, full screen
- Keyboard, mouse as the stylus, and controllers, with every key to choose
- The game and the launcher in English, French, German, Italian or Spanish, chosen in the launcher

Known issues: the story was played to the end credits by automatic tests, which skip some rooms, and the side quests not all to their end; Tag Mode never finds another player; few Windows PCs and controllers have been tried. Keep a copy of your save.
