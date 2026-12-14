"""Reference pictures and a frame-time gate for the ProQuest test route.

  (every command also takes --image <disc image>; by default the one the game looks for beside --disc)
  python -I tools/golden.py record [--disc ../disc] [--golden ../work/golden]
      Runs the route (turbo, no window, 1x) and stores its pictures and their hashes.
  python -I tools/golden.py check  [--disc ../disc] [--golden ../work/golden]
      Runs it again and compares: exit 0 when every picture is the same, 1 when not
      (with how many pixels differ), 2 when the run itself failed.
  python -I tools/golden.py gate   [--disc ../disc] [--scale 4] [--p99 16.7] [--over17 20]
      A real-time run with a window: fails (exit 1) when the 99th-percentile frame time or
      the number of frames over 17 ms is above the limit. --log FILE checks a log instead.

Run from bmx2recomp/. Everything goes under ../work (not in git: the pictures are game output);
--golden must be inside it. The route runs on a scratch copy of the disc folder (work/golden-disc:
the game's files copied, only the read-only ASSETS folder linked), with its own empty memory card
and bmx2.ini, so the real disc folder's saves and settings are never touched. A run is stopped after
15 minutes or when what it wrote passes 2 GB, and must reach its frame limit.
Exit codes: 0 passed, 1 pictures differ / gate failed, 2 the run itself failed."""
import argparse, hashlib, json, os, re, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
PROJ = os.path.dirname(HERE)                       # bmx2recomp/
WORK = os.path.join(os.path.dirname(PROJ), "work")
EXE = os.path.join(PROJ, "build", "bmx2.exe" if os.name == "nt" else "bmx2")
# the route: start, the main menu into ProQuest, a rider, a level; the pictures from 7700 on are the ride
PAD_SCRIPT = ("1000:start,1008:-,2600:x,2606:-,3000:x,3006:-,3400:x,3406:-,4000:x,4006:-,4400:x,4406:-,"
              "4800:x,4806:-,5200:x,5206:-,5600:x,5606:-,7000:x,7006:-,7300:x,7306:-,7600:x,7606:-,7900:up,9000:-")
FRAMES, SHOT_FROM, SHOT_TO, SHOT_EVERY = 8400, 7700, 8400, 100
LIMIT_S, LIMIT_BYTES = 900, 2 << 30
# the scratch disc: the game's files are copied (small; a copy, not a hard link, so nothing the game
# writes reaches the real folder), skipping what the game writes; ASSETS (large, only read) is linked
SKIP = {"bmx2.ini", "bmx2.ini.new", "missing_entries.txt", "trace.txt"}   # compared in lower case
LINKED_DIRS = {"assets"}
# every variable the game reads (getenv in runtime/), dropped from a test run: some write files anywhere
# (EE_DUMP, IPU_DUMP, VU_DUMP, SPU_WAV, GS_SHOT, PROF ...), the rest change what is drawn or timed. Kept:
# what any program needs, and VU_CHECK (a developer's own check, reported as mismatches).
DROP_ENV = ("BMX2_VERSION", "BMX2_WATCH_PID", "EE_COUNT", "EE_DUMP", "EE_DUMP_DIR", "EE_DUMP_EVERY", "EE_POKE",
            "EE_WATCH", "FF_SCRIPT", "FT_FROM", "GS_ASYNC_TEX_SYNC", "GS_DUMP_KEY", "GS_FBFETCH", "GS_FEATURES",
            "GS_FRAME_TIMES", "GS_FRAMES_AHEAD", "GS_NO_TEXCACHE", "GS_NO_WRAP", "GS_PRESENT_BILINEAR",
            "GS_PRIMARY_MONITOR", "GS_SHOT", "GS_SHOT_EVERY", "GS_SHOT_FROM", "GS_SHOT_TARGET", "GS_SHOT_TO",
            "GS_SHOT_WINDOW", "GS_SPLIT", "GS_SYNC_PER_FRAME", "GS_THREAD", "IPU_DUMP", "IPU_DUMP_EVERY",
            "LOG_GS_FROM", "LOG_GS_LEVEL", "MENU_TEST", "NO_VSYNC", "PAD_RUMBLE_TEST", "PAD_SCRIPT", "PAD_UNPLUG_TEST",
            "PAD2_SCRIPT", "PRESENT_LOG_ALL", "PROF", "PROF_FROM", "PROF_GS", "RECOMP_DISCOVER", "RECOMPLAUNCHER_MODE",
            "SPU_VOLUME", "SPU_WAV", "VU_DUMP", "VU_DUMP_AT", "VU_INTERP", "VU_RECORD", "ZAUDIO_HLE")
RUN_DIRS = ("golden-disc", "golden-run", "golden-check", "golden-gate")   # the tool's own folders in work/


def link_dir(src, dst):
    if os.name == "nt":
        import _winapi
        _winapi.CreateJunction(src, dst)
    else:
        os.symlink(src, dst, target_is_directory=True)


def is_link(p):
    """a symlink, or on Windows a junction (any reparse point): removed itself, never followed"""
    if os.path.islink(p):
        return True
    try:
        return bool(os.lstat(p).st_file_attributes & 0x400)   # FILE_ATTRIBUTE_REPARSE_POINT
    except (AttributeError, OSError):
        return False


def remove_link(p):
    if os.name == "nt" and os.path.isdir(p):
        os.rmdir(p)          # a junction: removes the link, not the folder it points to
    else:
        os.unlink(p)


def inside(child, parent):
    child, parent = os.path.realpath(child), os.path.realpath(parent)
    return os.path.normcase(child) == os.path.normcase(parent) or \
        os.path.normcase(child).startswith(os.path.normcase(parent) + os.sep)


def clear_dir(d):
    """empties d without ever following a link out of it"""
    if is_link(d):
        remove_link(d)
        return
    if not os.path.isdir(d):
        return
    for n in os.listdir(d):
        p = os.path.join(d, n)
        if is_link(p):
            remove_link(p)
        elif os.path.isdir(p):
            clear_dir(p); os.rmdir(p)
        else:
            os.remove(p)


def scratch_disc(src):
    """work/golden-disc: the disc folder's files copied, ASSETS linked (junction / symlink); a fresh
    memory card and bmx2.ini every run. The real disc folder is only read."""
    src = os.path.abspath(src)
    if not os.path.isfile(os.path.join(src, "SLUS_201.59")):
        sys.exit("%s has no SLUS_201.59: give the extracted disc folder with --disc" % src)
    d = os.path.join(WORK, "golden-disc")
    if inside(d, src) or inside(src, d):
        sys.exit("the scratch disc %s and --disc %s overlap" % (d, src))
    clear_dir(d)
    if os.path.isdir(d):
        os.rmdir(d)
    os.makedirs(d)
    for n in os.listdir(src):
        s, t, low = os.path.join(src, n), os.path.join(d, n), n.lower()
        if low in SKIP:
            continue
        if os.path.isdir(s):
            if low in LINKED_DIRS:
                link_dir(s, t)
            continue   # memcard, crashes, screenshots and anything else the game writes: not taken
        shutil.copy2(s, t)
    os.makedirs(os.path.join(d, "memcard"), exist_ok=True)
    with open(os.path.join(d, "bmx2.ini"), "w", newline="\r\n") as f:
        f.write("pad1 = keyboard\npad2 = off\nvolume = 0\n")   # no gamepad (a connected one would disturb the route)
    return d


def folder_bytes(d):
    """bytes in d, never counting through a link (ASSETS is the real disc's)"""
    n = 0
    try:
        names = os.listdir(d)
    except OSError:
        return 0
    for name in names:
        p = os.path.join(d, name)
        if is_link(p):
            continue
        if os.path.isdir(p):
            n += folder_bytes(p)
        else:
            try:
                n += os.path.getsize(p)
            except OSError:
                pass
    return n


IMAGE = None   # the disc image (--image), set in main


def default_image(disc):
    """the game's own default: "../Dave Mirra Freestyle BMX 2 (USA)/SLUS-20159 (1.00).bin" beside the disc folder"""
    return os.path.join(os.path.dirname(os.path.abspath(disc)), "Dave Mirra Freestyle BMX 2 (USA)", "SLUS-20159 (1.00).bin")


def run_route(disc, out, turbo, window, scale, frames=FRAMES, shots=True):
    """runs the route; returns the log text. out: a fresh folder for the log and the pictures."""
    if not os.path.isfile(EXE):
        fail_run("no %s: build the game first (sh build.sh)" % EXE)
    clear_dir(out)
    os.makedirs(os.path.join(out, "shots"))
    env = {k: v for k, v in os.environ.items() if k.upper() not in DROP_ENV}
    env.update(PAD_SCRIPT=PAD_SCRIPT, SPU_VOLUME="0")
    if shots:
        env.update(GS_SHOT=os.path.join(out, "shots"), GS_SHOT_EVERY=str(SHOT_EVERY),
                   GS_SHOT_FROM=str(SHOT_FROM), GS_SHOT_TO=str(SHOT_TO))
    args = [EXE, "--frames", str(frames), "--scale", str(scale), "--image", IMAGE]
    if turbo:
        args.append("--turbo")
    if not window:
        args.append("--no-window")
    args.append(disc)
    log_path = os.path.join(out, "log.txt")
    with open(log_path, "wb") as log:
        p = subprocess.Popen(args, cwd=out, env=env, stdout=log, stderr=subprocess.STDOUT)
        t0 = time.time()
        why = None
        while p.poll() is None:
            time.sleep(2)
            # what the run wrote: its own folder and the scratch disc it runs in (not the linked ASSETS)
            why = ("took over %d s" % LIMIT_S if time.time() - t0 > LIMIT_S else
                   "wrote over 2 GB" if folder_bytes(out) + folder_bytes(disc) > LIMIT_BYTES else None)
            if why:
                p.kill(); p.wait()
                break
    if not why and folder_bytes(out) + folder_bytes(disc) > LIMIT_BYTES:
        why = "wrote over 2 GB"
    if why:
        fail_run("the run %s: stopped" % why)
    with open(log_path, encoding="utf-8", errors="replace") as f:
        text = f.read()
    if p.returncode != 0:
        fail_run("the game ended with code %s; see %s" % (p.returncode, log_path))
    if "frame limit reached" not in text:   # closed early (a window closed by hand ends with code 0 too)
        fail_run("the run ended before its frame limit; see %s" % log_path)
    return text


def fail_run(msg):
    """the run itself failed: exit 2 (1 means the pictures or the gate failed)"""
    sys.stderr.write(msg + "\n")
    sys.exit(2)


def pictures(d):
    sd = os.path.join(d, "shots")
    return {n: hashlib.sha1(open(os.path.join(sd, n), "rb").read()).hexdigest()
            for n in sorted(os.listdir(sd)) if n.endswith(".ppm")}


def read_ppm(p):
    with open(p, "rb") as f:
        data = f.read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+(\d+)\s", data)
    if not m:
        return None
    return int(m.group(1)), int(m.group(2)), data[m.end():]


def pixel_diff(a, b):
    """(differing pixels, all pixels, largest channel difference), or None if the sizes differ"""
    pa, pb = read_ppm(a), read_ppm(b)
    if not pa or not pb or pa[:2] != pb[:2]:
        return None
    da, db, n, worst = pa[2], pb[2], 0, 0
    for i in range(0, min(len(da), len(db)) - 2, 3):
        if da[i:i + 3] != db[i:i + 3]:
            n += 1
            worst = max(worst, abs(da[i] - db[i]), abs(da[i + 1] - db[i + 1]), abs(da[i + 2] - db[i + 2]))
    return n, pa[0] * pa[1], worst


def log_problems(text):
    bad = [l for l in text.splitlines() if re.search(r"missing code|not recompiled|crash:", l)]
    m = re.search(r"vu: .* (\d+) mismatches", text)
    if m and int(m.group(1)):
        bad.append(m.group(0))
    return bad


N_PICTURES = (SHOT_TO - SHOT_FROM) // SHOT_EVERY   # 7700 .. 8300: the run ends at frame 8400


def golden_dir(p, disc):
    """--golden: inside work/, a folder of its own (never the disc folder or one around it)"""
    p = os.path.abspath(p)
    if not inside(p, WORK) or os.path.normcase(os.path.realpath(p)) == os.path.normcase(os.path.realpath(WORK)):
        sys.exit("--golden must be a folder inside %s" % WORK)
    if inside(p, disc) or inside(disc, p):
        sys.exit("--golden %s and --disc %s overlap" % (p, disc))
    for r in RUN_DIRS:   # the runs clear these: a reference in or around one would be deleted
        rd = os.path.join(WORK, r)
        if inside(p, rd) or inside(rd, p):
            sys.exit("--golden %s overlaps the tool's own folder %s" % (p, rd))
    if is_link(p):
        sys.exit("--golden %s is a link: give a plain folder" % p)
    return p


def cmd_record(a):
    golden = golden_dir(a.golden, os.path.abspath(a.disc))
    if os.path.isdir(golden) and os.listdir(golden) and not os.path.isfile(os.path.join(golden, "golden.json")):
        sys.exit("%s holds other files (no golden.json): not replacing it" % golden)
    disc = scratch_disc(a.disc)
    tmp = os.path.join(WORK, "golden-run")
    text = run_route(disc, tmp, turbo=True, window=False, scale=1)
    bad = log_problems(text)
    if bad:
        fail_run("not recorded: the run reported\n  " + "\n  ".join(bad))
    pics = pictures(tmp)
    if len(pics) != N_PICTURES:
        fail_run("not recorded: the run made %d pictures, not %d (see %s)" % (len(pics), N_PICTURES, os.path.join(tmp, "log.txt")))
    clear_dir(golden)
    if os.path.isdir(golden):
        os.rmdir(golden)
    shutil.copytree(os.path.join(tmp, "shots"), golden)
    with open(os.path.join(golden, "golden.json"), "w") as f:
        json.dump({"pictures": pics, "recorded": time.strftime("%Y-%m-%d %H:%M:%S"),
                   "exe_sha1": hashlib.sha1(open(EXE, "rb").read()).hexdigest()}, f, indent=1)
    print("recorded %d pictures in %s" % (len(pics), golden))


def cmd_check(a):
    golden = golden_dir(a.golden, os.path.abspath(a.disc))
    man = os.path.join(golden, "golden.json")
    if not os.path.isfile(man):
        sys.exit("no %s: run 'record' first" % man)
    want = json.load(open(man)).get("pictures", {})
    if len(want) != N_PICTURES:
        sys.exit("%s lists %d pictures, not %d: record it again" % (man, len(want), N_PICTURES))
    for n, h in want.items():   # the reference itself must be whole
        p = os.path.join(golden, n)
        if not os.path.isfile(p) or hashlib.sha1(open(p, "rb").read()).hexdigest() != h:
            sys.exit("the reference picture %s is missing or changed: record it again" % p)
    disc = scratch_disc(a.disc)
    out = os.path.join(WORK, "golden-check")
    text = run_route(disc, out, turbo=True, window=False, scale=1)
    bad = log_problems(text)
    if bad:
        fail_run("the run reported\n  " + "\n  ".join(bad))
    got = pictures(out)
    fails = []
    for n, h in want.items():
        if n not in got:
            fails.append("%s: missing in this run" % n)
        elif got[n] != h:
            d = pixel_diff(os.path.join(golden, n), os.path.join(out, "shots", n))
            fails.append("%s: differs (%s)" % (n, "size changed" if d is None else
                         "%d of %d pixels, largest difference %d" % d))
    for n in got:
        if n not in want:
            fails.append("%s: not in the reference" % n)
    if fails:
        print("CHECK FAILED (%d):\n  %s\nthis run: %s" % (len(fails), "\n  ".join(fails), out))
        sys.exit(1)
    print("check passed: %d pictures the same as the reference" % len(want))


def frames_line(text):
    m = re.search(r"^frames: (\d+) timed, (\d+) over 17 ms.*?99th percentile ([0-9.]+) ms", text, re.M)
    if not m:   # "100 ms or more": only a lower bound, so no limit can pass it
        m2 = re.search(r"^frames: (\d+) timed, (\d+) over 17 ms.*?99th percentile 100 ms or more", text, re.M)
        return (int(m2.group(1)), int(m2.group(2)), float("inf")) if m2 else None
    return int(m.group(1)), int(m.group(2)), float(m.group(3))


def cmd_gate(a):
    if a.log:
        text = open(a.log, encoding="utf-8", errors="replace").read()
        if "frame limit reached" not in text:
            fail_run("%s: the run did not reach its frame limit" % a.log)
        # gs_gl.c choose_vsync writes one of these three in every run with a window (any refresh rate)
        paced = r"^gs: (frames paced by vsync|vsync off, timer pacing|vsync on, each frame held to the next refresh)"
        if "(--turbo)" in text or not re.search(paced, text, re.M):
            fail_run("%s: not a real-time run with a window (turbo, or no picture): its timing proves nothing" % a.log)
    else:
        disc = scratch_disc(a.disc)
        text = run_route(disc, os.path.join(WORK, "golden-gate"), turbo=False, window=True, scale=a.scale, shots=False)
    r = frames_line(text)
    if not r:
        sys.exit("no frames: line with a 99th percentile in the log")
    n, over, p99 = r
    ok = p99 <= a.p99 and over <= a.over17
    print("%s: %d frames, %d over 17 ms (limit %d), 99th percentile %.1f ms (limit %.1f)"
          % ("gate passed" if ok else "GATE FAILED", n, over, a.over17, p99, a.p99))
    sys.exit(0 if ok else 1)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name in ("record", "check", "gate"):
        s = sub.add_parser(name)
        s.add_argument("--disc", default=os.path.join(os.path.dirname(PROJ), "disc"))
        s.add_argument("--image", help="the disc image (default: the one the game looks for beside --disc)")
        if name != "gate":
            s.add_argument("--golden", default=os.path.join(WORK, "golden"))
        else:
            s.add_argument("--scale", default="4")
            s.add_argument("--p99", type=float, default=16.7)
            s.add_argument("--over17", type=int, default=20)
            s.add_argument("--log")
    a = ap.parse_args()
    global IMAGE
    IMAGE = os.path.abspath(a.image or default_image(a.disc))
    if not os.path.isfile(IMAGE) and not (a.cmd == "gate" and a.log):
        fail_run("no disc image at %s: give it with --image" % IMAGE)
    {"record": cmd_record, "check": cmd_check, "gate": cmd_gate}[a.cmd](a)


if __name__ == "__main__":
    main()
