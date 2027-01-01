# Dave Mirra Freestyle BMX 2 (PS2, SLUS-20159) static recomp — working notes

Everything lives in `Desktop\rea\Dave Mirra PS2\` (moved 2026-11-19):
`disc\` = extracted disc (from the .bin, MODE2/2352), `bmx2recomp\` = this project.

## Build / run
    python -I tools/recomp_ee.py ../disc/SLUS_201.59 gen --extra extra_ee.txt   # EE ELF -> gen/*.c (without --extra ~70 functions are missing)
    sh build.sh                                              # -> build/bmx2.exe (clang); on Linux build/bmx2 (see "Linux")
    build/bmx2.exe --turbo --log-sys 1 --frames 900 ../disc  # headless, logs to stderr
`OPT="-O1 -DEE_TRACE" sh build.sh` (after `rm -rf build/obj`) records function
entries; the last 4M are written to `disc/trace.txt` on exit.
`tools/irxdis.py <irx>` disassembles an IOP module with import stubs named.
`tools/eedis.py <elf> -f ADDR | ADDR N | --xref ADDR [--span N]` disassembles
EE code (full R5900, constant-tracked register/string/function annotation,
xref search). Names come from `tools/names.txt`; add confirmed ones there.
`tools/dis.py` needs capstone (not installed) and REA cannot analyse MIPS ELFs
on Windows, so use eedis.py. Workflow summary: skill `ps2-static-recomp`.

**New worktree or test copy (2027-01-01):** git does not track `gen/`, `gen_iop/` or `gen_vu/`. Copy all three,
including **`gen_vu/vu1_rec.h`**. Without that file `vu.c` builds the VU1 interpreter only, with no error: riding
is sluggish, `build/obj/runtime_vu.o` is ~120 KB instead of ~2.9 MB, and the log says `VU1 code ... not
recompiled, interpreting`. Do not copy `build/obj` from another tree (older sources are then not rebuilt), or
`touch` the changed sources afterwards. `git diff` misses staged changes: use `git diff HEAD`.

## Modern-port work (2026-12-12, after v1.0.5, not released)
Checklist and status: `docs/modern-port-checklist.md`, `docs/modern-port-status.md` (work list there).
- Internal resolution 1-8x or `scale = match` (picture height on screen / game rows, rounded up,
  after 30 unchanged presents, applied after the swap; 7x at 1440 lines). Capped at start-up by
  GL_MAX_TEXTURE_SIZE / 2048. One atomic setting (gs_gl.c scale_set) between menu and GS thread.
- Targets and depth buffers hold a power of two of rows from 256 (target.ah, ztarget.h) and grow
  by a blit copy (target_realloc, depth_for) before a draw, a texture read, a matching upload or
  the display reaches past them. 4x at 3440x1440: 534 MB GPU memory (was 794), 8x 990 MB.
  ProQuest route frames at 1x and 4x byte-identical to v1.0.5, also with targets starting at 32 rows.
- Present filters: smooth (area, default), nearest, bilinear, sharp (sharp bilinear).
- Test harness (scratch, not in the repo): the game reads bmx2.ini from the disc folder, so test
  runs write a temporary disc\bmx2.ini (gamepad = 0, volume = 5) and pass --scale.

## Remap pages (2026-12-31, branch remap from b6a0e5a, UNCOMMITTED)
Controls has two new rows, ported from Tenchu's runtime (config.c padmap, pad.c, menu.c):
- **Remap controller** and **Remap keyboard and mouse**: Back, Reset to defaults, then one row per PS2
  control in two columns. Left: what the control does in the game. Right: its button or key; "None" in
  red when it has none (after Clear).
- Capture: Cross / Enter, then the new input (pad: button, trigger past 62%, stick past 62%; keys: any
  named key or mouse button, not Esc). 8 s timeout; Esc on the keyboard cancels. A control that had the
  new input gets the rebound control's old input (swap), so no control silently loses its button
  (WRC's review trap: Throttle left with no button). The swap is logged.
- bmx2.ini `pad_<control> = input[,input]` (pad_up ... pad_rstick_right; inputs a b x y lb rb lt rt
  back start ls rs dpad_up ... lstick_up ... rstick_right none). Written for all 24 controls when the
  layout changes. Files without pad_ keys load the built-in layout.
- The built-in layout keeps the old gamepad_in code (cfg_pad_is_default), so it plays exactly as
  before. A changed layout goes through gamepad_mapped (Tenchu's pad_sources, rescaled sticks).
  Players 1 and 2 use the same layout. The menu reads raw pad bits (pad_menu_buttons), so menu moves
  and Select+Start do not follow the layout.
- An arrow key that no control uses still works as the D-pad (cfg_arrow_free, from Tenchu), so the
  game's menus work after the arrows are rebound.
- Android: Remap controller works (the app's pads); the keyboard row says "Not on Android".
- PAD_SCRIPT knows rs_up, rs_down, rs_left, rs_right (the right stick all the way), for tests.
- MENU_TEST knows k<code>: that virtual key is held for a key binding.

Action names (left column), source: the game's own Options > Controller 1 screen, read in a
screenshot (2026-12-31, the PS2 picture of UILIB.ZAL ControllerFrame, Normal and Expert setups give
the same labels): D-pad up START (AUTO-ACCELERATE) in Normal, (MANUAL ACCELERATE) in Expert ->
"Accelerate"; Down BRAKE; Left/Right and the left stick NAVIGATE; Cross START/JUMP (Cross is also
Select in the menus); Circle MODIFIER; Triangle GRIND/STALL (and Cancel/Back in the menus); Square
TRICK; L1 L2 R1 R2 SPIN/SLIDE. Start: the pause menu. Select, L3, R3 and the right stick are not on
the picture.

Unused buttons ("Not used"), checked 2026-12-31: two turbo ProQuest rides (Woodward Camp, route in
tests\remap-probe\ride.sh) gave 35 identical screenshots (frames 4000-10800, every 200). A third ride
with Select (8200), L3 (8500), R3 (8800) and the right stick up, left, down, right (9100-9760) pressed
while riding gave the same 35 pictures. Not checked: menus, the park editor, multiplayer.

Codex round 1 (2026-12-31), fixed: a swap from a control with no input left another control without
one (now it keeps the shared input); F1 closed the menu during a key binding (key messages are taken
while binding; F11 cannot be bound); an input just bound and still held when Select+Start closed the
menu reached the game (fixed then by a 1.5 s wait at close; replaced 2027-01-01, below); an arrow key cleared on purpose still worked as the D-pad (the fallback now needs that
direction to have some key). Kept: Reset settings leaves both layouts alone (its help says so).
Codex round 2 limits FIXED (2027-01-01): closing no longer waits. pad.c pad_vsync holds back, per
player, every PS2 button and stick axis still held when the menu closes until that one is let go (axis:
back within 2 of rest). So player 2 delays nothing, nothing held leaks after any time, and a light
trigger bound to a stick is held back too. menu.c held_any and pad.c pad_analog_held are gone.
Codex 2 rounds on it: a frame the player's pad missed neither ends nor (alone) starts the hold-back (keys held
then are added; 3 misses = pad gone); PAD_SCRIPT players are skipped; an axis is released at exactly 128 or when
pushed the other way; state is cleared at each close. Accepted limit: a fresh press of the same PS2 button from a
second device (pad Cross held, then Space) stays blocked until both are let go. Alt+Enter, F-keys and Tab were not
in the old wait either and still act at once.

## Known limits
- skip_intro = after_first (2026-12-12): a 31-frame IPU stall right after a title press that does
  not leave the title can save the first-launch flag (intro_seen = 1) early, so the intro is skipped
  one launch sooner than intended. Codex rated it Medium; it was accepted, not fixed (the player has
  then seen the whole intro). Card requests were tried as a firmer "title left" sign, but the game
  polls the card on the title screen too.
- FSR 1 is not offered: branch claude/fsr1-wip, see its NOTES.md "FSR 1 swap stall".

## VU0 macro ops inline (2026-12-24, native-PC step 1, not committed)
- COP2 macro ops in EE code were an out-of-line scalar interpreter call per instruction (vu0.c);
  PROF in Woodward Camp (frames 5800-8400): vu0_macro 9.1% of the main thread's samples.
- runtime/vu0_macro.h (from the WRC recomp, minus its MAC/status flags: this game's vu0.c never set
  them, and results must stay bit-identical): vu0_macro is static always_inline SSE, included from
  ee.h; generated code passes a constant word, so clang folds decode, masks and registers. Integer
  ops, VCALLMS(R), MR32, LQI/SQI/LQD/SQD, MTIR/MFIR, ILWR/ISWR, random call vu0_macro_ref (the old
  code). arm64: sse_neon.h has every intrinsic used.
- Android: BMX2_GAME_ABI 3 (game files import vu0_macro_ref now); android/vu0_compat.c keeps an
  exported vu0_macro in the app so an ABI 2 libgame.so still loads and is refused by version.
- Checked: random-state harness (scratch vu0_harness.c, 4M ops with inf/nan/denormal/edge values,
  vu0_macro vs vu0_macro_ref) 0 mismatches; the scripted route (NOTES "Pad", 8400 frames turbo,
  GS_SHOT_EVERY=50) 167 of 167 pictures byte-identical to v1.0.6 and the same 4528935 GS commands
  queued. Main-thread busy samples in the level 42.7% -> 32.0% (~24% less EE work).

## Native movie decoder (2026-12-24, native-PC step 2, not committed)
- runtime/mpeg.c (from the Mat Hoffman 2 recomp) replaces libmpeg's sceMpegGetPicture (fn 1cf4b8) with an
  MPEG-2 video decoder in C. Hooks (recomp_ee.py HOOKS, main.c ee_hook -> mpeg_hook): 1cf238 Create,
  1cf478 Delete, 1cf4b8 GetPicture, 1cf5f0 Reset, 1cf6c0 libmpeg's callback dispatcher (MOVIE_LOG only).
  libmpeg's functions were found by a masked byte match against MH2's (scratch findlib.py).
- Data path as the game built it: ch4 is a source chain over the game's ring; ipu.c's own reader
  (ch4_next, exported as ipu_ch4_read, with each quadword's EE address) feeds the decoder, and ipu.c stops
  reading ch4 meanwhile (g_ipu_in_off). Callbacks go through libmpeg's own dispatcher with its data:
  no data (fn 1cf710 -> game 10f7e8: lets the demux thread run, then 10fea0 starts ch4 on the ring); if
  still dry, time passes to the next event (as the kernel's idle loop) and it asks again; 600 dry frames
  end the movie. Time stamp (type 5) once per picture at its first slice start code, with D4_MADR and
  IPU_BP (g_ipu_bp_view) showing that byte, because the game's callback (fn 110878) computes the stream
  position from them. Background (type 4) once per GetPicture. StopDMA/RestartDMA (2/3) only served the
  IPU's CSC and are not called.
- mp fields as libmpeg (fn 1d5258): width, height, count = shown - 1, pts/dts of the shown picture's
  buffer, flags = type | structure << 3 | repeat_first_field << 5 | top_field_first << 6 |
  progressive_frame << 7 | progressive_sequence << 8. pad.c's intro skip counters (g_ipu_decodes,
  g_ipu_last_frame) are fed by the native output too.
- Differences from MH2's decoder: frame pictures with field DCT and field prediction (INTRO.PSS has
  frame_pred_frame_dct 0); no rounding quirk (this libmpeg's MC routines, fn 1d1970-1d2608, round as
  ISO 13818-2; MH2's quirk made 760 boot pictures differ).
- MOVIE_DECODER=ipu runs the old path. MOVIE_LOG=1 logs per picture a CRC-32 and the mp fields, and
  every libmpeg callback (time stamps with the position the game computes), on either path.
  MOVIE_SWAP=<NAME.PSS> (iop.c, test switch) opens that movie in place of ACCLAIM.PSS.
- Waiting for data: after the no-data callback, time passes in steps of 50000 cycles (about libmpeg's
  5000 IPU polls between two callbacks). Jumping straight to the next event instead showed every movie
  picture 1 frame later than v1.0.6; with the steps every GetPicture runs on the same frame as on the IPU
  path, and a frame-by-frame capture of frames 130-1498 is identical to v1.0.6.
- Robustness (Codex rounds): ch4_next stops a chain after 4096 tags without data; one GetPicture pulls
  at most 32 MB, then the stream ends (bits read as 0, so every loop stops); 1 MB per refill; a time
  stamp register view only for the calling thread (ipu_view_active), never a write to D4_MADR.
- Checked (turbo, MOVIE_LOG on both paths, scratch permovie.py / cmpcrc.py): boot movies 1664 of 1664
  pictures byte-identical (ACCLAIM 92, ZINTRO 486, INTRO 1086); all 14 rider movies (MOVIE_SWAP)
  12898 of 12898; all 1666 time-stamp positions identical; 0 underruns in every turbo run; the scripted
  route 167 of 167 pictures identical to v1.0.6. Real time (boot, 3600 frames, 2 other games running on
  the PC): native 0 and 1 underruns, 0-1 frames over 17 ms, 99th percentile 5.2-5.5 ms; IPU path 2
  underruns, worst frame 30 ms (frame 141, the first movie picture), 99th percentile 12.0 ms.
  Known: 3 of 1666 PTS values land one picture off (the game's demux thread fills its time-stamp table at
  a slightly different moment); at the end of TODD.PSS the IPU path shows the last picture one extra time
  (1 more GetPicture before the game moves on). Pictures are unaffected.

## Sharper movies (2026-12-29, owner: "The Acclaim needs to be cleaner", not committed)
- Asked for after the native decoder's hand test: ACCLAIM.PSS is 256x128 and drawn over the whole 640x224 frame
  (about 11x on a 1440-line screen), so its 8x8 blocks and 2x2 colour blocks showed. The decoded pictures were
  already identical to v1.0.6: this is new, on top. bmx2.ini `videos = sharp` (default) | `original`; menu
  Display "Videos"; RecompLauncher "Videos".
- runtime/film.c: mpeg.c output() puts each whole picture (planes + the RGBA the game uploads) in a ring of 8,
  EE thread, under an SRW lock. gs_gl.c texture_from_memory_: a PSMCT32 texture of 64x64 or more whose texels
  match a ring picture (all but 1 in 256; the game writes 8 texels of something else at the bottom right of
  ZINTRO's 512x256 texture, and shows a picture or two older than the newest) gets a film texture: the picture
  deblocked (8x8 edges with a small step and flat sides, H.264-like weak filter), brightness unsharp-masked
  (3x3, 0.8, not under a 1-step difference), chroma brought to full size bilinearly (centred 4:2:0), stored as
  Y, Cb, Cr. The batch then samples it in the shader (u_filmon, unit 7): Catmull-Rom 16 taps at each pixel,
  the IPU's integer CSC formula in floats, th0/th1 alpha. Only plain draws: no mipmaps, wrap modes 0/1, no
  region growth. The movie batch is a 640x224 quad with STQ coordinates (fst 0), texture 1ba0 (ACCLAIM) or
  1da0 (ZINTRO, INTRO), 4 copies a frame (two targets).
- Checked: 714 of 715 boot movie pictures to frame 1700 drawn sharp (log line "gs: movies: N pictures, M made
  sharp, B batches drawn from them"); window shots at 4x (scratch acc/cmp*.png). Real time to frame 1700,
  sharp vs original: 0 frames over 17 ms both, worst 4.8 vs 3.6 ms, 99th percentile 3.3 vs 2.7 ms, 0
  underruns. MOVIE_DECODER=ipu: not sharp (only mpeg.c fills the ring).

## FreeSync: DXGI flip-model present (2026-12-30, ported from MH2 tests\wt_dxgi, not committed)
- Windows only (runtime/dxpresent.c, whole file under _WIN32). OpenGL renders on a hidden 1x1 helper window; the
  game window gets a FLIP_DISCARD swap chain (tearing allowed when supported). present_rect_ draws into a GL FBO
  shared with the D3D11 back buffer through WGL_NV_DX_interop2, then Present(vsync_interval). All three window
  modes get it; Borderless has no extra row then (the row is only for SwapBuffers). DXGI interval max 4: past
  240 Hz want=1.
- Fallback: a DXGI failure moves the context to the game window (same pixel format) with SwapBuffers; Borderless
  gets its row back (refit_borderless). If that fails too, start-up is redone with SwapBuffers, else exit 5.
  BMX2_PRESENT=gl starts on SwapBuffers; BMX2_DXP_FAIL=<n> turns DXGI off at present n (test).
- gsthread.c: the EE thread takes sent messages while waiting for the GS stage (Present/ResizeBuffers send to
  the window); WM_SYSCOMMAND move/size is reposted meanwhile.
- Links -ld3d11 -ldxgi -ldxguid (build.sh and launcher LINK); android/build_pc.sh leaves dxpresent.c out.
  Launcher change: LAUNCHER_VERSION bump owed at release.
- Checked on the Dell (60 Hz, RX 7900 XTX), 1500 frames each, no screenshots: windowed, fullscreen 0 frames over
  17 ms; borderless 0, 47 and 145 in three runs (GL borderless 0: open, look at it in the hand test); fallback
  in fullscreen and borderless works, mode kept. Screenshot runs (GS_SHOT_WINDOW at 3440x1440) add ~130 ms gaps.
  Builds: Windows, Linux (WSL), Android arm64, null GS. Codex 5 rounds; open by choice: VSync on uses interval 1
  (as MH2; Microsoft's VRR doc asks for interval 0 + tearing in windows), --frames exit can say 0 after a failed
  fallback (test path only).
- Samsung LC49G95T (5120x1440, 240 Hz, primary) runs 2026-12-30, 1440 timed frames each (GS_PRIMARY_MONITOR=1):
  windowed DXGI 0 over 17 ms; fullscreen DXGI 614, borderless DXGI 596 (all ~20 ms, 0 over 25 ms);
  fullscreen SwapBuffers 630 over 17 ms, 5 over 25 ms, 22 present gaps (worse than DXGI). Fullscreen DXGI at
  scale 2: 0 over 17 ms. Later runs showed the real cause: every other frame (each new 30 fps movie
  picture; all 1500 test frames are the intro movies) took ~18-21 ms, and only with variable refresh active
  (Samsung fullscreen/borderless; the Dell runs at 60 Hz). NO_VSYNC=1: 0 over 17 ms. Cause: DXGI Present
  interval 4 at 240 Hz. Fix in choose_vsync: with DXGI the interval is at most 1 and the timer paces 60.00 Hz
  (as 144 Hz screens already did). After it: Samsung fullscreen 0, borderless 0; Dell full/bord/win 0.
  Codex r6: no bug; on fixed 120/240 Hz a short-then-long hold is possible (not measured; no such screen here);
  the SwapBuffers fallback still asks 2 or 4 as before. MH2 has the same rule (its FreeSync test).
- Riding runs (fs-run/run_ride.sh, NOTES "Pad" route, 9000 frames, riding from 7900, shot at 8600 shows riding):
  Samsung fullscreen 0 of 8940 over 17 ms (riding 0). Dell fullscreen (60 Hz) 635 over 17 ms, 104 while riding
  (98 of them 17.x ms), plus loading spikes 589 ms @5433 and 308 ms @3058; same present path as before the fix
  (interval was already 1 at 60 Hz), so not caused by it. Why (2026-12-30, --log-frames present lines, frames
  7900+): on the Dell every present was queued 35.7 ms and blocked 14.4 ms in Present: both queues full (EE 2
  frames ahead, gsthread.c gst_present; DXGI's own queue), ~50 ms from game to screen. The old SwapBuffers path
  is the same (35.5 / 14.5 ms, 140 riding frames over 17 ms), so it predates the port. Samsung (240 Hz,
  interval 1): queued 0, 3.6 ms in Present. Dell reports exactly 60/1 Hz (QueryDisplayConfig). Likely
  mechanism: after a load spike pace() catches up (kernel.c "later frames catch up") and fills the queues; at
  equal rates (timer 60.00, display 60) they never drain, and small timing jitter shows as 17-18 ms frames.
  FIXED (2026-12-30, uncommitted): DXGI already had SetMaximumFrameLatency(1). Now with vsync on PC the EE
  runs 1 frame ahead, not 2 (gsthread.c gst_present; GS_FRAMES_AHEAD=n overrides; Android keeps 2), and a slow
  frame no longer makes later frames catch up (kernel.c pace; PACE_CATCHUP=1 = old way). vsync_interval is now
  written and read atomically (Codex r7). Dell rides, 8940 frames: old 635/590 over 17 ms, 104/209 riding,
  ~50 ms queued+present; either change alone 330 / 28 over 17 ms but ~60 present gaps; both 36/70/69/36 over
  17 ms, 2-6 gaps, 0-3 underruns, ~33 ms (one outlier run of 690 / 585 gaps / 603 underruns, not repeated);
  half a frame of catch-up instead: 1000/1562 over 17 ms (worse, dropped). Open (Codex r7): no catch-up loses
  time after repeated short slow frames, so on a slower PC sound could run dry. Not run on the Samsung (no
  runs left), Linux, Android or a slow PC.
- Not done: a person looking at FreeSync on the Samsung (monitor OSD refresh counter), PresentMon check of
  Independent Flip, a cheaper 4x path for 5120x1440.

## State (2026-11-30): v1.0.0, complete
The user played by hand (about 26 minutes, what was played not recorded)
and found everything working; the log had no warning lines. v0.2.5 moved
the release program to one-folder mode (see "Virus scanner false
positives"). The game sets no reverb (see "Not written yet"). DATE, dither,
the Ad factor, FIX>0x80, local->host and Z texture were counted over all 8
levels and are not used; some blend-factor cases are inferred or not
checked (see the GS "Not done" bullet).
v1.0.0 is the same game and launcher (12) as v0.2.5 plus those checks.
The RecompLauncher catalog lists the game (checked 2026-12-02, showing v1.0.2).
v1.0.1 (pads in any XInput slot) and v1.0.2 (SDL3 pads on Windows, Player 1
setting, black far carts fixed) followed; see the dated sections below.
v1.0.4 (launcher 14; prepared 2026-12-10): the Codex review fixes and the
address-sharded recompiler output. Checked as players build it, from git archive:
v1.0.3 then v1.0.4 over it with the launcher (Windows), and a fresh setup in WSL.
All 8 Freeride levels, ProQuest, Session, the park editor and the menus ran 12200
turbo frames each with no missing code. Window fit measured with simulated work
areas (1366x728, 1280x680, 1024x728, 1920x1040): always inside, 4:3 or 16:9 kept.
Tag v1.0.4 (29a4395) was never released: it was made before the Android merge.
v1.0.5 (launcher 15, 2026-12-12) is v1.0.4 plus the Android port (merged
2026-12-12, 68dde80): setup's "Also make the Android game file" option (see
"Android, steps 3-6"). Checked on main after the merge, as players update: the
release program over a copy of a v1.0.3 RecompLauncher install built the game
and the Android game file; boot ran 3000 turbo frames and the ProQuest route to
a Woodward Camp ride 10000, no missing code, no sound underruns. The 12200-frame
crawls above were not repeated.

## State (2026-11-24): v0.2.0 published, installs through RecompLauncher
v0.2.0 (full release, Latest, tag at 2a0c8ad) replaces the launcher window
with RecompLauncher support: the release zip holds "Dave Mirra Freestyle
BMX 2.exe" (setup + start, no window) and recomplauncher.json (see
"RecompLauncher instead of the launcher window"). Tested in RecompLauncher
0.90 Beta 68: add (Settings > Bring Your Games > Pick a Folder), setup with
downloads, settings writes, Play, and Big Picture fullscreen on the Dell all
pass. v0.1.9 gave bmx2.exe the game's icon and name. The test laptop is
scrapped (user, 2026-11-25): its tearing is not pursued and it is no longer
used for tests (see "Two-chip laptops"). Next: playtest (see "Next step").
The State sections below are older snapshots.

## Virus scanner false positives (2026-11-30)
VirusTotal (hash lookups; the user uploads): the v0.2.4 zip was 3/67
(Bkav, DeepInstinct, Elastic: generic or machine-learning verdicts), and
the flagged file was "Dave Mirra Freestyle BMX 2.exe" itself, 4/68 (those
three plus Skyhigh "BehavesLike.Win64.Injector"); chdread.exe 0/68. The
zip was tagged obfuscated, long-sleeps, detect-debug-environment, which
fits a PyInstaller one-file exe: it unpacks 52 files to a temporary folder
at every start. The source-built bootloader (v0.2.3) did not change these.
- One-folder mode (launcher/build_exe.sh --onedir; the exe and _internal,
  64 files, at the top of the zip): the same v0.2.4 program scanned 2/68
  for the exe (Bkav, Skyhigh; DeepInstinct and Elastic gone) and 2/47 for
  the zip (Bkav, Panda "Trj/GdSda.A" on a file in _internal, not found
  which; 20 engines had not answered). Release builds use one-folder mode
  from v0.2.5.
- One-folder changes Close Game: there is no bootloader starter process any
  more, so RecompLauncher's Close Game ends the program itself. The program
  (ONE_FOLDER in bmx2launcher.py) then passes BMX2_WATCH_PID=<its pid> to
  the game, puts the game in no kill-on-close job and does not watch its
  own parent; the game (gs_gl.c gsgl_watch_program, first thing in main)
  waits on that process and, when it ends, closes its window as the close
  button does ("gs: the program that started the game has ended: closing
  the game", then "gs: window closed"), ending itself 10 s later if still
  running. Before its window exists it just ends; if the process is gone
  already, or the id names a process newer than the game (a reused id), it
  ends at once. Tested by ending the one-folder program's process during
  play (closed in under 2 s), and the watched process dead before start
  (ended at once) or killed 50 ms into start-up (closed in 0.3 s). A
  one-file build keeps the old starter watch.
- Left: Bkav flags nearly every build; Skyhigh and Panda could be reported
  to the vendors as false positives (the user's call).

## State (2026-11-23): v0.1.8 published, playable
Every level loads and rides, sound plays, memory card saves work, player 2,
vibration, widescreen, scale 1-4x, launcher with Download / Update / Build.
v0.1.8 (full release, Latest, tag at 36ef133, launcher 7) adds the setting
vsync_two_chip; v0.1.7 made two-chip laptops run on the dedicated chip and
pace frames evenly (see "Two-chip laptops"); v0.1.6 added the in-game menu
(see "In-game menu"); v0.1.4 and v0.1.5 made the graphics pipeline fast
enough that the user sees no stutter with other programs running (see
"Stutter under CPU load"). Open: the laptop still tears (see "Two-chip
laptops"). After v0.1.8: bmx2.exe gets the game's icon and name (see "Exe
icon and name"). Next: playtest (see "Next step"). The State sections below
are older snapshots, kept for history.

## Linux (2026-11-25): builds and runs on x86-64 Linux, Windows unchanged
- Platform layer: `runtime/plat.h`. On Windows it is `<windows.h>` and
  nothing else, so the Windows code paths are the same as before. On Linux it
  declares the small Win32 subset the runtime uses (QueryPerformanceCounter =
  CLOCK_MONOTONIC ns, Sleep, CreateThread/events on pthreads, SRWLOCK =
  pthread_rwlock, VirtualAlloc = mmap, VK_ codes, _stricmp etc.), implemented
  in `plat_posix.c`. Fibers: a hand-written x86-64 SysV switch in
  plat_posix.c (callee-saved registers + MXCSR + x87 control word; stacks are
  mmap'd MAP_NORESERVE with a guard page; the EE fibers reserve 32 MB as on
  Windows). ucontext was not used: swapcontext makes a sigprocmask syscall
  per switch.
- SDL2 (zlib licence, the system's libsdl2) on Linux only, in
  `plat_sdl.c` + gs_gl.c/spu2.c branches: window + OpenGL 3.3 core context
  (SDL_GL_*; GL 1.1 from libGL, the rest loaded as on Windows), event pump
  (close, F11/Alt+Enter, keys to menu_on_key), monitor choice (3440x1440
  first, else a non-primary display, else display 0; the window is fitted
  into its usable area in both directions), vsync (SDL_GL_SetSwapInterval, display
  Hz from SDL), keyboard (GetAsyncKeyState over SDL_GetKeyboardState, VK
  codes mapped to scancodes; letters and digits by layout as Windows does),
  gamepads (SDL_GameController read in XInput's layout, so pad.c's XInput
  code is unchanged; rumble via SDL_GameControllerRumble), audio (SDL
  callback pulls from the same ring with the same drift drop; waits for 2
  buffers at start and after running dry), message box.
- Threads and SDL: the EE thread pumps events and toggles fullscreen, the
  graphics thread swaps and reads the drawable size (as WGL does on
  Windows). SDL does not promise that; it works on X11 with libX11 1.8+
  (thread-safe Xlib). Native Wayland SDL is untested.
- No display and `--no-window` (ssh, CI): gs_gl.c makes an EGL context with
  no surface (Mesa surfaceless platform, else the default display). Ubuntu's
  SDL 2.0.20 has no offscreen driver, so SDL is not used for that.
- In-game menu text: GDI on Windows; on Linux `font_posix.c` draws the same
  layout with stb_truetype (third_party/stb_truetype.h, v1.26, nothing
  else vendored) and a system TTF (DejaVu/Liberation/Noto Sans from the usual
  folders, else `fc-match sans`). No font: the menu shows without text.
- Memory card (mc.c): PATH_SEP and a small directory iterator (opendir on
  Linux, _findfirst on Windows); SetFileInfo sets only the modified time on
  Linux (no creation time there). config.c saves bmx2.ini with fsync +
  rename on Linux.
- The game runs on a 64 MB-stack thread on Linux (main.c): Windows links
  bmx2.exe with --stack 64 MB, Linux's main stack is 8 MB.
- ee.h/gs.h: u64/s64 are `unsigned long long`/`long long` (uint64_t is
  `unsigned long` on Linux and every log printed %llu). Same type on Windows.
- build.sh: Linux branch (gcc or clang, `sdl2-config`, links `-lSDL2 -lGL
  -lEGL -lm -lpthread`, output `build/bmx2`, no resources). `export -f`
  only under bash (dash stopped there). prof.c (PROF) is Windows only.
- tools/chdread.c builds on Linux too (char paths there).
- Launcher: `WIN = os.name == "nt"`. Linux uses the system compiler
  (BMX2_CC, else cc/gcc/clang) and python3, checks SDL2/GL/EGL headers with
  the compiler's preprocessor and says which packages to install (Debian,
  Fedora, Arch lines) instead of downloading; links as build.sh; game is
  `game/bmx2`; builds `work/chdread` itself the first time a .chd is read;
  `run` sets PR_SET_PDEATHSIG so the game ends with the launcher (the job
  object's part on Windows); message boxes via zenity/kdialog.
  `prepare.done` is now `{data}/game/SLUS_201.59` (copied last, after the
  exe; the same name on both systems; an existing Windows install already
  has it, so it is not asked to set up again).
- Release: release.sh also packs `DaveMirraFreestyleBMX2-<v>-Linux-x86_64.tar.gz`
  with the program "Dave Mirra Freestyle BMX 2" (launcher/linux_program.sh:
  runs bmx2launcher.py with python3, pins the project through
  release_tag.txt -> BMX2_RELEASE_TAG), bmx2launcher.py and
  recomplauncher.json. recomplauncher.json: both program names, a Linux-only
  downloads option (project source only), `system.linux` OpenGL 3.3. 0 schema
  errors (jsonschema 3.2, draft-07).
- Tested in WSL2 Ubuntu 22.04 (gcc 11.4, SDL 2.0.20, Mesa 23.2 D3D12 on the
  AMD GPU, WSLg): gen/ from python3 3.10 = the Windows gen/ byte for byte
  (line endings aside). `--turbo --no-window --frames 1200`: same frame/VU
  stats as Windows (VU1 15550 recompiled runs, 0 mismatches; batch count
  3292 vs 3293 with the graphics thread, timing); with GS_THREAD=0 the whole
  exit dump is identical. Scripted route to Woodward Camp, frame 8400,
  GS_THREAD=0: exit dump identical, same picture; 14% of pixels differ by >8
  at edges and fine texture (GPU driver rasterisation, Mesa D3D12 vs AMD's).
  No display (DISPLAY/WAYLAND_DISPLAY unset): 1200 frames via EGL. Windowed
  on WSLg: vsync 60 Hz, PulseAudio sound, 400 frames none over 17 ms; keys
  through XTEST (Return, K, Q, Up, Backspace, Right Shift, 1, 3, Escape for
  the menu) all reach the pad. Launcher on Linux: prepare from the .bin
  (exit 0, ~1 min), again ("Already built"), run, and prepare + run from the
  CD CHD. launcher tests 35 of 35 on both systems at the time (Windows-flow
  tests run with bl.WIN forced; 3 new Linux tests). After the merge with
  the compiler-key and achievements work (2026-11-25): 41 of 41 on Windows
  and on Linux (WSL); every test that uses the pinned llvm-mingw carries
  @windows_flow, and a linux_flow test checks that a new compiler version
  line changes build_key and the object keys (BMX2_CLANG is Windows-only).
- Recomp Achievements on Linux: built and linked (libc + pthread only);
  the peer review ran the merged Linux build headless from the CD CHD with
  a stand-in launcher on a Unix socket (AF_UNIX RL_SESSION): hello,
  casual and an event (level_unlocked after an EE_POKE) arrived. The
  socket must be on a Linux filesystem (binding under /mnt/c fails with
  EOPNOTSUPP); tools/fake_rl.py is still Windows-only (named pipe).
  build.sh keeps Linux objects in build/obj-linux, so a Windows checkout
  can be built from WSL; .gitattributes keeps *.sh at LF.
- Not done / not tested: RecompLauncher's achievements on Linux, a gamepad on Linux (no pad in WSL), a real Linux
  desktop or Steam Deck, RecompLauncher on Linux, a PyInstaller Linux build
  (the tarball runs the .py with the system python3), an AppImage (the
  guide wants tarball + AppImage; the tarball needs the system's dev
  packages anyway), a window icon on Linux, Wayland-native SDL (SDL 2.0.20
  picks X11/XWayland).

## Android, step 1 (2026-12-11): arm64, no picture
Merged into main 2026-12-12 (68dde80).
Plan: android-plan.md (git-ignored, project folder).
- The app's `libbmx2.so` (runtime, NDK r30: android/build_app.sh) holds no game
  code. `libgame.so` (gen/, gen_iop/, runtime/vu.c; android/build_game.sh, only
  llvm-mingw's clang + ld.lld, no NDK) is made on the player's PC and loaded
  with dlopen (android/game_host.c). `BMX2_GAME_ABI` must match: raise it when
  ee.h, iop.h or what vu.c shares changes. NEVER publish libgame.so.
- Loading from the app's private folder works on Android 15 and 17 (emulator,
  app targets 37). Android 17 refuses System.load of a writable file, so the
  app makes it read-only.
- arm64: runtime/sse_neon.h (vu.c's SSE on NEON), a fiber switch in
  plat_posix.c, `-ffp-contract=off -fsigned-char`.
- Check: android/compare_run.sh (scripted Woodward ride, 10000 frames, turbo)
  with android/gs_null.c, a GS back end that draws nothing. On the emulator's
  arm64 translation the EE memory (EE_DUMP) and every vertex (GS_HASH=1) are the
  PC's, bit for bit; VU_CHECK 0 of 4207147 runs differ. With the null back end
  a run is deterministic: use the hashes as a regression test.
- The translation runs on x86, so it cannot show missing memory barriers:
  only a real phone can. Nor does it say anything about a phone's speed.
- android/app + build_apk.sh: the test app. android/phone_test.sh <serial>:
  installs it, copies the game files, runs everything, checks the hashes.
- Codex review: `gs_priv[2]` (SMODE2) is read live by the GS stage (gs.c
  to_vertex) while the EE may write it, on every system; not fixed. gst_init
  ignores a failed CreateThread; not fixed.

## Android, step 2 (2026-12-11): the picture, on OpenGL ES 3.2
- gs_gl.c runs on GLES: compile() puts an ES prefix in place of `#version 330`.
  Phones without dual-source blending (Mali) use framebuffer fetch (g_fbfetch:
  EXT, else ARM): the shader reads the pixel under it and does the blend, the
  colour wrap and the FBMSK bits itself (per fragment, as the GS does), with
  no wrap pass. Dual-source on GLES is written but not tested on any phone.
- Vertex uploads use unsynchronized maps (ring_write): glBufferSubData into a
  buffer the GPU still used cost up to 300 ms a frame on Mali.
- **Texture cache 512 -> 2048 entries, Android only** (the PC keeps 512 until measured there): Airport Garage's start view
  uses ~1600 textures (mip levels count), so all were decoded again each frame
  (480188 -> 2788 decodes in 6300 frames; 36 -> 60 fps on the phone).
- Checked: android/route.py <level> (Freeride, all 8 levels, cheat 7), shots every
  100 frames, phone against PC: never over 0.02% of pixels differ by more than 8.
- The app's "Picture" run: android/screen_run.sh. Pixel 9 Pro, Airport Garage, 2x:
  12 late frames (over 20 ms) in 2100 riding; GPU 5.7 ms. Movies still show late
  frames (the phone lowers its clock when there is little to do): step 6.
- A lost surface ends the app (step 3 does pause/resume).
- Open, PC too: `route.py 2` (Swamp Trails, X at frame 4800) hangs on the loading
  screen, in builds back to 2026-11-23; X at 5100 loads. See the side session.
- Pixel 6 (Tensor G1, Mali-G78, Android 17), 2026-12-11: step 1 bit-exact (single and
  multi-thread), 16.68 ms real time, 7.3 ms flat out (multi-thread); all 8 levels within
  0.02% (pixels off by more than 8) of the PC.

## Android, steps 3-6 (2026-12-11): the app
No SDL on Android (no download): the app's own Java and the NDK do it.
- Game pack (android/app/.../Pack.java): a zip with pack.txt (`abi=<BMX2_GAME_ABI>`),
  libgame.so, SLUS_201.59 and disc.bin or disc.chd. Imported (system file picker) into
  files/pack; libgame.so read-only before its content; checked by dlopen before the old
  pack is replaced. The game runs from files/play (bmx2.ini, memory card: kept).
- PC side: `bmx2launcher.py ... prepare --android-pack` (RecompLauncher tick "Also make
  the Android game file", off by default) or `... android-pack`: compiles gen/, gen_iop/,
  vu.c for aarch64-linux-android29 with the setup's own llvm-mingw clang + ld.lld (12 s
  here), writes game/"Dave Mirra 2 - Android game pack.zip". Linux needs clang + lld.
  Skipped when nothing changed (launcher.json android_key).
- Sound: AAudio pulls from the same ring as SDL on Linux (spu2.c ring_pull). A lost
  device reopens; pause drops the old sound.
- Pause: Home/screen off -> Native.pause(1): the EE waits in gsgl_pump at a vblank. The
  surface goes and comes back through gsgl_android_surface; the thread that owns the GL
  context takes it at its next present (surf_service) and draws to a 16x16 pbuffer while
  there is none. Android requires the old surface let go before surfaceDestroyed returns:
  the UI thread waits up to 2 s. The GL context itself is kept (no texture rebuild).
- Pads: Pads.java -> Native.pad -> plat_android.c, XInput layout, slots 0-3; rumble read
  back every 50 ms. Slot 4 = the touch buttons (TouchPad.java), read as slot 0 while no
  real pad is there; they hide when a pad is used, a touch shows them again.
- The phone's Back button and the pad's Back/Guide open the in-game menu (menu.c
  menu_android_back); its text uses /system/fonts (DroidSans).
- GameActivity: own process (:game) and own task, configChanges so a pad connecting
  does not restart it.
- Performance hints (android/adpf.c, Android 13+): the busiest game thread's CPU time per
  frame against ADPF_TARGET_MS (8). Not yet measured against the movies' late frames.
- android/game_test.sh <serial> <pack zip>: import, ride with sound, Home, back, checks.
- android/build_release.sh: arm64 release APK, any package name (aapt2
  --rename-manifest-package), signed with a given key. Checked with the debug key only.
  Package name (user's choice, 2026-12-11): io.github.adhdtism.bmx2. Release key:
  a keystore kept outside the repository, alias bmx2, made by the user
  (keytool, own password); never in git, the user backs it up. Certificate SHA-256
  bef25d67...86fdfd (CN=ADHD-TISM, RSA 4096, v3 scheme). First signed build
  io.github.adhdtism.bmx2-0.1.0.apk (774,609 bytes, no game files) PASSED game_test.sh on the
  Pixel 6 (PKG=/APK= select it): 998 frames over 17 ms of 4438, the debug app 852 in the
  same test, so no change. The script now stops early when the password variable is empty.
  Test buttons, adb intents (auto=...) and the test extras for the game (script, env, args)
  now run only when the app is debuggable (MainActivity.debug); the release shows Play,
  Import a game pack and a short status. The test build passed game_test.sh again after it.
  game_test.sh cannot drive the release build any more (no auto intents). Release 0.1.1
  (code 2, same key) installed over 0.1.0 on the Pixel 6: shows only Play, Import and
  "Game pack ready", and ignored "--es auto play". Its Play button was not pressed (the
  release cannot be made quiet: no SPU_VOLUME there).
- Touch buttons: javac read TouchPad.java as cp1252, so the face buttons and the menu button
  showed mojibake (in 0.1.0 and 0.1.1 too). Fixed: javac -encoding UTF-8 in both build
  scripts, and the symbols are now drawn as shapes in PS2 colours (blue cross, red circle,
  pink square, green triangle, three-line menu). Checked by screenshot on the Pixel 6.
  Release 0.1.2 (code 3, same key, no game files, no mojibake in its code) installed over
  0.1.1 on the Pixel 6; its in-game buttons were not screenshotted (full volume).
- Review fixes before the branch first went to GitHub (code review + peer review, 2026-12-11):
  - The release APK carries the third-party licences: android/notices.py writes
    assets/NOTICES.txt (libchdr, zstd, miniz, LZMA SDK, dr_flac, stb_truetype, Recomp
    Achievements, rcheevos, cJSON); a Licences button shows it; build_release.sh fails without it.
  - BMX2_GAME_ABI 2 and BMX2_GAME_LAYOUT: libgame.so exports the shared struct sizes and the app
    refuses a game file made from other headers, even if nobody raised the ABI number.
  - Pack import: one at a time (Pack.guarded), files/pack.new always removed, installed() does not
    repair folders during an import, import state survives a recreated screen, MainActivity
    handles rotation itself, a duplicate zip entry is refused.
  - Release: the game task is <package>.game (not shared with the test app).
  - Launcher: a failed Android game file is logged; prepare still succeeds for the PC game (test).
  - .gitignore keeps .so/.zip/.apk/.jks/disc files under android/ out of git.
  - AAudio open failures are logged once a minute, not every 200 ms; DisplayListener unregistered.
  - android/build_pc.sh: the PC null-back-end reference build for phone_test.sh hashes.
  - Checked: game_test.sh PASSED on the Pixel 6 with an ABI 2 pack (zip import, sound, pause,
    menu; 151 frames over 17 ms of 4438), no pack.new left, Licences screen shown; launcher tests
    56 of 56; Windows clang and WSL gcc syntax checks of gs_gl.c and spu2.c.
- Second review's suggestions (after the branch went up): the launcher also catches OSError
  from the Android pack (test, 57 of 57); the release says "made for an older version" for a
  stale pack (Pack.stale); no speed log in the release (Native.run speed null); a rejected
  release APK is deleted, .iso counts as a game file; .iso/.cue ignored under android/;
  ADPF reports only the threads in its session. game_test.sh PASSED again (140 over 17 ms).
- Pixel 6 results: game_test.sh PASSED (import 700 MB zip, AAudio 48 kHz, Home -> game
  frozen -> back -> runs, Back opens and closes the menu). The screen is 90 Hz: the game
  asks for the 60 Hz mode (GameActivity.sixtyHz); before that 454 of 4444 frames were
  uneven. Full ride with hints: ~20 late frames in 3000 riding frames, at fixed game frames
  (8524, 9076, 9898...), same at 1x: not GPU, not read-backs (none in the ride). Hints off:
  120 late frames and 19 sound underruns. GS_FRAMES_AHEAD=3 did not help.
- Codex review (12 findings) fixed: no dlopen at import (ELF header check instead), pack
  swap keeps the old pack until the new one is in place, failed start ends the process,
  Android 13+ back gesture (OnBackInvokedCallback), stale Back cleared at menu open, AAudio
  start failures reopen, no logging in the audio callback, EGL work outside the surface
  lock, pack cache key covers runtime/ and android/ sources + compiler, temp files cleaned,
  test scripts fail on missing sound / unfinished runs / bad signature, debug switches
  (GS_FRAMES_AHEAD, slow-command log, read-back log) Android-only. Left as is: the
  surface wait can time out (2 s) when the graphics queue is far behind; a Home press in
  the first frames, before EGL starts, is not tested.
- Pixel 9 Pro (Android 17), 2026-12-12: game_test.sh PASSED (fresh ABI 2 pack: import, AAudio 48 kHz,
  0 underruns, Home and back, Back menu; 4 of 4438 frames over 17 ms). Its menu screenshot showed the
  SELECT and START touch buttons over the menu's hint line: they now hide while the menu shows
  (Native.menuOpen, read in the 50 ms rumble loop; TouchPad.setMenuOpen). Checked again: PASSED, hint line clear.
- Android 8 (API 26), 2026-12-13, for RecompLauncher's Android 8+ store: minSdk 26 (manifest, d8
  --min-api in build_apk.sh and build_release.sh), app library built for android26 (build_app.sh API=):
  no ELF TLS and no RELR then (both need 28-29+); AAudioStreamBuilder_setUsage (API 28) looked up
  by dlsym. libgame.so (packs, still built for android29) has no TLS or RELR and loads on 26, so
  v1.0.5 packs work. Checked on an API 26 x86_64 emulator (bmx2api26 AVD): import, phone_test.sh
  PASSED (game memory and every vertex identical to the PC, AAudio 48 kHz). The emulator has only
  OpenGL ES 3.1 and no blending extensions, so the picture can't run there: the game now logs
  "RUN FAILED: this phone's graphics can't run the game..." and the release's main screen shows it.
  Pack import accepts an x86-64 libgame.so on an x86-64 device (emulator). Test scripts: logcat -c
  may fail on Android 8; phone_test.sh LIBGAME=. Real phones need OpenGL ES 3.2 with framebuffer
  fetch or dual-source blending. Pixels after the change: game_test.sh PASSED on both (9 Pro: 8 of
  4438 frames over 17 ms). No-picture turbo on the Pixel 6: 8.69 ms per frame (API 26 build) against
  8.50 (API 29): emulated TLS (g_on_vu_stage, cur_fiber) costs about 2% at most. The Pixel 6 shows
  600-944 frames over 17 ms in game_test.sh on 2026-12-13 with either build (140 on 2026-12-11): the
  phone, not this change; not looked into.
- Open: hand test of the touch buttons, a real pad and rumble; the menu still lists PC
  items (Fullscreen, Vsync) and keyboard hints; steps 3-6 not run on the Pixel 9 Pro;
  dual-source blending (Adreno) never tested.

## RecompLauncher instead of the launcher window (2026-11-24)
- The user asked to remove the launcher and use RecompLauncher
  (github.com/elripalda/RecompLauncher, docs/ADD-SUPPORT.md and DEVELOPERS.md).
  The guide says to keep the project's own installer, so bmx2launcher.py
  stays as the one program players get ("Dave Mirra Freestyle BMX 2.exe"),
  without its Tk window: `--root DIR --disc=FILE prepare [--accept-downloads]`
  is the setup step (progress lines, exit 10 when downloads are needed but not
  allowed, "Already built" when nothing changed), `run [game args]` starts
  the game and returns its exit code, and no command starts a built game or
  shows a message box. release.sh packs the project version into the exe
  (release_tag.txt), so prepare installs that tag.
- recomplauncher.json: input `game` (.bin/.cue/.iso, later .chd; the check
  changed later, see the CHD bullet),
  start/prepare with `--root {data}` (everything under recompdata: tools,
  project, work, game), required option `--accept-downloads`, done
  {data}/game/bmx2.exe, config = {data}/game/bmx2.ini (ini, no sections),
  12 settings from the old Settings tab, saves = memcard/mc0 + bmx2.ini,
  looks off (ReShade would sit beside the wrong exe), no dumps (not checked
  against Redump), Windows 10 + OpenGL 3.3. Checked with a small draft-07
  checker against the official schema (0 errors; the 3 official examples
  also pass). Not in the RecompLauncher catalog yet (badge links the site).
- runtime/main.c: RECOMPLAUNCHER_MODE=bigpicture starts fullscreen.
- Review fixes: without --root the program uses RECOMPLAUNCHER_DATA (Easy
  Setup skipped); prepare exits 10 (not 3: the game's 3-6 have messages)
  when a new release's project version is missing and downloads are not
  allowed; a release zip (pinned version) never looks up the newest tag;
  release_tag only in the packaged exe; release.sh takes only vX.Y.Z and
  checks the tag is HEAD here and on origin, and the tree clean
  (TRY_RELEASE=1 skips that); build_key also hashes the link recipe and
  compiler name; bmx2.exe goes into place last (it is prepare.done); run
  puts the game in a kill-on-close job so it ends with the program; the
  last 3 logs are kept; nothing uncaught escapes (a windowed exe would show
  a dialog; after a double click a message box says what failed);
  exit_codes 3, 4, 5 and 6; build_key also hashes the compile flags and the
  windres arguments.
- Since v0.2.0: CHD images. libchdr (BSD, third_party/libchdr, built as
  third_party/libchdr_all.c, which adds the avhuff codec upstream's unity.c
  leaves out) + runtime/chd_disc.c: track 1 of a CD CHD (MODE2_RAW: data at
  24, or by byte 15; MODE1/MODE2_FORM1 at 0; MODE2 at 8) or a DVD CHD (2048).
  iop.c cd_read picks it by the "MComprHD" magic. The launcher cannot decode
  CHD in Python, so Image runs tools/chdread.c (chdread.exe, built by
  build_exe.sh and packed into the program; 256-sector chunks). Checked with
  chdman 0.289 (MAME, used locally only): createcd (cdlz/cdzl/cdfl) and
  createdvd (lzma/zlib/huff/flac) of the USA disc both decode to the exact
  .iso bytes, prepare from the CD CHD and 1140 frames from either play with
  no frame over 17 ms. RecompLauncher 0.90 Beta 68's own iso9660 check
  refuses both CHD kinds at Set Up ("That disc image isn't the release
  this recomp reads"; its picker accepts them), and a check is per input,
  not per format, so the user chose to drop the check from
  recomplauncher.json: the setup step's own check_disc (open_session, run
  before any download) now refuses a wrong disc with a message. Then the
  check became {"ids": ["SLUS-20159"]} (DEVELOPERS.md: a PS2 disc's serial;
  it is also how RecompLauncher finds the player's copies, which dropping the
  check would lose). Tried in RecompLauncher 0.90 Beta 68 (2026-11-24):
  setup and Play from cd.chd and dvd.chd work, and a PS1 disc is refused
  at the pick by the serial check. Cross = M (key binding) works in the
  game. A missing or wrong disc makes prepare, run, play and build exit 7
  (DiscFail): for run exit_codes explains it, a failed prepare shows its
  last error line (code 1 said nothing useful). A .chd that chdread
  refuses (old, damaged) stays 1: 7 would wrongly say another game.
  pg.chd (a test CHD whose cue marks the dump's first 150 sectors as a
  pregap) passes RecompLauncher's serial check but is refused by setup
  (7): RecompLauncher ignores the stored pregap, we do not; correct.
- Review fixes (CHD round): build_exe.sh writes THIRD_PARTY_NOTICES.txt
  (libchdr, zstd, miniz, LZMA, dr_flac, Python licences) into the program
  and the release zip (BSD/MIT need the notice with a binary); a stored
  track 1 pregap (PGTYPE V...) moves LSN 0 (checked with a chdman CHD of a
  cue with INDEX 00/01 00:02:00: the data is the .iso minus 150 sectors);
  MODE2_FORM_MIX reads like MODE2; a v3/v4 CHD (CHCD metadata) says to
  update it with chdman; chdread failures raise ChdFail, which identify()
  never caches; play() refuses a .chd when the build has no libchdr
  (launcher.json build_chd); chd_disc.c's object key includes the libchdr
  headers; Alt and F10 as pad keys no longer open the window's system menu
  (WM_SYSCOMMAND SC_KEYMENU, WM_SYSCHAR); --image keeps argv when the full
  path does not fit 4096 bytes.
- Round 2: the CHT2/CHTR text comes from the file, so chd_disc.c parses it
  with its own widths (%31s), never libchdr's CDROM_TRACK_METADATA(2)_FORMAT
  macros (bare %s: a crafted .chd overflowed the 32-byte buffers). The
  parse is chd_disc_parse_track1, tested by tools/test_chd_disc.c (build
  line in the file; 12 cases, each long field given alone with 150
  characters and the exact result asserted, which is the guard: ASan on
  mingw does not see sscanf's writes; every bare-%s mutant fails it).
  build_exe.sh stops when Python's LICENSE.txt is missing (it also
  lists OpenSSL, bzip2, libffi, Zstandard, Tcl/Tk). Old CHCD CHDs:
  the message says extractcd + createcd (chdman copy keeps the metadata,
  not checked).
- Recomp Standards: the Linux build (see "Linux (2026-11-25)") and Recomp
  Achievements (see "Achievements") were made in their own sessions and
  merged into claude/early-wip on 2026-11-25.
- Done since v0.2.1: dumps = Redump disc 12389 (USA 1.00 / Greatest Hits,
  1 track Mode 2, 720728064 bytes, CRC32 f37eefca = the user's .bin), for
  RecompLauncher's verified badge (only a .bin matches; .iso/.chd still
  work without the badge). Tried in 0.90 Beta 68: picking a .bin, .cue,
  .iso or .chd shows no badge and no warning (no read at the pick; the docs
  say the copy is read whole at setup); the badge at setup is not seen yet.
  Redump 12389 lists Edition "Original, Greatest Hits" (serials
  SLUS-20159, SLUS-20159GH): both pressings are the same dump.
- Done since v0.2.1: a newer pinned compiler or Python is installed over an
  old one: tools/llvm-mingw and tools/python carry bmx2-tools-version.txt;
  an unmarked folder counts as the one version pinned before the marks
  (UNMARKED, never to be changed) and gets marked; BMX2_CLANG is never
  replaced. build_key and every object key (object_key) include
  compiler_id (LLVM_NAME, or an own compiler's size and date), so a new
  compiler, pinned or own, makes the game out of date and recompiles every
  file; an unreadable mark means reinstall. compile_game takes build_key
  and compiler_id once, at the start. The first build after this change
  recompiles every file once (about a minute): the object keys changed.
  Marks are written atomically (.new + os.replace). Tests: an install of a
  newer pinned compiler and Python from fake downloads checks the marks;
  the real compile_game (stubbed compiler) recompiles every file after a
  pinned, own or changed own compiler, and nothing with the same one.
  Two roots (or two releases) that share one tools folder and pin
  different compilers replace each other's on every setup; RecompLauncher
  gives each game one {data}.
- Since v0.2.0: bmx2.exe carries a manifest (runtime/bmx2.manifest, in
  bmx2.rc as resource 1 type 24) with activeCodePage UTF-8, so its ANSI
  calls take UTF-8 and a disc or {data} path with any characters works
  (checked: v0.2.0 fails to open a disc in work\ünï_日本_тест, the new
  build plays from it, and prepare + run work from a root named
  mantest_ü日本). The rc now always builds; -D BMX2_ICON adds the icon
  when the disc gave one. The launcher's _resources knows three project
  ages (no rc; rc + icon; rc + manifest [+ icon]).
- Since v0.2.0: RecompLauncher settings for the window size (only when not
  fullscreen) and all 24 keyboard keys ("bindings", separator ", ",
  Return written as enter). The ini reader also takes the names the
  launcher's key chips write: return, escape, shift, ctrl, alt, f1-f12,
  mouse left/right/middle/4/5 (GetAsyncKeyState reads mouse buttons too);
  wheel up/down are accepted and do nothing.
- Tried in RecompLauncher 0.90 Beta 68 (2026-11-24, v0.2.0 zip): all steps
  pass. That version has no Developer tools page or "Add a build" button
  (DEVELOPERS.md is ahead of it). Launcher traps seen: the project-link list
  can pick the row under the mouse (it linked "007 Agent Under Fire" once);
  a removed and re-added entry keeps its old "set up" state until Game
  Settings > Setup Options runs setup again; its Discord hook logs the setup
  step as "started outside the launcher" (same exe for prepare and start).

## Achievements (2026-11-25)
Recomp Achievements (github.com/elripalda/RecompAchievements, faf094a) is
vendored unchanged in third_party/rl_achievements (Recomp Achievements
License 1.0: free for games, launchers need the author's permission;
rcheevos and cJSON MIT), built as third_party/rl_achievements_all.c by
build.sh and the launcher (LAUNCHER_VERSION 10: an older launcher run from
source would not build it and fail to link). It is in bmx2.exe only, not in
the launcher program, so THIRD_PARTY_NOTICES is unchanged.
- An events list: ../achievements.json (12 achievements, 190 points), hosted
  by RecompLauncher: game id "dave-mirra-2-recomp" (the catalog's), versions
  >=0.2.2. Saved in the developer hub on 2026-12-02 (passed its check), live
  for testers only. User test in RecompLauncher (v1.0.2, 2026-12-02):
  "ach: connected to RecompLauncher", then first_gap and first_trick (frame
  2884), rookie_objective (3168) and big_run (5471) popped up in the
  launcher; setup had put SDL3.dll in game\ and the pad read through SDL.
  runtime/achievements.c fires the events from checks on
  game memory once per vblank (kernel.c ee_event -> ach_vsync): a 16 KB
  compare of the rider profiles, a 32-byte loop, one float; no getenv.
  rl_ach_init("ps2", main RAM reader) reads RL_SESSION once; without it the
  library sends nothing, and every event still logs "ach: <name> (frame N)".
- Profiles count only while the game runs: the first 600 frames (boot), 300
  frames after the game reads BMX2SAVE.DAT (mc.c -> ach_save_read, which also
  sends save_loaded; the game reads it at boot when it exists) and the frame
  of a cheat code take the profiles as the new baseline.
- Cheats: CheatSniffer (fn_001adf60) appends '1'..'5' to a 32-byte ring at
  0x246568 and zeroes the matched digits when a code matches; nothing else
  writes the ring, so fewer non-zero bytes than last frame = a code fired ->
  rl_ach_casual("cheats").
- Memory (P = 0x2174a8 + 968 * rider, 17 riders; R = P + 328 + 68 * level,
  8 levels, Woodward Camp = 2; functions named in tools/names.txt):
  - Score: float at 0x25bc28 (gp-3144), written by hud_set_score
    (fn_0018e390, 'InGameUI.Overlay.LabelScore'); 2^32 = none shown. Ride
    time left in frames at 0x25bc38. Found by matching the HUD numbers in
    screenshots (4900, 9680, 15430) against EE dumps (EE_DUMP_EVERY).
  - Objectives: byte R + 12*tier + 3*i, low 5 bits = progress, bit 0x40 =
    done; goals per tier 1,4,4,4,1 (table 0x2566d0); R+61 tier (Rookie,
    Amateur, Pro, Hardcore, Expert), R+62 done in tier (objectives_text
    fn_001892e8, goal_progress fn_0017f8d0, tier_recount fn_00181f58). An
    EE_WATCH on R+0 caught goal_progress writing 0xe1 at frame 12417, when
    the scripted ride passed 10,000 points (the Rookie goal "clear 10,000
    points in a single run"); R+62 went 0 -> 1 at the same time.
  - levelselect_proquest_info (fn_001afe58): P+156+4*level respect ("N OUT
    OF 5,000"), R+60 bit 0 unlocked / bit 1 competition open / bit 4
    objectives done ($KSTRSP_OBJCTV_DONE), R+63 medal (None, Bronze, Silver,
    Gold), R+64 gap bits (counted for "N OUT OF M").
- Events (achievements.json id, event, check):
  1 first_trick: score goes from none/0 to > 0.
  2 rookie_objective: tier 0's objective byte gets 0x40.
  3-5 amateur/pro/hardcore_objectives: every objective byte of tier 1/2/3
    gets 0x40 (not R+61/R+62: tier_recount clears and recounts them in one
    pass, a vblank in it could show the new tier with the old count).
  6 level_unlocked: R+60 bit 0 rises on a level other than Woodward Camp.
  7 first_gap: a new bit in R+64.  8 medal: R+63 rises to 1-3.
  9 gold_medal: R+63 becomes 3.  10 max_respect: respect reaches 5000.
  11 big_run: score >= 25,000 (bonus).
  12 proquest_master: R+60 bit 4 on all 8 levels of one rider (win).
- Checked (scripted, turbo, test folders in the scratchpad, never game\):
  - The ProQuest ride (route in "Pad" + random jumps and tricks, seed 1):
    first_trick at frame 8212, rookie_objective at 12418, through
    tools/fake_rl.py (a stand-in for the launcher's pipe: hello, list_ok,
    event messages, matched against achievements.json).
  - Events 3-12 with EE_POKE (main.c: frame:addr:byte, written before the
    vblank checks) during that ride: each fires once at its poke; R+61 = 2
    with R+62 = 4 (tier moved on, old count) fires nothing; a level unlock
    poked at frame 300 (boot baseline) fires nothing.
  - Cheat code 7 at the main menu: casual sent, all levels unlocked, no
    level_unlocked event. Saving that state (Options > Save Game) and
    booting again: the game reads the save at boot, save_loaded is sent once,
    no events.
  - 12000 frames idle at the main menu: no attract demo, no events.
- EE_POKE, PAD_SCRIPT or PAD2_SCRIPT set at start: casual("debug") is sent
  (all unlocks of that session are Casual). Save reads count only for
  BMX2SAVE.DAT opened read-only (mode 1).
- Not checked: the real game reaching events 3-12 (needs real play); replay
  playback (Cool Stuff > Load Replay, BMX2RPLY.DAT, no save_loaded) may
  drive the HUD score and give first_trick or big_run; whether Freeride or
  Session show a score with no time limit (big_run says "single run"); RecompLauncher 0.90 Beta 68 itself (it sets RL_SESSION, but
  the game has no hosted list there and that version has no developer
  log). game_mode (0x257cb6) stayed 0 through menus and ProQuest, so it
  cannot gate the checks to "riding".

## Exe icon and name (2026-11-23)
- The disc's ASSETS/ICON.DAT (the memory card icon, the same bytes as the
  save's bmxicon.ico) is a PS2 icon: header 0x00010000, 1 shape, texture
  type 7 (uncompressed), 36 vertices, and a 128x128 A1B5G5R5 texture in the
  last 32768 bytes, which is the "Dave Mirra 2 freestyle bmx" logo tile.
- tools/make_icon.py turns that texture into a .ico (16-128 px, 32-bit);
  runtime/bmx2.rc puts it into bmx2.exe with a version block (ProductName and
  FileDescription "Dave Mirra Freestyle BMX 2"); gs_gl.c loads it as the
  window icon. The icon comes from the player's disc at build time
  (build.sh: from ../disc; launcher: generate() reads ASSETS/ICON.DAT, which
  needed subfolder reading in Image.read) and is never committed.
- Launcher 8: window title "Dave Mirra Freestyle BMX 2 launcher", and the
  window takes gen/bmx2.ico once the game is built. The launcher exe's own
  file icon stays PyInstaller's default: it is a public download, so it
  cannot carry game art. A project without make_icon.py and bmx2.rc (v0.1.8
  or older) still builds, without the icon.

## Two-chip laptops (2026-11-23)
Closed 2026-11-25: the user scrapped the test laptop. The code below stays
(dedicated-chip exports, timer pacing, vsync_two_chip); the open tearing
item ("Dropped" below) is dropped, not fixed.
Test laptop (reached over SSH): i5-9300H 4 cores / 8 threads, GTX 1050 Ti +
UHD 630, 16 GB, panel 60.003 Hz, compositor 60.04 Hz. Runs go to the
logged-in desktop through a one-off `schtasks /create /it` task (over SSH
alone there is no display), deleted after.
- Before v0.1.7 the game ran on the Intel chip: no dedicated-chip request.
  gs_gl.c now exports NvOptimusEnablement and
  AmdPowerXpressRequestHighPerformance; the log line "gs: OpenGL ... (<chip>)"
  names the chip in use.
- On the NVIDIA chip with vsync, the scripted ride (a PAD_SCRIPT route from
  the main menu into a level, riding from frame 6500; kept in the
  ignored scratch file ride.txt; 7600 frames, real time) had ~52 presents
  over 20 ms apart after frame 6600 (desktop: 0). Not the CPU (12% busy),
  not the GPU (scale 2 cut GPU frames
  over 12 ms from 455 to 10, gaps stayed), not the queue (timer at 60.6 Hz
  kept 2 frames queued, gaps stayed). Vsync off: 3. The picture is copied
  from the NVIDIA chip to the Intel chip, and vsync on that path is uneven.
- choose_vsync now compares the GL_RENDERER vendor with the DeviceString
  vendor of the adapter owning the window's monitor (EnumDisplayDevicesA);
  if they differ, swap interval 0 and timer pacing (59.94 Hz), logged as
  "vsync off, timer pacing (display 60 Hz, driven by another graphics chip)".
  Laptop after: 3 gaps windowed and fullscreen; desktop (RX 7900 XTX on the
  Dell) unchanged, vsync, 0 gaps.
- Fullscreen, scale 4, watched by the user: timer pacing tears (6 riding
  gaps over 20 ms, longest 51.7 ms); vsync forced on does not tear but has
  61-64 riding gaps (6577 swap waits over 8 ms). Setting vsync_two_chip
  (bmx2.ini, launcher Settings > Video, default 0) keeps vsync on such a
  laptop; the log line then ends "driven by another graphics chip;
  vsync_two_chip = 1". Not in the in-game menu.
- Smart App Control on the laptop blocked a fresh unsigned bmx2.exe once
  (CodeIntegrity event 3118); earlier builds that day ran. The user turned
  it off there. Players with it on may hit the same block.
- Not covered: two chips from one vendor (AMD + AMD, Intel Arc + Iris Xe)
  keep vsync.
- Dropped (was open after v0.1.8): the user saw tearing with
  vsync_two_chip = 1 in fullscreen and with timer pacing in a window (3
  riding gaps), so neither vsync nor desktop composition stops it. A test
  build without the NVIDIA request still ran on the GTX 1050 Ti (the
  driver chose it; no Windows graphics preference was set for that exe),
  so the Intel-only comparison has not run. Ideas: run on the chip that
  drives the panel (Windows graphics preference Power saving), present
  through DXGI (WGL_NV_DX_interop and a flip-model swap chain), or check
  whether the desktop tears too (then it is the game's own drawing, not the
  chip copy).
- One long frame at the level load (frame ~5209: 88 ms laptop, 366 ms
  desktop after a rebuild), not looked into.

## State (2026-11-19, sixth session): levels run at full speed
Woodward Camp averages 68 fps in --turbo (was 6-35) and holds 59.9 fps in
real time in the window. VU1 microcode is statically recompiled to C
(gen_vu/), GS write-backs are cut down, and two host bugs were fixed (getenv
on every XGKICK, frame pacer). Game printf (DECI2 TTY) now prints. See
"Performance" and "VU1 static recompile". Still no sound.

## State (2026-11-19, fifth session): pad input works
Keyboard / XInput / scripted pad input (see "Pad" below). Start skips the
intro; the main menu, rider/bike/modifier/level screens, the loading screen
and the first level (Woodward Camp, 3D, rider on screen) all render, and
the rider rides, crashes and respawns with the run timer counting (headless,
scripted, to frame 9400). Levels run slowly (6-35 fps host). Still no sound.
The fourth-session state below is unchanged otherwise.

## State (2026-11-19, end of fourth session)
The game opens a window (on the Dell) and shows the boot movies through the
GPU GS: Acclaim logo, Z-Axis logo, the whole intro, 3600 frames with no stall
(19 s in `--turbo`). New this session: GS front end + OpenGL 3.3 back end,
VIF0/VIF1, VU0/VU1 micro mode interpreter, VIF i-bit interrupts with a
resumable DMA. No sound, no pad input yet. Where boot goes after the intro is
the next thing to find. The bullets below are from 2026-11-16 unless marked.
- EE recompiler: 4713 functions (5 from `extra_ee.txt`, found by
  `sh tools/iterate.sh <rounds> [args]`, which reruns and adds missing entries).
- Runtime: memory map, timers, DMAC (normal/chain), INTC, EE kernel HLE with
  fiber threads/semaphores/handlers/alarms, DECI2 printf, FPU, MMI (ops the
  game uses), VU0 macro mode, SIF command + RPC protocol.
- IOP: `python -I tools/recomp_iop.py ../disc/ZCDDVD.IRX zcddvd 80000 gen_iop`
  recompiles an IRX (relocated to a fixed base, image embedded);
  `runtime/iop.c` runs it on fibers against HLE kernel libs (thbase, thsemap,
  intrman, loadcore, stdio, sysclib, sifman, sifcmd incl. RPC servers and
  IOP->EE calls, cdvdman reading the .bin). ZCDDVD.IRX runs this way at
  0x80000. To add a module: list it in `modules[]` and its sids in
  `iop_is_lle_sid` (iop.c). Other servers are still RPC-level stubs in sif.c
  (loadfile, cdvd 0x8000059x, mcserv, padman, ZAUDIO 0x47, sdrdrv 0x80000701).
- Boot reaches: CD mounted, files opened/read (callbacks to EE sid 0x46 work),
  ~58k qw of GIF data sent, ZAUDIO init calls, then the Acclaim logo movie
  (ASSETS/MOVIE/ACCLAIM.PSS). (2026-11-19: the IPU now exists and the movies
  play, see below.)
- `--no-movies` (fails .PSS opens) does NOT work as a skip: the game then
  calls a null device method (ra 0x130038).
- Flags: `--log-sys 1|2`, `--log-iop`, `--log-io`, `--log-ipu`, `--turbo`, `--frames N`,
  `--log-gs 1|2|3` (targets / every batch / every vertex and GIF tag),
  `--log-vif 1|2`, `--no-window` (hidden window, GL still runs), `--scale N` (1-4, default 2),
  `--log-pad`; env `PAD_SCRIPT` (see Pad), `PROF`/`PROF_FROM`, `FT_FROM`, `LOG_GS_FROM`/`LOG_GS_LEVEL`,
  `VU_RECORD`, `VU_CHECK`, `VU_INTERP`, `GS_EXACT_SYNC`, `GS_SYNC_PER_FRAME` (see Performance / VU1 static recompile),
  `--log-frames` (see In-game stutter), `--no-audio`, `--log-spu N`, `SPU_WAV`, `ZAUDIO_HLE` (see Audio).
- Env: `GS_SHOT=<dir> GS_SHOT_EVERY=N` writes the displayed picture as PPM;
  `VU_DUMP=<dir> [VU_DUMP_AT=frame]` writes vu1_code.bin/vu1_mem.bin at the
  next XGKICK; `EE_DUMP=<file>` writes EE RAM at the frame limit;
  `IPU_DUMP` as before. `tools/vudis.py vu1_code.bin [start [count]]`
  disassembles VU micro code.

## IPU (2026-11-19, third session) — works, movies decode
`runtime/ipu.c`: commands run on a host fiber and stall where the hardware
does (input FIFO empty with ch4 idle, output FIFO full with ch3 idle). Keeps
the real 8+2 qw input FIFO so D4_MADR, IPU_BP (BP/IFC/FP) and IPU_CTRL.IFC
agree: sceMpeg saves/restores the stream as MADR - 16*(IFC+FP) + BP
(`ipu_dma_save` 0x110090 / `ipu_dma_restore` 0x110190). ch4 normal + source
chain, ch3 normal. All commands (BCLR IDEC BDEC VDEC FDEC SETIQ SETVQ CSC PACK
SETTH); VLC tables B.1-B.15 checked for prefix overlaps at start-up
("VLC tables are inconsistent" means a typo in a table).
- The coded block pattern is not a VDEC table: BDEC reads the CBP VLC itself
  for non-intra MBs and reports it in IPU_CTRL.CBP. The game only uses VDEC
  TBL 1 (MB type) and 2 (motion code). sceMpeg does motion compensation on the
  EE and colour-converts with CSC (one CSC per picture, RAW8 in).
- sceMpeg's picture output is macroblocks in **column-major** order.
- Debug: `--log-ipu` (every command but FDEC 8, plus ch4 starts),
  `IPU_DUMP=<dir> IPU_DUMP_EVERY=N` writes every Nth CSC picture as PPM;
  `ipu_stats()` prints command counts at the frame limit.
- Verified: ACCLAIM.PSS (256x128) and the Z-Axis intro (512x256) decode to
  clean pictures incl. P/B frames.

## Fixes that unblocked movie playback (2026-11-19)
- sdrdrv 0x80000701 (sif.c): `BlockTrans` (0x80e0) records the looping SPU2
  buffer; `BlockTransStatus` (0x8100) returns (half << 24) | addr advancing at
  48 kHz 16-bit stereo. With a constant 0 the movie thread never refills audio
  and the demuxer stops feeding video. No sound is produced (no SPU2 yet).
- IOP sceSifCallRpc (iop.c): the packet's rmode is not the call mode. Waiting
  calls need rmode 1 (EE answers with RPC_END), no-wait calls rmode 1 only with
  an end function. With rmode 0 the EE's sceSifExecRequest (0x1e14b0) DMAs the
  end packet to pkt_addr and sends nothing. Each IOP client now has its own
  packet buffer at 0x1f000 + 0x40*n, and sceSifCheckStatRpc checks that
  packet's rpc_id/alloc flag (bind marks it too). Before this, ZCDDVD's
  double-buffered reads (flag 1, type-4 callback, mode 0 call) hung at the end
  of a file.
- New EE entry 0x1d18f8 (indirect target in the macroblock decoder).

## GS, VIF, VU (2026-11-19, fourth session)
Files: `gs_mem.c` (swizzle), `gs.c` (front end), `gs_gl.c` (GPU back end),
`vif.c`, `vu.c`, `gs.h`. `stubs.c` is empty now.
- `gs_mem.c`: all storage layouts (CT32/24/16/16S, T8, T4, T8H/T4HL/T4HH,
  Z32/24/16/16S). Checked against the reference's address functions with a
  scratch harness: 0 mismatches over 4 base pointers x 4 widths x 256 lines.
  T8/T4 columns are the CT32 column pattern with every other row pair
  rotated by 4 (derived, not a copied table).
- `gs.c`: GIF PACKED/REGLIST/IMAGE per path (1 XGKICK, 2 VIF DIRECT, 3 DMA),
  all drawing registers, vertex queue for every primitive (sprites become 2
  triangles, points 1x1 quads, flat shading done on the CPU), host->local
  and local->local transfers, CLUT loads (CSM1/CSM2, CLD modes), SIGNAL/FINISH
  interrupts, display from DISPFB/DISPLAY/PMODE/SMODE2 (field mode halves the
  height; the game runs 640x224 fields).
- `gs_gl.c` (meets the "Renderer requirement" below): render targets are
  RGBA8 FBOs of FBW*64 x 1024 GS pixels at `--scale`, Z is DEPTH32F written
  from the shader; batches merge until the draw state changes; the shader
  does texelFetch with GS wrap modes (incl. region clamp/repeat), bilinear by
  hand, TFX/TCC, fog, alpha test (2 passes for AFAIL), and builds the GS blend
  with dual-source blending. Local memory stays the truth: uploads are mirrored
  into overlapping targets of the same layout, readers of memory a dirty target
  covers download it first, textures that are a target are sampled from it.
  Decoded textures are cached on TEX0/CLUT/TEXA + per-page write generations.
  Not done: DATE, dithering, Ad as blend factor (taken as 1.0), blend factors
  above 1.0 on the destination side, local->host transfers, Z buffer
  readback. GS_FEATURES=1 counts their use at exit: over the whole test route
  the game uses none of them (2026-11-21). Rechecked 2026-11-30 with a
  Freeride crawl of all 8 levels (code 7, ~5000 frames of riding each, 88-129M
  prims per level): DATE, dither, Ad factor, FIX>0x80, local->host and Z
  texture all 0; no "not supported" line. The exit line's "Cd as A/B/D"
  counts Cd in A/B/D, which is done (it was misnamed "Ad as A/B/D" before).
  PABE and FBA (done) were 0 too.
  Blend factors the GL path cannot draw (counters since 2026-11-30, review
  of 61b4aea): per side k = (sel(A) - sel(B)) * f + sel(D). The draw sets a
  subtract equation for a side whose (A-B) term is negative and whose D is
  not its own colour, the shader writes max(k, 0), and GL clamps the
  dual-source factor to [0,1] (on every path, COLCLAMP 0 too). So k is
  wrong when D is not the side's colour and |A-B| f > 1, when D is and
  A-B = +1 with f > 0, when D is and A-B = -1 with f > 1, and when both
  sides need a subtract. With C = As that means As > 0x80 in the standard
  (Cs-Cd)*As+Cd blend. gs.c counts FIX setups, setups wrong for any As, and
  As > 0x80 from the vertex (untextured, TCC 0, or MODULATE); gs_gl.c
  records each decoded texture's highest alpha and counts As blends on a
  texture whose alpha passes 0x80 ("As blends from textures" exit line).
  Result, all 8 levels: gs.c counters 0; textures: 90-226k As blends per
  run, 1468 of them on a texture whose decoded block has alpha up to 0xff,
  all A0 B1 C0 D1 MODULATE on CT32 at tbp 0x1da0 in the boot movies (also
  in a 400-frame boot run: the Acclaim/Z-Axis logos). amax is over the
  whole 2^tw x 2^th block, not the texels the quad samples; IPU CSC writes
  alpha 0, 0x40 or 0x80 only (ipu.c), so the movie's own texels most
  likely give As = 0x80 * 0x7f >> 7 = 0x7f, which is drawn exactly, and the
  0xff comes from texels outside the frame (inferred, not checked; see
  "Movie brightness" below, which this does not change). Not checked:
  As blends that sample a render target (40-122k per level with mip-only
  batches, counted together in that run; split since), mip levels 1+,
  TFX 2 (HIGHLIGHT, As = At + Af can pass 0x80 with At <= 0x80), and the
  vertex alpha of any vertex but the kicking one.
  Route: Start at frames 1000 and 1800, main menu by ~2200, code 7 from
  frame 2400 (2800 if it misses: the menu comes up later on some runs),
  3x Up, then X 4 times (Freeride, rider, bike, modifiers), Right x level
  index (0-7), X. Check a screenshot per level: a missed cheat ends in the
  save menus with ~2M prims. COLCLAMP wrap and FBMSK bits inside
  a channel are done (see "Shadows").
- `vif.c`: every VIF command; UNPACK with cycle (skip and fill), mask,
  row/col, add modes, FLG/TOPS; BASE/OFFSET double buffering; MPG; DIRECT.
  **i-bit interrupts matter**: the game's VIF1 handler (0x107668) reads
  VIF1_MARK/VIF1_CODE, builds the movie's GIF chain (path 3) and writes the
  movie quad into the VIF stream, then resumes with FBRST.STC. So the VIF
  stalls at the i-bit, keeps the rest of the quadword, and the DMA (hw.c)
  keeps its state in MADR/QWC/TADR and continues from `dma_resume()`.
  Without the stall the movie quad had position -0.5 and Z = FLT_MAX.
- `vu.c`: VU0/VU1 micro mode interpreter (VU0 shares the COP2 registers).
  Upper result committed after the lower op; one branch delay slot; E bit ends
  after the next pair; Q/P land after their latency unless WAITQ/WAITP;
  MAC/status/clip flags without delay; XGKICK feeds path 1 at once. VU1 code
  is a jump table at 0 (`b target` + `iaddiu vi13` in the delay slot).
- Movie brightness (settled 2026-11-20, game behaviour, not ours): the movie
  quad's colour is 0x40 with alpha 0x7f, MODULATE, so the movie shows at half
  the decoded brightness. Traced with the EE write watch: the draw function
  fn_00104c68 builds vertex colours as model byte >> ctx[52] (context at
  0x25cc68, shift set by fn_001040d0: 1 unless the caller passes flag bit 4,
  which the movie player does not), and the movie source colour is 0x80,
  alpha 0xff -> 0x40 / 0x7f. All of that is the game's own code and data;
  our MODULATE (Cf * Ct >> 7) matches the GS manual, so a real PS2 shows the
  same. Nothing to fix.

## Pad (2026-11-19, fifth session) — works, menus and a level reached
`runtime/pad.c` is the IOP side of padman (sids 0x80000100/0x80000101) at
RPC level; the game's own EE libpad (xpad flavour, 2200, at 0x1d8c78..)
runs unchanged. padPortOpen (cmd 1) gives a 256-byte area: two 128-byte
frames; every vblank `pad_vsync()` writes the next one with a bigger frame
counter (+0x58) and the EE (getDmaStr 0x1d92a8) reads the newer. Offsets are
in the comment at the top of pad.c, taken from the game's padRead/
padGetState/padInfoMode/padInfoAct/padInfoComb. Port 0 is a DualShock 2
(mode 0x73, 0x79 with pressure after setButtonInfo); port 1 is disconnected.
So far the game only sends cmds 0x12, 0x10, 1 — it never set the main mode.
- Keyboard (window focused): arrows = D-pad, Enter = Start, Backspace /
  RShift = Select, K or Space = X, J = Square, L = Circle, I = Triangle,
  Q/E = L1/R1, 1/3 = L2/R2, Z/C = L3/R3, WASD = left stick, numpad 8462 =
  right stick. XInput pad 0 maps the usual way (A = X, B = Circle, X =
  Square, Y = Triangle, triggers = L2/R2).
- `PAD_SCRIPT="frame:buttons,..."` holds buttons from a frame until the next
  entry (`start`, `x`, `up+x`, `-` for none) for headless runs; `--log-pad`
  logs every change and every pad RPC.
- Route that works headless (turbo, frames are vblanks): `1000:start` skips
  the intro (main menu ~2550), then X at 2600/3000/3400/4000/4400/4800/
  5200/5600 goes ProQuest -> rider -> bike -> modifiers -> Woodward Camp ->
  loading -> instructions -> Rookie challenge panel over the 3D level
  (~5800; display drops to 512x224 in game); X at 7000/7300/7600 starts
  the run, then `7900:up` rides.
- Going this far needed 15 new `extra_ee.txt` entries (20 in all) (iterate.sh with
  PAD_SCRIPT exported).

## Performance (2026-11-19, sixth session): level 22 -> 68 fps turbo, 60 real time
Measured with `--log-gs 1` (host fps every 60 frames) on the scripted route
(NOTES "Pad"), frames 7740-8340 in Woodward Camp. Per frame there: ~1.2M VU1
instruction pairs, ~760 VU1 runs, ~280 GL batches, ~18k prims.
- Profiler: `PROF=<file> [PROF_FROM=frame]` (runtime/prof.c) samples the main
  thread's RIP at ~1 kHz; `python -I tools/prof.py build/bmx2.exe <file> [N]`
  groups by source file / function, and by DLL for samples outside the exe.
  `FT_FROM=<frame>` adds cycle shares for GL texture/state/draw/present to the
  exit stats. `LOG_GS_FROM=<frame> [LOG_GS_LEVEL=n]` turns GS logging on late.
- What it was, in order of gain:
  1. `getenv()` on every XGKICK (vu_dump) - 40% of level time. Cached. Never
     call getenv on a hot path.
  2. VU1 interpreter (~45%) -> static recompile, see below.
  3. Render-target write-backs: whole 512x224 target read back and written
     pixel by pixel ~20x a frame. Now only the page rows a reader touches
     (`clean` mask per target, `gs_write_row32`), batches wholly outside the
     scissor are dropped before texture lookup, and texture decodes reuse a
     write-back from earlier in the same frame (`sync_for_texture`; exact
     with `GS_EXACT_SYNC=1`). That last one is an approximation made for the
     TBP 0 textures (since explained: mipmapping, see "Mipmapping")
  4. Frame pacer: no `timeBeginPeriod(1)` (Sleep overslept) and a late frame
     reset the schedule. Real time was 53-57 fps, now 59.9.
- GL calls themselves were ~2% (uniforms are cached now and vertices go to a
  16 MB ring, neither changed fps measurably).
- Left over (turbo): compiled VU1 37%, vif_word 11%, ntdll 9%, io_read32 6%,
  gs_read_pixel (texture decode) 6%.

## In-game stutter (fixed 2026-11-19, ninth session)
User report: picture and music stutter in play. Measured with `--log-frames`
(each frame over 17 ms; the exit line "frames: N timed, ... over 17 ms"
counts them, work time only, without the pacer's wait). Woodward Camp,
real time: ~820 slow frames (20-22 ms, max 42) -> 72 (max 21); turbo:
490 -> 29; level average 66 -> 119 fps turbo; audio underruns only at
loads now. Causes, in order of effect:
1. The once-per-frame synchronous write-back for TBP 0 textures (see
   Performance 3) made the CPU wait for the GPU every frame. Now
   asynchronous: sync_for_texture records the rows, present() reads them
   back into a PBO (2 per target, every 2nd frame) and a capture at least 2
   frames old is copied into local memory at the next texture read. Those
   textures therefore show the frame buffer 2-4 frames late. Exact:
   `GS_EXACT_SYNC=1`; the old synchronous version: `GS_SYNC_PER_FRAME=1`.
2. WaitVSync (0x1de520) spins on INTC_STAT. hw.c io_read32 now jumps to the
   next scheduled event after 4 identical reads of a status register within
   256 cycles (timers and IPU excluded). Skips ~108 of 140 s of emulated time
   on the route; exit line "hw: N poll loops skipped ahead".
3. VU1 flag liveness (recomp_vu.py flag_liveness): of 302 MAC/status updates
   in the reachable code only 20 can be read (FMAND, FSAND mask 2), the rest
   skip set_flags. VU_CHECK no longer compares MAC/status (vi16/vi17); 0
   mismatches over 3.67M runs.
Left: ~70 frames of 18-21 ms in the level, and single long frames at loads.

## Graphics thread + vsync (2026-11-19, tenth session)
User: still stutter; asked to sync to the display and to move work off the
main thread. Measured (real time, window on the 60 Hz Dell, route to frame
9400): GPU 3D engine 8-10% busy, CPU one core full. Presentation gaps over
20 ms after frame 6600 (frames shown twice): 447 before, 26 now. EE slow
frames 125 -> 40. No audio underruns in the level either way.
- Vsync (gs_gl.c choose_vsync): at a 60 Hz monitor or a multiple (see "High
  refresh" below for the rates in between) the swap interval is refresh/60
  and the timer paces 60.00 Hz instead of 59.94 (the swap alone does not
  hold the rate: in a window the compositor followed the 120 Hz primary).
  Off: `vsync = 0` in bmx2.ini or NO_VSYNC=1, and when
  the window's monitor is driven by another graphics chip than the renderer
  unless `vsync_two_chip = 1` (see "Two-chip laptops"). A driver that
  refuses the interval (2 at 120 Hz) gets 1, else 0 (timer pacing), and the
  refused interval is not asked for again that run. Audio: the waveOut
  thread skips 1 frame in 256 while more than ~64 ms is queued (exit line
  "frames dropped for drift").
- High refresh (2026-12-07): a monitor between the 60 Hz multiples (75, 100,
  144, 165 Hz...) used to turn vsync off (tearing, drift). It now swaps with
  interval 1 and each frame waits for the next scan-out (1-2 refreshes at
  100 Hz, 2-3 at 144). The timer paces 60.00 Hz there too (one rule with
  the multiples; 59.94 looks the same and was tried, 3034e95, then reverted).
  Measurement trap: rides started from PowerShell (Start-Process with
  -RedirectStandardError/-Output) showed 30-170 ms stalls at loads (frames
  141, 389, 1063, 3986; 166 ms at 3986 in one run) and 10-31 sound
  underruns, whatever the pace, build (v1.0.2 too) or monitor. A profile
  put 227 of 271 samples in ZwWriteFile: with that capture each log line
  costs ~6 ms, and the IOP prints ~30 "ALLOC" lines at the level load. The
  same ride started from bash (`> run.log 2>&1`) or as the launcher does
  (Popen to a file), both on the Dell at 60 Hz: worst frame 18 ms, 0
  underruns, 0 drift drops. Players are not affected; time test rides from
  bash or the launcher, never through Start-Process redirection. Multiples now go to 8x
  (480 Hz). Under 59 Hz the timer paces with vsync off, as before. With
  gs_thread = 0 the EE itself waits in the swap (up to one refresh a frame);
  the frame stats subtract that wait. Log:
  "vsync on, each frame held to the next refresh". The user checked 240 Hz
  and 100 Hz (switched while playing) at 60.00 pacing, and 100 Hz again at
  59.94: smooth, no tearing either way. One freeze in the
  intro at 240 Hz was not seen again in 4 runs (other game tests were using
  the GPU at the time).
- Graphics thread (runtime/gsthread.c): VIF1, VU1, the GS front end and all
  GL run on a worker. The EE copies VIF1 DMA data and GIF path 3 data into a
  64 MB ring; a scan-only VIF1 (vif.c unit 2) on the EE follows the stream for
  i-bit stalls/interrupts and VIF1 register reads; the worker's VIF1 ignores i
  bits. VU1 starts from CTC2 vi31 are queued. PRESENT carries a copy of the GS
  privileged registers. SIGNAL/FINISH are posted and applied to CSR in
  ee_event / on CSR reads (poll-skip leaves CSR alone while the worker is
  busy). The EE waits when more than 2 frames are queued and drains the
  worker before the exit stats. Off: `gs_thread = 0` or GS_THREAD=0.
- Not covered: EE writes to VU1 memory through the 0x11008000/0x1100c000
  mapping would race with the worker (the game has no constant references to
  them); GS -> EE downloads are not implemented at all. VU_CHECK and the
  VU1 recompile run on the worker unchanged.
- Exit lines: "gst: N commands, ... waits for frames", "gs: N presents, X
  gaps over 20 ms (Y after frame 6600 ...)".

## VU1 static recompile (2026-11-19, sixth session)
The game loads one VU1 program (hash 67ff695f7ff5f9a4) at boot and keeps it
through intro, menus and Woodward Camp.
- `VU_RECORD=<dir>` writes every new VU1 code snapshot as vu1_<hash>.bin and
  the entry pcs used as vu1_<hash>.pcs (code changes are seen through MPG
  writes in vif.c; EE writes to the 0x11008000 mapping are not tracked).
- `python -I tools/recomp_vu.py gen_vu/vu1_rec.h gen_vu/vu1_*.bin` generates
  one function per snapshot from the pairs reachable from the entries (plus
  pc+16 after BAL/JALR). Each pair calls vu.c's upper()/lower()/upper_commit()
  with constant words; they are always_inline, so the decode folds away and
  the behaviour is the interpreter's by construction. vu.c includes the
  header; compiling vu.c takes ~4 minutes. build.sh rebuilds vu.o when the
  header changes.
- A jump to a pair that was not generated logs "jumped to XXXX, not
  generated" and continues in the interpreter: add the pc to the .pcs file and
  regenerate. Six computed-jump targets were added that way.
- `VU_CHECK=1` runs the interpreter on a copy first and compares registers,
  flags, Q/P state, tpc and data memory after every run: 3.6M runs, 0
  mismatches to frame 9400. `VU_INTERP=1` uses the interpreter only.
- A new snapshot (another level may load other code) runs interpreted and logs
  "not recompiled, interpreting"; record it and regenerate.

## Missing code in play (2026-11-19)
The first hand play-test died at once: the main menu's CheatSniffer callback
(0x1adf60) was never reached by the scripted runs. Menu callbacks are
registered as code-built constants (lui + addiu a1), so the recompiler does
not see them. A scan of every lui/addiu|ori constant that lands on a
function start (`addiu sp,sp,-N`) or right after a function end (`jr ra`/`j`
+ delay slot) found 47 more; all are in extra_ee.txt (70 entries now), plus
three found by poking every main-menu item with PAD_SCRIPT + iterate.sh. In
a windowed run, reaching missing code now shows a message box (main.c
missing_code) instead of the window just vanishing; the address still goes
to disc\missing_entries.txt. Expect more in screens not visited yet.
- 0x19013c and 0x14e45c (user play-tests) were switch cases, not functions:
  recomp_ee.py find_jump_table missed a table base loaded far up the
  function, tables with no bound check, and at 0x14e3e4 took an unrelated
  loop's `sltiu` (bound 2) for a 249-case table. The bound now has to test the
  register that is shifted into the table offset; without one the table is
  counted from its words (up to 256). `gen/unresolved_jr.txt` lists any jr
  still unresolved (0 now). A launcher-built game logs to game\bmx2.log and
  writes game\missing_entries.txt.

## Audio (2026-11-19, eighth session) — works, confirmed by ear by the user
- `runtime/spu2.c`: mixes in emulated time (48 kHz from ee.cycles, at every
  vblank and on every libsd call) into a ring; a waveOut thread plays it
  (8 variable-length buffers, silence only when about to run dry). No device
  in --turbo or with `--no-audio`. `SPU_WAV=<file>` writes everything mixed
  (works in turbo); `--log-spu 1|2` logs switches / every param.
- Movies: SDRDRV stays an RPC-level HLE in sif.c (sid 0x80000701); its
  BlockTrans now plays the IOP loop buffer (512-byte L/R blocks) and
  BlockTransStatus reports the real play position.
- ZAUDIO.IRX runs recompiled at 0xb0000 (gen_iop/iop_zaudio.c, sid 0x47 is
  LLE; `ZAUDIO_HLE=1` brings back the old stub). LIBSD.IRX is not run:
  `libsd_N` imports are HLE in iop.c over spu2.c. Ordinals from LIBSD.IRX's
  export table: 4 Init, 5 SetParam, 6 GetParam, 7 SetSwitch, 8 GetSwitch,
  9 SetAddr, 10 GetAddr, 11 SetCoreAttr, 17 VoiceTrans, 18 BlockTrans,
  19 VoiceTransStatus, 20 BlockTransStatus. Entry = core bit 0, voice bits
  1-5, register bits 8-15 (0 VOLL 1 VOLR 2 PITCH 3 ADSR1 4 ADSR2 5 ENVX 9/a
  MVOL; switches 13 PMON 14 NON 15 KON 16 KOFF 17 ENDX 18-1b VMIX; addr 20 SSA
  21 LSA 22 NAX). ZAUDIO never writes VMIX: spu2_reset routes all voices dry.
- ZAUDIO's tick: timrman hardware timer, 16666 us (USec2SysClock), handler
  ZAUDIO+0x4150 does iSignalSema and returns the next compare. iop.c
  run_timers() calls it from iop_run like an interrupt (own stack, 8 EE
  cycles per 36.864 MHz tick).
- Voice model: ADPCM with loop flags, 4.12 pitch, linear interpolation, ADSR
  as on the PS1/PS2 SPU, fixed volumes. Not modelled: reverb (effect sends),
  noise, pitch modulation, volume sweeps (logged as "volume reads in sweep
  mode"), SPU IRQ. Check by ear against the real game.
- Two IOP fixes this needed: the EE-side IOP heap (sif.c, sid 0x80000003)
  and iop.c's thread stacks both started at 0x100000 (now 0x180000 and
  0x100000-0x17ffff), and the RPC request queue was shared by all server
  threads, so ZAUDIO's thread ran ZCDDVD requests with ZAUDIO's gp; each
  sceSifRpcLoop now takes only requests for servers on its own queue.
- Underruns: three bursts in the first 1500 frames, at single slow frames
  (movie start / loads at frames ~140, ~388, ~1424), none in steady play.

## Memory card (2026-11-19, eleventh session) — save and load work (user: Options save and the save after a complete run both work)
`runtime/mc.c`: HLE MCSERV (sid 0x80000400) over host files; the game's own
EE libmc (SCE 2200, old v1 protocol) runs unchanged, MCMAN/MCSERV are not.
Card 1 = `memcard\mc0\` in the run folder (disc\ for build\bmx2.exe,
game\ for the launcher's build, which a rebuild never deletes); every card
directory/file is a host one. Slot 2 is empty (GetInfo -10).
- Request layouts and fn numbers are in the comment at the top of mc.c (from
  libmc at 0x1e5cd0..0x1e7338). Read writes straight into the EE buffer and
  zeroes the head/tail counts the end callback (0x1e62d0) would copy; Write
  takes the head bytes from the request and the body from EE RAM.
- Checked: Options -> Save Game -> slot 1 -> Save writes
  BASLUS-20159BMX2GAME\ (BMX2SAVE.DAT 24704 B, bmxicon.ico, icon.sys,
  BASLUS-20159BMX2GAME) and shows "SAVE COMPLETE"; after a reboot Load Game
  shows "LOAD COMPLETE". The game also opens BMX2PARK.DAT / BMX2RPLY.DAT
  (park editor, replays) at boot. `--log-mc` logs every call.
- Rewrites (2026-12-07, Codex review): an existing file opened with mode
  0x400 (truncate) is written to memcard\stageN.tmp and replaces the file at
  Close only after flush + FlushFileBuffers/fsync; a failure keeps the old
  file and Close returns -5. This game never uses 0x400: Save Game over an
  existing save opens BMX2SAVE.DAT with mode 2 (in place, same 24704 bytes).
  Checked by tools/test_mc.c and a scripted overwrite save ("SAVE
  COMPLETE"). While a staged file is open: a Delete or rename of the target
  is undone at Close, another open handle on it makes the replace fail on
  Windows, and GetDir shows the old size (a Flush after a Write stamps the
  old file's modified time, as mcman would the file).
- A second open for writing of a file already open for writing returns -5,
  as mcman refuses it. A read-only open beside it is allowed. The game opens
  one file at a time (--log-mc: fd 0, then Close). Differences from mcman,
  none used by the game: the check is by host path, not directory entry;
  mode 0 counts as writable here (opened r+b) and 0x201 does not; a fd never
  closed blocks writers until exit (a PS2 card change clears handles).
- SetFileInfo times (flags 1/2) are set at once, and set again after Close
  on the fd open for writing on that file (in place or staged), as mcman
  does (ps2sdk mcman, behaviour only): the created time always; the
  modified time only if that fd wrote nothing since its last Flush, else the
  Close or Flush time (mcman stamps a written file at Flush and Close). A
  failed staged replace leaves the new times on the old file.
- tools/test_mc.c checks rewrites, file times, Flush/Close errors and the
  second-writer refusal (17 checks on Windows, 15 on Linux: no created
  time there). Build line in its header. Run it from an empty folder, not
  the game folder: it makes its own memcard folder there (it refuses to
  start if one exists).
- Flush and Close return -5 on any fd after a stream error (ferror: a failed
  Write or Read).
- Not done: SetFileInfo attributes (flag 4) are not kept; no PS1 cards, no
  real .ps2 card image (a folder, not an 8 MB file).

## Coverage crawls (2026-11-20)
PAD_SCRIPT now takes 4096 events (pad.c). Scripted crawls with
tools/iterate.sh found no missing code:
- Freeride in Woodward Camp, ~1000 random trick/direction presses over 6000
  frames while riding (tricks fired: Rocket Air, X-Up, Turndown, combos).
- Park Editor, ~120 random presses over 4800 frames (place, rotate, copy).
On a fresh card only Woodward Camp is open; the other 5 levels (Trainyards,
Swamp Trails, Commercial District, Galloon Water Park, Hwy 47 Cloverleaf)
say "play more to unlock" and were not crawled.

## Menu-mode crawls (2026-11-21)
Main menu order: ProQuest, Session, Freeride, Park Editor, Options, Cool
Stuff, Multiplayer (greyed: needs a second pad; pad.c reports port 1 as
empty). Crawls of 14000 turbo frames each (boot, down N, X a few times, then
random riding or menu presses), run from separate folders: no missing code.
- ProQuest (Woodward Camp): instructions, riding, pause menu, records.
- Session: riding, pause menu.
- Options: controller setup, Save Game ("SAVE COMPLETE"), overwrite prompt.
- Cool Stuff: level records, movie list (a movie plays), Load Replay slots.
- ProQuest on the other 7 levels (cheat 7 first, ProQuest = 5x Up from
  Cool Stuff, X x4, k x Right on level select): Trainyards, Swamp Trails,
  Commercial District, Galloon Water Park, Hwy 47 Cloverleaf, Devil's Peak
  and the 8th level all load and ride; a pro challenge screen (Rick
  Moliterno) appears. No missing code.
The only odd log line in every run: "unhandled syscall 0x6b" once at boot
(pc 001de374), harmless so far.

## Mipmapping, and the TBP 0 textures explained (2026-11-20)
The TBP 0 textures were not a bug in the game or in texture upload. The
VIF1 interrupt handler (vif1_intc_handler 0x107668) allocates VRAM and
uploads a texture's mip levels lazily, from the level of detail the draw
asks for (VIF1_CODE & 0xf) down; for distant objects level 0 is never
uploaded, so TEX0's TBP (level 0) stays 0, while MIPTBP1/2 hold the real
levels. All 299 such batches in a sampled frame: MXL 2, MMIN 5 (trilinear),
LCM 0, L 0, K -4.25. The renderer had no mipmapping and always sampled level
0, i.e. frame buffer 0. Found with a debug write watch (see below) on the
texture object (TEX0 at +1304, level records of 160 bytes from +16, VRAM
address at +8 of each; allocator fn_00106ea8 state at 0x25cd20; level free
fn_00107278 on level load).
- gs.c build_state now reads TEX1 MXL/LCM/L/K and MIPTBP1/2 (regs 0x34-0x37).
- gs_gl.c: the fragment shader computes the GS LOD per pixel
  ((log2(1/|Q|) << L) + K, or K with LCM=1), clamps to MXL and samples by
  MMIN (2..5 = X_MIPMAP_Y: X within a level, Y between). Levels 1..6 are
  decoded from memory onto texture units 1..6. A batch whose vertices all have
  LOD >= 1 does not decode level 0 at all (Q is linear in screen space, so the
  largest |Q| is at a vertex).
- Result: texture decodes on the route 55k -> 4-6k, read-backs ~20/frame ->
  275 page rows per run, so texture write-back is exact again by default.
  GS_ASYNC_TEX_SYNC=1 (launcher Debug "Approximate texture write-back") keeps
  the 2-4 frame old PBO variant; GS_SYNC_PER_FRAME=1 the once-per-frame one.
  The old `exact_gs_sync` ini key does nothing now. Real time in the level:
  33 frames shown twice (26 with the approximation), no underruns.
- Debug write watch: build with `-DEE_WATCH -DEE_TRACE` (e.g. -O1 into a
  scratch obj dir, ~75 s) and run with `EE_WATCH=<hex addr>[:hex len]`; each
  EE store into the range logs frame, value and the last 3 function entries
  (main.c ee_watch_hit). Use GS_THREAD=0 with it.

## Levels and cheats (2026-11-21)
The main menu's CheatSniffer (fn_001adf60) matches key strings: each D-pad /
Square press appends a digit (1 Up, 2 Down, 3 Left, 4 Right, 5 Square) to a
32-char ring at 0x246568; the 10 codes are pointed to from 0x246540, their
effects in the jump table at 0x2509c0. Rider profiles: 17 x 968 bytes at
0x2174a8; +388 + 68*k bit 0 = level k unlocked (8 levels).
- Code 7, 13241134125 = Up Left Down Right Up Up Left Right Up Down Square,
  sets every rider's level bits (checked in an EE dump: 0,0,1,0,... ->
  all 1). Code 8 (16 presses, 1423441234134425) sets much more (looks like
  "everything"). The others were not identified.
- With code 7, Freeride crawls (tools: PAD_SCRIPT + iterate.sh, ~6000 frames
  of random tricks each) of Trainyards, Swamp Trails, Commercial District,
  Galloon Water Park and Hwy 47 Cloverleaf all loaded and rode with no
  missing code. After the cheat the cursor is on Cool Stuff (Freeride = 3x Up).

## Frames shown twice in boot / logos (fixed 2026-11-21)
388 of the first 1200 frames reached the screen more than 20 ms apart, every
4th frame during the 15 fps logo movies. Not the graphics thread (presents
started <0.1 ms after queueing, took <0.3 ms) and not vsync: the EE queued
PRESENT at the end of the frame's work, before pace() waited, so screen times
followed the work time, which jumps ~4 ms on frames that decode a movie
picture. kernel.c ee_event now calls pace() first, then gs_vsync() and
pad_vsync(): 388 -> 7 (loads), whole route 42, none in the level.
--log-frames also logs "present gap" lines; PRESENT_LOG_ALL=1 logs every
present's queue latency. PROF_GS=1 makes the profiler sample the graphics
thread. Host->local 32-bit uploads and CT32/CT24 texture decodes now go by
rows (gs_write_span32 / gs_read_span32) instead of a call per pixel.

## Volume (2026-11-21)
SPU_VOLUME=<percent> scales the mix (spu2.c); `volume = N` in bmx2.ini (launcher
Audio tab) sets it. Real-time test runs use SPU_VOLUME=50 (user request).

## Not written yet
In the GS: see "Not done" above (unused by the game). In audio: reverb,
volume sweeps, noise, pitch modulation: never set by the game (ZAUDIO or EE).
Rechecked 2026-11-30: ZAUDIO imports only libsd 4-11, 17, 19 (no
SetEffectAttr), its one SetCoreAttr is (0x0a = SPDIF mode, 0), and a
6000-frame --log-spu 2 run (intros, menus) wrote no effect register, ESA/EEA,
VMIXEL/R or EVOL, and no unhandled sdrdrv call. The PS2 plays it dry too, so
the README no longer lists reverb as a gap.

## Renderer requirement (user, 2026-11-16): use the GPU
The GS renderer is to be hardware-accelerated, not a software rasteriser:
- OpenGL 3.3 core via WGL (opengl32 is already linked; same route the PS1
  project uses for presentation). GS framebuffers/Z-buffers = FBOs, so
  internal resolution scaling (2x/4x) comes for free.
- GS primitives are batched into vertex buffers and drawn as triangles/lines;
  flush on any state change (TEX0, ALPHA, TEST, FRAME, ZBUF, SCISSOR...).
- Textures: decode from GS local memory (PSMCT32/24/16, PSMT8/4 + CLUT) into a
  GL texture cache keyed on TEX0 + CLUT hash, invalidated by writes to those
  pages (host->local transfers and render-to-texture).
- GS alpha blend ((A-B)*C+D), alpha test, DATE, fog and TEXA go in the
  fragment shader / blend state; Z test in GL depth (32-bit Z as float depth).
- Framebuffer readback (local->host) and FB-as-texture need FBO read/copy.
- VU1 microprograms and VIF/GIF unpacking stay on the CPU; only GS drawing
  and final presentation (scaling, filter, aspect) run on the GPU.

## Reference: PS2Recomp (GPL-3.0) — read only, do not copy code
Cloned at `..\ref\PS2Recomp` (commit e563698, 2026-10-23), source only, not
built. Use it to check behaviour and numbering, never paste from it (GPL-3.0
would spread to this project). Useful places:
- `ps2xIOP/src/emulator/iop_emulator.cpp` — IRX modules on a virtual IOP kernel
- `ps2xRuntime/src/lib/Kernel/Syscalls/{System,RPC}.cpp`, `Kernel/EeScheduler.cpp`
- `ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`, `ps2_vu1_lower.cpp`, `ps2_vif1_interpreter.cpp`
- `ps2xRuntime/src/lib/gs/gs_frontend.cpp` (GS register/primitive handling;
  its backend is CPU-side, ours is to be GPU)
- `Kernel/Stubs/{MPEG,Pad,MemoryCard,CD,SIF}.cpp`

## ZCDDVD.IRX protocol (sid 0x45, EE client at 0x1fced0, state at 0x1fcec0)
Reply is a 128-byte block, word 0 = result. fn: 0 init, 1 mount check (1 = ok),
2/3 name lookup, 4 open(name[0x100]) -> {slot ptr, lsn, size}, 5 close(slot),
6/7 read {slot, ee_dest, size, flag, cb, cbarg, ...} (async, 32 KB jobs),
8 seek {slot, off, whence}, 9 tell -> {pos, size}, 10 stream read (32 KB).
File slot = {lsn, size, pos, used}, 32 slots. When the last job of a read
finishes the IOP calls back the EE RPC server sid 0x46 (EE thread entry
0x116548, callback 0x116618) with {slot, bytes, type, arg}; types 1-4.

## Launcher (built 2026-11-19, seventh session)
`..\launcher\bmx2launcher.py` (tkinter, modelled on the PS1 dmlauncher.py),
packaged by `sh ../launcher/build_exe.sh` (PyInstaller) to
`Dave Mirra PS2\Dave Mirra 2 Launcher.exe`. Root = the folder holding
`Dave Mirra 2\` / `bmx2recomp\`. CLI: `python -I launcher/bmx2launcher.py
status|download|update|build|play|update-launcher [--disc FILE] [--root DIR]`.
- Disc: finds a .cue/.bin/.iso in `Dave Mirra 2\`, checks SYSTEM.CNF boots
  SLUS_201.59, reads SLUS_201.59 + ZCDDVD.IRX itself (ISO 9660 root, raw
  2352 MODE1/2 or 2048 .iso) into `work\disc\`.
- Generate (keyed on image + recompilers + extra_ee.txt + vu_recipe.json):
  recomp_ee.py -> work\gen, recomp_iop.py -> work\gen_iop, VU1 snapshots
  rebuilt from the ELF by `vu_recipe.json` (offsets of the 6 pieces of the
  0x4000 code image in SLUS_201.59, sha256-checked, plus the .pcs entry list)
  -> recomp_vu.py -> work\gen_vu. So no game bytes need to ship. If a new VU
  snapshot is recorded, add it to vu_recipe.json (script in the 7th session:
  match 8-byte-aligned runs of the .bin against the ELF).
- Compile: per-file keyed objects in work\obj, build.sh's flags without -g,
  `-static`, vu.c started first. Output `game\bmx2.exe` + a copy of
  SLUS_201.59 + default `game\bmx2.ini` (never overwritten).
- Play: `bmx2.exe --image <bin/iso> [debug flags] <game dir>`, stdout/stderr
  to game\bmx2.log unless "console window" is ticked. "Close the launcher
  when the game starts" option, off by default.
- Tools: llvm-mingw 20261104 and embeddable Python 3.12.8 (same pins as the
  PS1 launcher) into tools\; `BMX2_CLANG=<clang.exe>` uses another clang.
- Project: REPO is empty (not published). A bmx2recomp folder without the
  `.downloaded-by-launcher` marker is a working copy and is never replaced.
- Runtime side: `runtime/config.c` reads bmx2.ini from the game folder
  (scale, window_size, fullscreen, aspect, filter, frame_limit, gamepad,
  key_* incl. sticks, exact_gs_sync / vu_mode via _putenv). No ini = old
  defaults. F11 / Alt+Enter toggle borderless fullscreen. `--image PATH`
  sets the disc image; cd_read also takes 2048-byte .iso images.

## Field jitter (fixed 2026-11-19, seventh session)
The whole picture bobbed by half a line every frame. The game runs field
mode (SMODE2 = 3, 640x224 fields) and moves XYOFFSET y by +8 (0.5 line) on
every other field (30976 / 30984), because a TV shows that field half a line
lower. We show each field progressively, so the offset became jitter.
`to_vertex()` in gs.c now drops the sub-line bits of XYOFFSET y in field
mode. Checked on the intro movie: the letterbox edge row alternated
12.5 / 9.6 brightness every frame before, steady 9.6 after. Frame pacing
(Sleep-based, swap interval 0) was not measured and may add judder on
high-refresh monitors.

## Load hitches (fixed 2026-11-21)
- The 300-590 ms frames at level loads (frames 5162-5170 of the test route)
  came only from `--log-sys 1`: thousands of sif/rpc log lines per frame
  while ZCDDVD reads the level. Without it the load has no long frame and no
  underrun. Do not judge frame times or audio with --log-sys on.
- The 3 frames of ~170-195 ms at each movie start (141, 389, 1063) were fiber
  switches: the game polls the IPU while the decoder fiber waits for input,
  and every poll switched into the fiber and back. ipu.c run() now resumes a
  stalled fiber only when in_fill/out_drain made progress: 196 -> 15 ms, IPU
  command counts identical.
- cd_read reads up to 64 sectors per fread and skips seeks on sequential reads.
- Full real-time route (9400 frames): worst frame 18.1 ms, 0 underruns, 0
  present gaps.
- Profiler: samples outside bmx2.exe also record the first return address
  into bmx2.exe on the stack, in <PROF>.callers (resolve with tools/prof.py).

## Shadows: colour wrap + bit masks (2026-11-21)
Riding levels draw stencil-style shadow volumes every frame into a 16-bit
512x224 buffer at FBP 0x1200: fill 0x78 where the scene is far, add 0x08
(front faces) and 0xf8 (back faces, -8 mod 256) with COLCLAMP 0 and Z test
GREATER, write 0 with FBMSK 0x80808080 (keeps bit 7 only), then subtract
the buffer from the frame ((Cd - Cs) * FIX, vertex colour 0x10). With
clamping and whole-channel masks the mask was always 0: no shadows.
gs_gl.c now sends a batch with COLCLAMP 0 or FBMSK bits inside a channel
through a merge path: copy the target into an RGBA32F texture (same depth
attachment), draw there, then a resolve pass writes (new mod 256, or
clamped) & ~FBMSK | old & FBMSK. 16-bit targets compare masks on bits 3-7.
The rider's shadow now shows (darkens the ground by 8). GS_NO_WRAP=1 restores
clamping; GS_SHOT_TARGET=1200 also shoots that buffer with GS_SHOT.
Real-time route: worst frame 17.8 ms, 0 underruns.

## Audio over SDRDRV (2026-11-21)
The EE calls libsd remotely (sid 0x80000701, fn 0x8000 + 0x10 * (ordinal - 4)).
Besides BlockTrans/Status it sends SetParam BVOLL/BVOLR (0x0f81/0x1081, core 1)
= 0x7fff before each movie and 0 after, and 5 VoiceTrans of 2 KB to SPU
0x4000 (the core 0 input buffer). sif.c now passes SetParam/GetParam/
Set/GetSwitch/Set/GetAddr/SetCoreAttr/VoiceTrans(+Status) to spu2.c (args
are read before the reply clears the buffer), and block PCM is scaled by
BVOL (plain 16-bit signed). Movie sound unchanged (RMS within 1).
ZAUDIO's libsd calls (--log-spu 2) are only VOL/PITCH/ADSR/SSA, KON/KOFF and
MVOL: no reverb, noise, sweeps or pitch modulation, so none is modelled.

## Memory card free space (2026-11-21)
GetInfo reports 8000 clusters less each file's 1 KB clusters and each
directory's entry clusters (2 entries of 512 bytes per cluster, with . and ..),
e.g. the game's save folder (4 files, 60 KB) leaves 7936. SetFileInfo flags 1/2
now set the host file's creation/modification time from the table entry;
attributes (4) are not kept. Checked 2026-11-21 with a scripted save
(Options -> Save Game -> slot 1) on an empty card, then a boot with that
save: the game only calls GetInfo, Open, Close, Read, Write and GetDir (fns
1 2 3 5 6 13). It never calls SetFileInfo, Delete or ChDir, so attributes and
file dates do not matter for this game; free space after the save is 7936
as computed.

## Launcher Download/Update test (2026-11-21)
Against the published v0.1.0 (ADHD-TISM/Dave-Mirra-2-Recomp), from empty
scratch folders with BMX2_CLANG set (the 190 MB compiler download not re-run):
- Download failed in launcher 2: the archive holds the project in
  bmx2recomp/, the launcher expected it at the top. Fixed in launcher 3
  (released in v0.1.1 as launcher 4). Launcher 2 copies get it through
  update-launcher only once a new tag (v0.1.1+) holding it is published:
  update-launcher downloads the newest tag, not main. v0.1.0's launcher
  cannot Download. Checked live after v0.1.1 went up: a launcher 2 copy ran
  update-launcher, became launcher 4, then downloaded v0.1.1.
- Peer review follow-ups (same day): the project folder is unpacked straight
  from <repo>-<ref>/bmx2recomp/ into bmx2recomp.tmp (safe_extract only=),
  folder renames retry 10 x 0.5 s (WinError 5 from virus scanners),
  replace_dir moves the old folder aside first (never half-deleted), temp
  folders and the zip are removed on failure, a damaged zip or a cut-off
  download is a clear error, and a bmx2recomp folder without the launcher
  marker that is incomplete is refused instead of replaced.
- Passed with the fix: download, build (script and packaged exe, the exe
  with its downloaded embedded Python), the built game boots to riding;
  update when current ("up to date"), update from an older tag (re-downloads,
  game/ kept), update-launcher from version 1 (replaces the .py).
- The packaged exe cannot update itself; it points to the releases page.
  Release v0.1.1 (pre-release, 2026-11-21) carries Dave-Mirra-2-Launcher.exe,
  launcher 4 built from 0c7532f (GitHub turns spaces in asset names into dots,
  so the asset uses dashes).

## Build time (2026-11-21)
The first launcher build took ~100 s on 16 cores, 98 s of it vu.c: the VU1
program was one function of 1388 inlined pairs, and clang's loop passes
(LoopRotate, LoopFullUnroll, LICM, GVN) grow faster than the function.
recomp_vu.py now emits chunks of 64 pairs (CHUNK), one function each; a jump
out of a chunk saves the pipeline state (vu_rs: next, ea, bp, bt, guard) and
returns to a dispatcher. vu.c 98 -> 8 s, all 47 files 99 -> 12 s, launcher
build 13 s. VU_CHECK=1 over 6000 frames: 1,055,681 runs, 0 mismatches; turbo
7000 frames 31.4-36.7 s vs 37.1-37.3 s before (not slower). EE translation
takes 3 s (the launcher message said a minute).

## Lines through menus and the sky above 1x (2026-12-07)
A player reported lines through some menus and the skybox. They appear only
above 1x (the default is 2x): thin vertical lines where menu sprites meet
(header corner, menu box, button bar) and a dark row along the top of the
sky backdrop. The game draws its 2D sprites offset by half a pixel, so at 1x
every pixel samples a texel centre and the bilinear filter never reaches
past the sprite's first or last texel. Above 1x the edge pixels fall between
texels and the filter mixes in the next texel, which for a REPEAT texture is
the opposite edge (or, for a tiled sprite, the texel after its last one).
Fix (gs_gl.c sprite_edges): above 1x, each sprite-shaped triangle (flat Q,
half of a screen-aligned rectangle whose corners sharing x share u and
corners sharing y share v) gets in vertex attribute 4 (a second buffer, same
vertex index, given new storage whenever the vertex ring wraps) the texel
range its 1x pixel centres sample: half a screen pixel in from each edge, in
texels (half a texel for a 1:1 sprite, less for a magnified one, more for a
minified one, none for a textured point), and the shader clamps the sample
to it. A sprite under one screen pixel wide or tall would invert the range:
that axis is held at its middle texel. Exact at level 0 (a mipmapped 2D sprite's levels 1+ use
the same level-0 range). 3D models are not sprite-shaped (the rider has a
constant Q but fails the shape test) and stay as they were; 1x is
byte-identical. Woodward route at 2x: the menu seams and the sky's top row
are gone, level frames otherwise unchanged; about 75,000 batches (870,000
triangles, 64,000 axes under one texel) per route take the path. A first
version used a fixed half-texel inset, which moved points and one-texel
stretches onto the next texel (review).
The player also said the game ran at 60 fps on the PS2: it did, and so does
the recomp (the "High FPS" catalog tag may read as more than that).

## Black far carts on Woodward's road (2026-12-01)
The user saw black patches far down Woodward's outdoor road. They were the
golf carts: far carts drew pure black (0x000000), near ones correctly. Cause:
the carts' textures use CLAMP REGION_REPEAT (WMS/WMT 3: texel = (c & UMSK) |
UFIX) and mipmapping; the shader applied UMSK/UFIX unscaled on mip levels, so
on a 64-texel level 1 a mask of 127 read past the level, and texelFetch out
of range gave 0. Now the region (clamp bounds and REGION_REPEAT mask/fix) is
shifted by the level on both axes (fetchl: u_region >> l). Also:
- REGION_REPEAT decodes each level as far as (UMSK|UFIX) >> level (and V)
  reach, past TW/TH, so texelFetch stays inside it (region_grow). Not seen
  in the levels (crawl: same decodes and read-backs as before), kept as the
  GS rule.
- A mipmapped batch whose level 0 is not decoded (skip0: not reached, or TEX0
  TBP 0 = not uploaded, see "Mipmapping") holds the shader LOD at >= 1
  (u_mipmin), so the 1x1 black placeholder is never sampled. 216 TBP 0
  batches in a Woodward crawl. First tried as the fix (8c68f54); it was not
  the cause of the patches.
- Left as is: a thin black strip (3 px) under each cart, an 8x8 PSMT4 quad
  whose texels are black in memory as well (probably the cart's shadow).
Found with a new debug key: GS_DUMP_KEY=1 (read once; Windows) makes F9 log
one whole presented frame at GS log level 2 (each batch with its mip line and
a "box" line: screen box, alpha test, CLUT), save its shot (GS_SHOT, else the
current folder; GS_SHOT_TARGET adds a buffer), dump every texture the frame
decodes (tex_<tbp>_<tbw>_<psm>_<w>x<h>_c<cbp>_s<csa>.ppm, with counts), compare each
cached texture with a fresh decode ("STALE" lines), and after each batch into
FBP 0 or 0x700 count the pure-black pixels: a batch that adds some logs
"BLACK +n" and saves that buffer (black_<fbp>_<batch>.ppm). The frames
alternate FBP 0 and 0x700: match batches to the shot's buffer. The log level
from before F9 comes back after the dump; GetAsyncKeyState also sees F9
when the game window has no focus.
GS_NO_TEXCACHE=1 (debug, read once) decodes every texture each time.
Codex (second diagnosis) excluded the stale cache, self-copy, merge, fog and
alpha test and found the per-axis region shift. Checked by the user by hand
on Woodward (carts and road correct).

## Player 1 / Player 2 settings (2026-12-01)
The user found Gamepad On/Off plus Player 2 First/Second gamepad confusing
(the keyboard silently took player 1 with First gamepad). Now bmx2.ini has
pad1 = gamepad1 (the first gamepad and the keyboard, default) | keyboard
(the keyboard alone) and pad2 = gamepad (the next gamepad: the second, or
the first when player 1 is the keyboard, default) | off. RecompLauncher and
the in-game menu show Player 1 (Gamepad 1 / Keyboard) and Player 2 (Next
gamepad / Off; the menu says Gamepad 2 or Gamepad 1). The Gamepad setting is
gone from both. config_load moves old settings and writes them back (so
RecompLauncher shows a choice): pad2 = gamepad1 -> pad1 = keyboard, pad2 =
gamepad; gamepad2 -> gamepad1/gamepad; gamepad = 0 -> keyboard/off (and
gamepad = 1). An old gamepad = 0 is moved once like this (not a lasting switch). With
both players off the pads, the pause menu still reads gamepad slot 0. No
mouse: the game never used one. Tested headless with 5 ini files (old and
new values): the right player got the pad and the file was rewritten as
above. Not tested by hand yet: the in-game menu's new items.

## Gamepads through SDL on Windows (2026-12-01)
Windows now reads pads through SDL3 when SDL3.dll is next to bmx2.exe, so
PlayStation 4/5, Switch Pro and DirectInput pads work without Steam Input or
DS4Windows. Linux keeps SDL2 for everything (window, sound, pads): Ubuntu
24.04 and Debian 12 have no SDL3 package. This was first written for SDL2
(never released) and moved to SDL3 the same day.
runtime/sdlpad_win.c loads SDL3.dll at run time by its full path
(GetModuleFileNameW + LoadLibraryExW, never the search path; wide characters,
tested with a folder named with non-ANSI letters), takes 17 SDL functions by
name, checks the version is 3.x (SDL_GetVersion returns major*1000000 +
minor*1000 + micro), and maps the pads to 4 slots in XInput's layout
(plat_xinput_get/set, as plat_sdl.c on Linux), so pad.c is unchanged apart
from xi_load (SDL first, else the XInput DLLs; the log says which and why)
and one plat_sdlpad_pump() call per vblank and per paused menu frame.
- ABI points (hand-written prototypes, no SDL headers): SDL3 returns C bool
  (one byte) from SDL_Init, SetHint, GetGamepadButton, GamepadConnected and
  RumbleGamepad, so the pointers say bool, not int. SDL_Event is 128 bytes
  (static assert: PeepEvents fills an array of them); the gamepad device
  event is type, reserved, a 64-bit timestamp, then the instance ID at
  offset 16 (static assert). ADDED 0x653, REMOVED 0x654; the button and axis
  numbers match SDL2's (SOUTH = Xbox A = Cross). Pads are opened by instance
  ID (SDL_GetGamepads at start, SDL_free on the list); the start's queued
  ADDED events are skipped because those IDs are already open.
- No SDL window and no SDL_PumpEvents (it asserts the main thread; the pads
  are read on the EE thread): SDL_UpdateGamepads, SDL's documented way to
  update pads without the event loop, reads the pads and finds new ones, SDL_PeepEvents takes the connect and disconnect events,
  SDL_FlushEvents drops the rest. Hints: JOYSTICK_ALLOW_BACKGROUND_EVENTS = 1
  (our window is not SDL's), JOYSTICK_THREAD = 1. Rumble as on Linux. At exit
  an atexit hook (registered before pad.c's motor stop, so it runs after it: atexit is last in, first out)
  calls SDL_QuitSubSystem(GAMEPAD) so PlayStation/Switch pads get their stop.
- The setup step (bmx2launcher.py ensure_sdl, launcher 13) downloads the
  official SDL3-3.4.20-win32-x64.zip (1,166,032 bytes, SHA-256 pinned from
  GitHub's release digest; 3.4.22 was a day old, so not taken) into
  tools/sdl3 with its LICENSE.txt, only with --accept-downloads, and copies
  SDL3.dll into game/ when missing or different; runs after a build and on
  "Already built" (so an update or an old install gets it). Best effort: any
  failure is logged and the game keeps to XInput pads; a failed download is
  tried again only after a day (tools/sdl3.failed). Not in the release zip
  (no new binary for virus scanners).
- Tested with SDL2 2026-12-01 with the user's Xbox pad: menus, a ride,
  triggers, bumpers, vibration on a grind, the pause menu, disconnects and
  reconnects, Player 2 First -> Second gamepad and back.
  SDL3 port: the game loads it ("read through SDL 3.4.20"), builds on Windows
  and Linux, 53 launcher tests pass; a hand test with a pad is still to do.
- Not tested: PlayStation, Switch and DirectInput pads (none here); the game
  under RecompLauncher with the new launcher. Log lines say "gamepad slot"
  (an SDL slot or an XInput slot).

## Pads in any XInput slot + pad log (2026-12-01)
A player reported (v1.0.0, Windows) that the controller did not work with
Gamepad on (their setup is not known yet; the new log will show it).
Player 1 read only XInput slot 0 and player 2 only slot 1, so a pad in a
later slot with slot 0 empty read as nothing. Now pad_vsync reads all 4
slots once per vblank (scan_pads). A player keeps its slot while that slot
has a pad; a player without one takes the first slot with a pad that the
other player does not use (player 1 first; pad2 = gamepad1: player 2
alone). So in a 2-player game a dropped pad never hands the other player's
pad over. Changing Gamepad or Player 2 (in-game menu) picks both again, so
First gamepad -> Second gamepad gives a single pad back to player 1. A
device present in slot 0 at the pick (an idle wheel, a virtual copy of a
pad) is still taken first. Vibration goes to each player's slot, slots 2-3
included. Paused with no pad for player 1 (pad_vsync does not run in the
menu), pad_menu_buttons probes player 1's last slot (else the first slot
player 2 does not use) once a second, as v1.0.0 did with slot 0. Empty slots are retried every 45 + 15 *
slot frames. The log now always has: the XInput DLL loaded and the gamepad
and pad2 settings, each slot's pad connecting or going, and which slot each
player uses or "has no gamepad". Still XInput only on Windows: PlayStation,
Switch and DirectInput pads need Steam Input or DS4Windows (SDL on Windows
not done). Tested with the user's Xbox pad: slot 0 as before (buttons, and
vibration felt on a grind); and with a temporary build that read slot n
from real slot n-1: player 1 used slot 1, 156 button changes reached the
game, vibration was sent to slot 1 (the shim did not move vibration, so it
was not felt there). Linux (SDL) builds too; not run with a pad.

## Player 2 (2026-11-21)
pad.c now feeds port 1 slot 0 as well. bmx2.ini pad2 (launcher Gameplay tab):
gamepad2 (default) = the second XInput pad is player 2; gamepad1 = the first
XInput pad is player 2 and player 1 is the keyboard alone; off. Player 2
reads as plugged in only while its pad is connected (or PAD2_SCRIPT is
set, for headless runs); an empty XInput slot is polled once a second, as
XInputGetState on an empty slot is slow. Analog/pressure/lock mode is kept
per port. With player 2 plugged in the main menu's Multiplayer is no longer
grey.
Crawl (turbo, PAD_SCRIPT + PAD2_SCRIPT, 32000 frames): Multiplayer -> rider,
bike, modifier setup for both players, Select Game (Best Run 2 min), player
1 rides, New Record name entry (from A: Up, Left, Down = END, X), player 2
ready, rides and lands tricks on its own input, Time Up, View Replay/Exit.
No missing code.
All Select Game games crawled 2026-11-21 (turbo, 30000 frames each, both
players scripted; menu X presses must stop at frame 4600 or the last one
picks Best Run; the list has 14 entries and wraps): Best Run - 3 min, High
Five, B-M-X, Random Spot, Wipeout, Longest Grind, Highest Walltap, Big Air
Contest, Huge Combo Contest, Super Spin Contest, Furthest Jump, Longest
Manual, Longest Nose Wheelie and the 14th entry. Every one entered its game
and rode (attempt screens, tricks, name entry, Exit menus); no missing code,
0 VU1 mismatches. Player 2's own turn was seen in Best Run; in the others the
screenshots do not show which player is riding. Repeated identical shots are
the crash pose before a respawn, not a hang.

## Pad protocol fix + vibration (2026-11-21)
The game's libpad uses older padman command numbers than pad.c assumed
(found from fn 1d9008.., all at the 0x2fc180 request buffer):
1 open (+12 result, +20 IOP address of a 64-byte act buffer), 6 setMainMode
and 8 setActAlign (result +20), 10 setButtonInfo (result +16), 12 portMax,
13 slotMax, 14 close, 16 init, 18 version (+12). The button mask is read from
the pad frame (+0x79..), not by RPC. pad.c used 5/8/9/0x0b.. so the game's pad
setup (fn 112d98, per-pad records of 68 bytes at 0x260380, step at +17) gave
up at step 70 (no pressure buttons) before setActAlign; it now reaches step
99 (ready) with DualShock (+19), pressure mode (+18) and act align 00 01 ff...
Pressure-sensitive buttons are therefore on now (id 0x79); riding is
unchanged in the test route.
Vibration: padSetActDirect (fn 1d99a8) SIF-DMAs {counter, 1, 6, data[6]}
into half (counter & 1) of the act buffer; pad.c reads the newest half each
vblank, maps it with the game's align (actuator 0 small on/off, 1 large
0-255) and calls XInputSetState (left = large * 257, right = small ? max : 0)
on that player's pad, only on change; all motors stop at exit. bmx2.ini
rumble = 0 turns it off (launcher Gameplay tab). Not verified with a real
pad: in scripted crawls the game never asked for vibration. Its vibrate
entry fn 16bb80(player, motor, strength) is reached only from 3 places
(19d700, 19ea48 surface effects, 1af550) and none fired in Best Run riding;
fn 16bb80 checks the Vibration option bit (0x21c41c + 17 * player) and a
global block flag (gp-3568 = 0x25ba80).
Debug aid: EE_TRACE builds take EE_COUNT=addr[,addr..] (up to 8) and print
how often those functions were entered (direct calls only, not tail jumps).
When the game vibrates (2026-11-21, traced): fn 1907f8 runs the rider's
per-state handler from table 0x241e64 (index = state byte at rider+4080);
states 4 and 6 (grinding) run fn 19d700, which calls fn 16bb80(player, small
motor, 200) while rider+4312 (speed) > 0.03 and rider+352 bit 0 is clear.
fn 19ea48 (surface effect, jump table 0x24f440) calls it for surface id 12
only (large motor, strength speed * 1.7, at most 64). fn 1af550 buzzes once
when Vibration is switched on in the Controller menu. Nothing vibrates on
crashes, landings or plain riding. In the scripted ride the rider asked for
state 4 143 times (triangle presses), but enter fn 1941a8 refused each (no
rail), so 19d700 never ran. PAD_RUMBLE_TEST=<frame> calls fn 16bb80(0, 1,
255) at that frame: verified end to end (act blocks DMA'd every frame, large
motor 255 fading to 0 over 31 frames, then off).

## Widescreen (2026-11-21)
fn 100ad0(width, height) is the screen setup: it stores x = 1.0 and y =
(height / width) * 4/3 (the only reader of the 4:3 constant at 0x254880 =
gp - 0x7ff0) at 0x2073c0/c4; cameras copy them through fn 11dfd0(cam, x = f12,
y = f13) into cam+68/+72 when they are made (cam+56 is the FOV, a 16-bit
angle, 10012 = 55 deg). Writing 0x2073c0 later does nothing; patching the
4:3 constant only scales Y (Vert-).
tools/recomp_ee.py now has HOOKS: functions that start with ee_hook(addr)
(runtime/main.c). With bmx2.ini widescreen = 1 (launcher Video tab) the hook
on 11dfd0 multiplies x by 0.75 (Hor+: same height, 4/3 wider view) and the
picture is presented at 16:9 (auto window 1280x720). Checked in Woodward:
same subject size, more scene at both sides, nothing missing at the edges.
The 2D HUD and menus are stretched (not corrected). Changing recomp_ee.py
changes the launcher's regen key, so installs regenerate gen/ once.

Culling at the 16:9 sides (fixed 2026-11-21, user: walls, windows, doors
popping in and out and going light/dark in Woodward, gone with widescreen
off). fn 1017e0 (camera update) calls fn 101570 (projection, uses cam+68/72)
then fn 101068, the view frustum builder: tan x = tan(fov/2) from the FOV
angle cam+56 (fn 127940 = the game's tan of a 16-bit angle), focal
cam+1096 = (w/2)/tan x (w, h = cam+24/+28), tan y = (h/2)/focal; it writes
cam-space planes at +608 (6, count +592), 8 corners at +704 (x = +-near or
far * tan x), then world planes / corners (+848, +944). It never sees the
aspect hook, so the cull volume stayed 4:3. HOOKS now include 0x101068 and a
hook returning nonzero skips the body: with widescreen, ee_hook runs the
builder itself with a FOV whose tan is 4/3 wider and h scaled by
tan / tan_wide (tan y unchanged), then restores cam+56, cam+28 and the
original focal cam+1096 (read by fn 101570 and copied to the draw state at
0x1fa600 + 704). Checked: A/B at the same frame differs only in the right
1/8 of the picture, where the old build left a ground piece out; a 12000
frame widescreen crawl ran clean. GS_SHOT_FROM / GS_SHOT_TO=<frame> limit
GS_SHOT to a frame range.

## Anti-aliasing: area-filter present (2026-11-21)
MSAA was not added: the shadow volumes count layers with exact per-pixel
wrap (COLCLAMP 0 + FBMSK merge), which a multisample resolve would average,
and every target is also sampled as a texture and read back to GS memory.
Instead the present pass (smooth filter) now averages every source texel a
window pixel covers (pfs_src in gs_gl.c: footprint from derivatives, up to
4x4 bilinear taps), so scale 2-4 is real supersampling; enlarging is one
bilinear tap as before. Checked at scale 4 in a 640x480 window: smoother
edges (A/B with GS_PRESENT_BILINEAR=1). GS_SHOT_WINDOW=1 also saves the
presented window with GS_SHOT. Real time at scale 4 + widescreen: worst frame
17.2 ms, 0 underruns.

## Stutter under CPU load, graphics thread speed-ups (2026-11-22)
User: major stutter at scale 4 + widescreen in Woodward, while other heavy
programs ran (another game, many Dave Mirra 1 runs, YouTube). Findings:
- Not the GPU (GPU_TIME ~1 ms a frame) and not the cull fix. The graphics
  thread's CPU work (VIF1 unpack + VU1 + GS) is ~3 ms a frame idle; when other
  programs share the cores (SMT) it runs ~35% slower with spikes over 16.7 ms,
  the EE then waits for frames ("waits for frames" in the gst line) and audio
  underruns. Bimodal per run on a busy PC; never with nothing else running.
- No effect: swap interval 0, pinning EE / graphics threads to separate cores,
  disabling power throttling, a 1 ms timer thread, above-normal process
  priority (1139 vs 1175-1343 slow frames under a 16-thread load).
- Speed-ups (identical frames, VU_CHECK 0 mismatches over 9.6M runs):
  vif.c unpack_bulk decodes whole UNPACK elements from the transfer and
  stores them directly when there is no mask/mode/fill (was a byte at a time);
  XGKICK sends its packet in one gif_transfer per contiguous run; VU_PAIR no
  longer counts pairs or zeroes vi[0] (nothing writes it); recomp_vu.py emits
  VU_PAIR_PLAIN (no delay-slot / E-bit bookkeeping) for pairs that are no
  branch, no E bit and do not follow one (1072 of 1388). Turbo benchmark of
  the ride (min of 3): 3.14 -> 2.46 ms graphics-thread work per frame. Real
  time under a 16-thread load: slow frames 1128-1281 -> 750-782, audio
  underruns 750-947 -> 330-354. Not helping: -O3, -march=x86-64-v3, a
  branch-free fx() (slower).
- Debug: GS_FRAME_TIMES=1 logs GPU time (timer queries), graphics thread busy
  time, swap waits, and its work per frame by command kind at exit.
- Second round: recompiled VU1 chunks run with v = &VU[1] constant and vu.c
  reaches the register files through VFP/VIP/ACCP/QP/IP/MEMP, which fold to
  the VU1 globals there (~1%). CLUT loads cache the entries read per source
  (cbp, cpsm, csm, size, TEXCLUT) until gsgl_vram_gen of the page changes, and
  rehash the CLUT only when an entry changed (no measurable gain; frames the
  same). Skipping gsgl_flush in gsgl_sync_vram when no dirty target overlaps
  changed the picture and was reverted. GS_FRAME_TIMES also prints graphics
  thread Mcycles per frame (QueryThreadCycleTime, from frame 6500): ~34.4 at
  the end. Under a 16-thread load: slow frames 988-1260 (old) -> 557, audio
  underruns 873-941 -> 378.
- Two graphics threads (gsthread.c): a VU stage (VIF1 + VU1) and a GS stage
  (gs.c + OpenGL), linked by a second ring. On the VU stage gs.c
  gif_transfer forwards (g_on_vu_stage, gst2_gif); path 3 data and PRESENT
  pass through in queue order. gst_sync and gst_busy cover both rings; the GS
  stage signals the EE after presents and commands. GS_SPLIT=0 = one thread
  as before; PROF_GS=1/2 profiles the VU / GS stage. Turbo ride: 8.44 ->
  5.53 ms wall per frame (min of 4); frames identical, VU_CHECK clean,
  14000-frame crawl and a Multiplayer crawl clean. Real time under a
  16-thread load (same build, GS_SPLIT=0 vs on): slow frames 508-530 ->
  190-299, audio underruns 55-58 -> 12-45.
- Review fixes (2026-11-22): the frustum hook saves the whole ee state at
  entry and puts it back before the builder runs and on the odd-FOV bail
  path (game_tan changed a0, so a bail used to run the builder on a garbage
  pointer). recomp_vu.py emits no plain pairs if any branch sits in a branch
  delay slot (none in the current snapshot). The CLUT cache covers CSM1 only
  (a CSM2 row may lie outside the page whose generation is checked). Ring
  sleep / wait handshakes use seq_cst fences; the GS stage wakes the EE only
  when its ring drains (and after each present).
- Known deviation, unchanged: an UNPACK whose last word has padding bytes
  decodes elements from them too (S-8 num 5 writes 8 quadwords), in both
  the byte and bulk paths; hardware writes exactly num. Not fixed: changing
  it changes output and needs a hardware reference.
- Test runs must set `gamepad = 0`: the user's gamepad fed input into scripted
  runs (wrong menu path, frames differ) and could get vibration from them.
- Left: VU programs 13 and 4 (vertex transforms) are ~27% of the thread; the
  rest of the per-pair cost is memory traffic through vu_t pointers (vf, acc,
  q_wait) and fx clamps on every lane.
- Third round (2026-11-22), the VU stage was the bottleneck (GS stage ~45%
  idle in ring_next):
  - vu.c upper ops work on 4 lanes in SSE (fx4: the clamp without branches;
    MAXPS/MINPS are exactly S > T ? S : T). Checked bit-exact against the old
    per-lane code on 4M random words and registers (denormals, inf, NaN).
  - recomp_vu.py clamp_analysis: a forward dataflow of which VF lanes hold
    clamped values; where all 4 lanes of fs / ft are clamped, upper() skips
    fx4 (CL argument). Pairs entered from outside the model (set U: recorded
    run entries, BAL/JALR return points, pairs after a JR delay slot, pairs no
    edge reaches) start unclamped; every pair keeps its p -> p+8 edge; a
    branch in a delay slot turns the skip off. A run starting outside U is
    interpreted (vu_rec_new_entry logs it: record it with VU_RECORD). JR/JALR
    targets are not known statically (vi15 is also reloaded with ILW), so
    every JR/JALR delay slot is VU_PAIR_JRG: a taken JR to a pair outside U
    runs in the interpreter (none in the ride or the crawls).
  - Recompiled chunks keep the Q/P countdowns, status, MAC and P in a local
    vu_t (VU_REC_ENTER / VU_REC_LEAVE) and the VF registers they name in a
    local array (VU_REC_LOCAL_VF), copied back at every exit. VUSEL now tests
    vu_t.rf1.
  - vif.c unpack_bulk: one loop per format with the VIF fields in locals
    (-fno-strict-aliasing made every VU memory store reload them); masked and
    add-mode unpacks take it too. The EE's scan VIF1 only moves addr / cycle
    (decodes only for add mode 2, to keep ROW).
  - Turbo ride, process on one logical CPU per core (start /affinity 5555;
    without it the run-to-run spread is ~30%), median of 4: VU stage work
    1.82 -> 1.21 ms per frame, wall 6.25 -> 4.52 ms. Frames identical,
    VU_CHECK 0 mismatches. Once in about 40 ride runs (an early clamp-skip
    build) the game took another path (fewer VU runs, other key-ons, other
    poll skip counts) with no error in the log; it did not come back in the
    next 30 runs of that and later builds. Cause not known.
- GS stage round (2026-11-22), same benchmark, median of 4: GS stage work
  0.855 -> 0.73 ms per frame. draw_prim keeps the decoded gs_draw_state per
  class until st_gen moves (every register write that is not vertex data:
  RGBAQ ST UV XYZ* FOG; and every CLUT change), and tells gsgl_draw when the
  state is the one it passed last time, so the 292-byte memcmp is skipped.
  clut_load skips the 256-entry compare when the cached CSM1 source was the
  last thing applied at the same CSA (clut_ver). fu_count (GS_FEATURES stats)
  only runs when they are reported. The texture cache looks up a hint by key
  hash before its 512-entry scan. Frames identical; crawl screenshots too.
- In turbo the wall time is the whole pipeline's: the EE may be at most 2
  frames ahead of the GS stage (gst_present), so the EE, VU and GS stages
  all wait part of the time and any stage's speed-up shows.

## Next step (recommended, 2026-11-22)
1. Playtest further; add missing code from any message box. Every level now
   loads and rides in scripted crawls (see "Levels and cheats").
2. Speed is good enough (user stopped optimizing at v0.1.5: each graphics
   stage, VU 1.21 ms and GS 0.73 ms per frame, needs under 8% of a 60 fps
   frame; the EE thread was not measured alone; user: smooth, no stutter).
   If stutter under load comes back, buffering (a third frame in flight, a
   deeper audio buffer) is expected to help more than compute (not tested).
   Otherwise the VU stage is the limit (VU1 programs ~57%, VIF ~20% of it);
   the last GS-stage profile (PROF_GS=2, after the state cache) had
   to_vertex 7%, clut_load 6%, texture_from_memory 6%, vertex_kick 5% of
   its samples, about 47% of them waiting (ring_next, ntdll).

## Codex leftovers (2026-12-10)
Five more findings of the Codex review, each tested against the old code with a
simulated fault (scratch copies of pad.c, menu.c, spu2.c and kernel.c):
- Pause chord: pad_menu_buttons merges both pads, so it sets PAD_MENU_CHORD only
  when one pad holds Back and Start itself.
- Player 2 stays plugged in while its slot is kept: one missed read gives neutral
  input for that frame (as player 1), three in a row still unplug it.
- A refused SDL rumble call reaches pad.c, which tries again once a second, also
  in the pause menu. Not tested with a real pad that refuses.
  Linux: SDL 2.0.20 remembers a refused value, so the retried stop never reaches
  the pad there (newer SDL2 and SDL3 do not).
- waveOut: a refused buffer stays free and its sound stays in the ring. After a
  second of refusals the output is closed and opened again, once a second. Old
  sound is cut to 2 buffers on return. Tested: 3.5 s of refusals, then sound again.
- DeleteThread frees the host fiber (the game deletes thread 4 after each boot
  movie: 32 MB of address space each). Not while running on it (idle after
  ExitThread): that one still leaks.
Left alone: cdvdman read errors (the game gets zeros and no error; what it does
with one is unknown), and the launcher ones (two setups in one folder, a moved
tag, Linux update-launcher, the watcher not starting), the 5th controller, the F9
palette variants. sprite_edges skipping a batch by its first triangle happens in
rides; the sample logged used nearest filtering, so no line is expected.

## In-game menu: new look (2026-12-27)
The menu fills the window over the dimmed picture: section signs at the left
(Game, Display, Sound, Controls, Help), the section's rows, a panel that explains
the chosen row, key or pad names at the bottom (whichever was used last). Ported
from Tenchu's and WRC's menu; the settings, the log rows and the pause itself are
unchanged. Where the older section below differs, this one is right.
- menu_size: the window's size, 1440 lines at most (a taller window: scaled up).
  All places are in units of a 720-line picture (layout()).
- Shapes are drawn in menu.c. Letters: each line goes white on black into a small
  bitmap (ink(): GDI, or font_text in font_posix.c), which is blended as coverage.
  Line breaks and "..." are our own (para, text), so Linux looks the same.
- Up and Down go round inside a section; only Back leaves the rows. Left on Resume
  goes to the signs (on_rail) too. Esc or Circle goes back one level: rows, signs, game (at
  once from Resume); Back+Start or F1 closes the menu from anywhere. Q/E or L1/R1 change the section, Delete or
  Triangle sets the row's default.
- Mouse: menu_on_mouse (window procedure, SDL pump) queues it like a key;
  mouse_act turns it into one. Left click = next value, on the drawn "<" or with
  the right button = the value before; on the volume bar = that volume. The click
  that brings the window to the front chooses nothing (Windows).
- MENU_TEST also takes clear, prev, next, close, m<x>x<y> (mouse), c<x>x<y> (click),
  r<x>x<y> (right click). MENU_DUMP=<file.ppm> writes each picture.
- Open: on Android the touch buttons lie over the menu; look at it on a phone
  before the next Android release.

## In-game menu (2026-11-22)
Esc, or Back+Start on a gamepad, pauses the game and shows a menu over the
picture: Resume; Display (widescreen, picture shape, filter, fullscreen,
vsync, 3D resolution 1-4x); Sound (volume); Controls (gamepad, vibration,
player 2 pad); Exit game (press twice).
- runtime/menu.c. menu_vsync (kernel.c, each vblank after gs_vsync, before
  pad_vsync) runs the menu loop on the EE thread, so the game is paused: it
  pumps window messages, presents the last frame again (gs_present_again),
  sleeps 16 ms. The overlay is a GDI bitmap (menu_render, Segoe UI) that the
  presenting thread uploads when menu_version changes and draws with blending
  in present_rect_ (gs_gl.c menu_overlay), before the window shot.
- Keys reach it through the window procedure (menu_on_key; Esc opens it);
  pads are polled (pad_menu_buttons: the player slots, slot 0 also with
  gamepad = 0 while the menu is open). The motors stop while paused. On
  close, buttons and sticks still held are held back from the game until
  each is let go (pad.c pad_vsync; before 2027-01-01 a 1.5 s wait).
- Applied at once: g_cfg fields (widescreen, stretch, smooth, gamepad,
  rumble, pad2 are read live), fullscreen through set_fullscreen, vsync
  through choose_vsync (now reads g_cfg.vsync each time), volume through
  g_spu_volume (spu2.c), 3D resolution through apply_scale on the presenting
  thread: every target is written back to GS memory and freed, depth buffers
  too; they return at the new scale as the game draws.
- Settings changed in the menu are written into bmx2.ini on close, on Exit
  game and when the window is closed with the menu open (menu_save_pending ->
  config_save): the whole file is read, each `key = value` line of a changed
  key is replaced in place (line endings, comments, long lines kept), missing
  keys are appended, via bmx2.ini.new (flushed to disk, then MoveFileEx
  write-through); on an error, or a file with NUL bytes (UTF-16), the file
  stays. Only if a bmx2.ini was read at start-up. A failed write keeps the
  settings pending (menu.c dirty[]): the next menu close or the exit tries again.
- Widescreen: a camera takes the aspect when it is made (hook 11dfd0, a0 =
  cam; callers fn 100ad0, 11dc98, 16cd40). The hook records per camera the
  setting it was made with (cam_ws: 32 cameras, the least recently used is
  replaced, so cameras drawn every frame stay). The frustum hook (fn 101068,
  every frame) uses its camera's value and sets g_ws_active, which the
  picture shape follows (ws_active()); a camera the table does not know uses
  the current setting for its frustum and leaves the picture shape alone. The
  menu shows "next race" until the drawn camera has the new value (checked
  mid-ride: the picture keeps the camera's 16:9).
- Not in --turbo runs (g_turbo_cli; frame_limit = 0 keeps the menu) or
  without a window. Esc auto-repeat is ignored; the pause is not timed as a
  frame (g_pace_restart) nor counted as a present gap. Pads: outside the
  menu only player slots pad_vsync found are read (the empty-slot probe stays
  in pad_vsync); while paused every player slot is read, and a slot whose
  read failed waits a second (waiting flag, so the 49.7-day tick wrap cannot
  block it). Known nit: the waiting flag is cleared only by a good read, so it
  can outlive a menu session; that matters only with weeks of uptime between
  two openings. Audio is silent while paused (spu2 underruns are not counted
  then); pace() restarts its schedule after it.
- MENU_TEST=<frame>:<keys> (up down left right ok back) opens it in a
  scripted run and feeds one key every 4 passes; GS_SHOT_WINDOW=1 shoots the
  window with the overlay. Tested: 2x->3x, 4x->2x, widescreen, volume,
  gamepad, ini rewrite, exit.

## Skip intro movies (2026-11-21)
bmx2.ini skip_intro = 1 (launcher Gameplay tab, off by default). The boot
movies are ACCLAIM.PSS (frame 140), ZINTRO.PSS (266) and INTRO.PSS (394);
the game ends each one when Start is pressed, after about 2 s for the two
logos. iop.c reports every .PSS open (ZCDDVD sid 0x45 fn 3/4) to pad.c, ipu.c
keeps the frame of the newest IPU command; while a boot movie is open and the
IPU decoded within 10 frames, pad.c pulses player 1's Start (4 frames down, 4
up). Intro mode ends when another movie opens or 30 frames after INTRO.PSS
stops decoding, so Cool Stuff movies and the menus get no presses. Main menu
at frame ~600 instead of ~2000+. Only decodes after the movie's open count
(v0.1.3 review): the previous movie's last decode can no longer end intro
mode before INTRO.PSS shows its first picture. Failing the .PSS open (--no-movies) is still
not a skip: the game then calls a null method.

## v0.1.3 review follow-ups (2026-11-21)
- Vibration: a value is remembered only when XInputSetState succeeds. A
  failed send (a wireless blip) marks the slot unknown (0xffff, never a game
  value), so the next value, a stop included, is retried once a second. A slot
  whose reads miss 3 times is unknown and not sent to until a read finds a pad
  again; then it gets the game's current value. No pad = no XInput sends.
- build.sh also rebuilds runtime/ objects older than runtime/config.h or
  runtime/gs.h; gen/ includes neither (adding a
  bmx2_cfg field used to leave gs_gl.o/main.o with old offsets in dev builds;
  the launcher's build already hashes every header).
- iop.c: one ZCDDVD open check feeds skip_intro and --no-movies.
- Exit stop: no race. WM_CLOSE is dispatched by gsgl_pump from gs_vsync
  (kernel.c vblank), on the EE thread, just before pad_vsync; exit() runs the
  atexit rumble_stop_all on that thread, so no rumble_send can follow it. Not
  covered: a crash, a killed process, and the GS worker's fatal exit(6)
  (gsthread.c), which runs the stop on its own thread while the EE thread goes on.
- Multiplayer re-crawled after the pad protocol change (all 14 games, both
  players scripted, player 2 pad opened on port 1): every game rides, name
  entry and result menus show, exit 0, no missing code, 0 VU1 mismatches.
