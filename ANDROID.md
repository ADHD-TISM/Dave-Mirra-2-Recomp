# Dave Mirra Freestyle BMX 2 on Android

Play the game on an Android phone or tablet. The app holds no game. Your PC
makes a **game file** from your own disc, and the app imports it once.

**Never share the game file.** It holds your game.

## What you need

- A PC that runs the PC version (see [README.md](README.md)): Windows 10 or
  11, or Linux. It makes the game file.
- Your disc image of **Dave Mirra Freestyle BMX 2, USA (SLUS-20159),
  version 1.00**, as for the PC version.
- An Android phone or tablet:
  - Android 10 or newer. App 0.1.4 and newer also run on Android 8 and 9
    (tested only on an Android 8.0 emulator so far).
  - 64-bit ARM (almost every phone from 2017 on).
  - Graphics with OpenGL ES 3.2 and framebuffer fetch or dual-source
    blending. If the graphics lack them, the app says so when you press Play.
  - About 1.5 GB of free space while you import, 750 MB after.

**Tested phones:** Google Pixel 6 and Pixel 9 Pro (Mali graphics). Phones
with other graphics, such as Snapdragon (Adreno), are not tested yet. If the
picture looks wrong on yours, please open an issue.

## Set up, once

### 1. Make the game file on your PC

**With RecompLauncher:**

1. Open the game's setup screen in RecompLauncher.
2. Tick **Also make the Android game file**.
3. Run the setup. It takes about a minute longer than usual.
4. Press **Logs** on the game's page. It opens the folder with the file
   `Dave Mirra 2 - Android game pack.zip` (about 700 MB).

**Without RecompLauncher:** in the folder of the PC release, run:

```
"Dave Mirra Freestyle BMX 2.exe" --disc=<your .cue, .iso or .chd> android-pack
```

On Linux, run `"./Dave Mirra Freestyle BMX 2"` the same way.
The file is written to `game/Dave Mirra 2 - Android game pack.zip`.

**Linux:** install `clang` and `lld` first. The Linux setup uses them to
build the game file.

### 2. Copy the game file to the phone

1. Connect the phone to the PC with a USB cable.
2. On the phone, choose **File transfer** in the USB notification.
3. Copy `Dave Mirra 2 - Android game pack.zip` to the phone's **Download**
   folder.

Any other way to copy a file works too.

### 3. Install the app

**With RecompLauncher for Android:** find Dave Mirra Freestyle BMX 2 in the
catalog and press **Install**.

**Without RecompLauncher:**

1. On the phone, open the
   [Releases](https://github.com/ADHD-TISM/Dave-Mirra-2-Recomp/releases)
   page.
2. Download `DaveMirraFreestyleBMX2-<version>-android-arm64.apk`.
3. Open it. If Android asks, allow your browser or Files app to install apps.

The app is called **Dave Mirra 2**.

### 4. Import the game file

1. Open the app.
2. Press **Import a game pack**.
3. Pick `Dave Mirra 2 - Android game pack.zip` in the Download folder.
4. Wait for **Game pack imported. Press Play.** It takes about a minute.
5. Delete the zip from the Download folder. The app has its own copy.

## Play

Press **Play**. The game runs at 60 fps in landscape.

### Touch controls

| Button | Where |
|---|---|
| Stick (also the d-pad) | Left. It starts where your thumb lands. |
| Cross, Circle, Square, Triangle | Right |
| L1, L2, R1, R2 | Top corners |
| Select, Start | Bottom middle |
| Menu (three lines) | Top middle |

The touch controls have no L3, R3 or right stick.

### Gamepads

A Bluetooth or USB gamepad works as the PS2 pad, with the buttons in the
Xbox layout: A = Cross, B = Circle, X = Square, Y = Triangle. Up to 2
players use gamepads. The touch controls hide when a gamepad is used, and
come back when you touch the screen. The gamepad vibrates if it can.

### The game's menu

The phone's **Back** button, the gamepad's **Guide** button, **Back** and
**Start** held together on a gamepad, or the touch **menu** button pauses the
game and opens the menu. It has: Resume, widescreen, picture shape, filter,
3D resolution, volume, Player 1, Player 2, vibration, and **Exit game**.

**Fullscreen** and **Vsync** are PC settings. They change nothing on a phone.

Going to the home screen pauses the game. Come back to the app to go on.

## Saves

**Warning:** the memory card is inside the app. Uninstalling the app deletes
your saves and the imported game. The app has no cloud saves and no backup.

The phone's saves are separate from your PC's saves.

## Updates

- A new app version installs over the old one. Your saves and the imported
  game stay.
- Some updates need a new game file. The app then says **Your game pack was
  made for an older version of this app**. Update the PC version, make the
  game file again (step 1) and import it (step 4). Your saves stay.

## Troubleshooting

- **Play is greyed out:** import a game file first (step 4).
- **"this game pack is version 1; this app needs version 2":** make the game
  file again with the newest PC version, then import it.
- **"libgame.so is not a 64-bit ARM library":** the file is damaged, or it
  was not made by this project's setup. Make it again.
- **"this is not a game pack":** you picked another zip. Pick
  `Dave Mirra 2 - Android game pack.zip`.
- **The import stopped or failed:** free up 1.5 GB on the phone and import
  again.
- **"this phone's graphics can't run the game":** the phone's graphics lack
  OpenGL ES 3.2 with framebuffer fetch or dual-source blending. The game
  cannot run on it.
- **Stutter:** close other apps. On phones with a 90 or 120 Hz screen the
  app asks for 60 Hz while the game shows; that keeps the frames even.
- **Anything else:** open an issue on the
  [project's GitHub page](https://github.com/ADHD-TISM/Dave-Mirra-2-Recomp/issues).
  Say which phone you have and what you were doing.
