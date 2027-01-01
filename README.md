# Dave Mirra Freestyle BMX 2 — PC recompilation

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

> Complete (v1.0.6), with more features coming.

A native Windows and Linux build of **Dave Mirra Freestyle BMX 2** (PlayStation 2, USA,
SLUS-20159). The game's own program is translated to C and compiled for the PC.
It is not an emulator: the game code runs natively, and a small runtime stands
in for the PS2 hardware. Graphics run on your GPU through OpenGL.

**No game data is included.** You need your own copy of the game. The game is
built on your PC from your own disc image, in
[RecompLauncher](https://recomplauncher.com).

## Android

The game also runs on Android phones and tablets. Your PC makes a game file
from your disc, and the Android app imports it. See [ANDROID.md](ANDROID.md).

## What works

- The intro movies, menus, saving and loading on a memory card.
- All 8 levels, at 60 fps.
- Music, sound effects and movie sound.
- Keyboard and Xbox-style gamepads. PlayStation pads (DualShock 4,
  DualSense) should work but are untested; please report (see Controls).
- Higher internal resolution (2x to 8x, or matched to the window); window mode Windowed, Fullscreen or Borderless.
- Sharper movies: compression blocks smoothed and the small movie pictures enlarged crisply (Videos: Sharp or Original).

Known gaps: none seen in play. A few rarely used PS2 graphics features
(destination alpha test, dithering, some blend factors) are left out or
drawn differently; the checks so far found none of them used in the levels.

## Requirements

- Windows 10 or 11, 64-bit, or Linux on x86-64 (see Linux below).
- A GPU with OpenGL 3.3.
- About 1 GB of free disk space.
- Your own disc image of **Dave Mirra Freestyle BMX 2, USA (SLUS-20159),
  version 1.00**: a `.bin` + `.cue`, an `.iso`, or a `.chd` (made with
  chdman `createcd` or `createdvd`). Other regions do not work.

On Windows you do not need to install a compiler or Python. The setup step
downloads its own build tools and SDL3 for gamepads (about 200 MB) into the
game's folder and writes nothing outside it.

**Steam Deck**, or a Linux system without a C compiler: nothing to install. The
setup step downloads a portable compiler (Zig) and SDL2's headers (about 65 MB)
into the game's folder.

**Linux with a C compiler:** the game is built with your system's tools. Install
Python 3, and the SDL2, OpenGL and EGL development files first:

```
sudo apt install gcc python3 libsdl2-dev libgl-dev libegl-dev        # Debian, Ubuntu, Mint
sudo dnf install gcc python3 SDL2-devel mesa-libGL-devel mesa-libEGL-devel   # Fedora
sudo pacman -S gcc python sdl2 mesa                                  # Arch
```

The Linux release (`DaveMirraFreestyleBMX2-<version>-Linux-x86_64.tar.gz`)
holds the program `Dave Mirra Freestyle BMX 2`; it takes the same commands as
the Windows exe below. With your system's tools, the setup step only downloads the project's source.

## Install and play

1. Install [RecompLauncher](https://recomplauncher.com).
2. Find [Dave Mirra Freestyle BMX 2](https://recomplauncher.com/game/dave-mirra-2-recomp)
   in its catalog and install it.
3. On the setup screen, pick your disc image (`.cue` with its `.bin`, `.iso`
   or `.chd`), and tick **Download the build tools and the project's source**.
4. The setup step translates the game's code from your disc and builds it. The
   first build takes about a minute.
5. Press **Play**.

RecompLauncher brings each new release and builds the game again. Updates keep
your settings and memory card saves.

**Without RecompLauncher:** download `DaveMirraFreestyleBMX2-<version>-Windows-x64.zip`
from the [Releases](https://github.com/ADHD-TISM/Dave-Mirra-2-Recomp/releases)
page and unpack all of it. The folder `Dave Mirra Freestyle BMX 2` has the
launcher (`bmx2launcher.py`) and, in `python`, the official Python from
python.org that runs it. Then, in that folder, build once and play:

```
python\python.exe bmx2launcher.py --disc=<your .cue, .iso or .chd> prepare --accept-downloads
python\python.exe bmx2launcher.py --disc=<your .cue, .iso or .chd> run
```

On Linux, unpack the `.tar.gz` and use `"./Dave Mirra Freestyle BMX 2"` with
the same words after it (`--disc=... prepare --accept-downloads`, then `run`).
The built game is `game/bmx2`.

After `prepare`, a double click on `python\Dave Mirra Freestyle BMX 2.exe`
starts the game. It has no window of its own. Without `--disc=`, it uses the
first image of the game in a `Dave Mirra 2` folder next to it.

To update, unpack the new release zip over the folder and run the `prepare`
line again. From v1.2.1 the zip has this one folder; to update an older
release (with `Dave Mirra Freestyle BMX 2.exe` and `_internal` at the top),
copy what is inside the new `Dave Mirra Freestyle BMX 2` folder into your old
folder (the one with `game`), delete the old exe and `_internal`, and run the
`prepare` line again: your settings and saves stay in `game`. For another disc image, run `prepare` with the new `--disc=`.

## Controls

The keyboard defaults are below. Change them in `bmx2.ini` (see Settings).

| PS2 | Keyboard |
|---|---|
| D-pad | Arrow keys |
| Left stick | W A S D |
| Cross | K or Space |
| Circle | L |
| Square | J |
| Triangle | I |
| L1 / R1 | Q / E |
| L2 / R2 | 1 / 3 |
| Start | Enter |
| Select | Backspace or Right Shift |

A gamepad works as the PS2 pad, and this guide and the game's menus use the
PS2 button names. On an Xbox pad, Cross is A, Circle is B, Square is X,
Triangle is Y, and Select is Back. On a DualShock 4, Select is Share; on a
DualSense, Select is Create. **Select+Start** (Xbox: Back+Start; DualShock 4:
Share+Options; DualSense: Create+Options), **Esc** or **F1** opens the game's menu
(F1 not if you bound it to a PS2 button in `bmx2.ini`). Its **Reset settings**
row, pressed twice, puts every setting in it back to its default except
Fullscreen. On Windows the setup step downloads SDL3 (about
1.2 MB) for PlayStation, Switch Pro and other pads; without it only
Xbox-style pads work.

- Xbox pads are tested. PlayStation pads (DualShock 4, DualSense) should work
  but are untested: please report how yours does with the
  [controller report form](https://github.com/ADHD-TISM/Dave-Mirra-2-Recomp/issues/new?template=controller-report.yml).
- If a pad acts wrong when the game is launched from Steam, turn off Steam
  Input for the game (its Properties > Controller).

**Player 1** is the first gamepad and the keyboard
(**Gamepad 1**), or the keyboard alone (**Keyboard**). **Player 2**, for
Multiplayer, is the next gamepad: the second one, or the first one when
Player 1 is on **Keyboard**. **F11** or **Alt+Enter** switches
between a window and the last of Fullscreen or Borderless (the menu's
Window mode row has all three). In RecompLauncher's Big Picture mode the game
starts fullscreen, or borderless when that is chosen.
**F12** saves a screenshot of the window, at its full size and without the
pause menu, in the `screenshots` folder next to the game (in RecompLauncher:
`game\screenshots`). F12 does nothing if you bound it to a PS2 button. On a
gamepad, the pad's own share or capture button takes one too (Xbox Series:
Share; DualSense: the microphone button; Switch Pro: Capture). That needs
SDL3 on Windows (the setup step downloads it) or SDL 2.0.14 or newer on
Linux; plain Xbox 360 / One pads have no such button. It works on the pads of
player 1 and player 2.

On Windows and Linux, if a player's gamepad is disconnected while playing (a cable pulled, a
wireless pad switched off or out of battery), the game pauses in its menu.
Connect the pad again and choose **Resume**.

**Stick deadzone** (pause menu, RecompLauncher, or `deadzone` in `bmx2.ini`):
how far a stick must move before the game sees it. **Default** uses
XInput's values (24% for the left stick, 27% for the right); 0% to 40% sets
both. Lower it if small moves are lost; raise it if a worn stick drifts.

**Fast-forward** (Windows and Linux): hold **Tab** to run the game up to 4 times as fast, for
example through loading screens and intro movies. The sound is off while you
hold it. There is no fast-forward key if you bound Tab to a PS2 button, and
none on a gamepad.

## Settings

The game's page in RecompLauncher has the settings: internal resolution,
window mode, widescreen (16:9), picture shape, picture filter, V-Sync, intro
movies, volume, player 1, player 2 and vibration. Internal resolution 2-4 also
smooths edges. The game vibrates the pad only while grinding and on a few
surfaces, as on the PS2.

They are kept in `game\bmx2.ini`, which also has the window size and the key
bindings, with a comment on each line. Delete it to get the defaults back.

**Monitor:** the game's pause menu (Esc) has a **Monitor** row under Display: Auto, Primary,
or one of your monitors by its own name (for example `Dell AW3418DW`). The
window moves there at the next start. In `bmx2.ini` it is `monitor = auto`,
`primary`, or any part of the name. If that monitor is not connected, the
game opens on the primary one. Auto picks a 3440x1440 monitor, else a second
monitor, else the primary one. Two monitors with the same name are told apart
as `Name` and `Name#2`. On Linux under Wayland the desktop decides where a
window opens, so this setting may have no effect there.
In RecompLauncher, `game\` is inside the game's `recompdata` folder.

## Saves

The memory card is the folder `game\memcard\mc0`. RecompLauncher backs it up
after every session. Without it, back the folder up yourself.

## Troubleshooting

- **Sound crackles, or sound comes late:** set **Sound delay** in
  RecompLauncher (`audio_latency` in `bmx2.ini`) and start the game again.
  **High** gives a crackling PC more room; **Low** plays sound sooner (about
  30 ms on Windows), but may crackle on a busy PC.
- **The game crashed:** it saves a crash report in `game\crashes` (a small
  `.dmp` file on Windows and a `.txt` with the error), on your PC only:
  nothing is sent anywhere. The files contain folder paths, which can include
  your user name, and the `.dmp` holds pieces of the game's memory (its
  thread stacks). If you want to report the crash, attach them with
  `bmx2.log` to an issue on GitHub. Older reports beyond the newest 10 are
  removed when the game next starts.
- **Reporting a problem:** in the game, press Esc and choose **Copy log**: the
  game's log (the end of `game\bmx2.log`, 1 MB at most) goes to the clipboard,
  ready to paste into an issue. The log writes your user folder as
  `%USERPROFILE%` (Linux: `$HOME`), so your user name is not in it; other
  folder paths are. **Log folder** opens the
  folder with the logs of the last 10 runs. For a problem with saving,
  gamepads or smoothness, set **Log detail** to **Verbose** in RecompLauncher
  (`log_level = verbose` in `bmx2.ini`), play until it happens, then copy the
  log; set it back to Normal afterwards (verbose adds a few MB an hour). On Linux, paste the log before
  you quit the game (without a clipboard manager it goes when the game
  ends); under Wayland, if paste is empty, open the log file instead.
- **"is not a disc image" or "does not match":** check that the image is the USA
  version 1.00 (SLUS-20159) and is not compressed.
- **A message box says the game called code that was not recompiled:** please
  open an issue with a screenshot of the message and what you were doing.
- **The setup step stopped with code 10:** tick **Download the build tools and
  the project's source** on the setup screen (or add `--accept-downloads`).
- **Stutter:** make sure V-Sync is on in Settings, and try a lower resolution.
  Most laptops with two graphics chips from different makers (NVIDIA or AMD
  plus Intel, or NVIDIA plus AMD) run the game on the dedicated chip, and
  with vsync on the game paces frames with its own timer instead;
  `game\bmx2.log` then says "driven by another graphics chip". The picture
  may tear. If you mind the tearing more than stutter, turn on **V-Sync on
  two-chip laptops** (under Show Advanced Options, or `vsync_two_chip = 1`
  in `bmx2.ini`). The log line `gs: OpenGL ... (<chip>)` names the
  chip in use. If it names the integrated chip, open Windows Settings >
  System > Display > Graphics, add `game\bmx2.exe` (Browse) and set it to
  High performance.

## Building from source (developers)

The setup step does all of this for you. To work on the code directly:

- `bmx2recomp/tools/recomp_ee.py`, `recomp_iop.py` and `recomp_vu.py` translate
  the game's main CPU, sound/disc CPU and VU1 programs to C.
- `bmx2recomp/runtime/` is the hardware runtime: GS on OpenGL, VIF/VU, IPU
  movies, SPU2 sound, pad, memory card, kernel.
- `bmx2recomp/build.sh` builds `bmx2.exe` with clang (on Linux: `build/bmx2`
  with gcc or clang, SDL2 and libGL/libEGL). Its icon comes from the
  game's memory card icon on your disc (`tools/make_icon.py`, built into the
  exe with `runtime/bmx2.rc`), so no game art is in this repository.
- `bmx2recomp/NOTES.md` holds the research notes and the current state.
- `launcher/bmx2launcher.py` is the program players get
  (`python launcher/bmx2launcher.py --help`): the setup step (`prepare`) and
  the game starter (`run`) that `recomplauncher.json` names.
  `sh launcher/release.sh v1.2.3` packs the release: the Windows zip
  (`launcher/mkrelease.py`: the official embeddable Python 3.12.8 from
  python.org, signed by the Python Software Foundation, runs
  `bmx2launcher.py`; no PyInstaller program, which virus scanners flagged)
  with `chdread.exe`, `recomplauncher.json` and `THIRD_PARTY_NOTICES.txt`, and
  the Linux `.tar.gz`. Pass the pinned Python:
  `PY_EMBED_ZIP=<python-3.12.8-embed-amd64.zip> sh launcher/release.sh v1.2.3`
  (or `PY_EMBED_DIR=` with it unpacked and a `python-version.txt` naming it);
  every file is checked against its SHA-256. `launcher/build_exe.sh` still
  builds a PyInstaller program for testing.

Never commit game data: no disc images, extracted files or generated code.
The `.gitignore` only lets source files in.

## License

The code in this repository is under the [MIT License](LICENSE), except
`bmx2recomp/third_party/libchdr` (CHD reading: BSD 3-clause, Copyright Romain
Tisserand, its MAME-derived files BSD 3-clause, Copyright Aaron Giles, with its
own licence files or licence headers for LZMA, miniz, Zstandard and dr_flac),
`bmx2recomp/third_party/stb_truetype.h` (the Linux menu's text: public domain
or MIT, at your choice) and `bmx2recomp/third_party/rl_achievements` (Recomp
Achievements: the Recomp Achievements License 1.0 in its LICENSE file, free
for games, launchers need its author's written permission; it includes
rcheevos and cJSON, MIT; rcheevos's `md5.c` is under a zlib-style licence,
Copyright Aladdin Enterprises).
On Windows the setup step downloads the official SDL3 release (SDL3.dll,
zlib licence, with its LICENSE.txt in `tools\sdl3`) for gamepads; it is
not part of this repository.
The game's pause menu has the same list under Help, **Version and licences**.
None of these licences grant rights to Dave Mirra Freestyle BMX 2 or its data,
which belong to their owners.
This project is not affiliated with or endorsed by them.
