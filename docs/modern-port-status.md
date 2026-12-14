# Modern port status

Where the Dave Mirra Freestyle BMX 2 recomp stands against `docs/modern-port-checklist.md` (the checklist shared
by all the recomps). Section numbers match the checklist. Status as of 2026-12-12: release v1.0.5 (main f848cf6)
plus the commits after it (not released). From `bmx2recomp/NOTES.md`, `bmx2recomp/runtime/` and `launcher/`.
"Not found" means a search did not find it, not that it is proven absent. A section is done only when every
acceptance item in the checklist passes; most items have not been run.

| Mark | Meaning |
|------|---------|
| Done | Built and checked. |
| Partial | Some of the section exists. The "Missing" column lists the rest. |
| None | Not started, or not found. |

## P0

| # | Section | Status | Have | Missing |
|---|---------|--------|------|---------|
| 1 | Settings menu | Partial | Overlay menu (`menu.c`, Esc, F1 or Back+Start, pauses the game; F1 not when bmx2.ini makes it a pad key): Display (widescreen, picture shape, filter, fullscreen, vsync, 3D resolution, monitor), Sound (volume), Controls (Player 1, Player 2, vibration, stick deadzone), Reset settings (two presses: every menu setting to the launcher's default, Fullscreen kept), Exit game; changes written to `bmx2.ini` atomically | Apply / Revert per page; mouse use; Saves and Performance pages; rebinding in the menu (only in RecompLauncher) |
| 2 | Graphics API | Partial | OpenGL 3.3 on Windows and Linux, OpenGL ES 3.2 on Android; GS translated to batched GPU draws; texture cache; GS blending, wrap and masks in shaders; runs seen on NVIDIA, on AMD under WSLg and on an Intel laptop | Vulkan; a pipeline cache (GL compiles at start); alt-tab / hot-plug counts; a check on each GPU maker at the current version |
| 3 | Display and window | Partial | Windowed, borderless fullscreen, window size, vsync at the monitor's refresh rate (high-refresh vsync), `frame_limit`, two-chip laptop handling; monitor picker by the monitor's own name (bmx2.ini `monitor = auto | primary | <part of the name>`, pause-menu Monitor row, next start; Windows QueryDisplayConfig names, SDL display names on Linux; primary when it is not connected; monitors listed in the log) | Exclusive fullscreen; moving the window to another monitor without a restart; adaptive vsync; frame cap in 1 fps steps; VRR and HDR not checked |
| 4 | Resolution scaling | Partial | Internal resolution 1x to 8x or `match` (follows the picture's height on screen; 7x at 1440 lines), live from the menu, capped by the GPU's texture size; targets hold only the rows in use (4x at 3440x1440: 534 MB GPU memory, 8x: 990 MB); present filter `smooth` (area filter: up to 16 bilinear taps per window pixel, so above 1x is supersampling), `nearest`, `bilinear` or `sharp` (sharp bilinear), from the menu, `bmx2.ini` and RecompLauncher; sprite-edge fix for lines in menus and the sky above 1x; no seams, sprite gaps or cracks on the boot menus, bike select, modifier setup, loading text, challenges panel and riding HUD at 2x, 4x and 8x (fullscreen 3440x1440 window shots, 2026-12-12); 2D (HUD, text) is drawn by the GS at the same internal scale, so it is sharp and aligned at every scale, and FMV is decoded at 1x and enlarged by the present filter | FSR 1: `filter = fsr` is NOT offered (parked on branch claude/fsr1-wip: a 0.5-6 s swap stall in some real-time runs on the RX 7900 XTX, traced to the EASU shader; Codex: most likely a deferred AMD OpenGL driver event; details in that branch's NOTES.md); a separate 2D layer (only needed for temporal upscalers, with the motion vectors); 4x at 3440x1440 holds 60 fps (2026-12-12, real-time ProQuest route, 2 other games running, CPU 33%: 6 of 8340 frames over 17 ms, worst 67 ms, GPU 0.7 ms a frame, 0 sound underruns); 2D (HUD, text, FMV) scaled apart from 3D; seam checks at 8x; FSR 2/3, DLSS, XeSS (P2): motion vectors cannot be taken from VU1 output alone; see docs/motion-vectors-study.md |
| 5 | Widescreen | Partial | Hor+ 16:9 by a hook on the camera aspect (fn 11dfd0); frustum culling widened (hook on fn 101068); per-camera setting so a change waits for the next race | 21:9 and 32:9; HUD anchoring (HUD is stretched); FMV pillarbox; FOV slider |
| 9 | Save files | Partial | Card as host files (`memcard\mc0\`); a truncating rewrite of a file is staged and replaces it at Close (flush, then write-through on Windows, fsync and rename on POSIX), so a failed save keeps the old file; in-place writes (`r+b`) are not staged; one writer only; `tools/test_mc.c` | Folder under the user profile (cards sit in the game folder); last 3 backups; card image import and export; the 50-kill test |
| 10 | Controllers | Partial | SDL3 pads on Windows (XInput, PlayStation, Switch), SDL2 on Linux; keyboard; Player 1 / Player 2 settings; rumble with retry; key and mouse-button rebinding for Player 1 through RecompLauncher (`key_*`); pause on unplug, Windows and Linux (Android's touch pad takes over instead) (a player's pad gone for 3 reads with no free pad to take over opens the menu; `PAD_UNPLUG_TEST` for scripted checks); stick deadzone setting (`deadzone` = default or 0-50, pause menu row and RecompLauncher; default keeps XInput's 24% / 27%) | Pad button remapping; a response curve setting; glyphs; mouse axes |
| 11 | Optimizations | Partial | Full speed in real time; VU1 recompiled with clamp analysis; EE, VU and GS stages on 3 threads; SSE upper ops; 4x + widescreen worst frame 17.2 ms (2026-11-21); 4x at 3440x1440 holds 60 fps (see section 4); the `frames:` line at exit gives the 99th-percentile frame time (0.1 ms histogram) | Frame-time graph; a stored 99th-percentile record and a gate on it |
| 13 | Skip intro (the P0 item) | Done | `skip_intro = after_first` (default) / `always` / `never` (old `1` / `0` still read); the first start plays the 3 boot movies and writes `intro_seen = 1` into `bmx2.ini` once INTRO.PSS played and the player left its title (deleting the line plays them again); presses Start on the boot movies only, so Cool Stuff movies still play. Checked: first start plays them and writes the flag, second start is at the main menu by frame 1100, `never` plays them with the flag set. Known limit (Codex Medium, accepted): see NOTES "Known limits" | — |
| 14 | Disc handling | Partial | `.bin`/`.cue`, `.iso`, `.chd` (libchdr); serial check (SLUS-20159, exit code BAD_DISC); Redump dump listed in `recomplauncher.json`; game files extracted once and again only when the image fingerprint or the recompiler inputs change | A hash check against the dump; distinct messages for a bad and a modified dump |
| 15 | Logging and crashes | Partial | `bmx2.log` plus the 9 runs before it (`bmx2.1.log` .. `bmx2.9.log`) kept by the launcher; launcher errors shown where they can be seen; RecompLauncher's Logs button and the in-game menu's **Log folder** row open the log folder (Windows Explorer, Linux xdg-open; not on Android); the menu's **Copy log** row puts the end of `bmx2.log` (1 MB at most, from a line start) on the clipboard (Windows Unicode text, Linux SDL; not on Android); log levels: `log_level = normal | verbose` (bmx2.ini, RecompLauncher's Log detail, `--log-level`): verbose adds the memory-card, pad and frame-timing lines ; crash reports in `crashes\` on the PC only (Windows: a small MiniDumpNormal `.dmp`, a `.txt` and a dialog naming both and warning of folder paths; Linux: a `.txt` with a backtrace; newest 10 kept; `--crash-test`); present watchdog (Windows): a present over 1 s is logged with time, frame, window mode, monitor and idle time, and counted on the `frames:` line; the user's profile folder is written as `%USERPROFILE%` (Linux `$HOME`) in every log line and in Copy log (`logpriv.c`) | User names in folders outside the profile; levels below normal (the normal log is about 13 KB a start) |
| 16 | Regression tests | Partial | `--turbo`, `--frames`, `PAD_SCRIPT`, `MENU_TEST`, `GS_SHOT` frame ranges, `VU_CHECK`, ProQuest route, 12200-frame level crawls, `launcher/test_launcher.py`; `tools/golden.py`: `record` / `check` store and compare the ProQuest route's 7 pictures (hashes, changed-pixel counts on a difference; exit 1), `gate` fails a real-time run whose 99th-percentile frame time or frames over 17 ms pass a limit; it runs on a scratch copy of the disc folder (files copied, ASSETS linked; own empty memory card and bmx2.ini) and keeps everything in `work/` (not in git), with a 15-minute and 2 GB stop | A replay per level or mode; the gate in CI (needs a GPU) |
| 17 | Config versioning | Partial | `bmx2.ini` written atomically; old pad settings moved to `pad1` / `pad2` once (v1.0.2); `volume` clamped to 0-100; out-of-range `scale` ignored | A version line; step migrations with a backup; clamping of every value; a warning on a bad file |
| 18 | Licences | Partial | Project `LICENSE`; libchdr, rl_achievements, cJSON, rcheevos, lzma and zstd licence files in `third_party/` (the game is compiled on the player's PC from that source); `THIRD_PARTY_NOTICES.txt` in the release zip (launcher, chdread.exe, Python; `launcher/build_exe.sh`); Android notices (`android/notices.py`); the version in the window title and the pause menu's **Version** row (`BMX2_VERSION` from the launcher: the project tag the game was built from, or "local" for a developer's own folder; "development build" otherwise, and "See the app's info" in the Android menu); a **Licences** page in the pause menu (each built-in part, its licence and copyright holder, and where the full texts are; scrolls with Up/Down) | The Android app passing its version |

## P1 and P2

| # | Section | Status | Have | Missing |
|---|---------|--------|------|---------|
| 6 | Anti-aliasing | Partial | Supersampling through 3D resolution and the area filter | FXAA or SMAA on the 3D layer only. MSAA was rejected: the shadow volumes count layers with exact per-pixel colour wrap, which a multisample resolve would average |
| 12 | Audio | Partial | Master volume (`volume`, menu); waveOut with recovery on Windows, SDL2 on Linux, AAudio on Android; `audio_latency = low / normal / high` (bmx2.ini, RecompLauncher's Sound delay; at start): Windows measured 55-62 / 84-89 / 97-99 ms average delay (2 runs each; low had 1 and 32 underruns), Linux 512 / 1024 / 2048-frame SDL buffers, Android keeps AAudio's low-latency stream; the log's exit report gives the average delay (Windows) | Music and effects volumes; device picker |
| 13 | Quality-of-life | Partial | Clean Exit in the menu; pause menu; **F12 screenshot** at output resolution without the pause menu (`screenshots\bmx2_<date>_<time>.png` in the game folder; PNG written on its own thread; Windows and Linux), also from the pad's own Share / Capture / mic button (SDL MISC1; never passed to the game); debug captures (`GS_DUMP_KEY` F9, `GS_SHOT_WINDOW`); **fast-forward**: hold Tab for up to 4x (no vsync wait, sound off; none if Tab is a pad key) | A fast-forward button on gamepads; accessibility options |
| 19 | Packaging and updates | Partial | Release zip (one folder, its own Python), RecompLauncher manifest and catalog entry, update through the launcher, settings and saves kept across updates; the version the game was built from in its window title and pause menu (see 18); the pause menu's Licences page (see 18) | Saves outside the install folder |
| 20 | Linux and Steam Deck | Partial | Native Linux build (checked under WSL); Android build | A run on a real Linux PC; Steam Deck preset and test; XDG paths |
| 29 | Platform integration | Partial | Achievements (`achievements.json`, rl_achievements / rcheevos) | Rich presence; Steam Input |
| 23 | Texture replacement | Partial | The F9 debug capture dumps one frame's decoded textures as PPM files | Hashing, a pack folder, loading replacements |
| 7, 8, 21, 22, 24–28 | ReShade, RT, latency, patch database, localization, mods, photo mode, frame generation, online | None | — | — |

## Play coverage

- By hand: about 26 minutes by the user at v1.0.0; no faults found.
- Scripted (v1.0.4): all 8 Freeride levels, ProQuest, Session, the park editor and the menus, 12200 turbo frames
  each, no missing code.
- Android: plays on a Pixel 6 (release 0.1.3).
- Not done: a full ProQuest career from start to finish.

## Work list

In this order.

1. Resolution scaling (4): the FSR 1 swap stall; 2D apart from 3D; seams;
   a motion-vector study before any FSR 2/3, DLSS or XeSS work. Any AA or upscaler must keep the shadow wrap exact.
2. Config versioning (17).
4. Save backups: the newest 3 per file, from MH2's `mhrecomp/runtime/mc.c` design (9).
5. Licences (18): notices file, version display and the in-game Licences page done.
6. Logging (15): 10 logs, Log folder, Copy log, log levels, crash reports and the present watchdog done;
   user folder written as %USERPROFILE% / $HOME in the log and in Copy log (done).
7. Widescreen 21:9 and 32:9, HUD anchoring (5, large).
