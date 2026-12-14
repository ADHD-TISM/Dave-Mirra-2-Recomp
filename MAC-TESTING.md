# Testing the Mac version

The Mac version is new and has not run on a real Mac yet. You would be the first. Thank you.

## What you need

- A Mac with Apple Silicon (M1 or newer). Intel Macs are not supported.
- macOS 13 or newer.
- Your own copy of Dave Mirra Freestyle BMX 2 (USA, SLUS-20159, version 1.00): a .bin with its .cue, an .iso, or a .chd.
- About 2 GB of free space.
- A Terminal that runs natively: `uname -m` must print `arm64`. If it prints `x86_64`, Terminal is set to
  "Open using Rosetta" (Finder > Applications > Utilities > Terminal > Get Info): turn that off.

WARNING: The game folder this makes holds code translated from your disc. Never share or upload that folder.
Send only the files named under "What to send back".

## Set it up

1. Install Apple's command line tools. Open Terminal and run:

   ```
   xcode-select --install
   ```

   Click Install and wait until it finishes. Skip this if they are already installed.
2. Download `DaveMirraFreestyleBMX2-<version>-macOS-arm64.zip` from the test release.
3. Safari unzips it into your Downloads folder (other browsers: double-click the zip in Downloads). Move that folder into your home folder and rename it `BMX2`.
4. In Terminal, go to that folder:

   ```
   cd ~/BMX2
   ```

5. Build the game from your disc. Type the line below up to `--disc=`, then drag your disc image file onto the
   Terminal window. Terminal types its path for you. Add no quotes and no space after `=`. Then type the rest:

   ```
   ./"Dave Mirra Freestyle BMX 2" --root data --disc=/path/to/your/game.bin prepare --accept-downloads
   ```

   It downloads the project's source and SDL2 (about 7 MB) and builds the game. This takes 1 to 3 minutes.
   It ends with `Ready to play`.
6. Start the game, with your disc's path the same way:

   ```
   ./"Dave Mirra Freestyle BMX 2" --root data --disc=/path/to/your/game.bin run
   ```

If macOS blocks a file, run this once in the folder, then try again:

```
xattr -dr com.apple.quarantine .
```

RecompLauncher on Mac also works: add the unzipped folder as a game (Bring Your Games, Pick a Folder), then use
its setup step.

## Controls

- Keyboard: arrows move, K or Space is Cross, L Circle, J Square, I Triangle, Enter Start.
- Esc opens the game's menu (picture, sound, controls, exit).
- Option+Return, or the window's green button, switches fullscreen. F11 works too, but macOS uses it for Show
  Desktop unless that shortcut is turned off (System Settings > Keyboard > Keyboard Shortcuts > Mission Control).
- Gamepads: Xbox, PlayStation and Switch Pro pads through SDL2.

## What to check

1. Does the setup step end with `Ready to play`?
2. Does the game start, and do the logos and intro movie play with sound?
3. Do the menus look right? No black screens, no lines, no missing text.
4. Ride one level for a few minutes. Is it smooth (60 fps), or does it stutter?
5. Does Esc open the game's menu, with readable text?
6. Do fullscreen (Option+Return) and resizing the window work? Is the picture sharp on a Retina screen?
7. Does a gamepad work, if you have one?
8. Does quitting (Cmd+Q, or Exit game in the menu) close the game cleanly?
9. Does saving to the memory card work after a restart?

## What to send back

- Your Mac's model (Apple menu > About This Mac) and macOS version.
- The answers to the list above.
- `data/game/bmx2.log` (the game's log; it holds no game code).
- The setup step's output, if it failed (copy it from Terminal).
- Screenshots of anything that looks wrong.

Send them to the project's GitHub issues page, or to whoever gave you this test.
