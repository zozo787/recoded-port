# Working on Re:coded

A native Mac and Windows port of Kingdom Hearts Re:coded (European DS version), made from its decompilation.
This file has only what no other document tells: the maintainer's standing rules, and where the work stands.
Read it first when taking the work up again: here in `docs/`, no tool opens it by itself.
A new rule, or a line no longer true, is changed here with the change it comes with. It is public: nothing
private in it, under 200 lines, and no copy of what a document says: a link to it instead.

## Where to look

| For | See |
|---|---|
| What it does for the player, options, controls, known issues | [README](../README.md) |
| What may enter the repository, what is where, how a release is made | [CONTRIBUTING](../CONTRIBUTING.md): **its rules all apply here** |
| Tools to install, build commands and presets | [BUILDING](BUILDING.md) |
| From the sources to the program, what each file of `src/` does, 3D, 60 FPS, launcher, updates, the log | [HOW_IT_WORKS](HOW_IT_WORKS.md) |
| What to know before adding a file or a call | [When adding to it](HOW_IT_WORKS.md#when-adding-to-it) |
| Running without a window, the `KH_*` variables, the tools and tests, what has been played | [TESTING](TESTING.md) |
| What a line of `Recoded.log` means | [Reading the log](TESTING.md#reading-the-log) |
| Changing the game's own code, following the decompilation | [patches](../patches/README.md) |
| What each system's files do | [mac](../src/mac/README.md#files), [windows](../src/windows/README.md#files) |
| What each version brought | [CHANGELOG](../CHANGELOG.md) |

## Rules: the port

Besides those of [CONTRIBUTING](../CONTRIBUTING.md#rules):

- Every change is made in both applications *and tried in both* before it is called done.
- Quality is never lowered by itself, and nothing may look blurred or melted.
- The player chooses the 3D engine: no "Automatic" in the list. Another one draws only where the chosen one cannot.
- Drawing faster must give the same picture, bit for bit.
- The options' names are decided, in English and in French: those of `src/words.c`. The same everywhere.
- How the launcher and the window behave is decided too
  ([The application](HOW_IT_WORKS.md#the-application)). Also: the launcher closes when the game starts, no
  mouse column in the controls, the mouse's arrow stays visible in full screen.
- `Recoded.log` must be safe to send: no personal folder or name in it.
- A defect is called corrected only when it was reproduced, then measured before and after; else say so.
- Only the European version. No unofficial copy of a compiler, even outside the repository.

## Rules: the documents

- Files, comments and commits in English; answers to the maintainer in the language they write in.
- The README keeps its layout and its notice about AI, and has no picture of the game or of the launcher.
- Building on Windows is told as other ports do, without a detour by Ubuntu or WSL.
- **This file is kept up to date**: a rule the maintainer gives goes in at once, not at the end; "Where it stands"
  follows each change; what is no longer true goes out.
- Before every push: read again this file, the CHANGELOG, every README and `docs/`, correct what the change made
  untrue, and tell the maintainer what was changed there.

## Rules: commits, workflows, releases

- Push, tag, branch, draft or release only when the maintainer says so. They start and publish the releases.
- Commits are the maintainer's: no co-author, no "assisted by", no name of a tool or model, nor in pull requests.
- Add files by name: the working tree may hold a change kept back on purpose.
- `build.yml` and `release.yml` stay apart; no job compiles on Ubuntu; no built application as an artifact.
- A push cancels the build in progress; `.md` files alone start none.
- Nothing goes to another project (issue, pull request, message) without the maintainer's agreement.

## Where it stands

Tried for real, by playing:

- **Mac**: yes, version after version up to 0.40, on an Apple M3 with Metal, at 60 FPS and × 4, automatic update
  and "Check for Updates" included. 0.38 went through the first boss without a fall in FPS or a jump, in a window;
  0.39 and 0.40 through Traverse Town in full screen, a rift included, fluid. Still to be played since 0.38: a long
  walk on the island (the player's save is past it). What 0.41 brings is not tried there yet.
- **Windows**: started and played up to 0.27 on a PC. Since then, still to be tried on one: Direct3D 11 and
  Vulkan with a real graphics card, and the automatic update.

The other limits are the [known issues](../README.md#known-issues). The German, Italian and Spanish texts have not
been proofread by a speaker.

Being worked on:

- falls in FPS when large effects overlap at × 4: the chip's work grows with the layers, not with the number of
  polygons. Less by about a third in 0.38 with a simulated chip; the fights where it was seen are to be played again;
- blocks of the scenery that come a little late: one cause corrected in 0.38 (the game's own distance for some
  blocks); whether it is the one the players see is not known;
- GitHub's API refusing the launcher (403), seen in a player's log: 0.39 asks the release's page then, and notes
  why it refuses. The limit of requests an hour is likely, not proven: it has not come back since, with 56 to 59
  requests left of 60;
- pictures that jump after late ones: corrected in 0.38 with a simulated display; three late in four minutes of
  the boss on the Mac, where 0.37 had 149 in five, but full screen then; with 0.39 in full screen, two late
  in play in 12 minutes, elsewhere.

## Declined for now: do not propose again unasked

Bug form, other regions, Linux or Steam Deck version, quick save, automatic save copies, fast-forward,
screenshots, rumble, texture packs, sound smoothing, signed applications.
