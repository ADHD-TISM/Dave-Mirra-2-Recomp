# Modern port status

Where the Dave Mirra Freestyle BMX 2 recomp stands against `docs/modern-port-checklist.md` (the checklist shared by
all the recomps). Section numbers match the checklist. Status as of v1.0.2 (2026-12-03), from the README, `NOTES.md`
and a search of `bmx2recomp/runtime` and `launcher/`. "Not found" means a search did not find it, not that it is
proven absent.

| Mark | Meaning |
|------|---------|
| Done | Built and checked. |
| Partial | Some of the section exists. The "Missing" column lists the rest. |
| None | Not started, or not found. |

## P0

| # | Section | Status | Have | Missing |
|---|---------|--------|------|---------|
| 1 | Settings menu | Partial | Overlay menu (`menu.c`): Esc or Back+Start, game pauses; widescreen, picture shape, filter, fullscreen, vsync, internal resolution, volume, player 1, player 2, vibration, Exit; written to `bmx2.ini` when the menu closes | Undo / Reset to defaults; a controls page in the game (keys are set in RecompLauncher's key page or `bmx2.ini`; pad buttons cannot be remapped); performance page |
| 2 | Graphics API | Partial | OpenGL 3.3 (`gs_gl.c`), graphics thread (`gsthread.c`) | Vulkan or D3D12; NVIDIA and Intel GPU checks |
| 3 | Display and window | Partial | Windowed, borderless fullscreen, window size, vsync (with a two-chip laptop rule), `frame_limit` | Exclusive fullscreen; a monitor picker by name (the window opens on a hard-coded choice: the 3440x1440 monitor, else any non-primary one, `gs_gl.c`); VRR and HDR not checked |
| 4 | Resolution scaling | Partial | Internal resolution 1x to 4x, nearest or linear enlarging | 8x, FSR 1, separate 2D scaling |
| 5 | Widescreen | Partial | 16:9 with a wider 3D view (camera hook in `main.c`) | 16:10, 21:9, 32:9; HUD anchoring; FOV slider; a check of every level at each shape |
| 9 | Save files | Partial | The PS2 card as a folder (`game\memcard\mc0`); RecompLauncher backs it up after each session | Atomic writes (temp file, flush, rename) not found in `mc.c`; the game's own 3 backups; saves under the user profile |
| 10 | Controllers | Partial | Keyboard, XInput pads in any slot, SDL3 pads on Windows (PlayStation, Switch), player 1 and 2 choice, rumble, key bindings (RecompLauncher's key page or `bmx2.ini`) | Stick deadzone setting; pad button remapping; a hand test with a PlayStation or Switch pad; hot-plug check |
| 11 | Optimizations | Partial | All 8 levels at 60 fps, VU1 programs recompiled, graphics thread | Frame-time graph in the menu; measured 99th percentile |
| 14 | Disc handling | Partial | `.bin`/`.cue`, `.iso`, `.chd`; serial check (SLUS-20159) in the launcher | A hash match against known dumps (Redump) not found; revision named in the message |
| 15 | Logging and crashes | Partial | `game\bmx2.log`; the launcher keeps the last 3 runs (`bmx2.log`, `bmx2.1.log`, `bmx2.2.log`) | Minidump and crash dialog on a crash; "Open log folder" in the menu |
| 16 | Regression tests | Partial | `--turbo`, `--frames`, `PAD_SCRIPT`, screenshot dumps | A golden-image compare tool; a frame-time check |
| 17 | Config versioning | Partial | `volume` clamped to 0–100 on load | A version line in `bmx2.ini`, step-by-step migration with a backup; every value clamped and written back (`scale` and `window_size` out of range are ignored now, not clamped) |
| 18 | Licences | Partial | `LICENSE`, `THIRD_PARTY_NOTICES.txt` in the release | Licence list in an About page |

## P1 and P2

| # | Section | Status | Have | Missing |
|---|---------|--------|------|---------|
| 6 | Anti-aliasing | Partial | Supersampling through internal resolution 2x to 4x | FXAA, SMAA, MSAA |
| 12 | Audio | Partial | Master volume | Music and effects volumes, device picker |
| 13 | Quality-of-life | Partial | `skip_intro` on or off, clean Exit | `skip_intro = after_first` (P0 in the checklist); a screenshot key; fast-forward key (`--turbo` is a test option) |
| 19 | Packaging and updates | Done | RecompLauncher catalog entry, Windows zip and Linux tar.gz, one-folder launcher | — |
| 20 | Linux and Steam Deck | Partial | Linux build (SDL2, EGL) | A Steam Deck check |
| 29 | Platform integration | Partial | Recomp Achievements | Steam Input |
| 7, 8, 21–28 | ReShade, RT, latency, patch database, textures, localization, mods, photo mode, frame generation, online | None | — | — |

## Work list

In this order. Each item is small unless marked.

1. Config versioning (17): `config_version` in `bmx2.ini`, a backup before migrating, every value clamped on load and
   written back.
2. Crash reports (15): minidump, log and settings in a `crash-<time>` folder, and a dialog that names it.
3. Memory card safety (9): check how `mc.c` writes card files; write through a temp file and rename; keep 3 backups.
4. `skip_intro = after_first` (13): movies play on the first start only.
5. Controls (10): stick deadzone setting; pad button remapping; a hand test with a PlayStation pad.
6. Menu (1): Undo changes, Reset to defaults, a controls page.
7. Widescreen (5, medium): 21:9 and 32:9, HUD kept at 16:9, every level checked.
8. Golden-image tests (16, medium): fixed routes, screenshots compared against stored ones.
