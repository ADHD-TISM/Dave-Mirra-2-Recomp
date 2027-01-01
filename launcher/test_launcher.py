"""Offline checks for the launcher's download/unpack helpers (no network).

    python -I launcher/test_launcher.py
"""
import contextlib
import importlib.util
import io
import os
import shutil
import sys
import tarfile
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("bmx2launcher", os.path.join(HERE, "bmx2launcher.py"))
bl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bl)


def windows_flow(test):
    """Runs the test with the launcher's Windows paths (downloaded compiler and Python, resources), on any system."""
    def run(d):
        old, bl.WIN = bl.WIN, True
        try:
            test(d)
        finally:
            bl.WIN = old
    run.__name__ = test.__name__
    return run


@contextlib.contextmanager
def linux_flow():
    """The launcher's Linux paths (system compiler, SDL2), on any system."""
    old, bl.WIN = bl.WIN, False
    try:
        yield
    finally:
        bl.WIN = old


def check(cond, what):
    """assert that survives python -O"""
    if not cond:
        raise AssertionError(what)


def expect_fail(fn, text):
    try:
        fn()
    except bl.Fail as e:
        check(text in str(e), "Fail text %r lacks %r" % (str(e), text))
    else:
        raise AssertionError("no Fail (wanted %r)" % text)


def files_under(d):
    return sorted(os.path.relpath(os.path.join(r, f), d).replace(os.sep, "/") for r, _, fs in os.walk(d) for f in fs)


def make_zip(path, names):
    with zipfile.ZipFile(path, "w") as z:
        for n in names:
            z.writestr(n, "x")


def test_only_takes_the_project_folder(d):
    z = os.path.join(d, "repo.zip")
    make_zip(z, ["repo-v1/LICENSE", "repo-v1/launcher/bmx2launcher.py", "repo-v1/bmx2recomp/build.sh",
                 "repo-v1/bmx2recomp/tools/recomp_ee.py", "repo-v1/bmx2recompX/evil.txt"])
    out = os.path.join(d, "out")
    bl.safe_extract(z, out, strip=2, only="bmx2recomp/")
    check(files_under(out) == ["build.sh", "tools/recomp_ee.py"], files_under(out))


def test_damaged_zip_is_a_clear_error(d):
    bad = os.path.join(d, "bad.zip")
    with open(bad, "wb") as f:
        f.write(b"PK\x03\x04 cut off")
    expect_fail(lambda: bl.safe_extract(bad, os.path.join(d, "o")), "damaged")


def test_bad_crc_is_a_clear_error(d):
    z = os.path.join(d, "crc.zip")
    with zipfile.ZipFile(z, "w", zipfile.ZIP_STORED) as f:
        f.writestr("top/a.txt", "hello world")
    data = bytearray(open(z, "rb").read())
    data[data.index(b"hello world")] ^= 0xff          # corrupt the stored data, keep the index
    open(z, "wb").write(bytes(data))
    expect_fail(lambda: bl.safe_extract(z, os.path.join(d, "o2"), strip=1), "damaged")


def test_replace_dir_swaps_and_cleans_up(d):
    final, tmp = os.path.join(d, "final"), os.path.join(d, "tmp")
    os.makedirs(final); open(os.path.join(final, "old.txt"), "w").close()
    os.makedirs(tmp); open(os.path.join(tmp, "new.txt"), "w").close()
    bl.replace_dir(tmp, final)
    check(os.listdir(final) == ["new.txt"], os.listdir(final))
    check(not os.path.exists(tmp) and not os.path.exists(final + ".old"), "tmp or .old left")


def test_replace_dir_into_missing_final(d):
    final, tmp = os.path.join(d, "f2"), os.path.join(d, "t2")
    os.makedirs(tmp); open(os.path.join(tmp, "a"), "w").close()
    bl.replace_dir(tmp, final)
    check(os.listdir(final) == ["a"], os.listdir(final))


def test_replace_dir_rolls_back_when_the_swap_fails(d):
    final, tmp = os.path.join(d, "final"), os.path.join(d, "tmp")
    os.makedirs(final); open(os.path.join(final, "old.txt"), "w").close()
    os.makedirs(tmp); open(os.path.join(tmp, "new.txt"), "w").close()
    real = bl.rename_dir
    def failing(src, dst):
        if src == tmp:
            raise PermissionError("simulated: tmp is locked")
        real(src, dst)
    bl.rename_dir = failing
    try:
        bl.replace_dir(tmp, final)
    except PermissionError:
        pass
    else:
        raise AssertionError("the simulated failure did not surface")
    finally:
        bl.rename_dir = real
    check(os.listdir(final) == ["old.txt"], "old folder not put back: %r" % os.listdir(final))
    check(not os.path.exists(final + ".old"), ".old left")


def test_replace_dir_no_restore_without_a_move(d):
    # no final to move aside: the only rename is the swap, and when it fails nothing is "restored"
    final, tmp = os.path.join(d, "final"), os.path.join(d, "tmp")
    os.makedirs(tmp)
    real, calls = bl.rename_dir, []
    def failing(src, dst):
        calls.append((src, dst))
        if src == tmp:
            raise PermissionError("simulated: tmp is locked")
        real(src, dst)
    bl.rename_dir = failing
    try:
        bl.replace_dir(tmp, final)
    except PermissionError:
        pass
    else:
        raise AssertionError("the simulated failure did not surface")
    finally:
        bl.rename_dir = real
    check(calls == [(tmp, final)], "unexpected renames: %r" % calls)
    check(not os.path.exists(final), "a folder appeared although none was moved aside")


def test_replace_dir_refuses_a_stuck_old_folder(d):
    if os.name != "nt":
        print("skip %s (needs Windows: an open file blocks deleting its folder)" % "test_replace_dir_refuses_a_stuck_old_folder")
        return
    final, tmp = os.path.join(d, "final"), os.path.join(d, "tmp")
    os.makedirs(final); open(os.path.join(final, "keep.txt"), "w").close()
    os.makedirs(tmp)
    os.makedirs(final + ".old")
    held = open(os.path.join(final + ".old", "locked.txt"), "w")   # an open file: Windows cannot delete it
    try:
        expect_fail(lambda: bl.replace_dir(tmp, final), "left from an earlier update")
    finally:
        held.close()
    check(os.listdir(final) == ["keep.txt"], "final changed: %r" % os.listdir(final))


def test_unsafe_path_is_refused(d):
    z = os.path.join(d, "evil.zip")
    make_zip(z, ["top/../../escape.txt"])
    expect_fail(lambda: bl.safe_extract(z, os.path.join(d, "o"), strip=1), "unsafe path")
    check(not os.path.exists(os.path.join(os.path.dirname(d), "escape.txt")), "file escaped")


def test_only_needs_strip_and_slash(d):
    z = os.path.join(d, "a.zip")
    make_zip(z, ["top/bmx2recomp/a"])
    for kw in (dict(strip=0, only="bmx2recomp/"), dict(strip=2, only="bmx2recomp")):
        try:
            bl.safe_extract(z, os.path.join(d, "o"), **kw)
        except ValueError:
            continue
        raise AssertionError("no ValueError for %r" % kw)


def test_bad_offsets_are_a_clear_error(d):
    # central directory intact but pointing past moved data: zipfile seeks to a negative offset (EINVAL)
    z = os.path.join(d, "off.zip")
    with zipfile.ZipFile(z, "w", zipfile.ZIP_STORED) as f:
        f.writestr("top/a.txt", "A" * 4000)
        f.writestr("top/b.txt", "B" * 4000)
    data = open(z, "rb").read()
    cut = data.index(b"B" * 100)
    open(z, "wb").write(data[:cut - 2000] + data[cut:])   # drop 2000 bytes before b.txt's data
    expect_fail(lambda: bl.safe_extract(z, os.path.join(d, "o"), strip=1), "damaged")


def _dirrec(name, lba, size, is_dir):
    """One ISO 9660 directory record."""
    n = name.encode("ascii")
    rec = bytearray(33 + len(n) + (1 - len(n) % 2))
    rec[0] = len(rec)
    rec[2:6] = lba.to_bytes(4, "little"); rec[6:10] = lba.to_bytes(4, "big")
    rec[10:14] = size.to_bytes(4, "little"); rec[14:18] = size.to_bytes(4, "big")
    rec[25] = 2 if is_dir else 0
    rec[32] = len(n)
    rec[33:33 + len(n)] = n
    return bytes(rec)


def _make_iso(path):
    """32 sectors: root (sector 20) with ASSETS/ and SLUS_201.59; ASSETS (sectors 21-22) with ICON.DAT
    in its second sector; file data at 30 and 31."""
    sec = [bytearray(2048) for _ in range(32)]
    sec[16][0:6] = b"\x01CD001"
    sec[16][156:156 + 34] = _dirrec("\0", 20, 2048, True)
    sec[20][:] = (_dirrec("\0", 20, 2048, True) + _dirrec("\1", 20, 2048, True) + _dirrec("ASSETS", 21, 4096, True)
                  + _dirrec("SLUS_201.59;1", 30, 5, False)).ljust(2048, b"\0")
    sec[21][:] = (_dirrec("\0", 21, 4096, True) + _dirrec("\1", 20, 2048, True)
                  + _dirrec("A.BIN;1", 30, 5, False)).ljust(2048, b"\0")
    sec[22][:] = _dirrec("ICON.DAT;1", 31, 6, False).ljust(2048, b"\0")
    sec[30][:5] = b"slus!"
    sec[31][:6] = b"icon!!"
    with open(path, "wb") as f:
        f.write(b"".join(sec))


def test_image_reads_subfolders(d):
    p = os.path.join(d, "game.iso")
    _make_iso(p)
    im = bl.Image(p)
    try:
        check(im.read("SLUS_201.59") == b"slus!", "root file")
        check(im.read("ASSETS/ICON.DAT") == b"icon!!", "file in the second sector of a subfolder")
        check(im.read("assets/icon.dat") == b"icon!!", "names are case-insensitive")
        check(set(im.root(dirs=True)) == {"ASSETS"}, "subfolders: %r" % im.root(dirs=True))
        check(set(im.root()) == {"SLUS_201.59"}, "root files: %r" % im.root())
        for bad in ("ASSETS/NOPE.DAT", "NOPE/ICON.DAT", "ASSETS/X/Y", "ASSETS"):
            expect_fail(lambda b=bad: im.read(b), "is not on this disc")
    finally:
        im.close()


def test_image_refuses_a_file_past_the_end_or_over_the_limit(d):
    # a damaged directory: SYSTEM.CNF claims nearly 4 GiB on a 32-sector image
    p = os.path.join(d, "bad.iso")
    _make_iso(p)
    data = bytearray(open(p, "rb").read())
    root = 20 * 2048
    data[root:root + 2048] = (_dirrec("\0", 20, 2048, True) + _dirrec("\1", 20, 2048, True)
                              + _dirrec("SYSTEM.CNF;1", 30, 0xfffff000, False)
                              + _dirrec("SLUS_201.59;1", 30, 5, False)).ljust(2048, b"\0")
    open(p, "wb").write(bytes(data))
    im = bl.Image(p)
    try:
        expect_fail(lambda: im.read("SYSTEM.CNF"), "damaged")
        expect_fail(lambda: im.read("SLUS_201.59", limit=4), "damaged")
        check(im.read("SLUS_201.59", limit=5) == b"slus!", "a file at the limit reads")
    finally:
        im.close()


def test_replace_dir_restores_old_after_a_stopped_update(d):
    # an earlier update moved final to .old and stopped: the retry must not delete .old before
    # the new folder is in, and a failing swap must leave the old install in place
    final, tmp = os.path.join(d, "final"), os.path.join(d, "tmp")
    os.makedirs(final + ".old"); open(os.path.join(final + ".old", "old.txt"), "w").close()
    os.makedirs(tmp); open(os.path.join(tmp, "new.txt"), "w").close()
    real = bl.rename_dir
    def failing(src, dst):
        if src == tmp:
            raise PermissionError("simulated: tmp is locked")
        real(src, dst)
    bl.rename_dir = failing
    try:
        bl.replace_dir(tmp, final)
    except PermissionError:
        pass
    else:
        raise AssertionError("the simulated failure did not surface")
    finally:
        bl.rename_dir = real
    check(os.path.isdir(final) and os.listdir(final) == ["old.txt"], "old install lost: %r" % os.listdir(d))
    bl.replace_dir(tmp, final)          # the next retry succeeds
    check(os.listdir(final) == ["new.txt"], os.listdir(final))
    check(not os.path.exists(final + ".old"), ".old left")


def test_image_reads_a_chd_through_chdread(d):
    iso = os.path.join(d, "game.iso")
    _make_iso(iso)
    with open(iso, "rb") as f:
        data = f.read()
    p = os.path.join(d, "game.chd")
    with open(p, "wb") as f:
        f.write(bl.CHD_MAGIC + b"\0" * 2040)      # only the magic matters: chdread is stubbed below
    calls = []

    def fake_chdread(self, *args):
        calls.append(args)
        if args[0] == "info":
            return b"sectors 32\n"
        lba, n = int(args[2]), int(args[3])
        return data[lba * 2048:(lba + n) * 2048]
    old = bl.Image._chdread
    bl.Image._chdread = fake_chdread
    try:
        im = bl.Image(p)
        check(im.read("SLUS_201.59") == b"slus!" and im.read("ASSETS/ICON.DAT") == b"icon!!", "files from a CHD")
        check(im.sector(40) == b"\0" * 2048, "past the end is zeros")
        reads = [a for a in calls if a[0] == "read"]
        check(reads == [("read", p, "0", "32")], "one chunked read for a small disc: %r" % reads)
        im.close()
    finally:
        bl.Image._chdread = old
    check(bl.is_chd(p) and not bl.is_chd(iso), "is_chd")


@windows_flow
def test_a_newer_pinned_compiler_is_installed_over_an_old_one(d):
    P = bl.Paths(d)
    os.makedirs(os.path.dirname(P.clang))
    open(P.clang, "w").close()
    mark = os.path.join(P.llvm, bl.TOOL_MARK)
    old_env = os.environ.pop("BMX2_CLANG", None)
    old_name = bl.LLVM_NAME
    try:
        check(bl.UNMARKED == {"llvm": "llvm-mingw-20261104-ucrt-x86_64", "python": "python-3.12.8-embed-amd64"},
              "UNMARKED is frozen: never change it on a version bump")
        bl.LLVM_NAME = bl.UNMARKED["llvm"]
        check(bl.compiler_current(P), "an unmarked install from v0.2.1 or older is kept")
        with open(mark, encoding="utf-8") as f:
            check(f.read().strip() == bl.LLVM_NAME, "and it gets its mark")
        bl.LLVM_NAME = "llvm-mingw-20990101-ucrt-x86_64"     # a later release pins a newer compiler
        check(not bl.compiler_current(P) and not bl.toolchain_ok(P), "a newer pinned compiler is not current")
        os.remove(mark)
        check(not bl.compiler_current(P), "an unmarked install is not taken for a newer pinned compiler")
        bl.LLVM_NAME = bl.UNMARKED["llvm"]     # where it matters: else it would be re-marked and accepted
        with open(mark, "wb") as f:
            f.write(bytes([0xff, 0xfe]) + b" junk")
        check(not bl.compiler_current(P), "an unreadable mark means install again, not a crash")
        old_id = bl.compiler_id(P)
        bl.LLVM_NAME = "llvm-mingw-21000101-ucrt-x86_64"
        check(bl.compiler_id(P) != old_id, "a new pinned compiler changes the object keys, so everything recompiles")
        os.environ["BMX2_CLANG"] = P.clang
        check(bl.compiler_current(P), "a developer's own compiler (BMX2_CLANG) is never replaced")
        own = bl.compiler_id(P)
        with open(P.clang, "w") as f:
            f.write("a newer compiler at the same path")
        check(bl.compiler_id(P) != own, "a new own compiler at the same path recompiles everything")
    finally:
        bl.LLVM_NAME = old_name
        os.environ.pop("BMX2_CLANG", None)
        if old_env is not None:
            os.environ["BMX2_CLANG"] = old_env


@windows_flow
def test_install_toolchain_marks_a_new_pinned_compiler_and_python(d):
    P = bl.Paths(d)
    clang_rel = os.path.relpath(P.clang, P.llvm).replace(os.sep, "/")

    def fake_fetch(url, dest, log, sha256=None, label=None):     # a tiny "download" with the files that matter
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        with zipfile.ZipFile(dest, "w") as z:
            if url == bl.LLVM_URL:
                z.writestr("llvm-mingw-x/" + clang_rel, "clang")
            else:
                z.writestr("python.exe", "python")
    old = (bl.LLVM_NAME, bl.FROZEN, os.environ.pop("BMX2_CLANG", None), bl.PY_NAME)
    bl.LLVM_NAME, bl.FROZEN = "llvm-mingw-21000101-ucrt-x86_64", True     # a later release, packaged,
    bl.PY_NAME = "python-3.99.0-embed-amd64"                               # pinning a newer compiler and Python
    try:
        with _Stubs(fetch=fake_fetch):
            bl.install_toolchain(P, lambda s: None)
        check(bl.toolchain_ok(P), "after installing a newer pinned compiler and Python, the tools are current")
        for folder, want in ((P.llvm, bl.LLVM_NAME), (P.pydir, bl.PY_NAME)):
            with open(os.path.join(folder, bl.TOOL_MARK), encoding="utf-8") as f:
                check(f.read().strip() == want, "%s is marked %s" % (folder, want))
            check(not os.path.exists(os.path.join(folder, bl.TOOL_MARK + ".new")), "no half-written mark left")
    finally:
        bl.LLVM_NAME, bl.FROZEN, bl.PY_NAME = old[0], old[1], old[3]
        if old[2] is not None:
            os.environ["BMX2_CLANG"] = old[2]


@windows_flow
def test_a_new_compiler_changes_the_build_and_object_keys(d):
    root = os.path.join(d, "r")
    for sub, f in (("bmx2recomp/runtime", "main.c"), ("work/gen", "code.c"), ("work/gen_iop", "iop.c"),
                   ("work/gen_vu", "vu.h")):
        os.makedirs(os.path.join(root, sub), exist_ok=True)
        with open(os.path.join(root, sub, f), "w") as fh:
            fh.write("int x;\n")
    P = bl.Paths(root)
    src = os.path.join(root, "bmx2recomp", "runtime", "main.c")
    old = (bl.LLVM_NAME, os.environ.pop("BMX2_CLANG", None))
    try:
        keys = (bl.build_key(P), bl.object_key(P, "h", bl.compiler_id(P), src))
        bl.LLVM_NAME = "llvm-mingw-21000101-ucrt-x86_64"
        new = (bl.build_key(P), bl.object_key(P, "h", bl.compiler_id(P), src))
        check(new[0] != keys[0], "a new pinned compiler makes the game out of date")
        check(new[1] != keys[1], "a new pinned compiler gives every object a new key")
        own = os.path.join(d, "own-clang.exe")
        with open(own, "w") as fh:
            fh.write("v1")
        os.environ["BMX2_CLANG"] = own
        k1 = bl.build_key(P)
        with open(own, "w") as fh:
            fh.write("version 2")
        check(bl.build_key(P) != k1, "a changed own compiler (BMX2_CLANG) makes the game out of date")
    finally:
        bl.LLVM_NAME = old[0]
        os.environ.pop("BMX2_CLANG", None)
        if old[1] is not None:
            os.environ["BMX2_CLANG"] = old[1]


def test_a_new_linux_compiler_version_changes_the_build_and_object_keys(d):
    root = os.path.join(d, "r")
    for sub, f in (("bmx2recomp/runtime", "main.c"), ("work/gen", "code.c"), ("work/gen_iop", "iop.c"),
                   ("work/gen_vu", "vu.h")):
        os.makedirs(os.path.join(root, sub), exist_ok=True)
        with open(os.path.join(root, sub, f), "w") as fh:
            fh.write("x")
    src = os.path.join(root, "bmx2recomp", "runtime", "main.c")
    version = ["gcc (Ubuntu 11.4.0-1ubuntu1~22.04) 11.4.0"]

    class _R:
        def __init__(self, out):
            self.stdout, self.stderr, self.returncode = out, "", 0

    def fake_run(cmd, **k):          # the system compiler's --version, at a path that never changes
        if "--version" not in cmd:
            return _R("")             # pkg-config (sdl2_flags on Linux): nothing, so link_args stays fixed
        return _R(version[0] + "\nCopyright\n")
    old = (bl.subprocess.run, os.environ.get("BMX2_CC"), os.environ.pop("BMX2_CLANG", None))
    bl.subprocess.run = fake_run
    os.environ["BMX2_CC"] = "/usr/bin/cc"
    try:
        with linux_flow():
            P = bl.Paths(root)
            cid = bl.compiler_id(P)
            check(cid == version[0], "the version line is the Linux compiler id: %r" % cid)
            keys = (bl.build_key(P), bl.object_key(P, "h", cid, src))
            check((bl.build_key(P), bl.object_key(P, "h", bl.compiler_id(P), src)) == keys, "same compiler, same keys")
            os.environ["BMX2_CLANG"] = os.path.join(d, "stray")     # Windows-only: ignored here
            check(bl.compiler_id(P) == cid, "BMX2_CLANG does not change the Linux compiler id")
            version[0] = "gcc (Ubuntu 12.3.0-1ubuntu1~22.04) 12.3.0"     # an upgrade at /usr/bin/cc
            new = (bl.build_key(P), bl.object_key(P, "h", bl.compiler_id(P), src))
            check(new[0] != keys[0] and new[1] != keys[1], "a new compiler version changes both keys")
    finally:
        bl.subprocess.run = old[0]
        for name, value in (("BMX2_CC", old[1]), ("BMX2_CLANG", old[2])):
            os.environ.pop(name, None)
            if value is not None:
                os.environ[name] = value


@windows_flow
def test_compile_game_recompiles_every_file_after_a_compiler_change(d):
    root = os.path.join(d, "r")
    for sub, f in (("bmx2recomp/runtime", "main.c"), ("bmx2recomp/runtime", "pad.c"), ("work/gen", "code.c"),
                   ("work/gen_iop", "iop.c"), ("work/gen_vu", "vu.h"), ("work/disc", "SLUS_201.59")):
        os.makedirs(os.path.join(root, sub), exist_ok=True)
        with open(os.path.join(root, sub, f), "w") as fh:
            fh.write("x")
    P = bl.Paths(root)
    os.makedirs(os.path.dirname(P.clang))
    open(P.clang, "w").close()
    compiled = []

    def fake_run(cmd, log, cwd=None, env=None, tag=""):    # the compiler and linker: just make the -o file
        out = cmd[cmd.index("-o") + 1]
        if "-c" in cmd:
            compiled.append(os.path.basename(cmd[cmd.index("-c") + 1]))
        with open(out, "w") as fh:
            fh.write("built")
        return ""
    old = (bl.LLVM_NAME, os.environ.pop("BMX2_CLANG", None))
    try:
        bl.LLVM_NAME = bl.UNMARKED["llvm"]     # the unmarked compiler above counts as this pinned one
        C = bl.Config(P.cfg)
        C.set("tag", "v1.0.6")
        with _Stubs(run=fake_run):
            bl.compile_game(P, C, lambda s: None)
            n = len(compiled)
            check(n == 4, "first build compiles every source: %r" % compiled)
            check(C.get("build_tag") == "v1.0.6", ("the build records its tag", C.get("build_tag")))
            with _Stubs(is_working_copy=lambda P: True):   # a developer's own folder: "local", not the old tag
                os.remove(P.exe)
                C.set("build_key", "")
                bl.compile_game(P, C, lambda s: None)
                check(C.get("build_tag") == "local", ("own copy", C.get("build_tag")))
            compiled.clear()
            os.remove(P.exe)                    # rebuild with the same compiler: nothing to compile
            bl.compile_game(P, C, lambda s: None)
            check(compiled == [], "same compiler: objects reused, got %r" % compiled)
            bl.LLVM_NAME = "llvm-mingw-21000101-ucrt-x86_64"
            bl._mark_tool(P.llvm, bl.LLVM_NAME)     # as install_toolchain would after the download
            bl.compile_game(P, C, lambda s: None)
            check(len(compiled) == n, "a new pinned compiler recompiles every file: %r" % compiled)
            compiled.clear()
            own = os.path.join(d, "own-clang.exe")
            with open(own, "w") as fh:
                fh.write("v1")
            os.environ["BMX2_CLANG"] = own
            bl.compile_game(P, C, lambda s: None)
            check(len(compiled) == n, "switching to an own compiler recompiles every file: %r" % compiled)
            compiled.clear()
            with open(own, "w") as fh:
                fh.write("version 2")
            bl.compile_game(P, C, lambda s: None)
            check(len(compiled) == n, "a changed own compiler recompiles every file: %r" % compiled)
    finally:
        bl.LLVM_NAME = old[0]
        os.environ.pop("BMX2_CLANG", None)
        if old[1] is not None:
            os.environ["BMX2_CLANG"] = old[1]


def test_a_chd_needs_a_build_that_reads_chd(d):
    P = bl.Paths(d)
    os.makedirs(P.game)
    open(P.exe, "w").close()
    chd = os.path.join(d, "game.chd")
    with open(chd, "wb") as f:
        f.write(bl.CHD_MAGIC + b"\0" * 2040)
    expect_fail(lambda: bl.play(P, _FakeConfig(disc=chd), lambda s: None), "cannot read .chd images")


def test_a_wrong_or_missing_disc_exits_7(d):
    iso = os.path.join(d, "other.iso")
    _make_iso(iso)          # an ISO 9660 image with no SYSTEM.CNF: not this game
    def no_download(*a, **k):
        raise AssertionError("the disc must be refused before any download")
    with _Stubs(install_toolchain=no_download, install_project=no_download):
        for args in (["--disc=" + iso, "prepare", "--accept-downloads"], ["--disc=" + os.path.join(d, "gone.iso"), "run"]):
            code = bl.cli(["--root", os.path.join(d, "root")] + args)
            check(code == bl.BAD_DISC == 7, "%r gave %r" % (args, code))
    P = bl.Paths(os.path.join(d, "root"))     # a built game, but no disc chosen at all
    os.makedirs(P.game, exist_ok=True)
    open(P.exe, "w").close()
    with _Stubs(install_toolchain=no_download, install_project=no_download):
        # the error text ties each 7 to "no disc chosen", not to a disc saved by an earlier call
        for cmd, said in (("run", "no game image chosen"), ("play", "no game image chosen"),
                          ("prepare", "no disc image given"), ("build", "choose it with --disc")):
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                code = bl.cli(["--root", P.root, cmd, "--accept-downloads"])
            check(code == 7 and said in out.getvalue(), "%s with no disc chosen gave %r: %r" % (cmd, code, out.getvalue()))


def test_identify_does_not_cache_a_chdread_failure(d):
    p = os.path.join(d, "game.chd")
    with open(p, "wb") as f:
        f.write(bl.CHD_MAGIC + b"\0" * 2040)

    def fake_chdread(self, *args):
        if args[0] == "info":
            return b"sectors 32\n"
        raise bl.ChdFail("game.chd: read error at sector 16")
    old = bl.Image._chdread
    bl.Image._chdread = fake_chdread
    C = _FakeConfig()
    try:
        expect_fail(lambda: bl.identify(C, p), "read error")
        check(not C.d.get("ident"), "the failure was cached: %r" % C.d.get("ident"))
    finally:
        bl.Image._chdread = old


class _Stubs:
    """Replace launcher functions for one test; put them back after."""
    def __init__(self, **fns):
        self.fns, self.old = fns, {}

    def __enter__(self):
        for k, v in self.fns.items():
            self.old[k] = getattr(bl, k)
            setattr(bl, k, v)
        return self

    def __exit__(self, *exc):
        for k, v in self.old.items():
            setattr(bl, k, v)


class _FakeConfig:
    def __init__(self, **d):
        self.d = d

    def get(self, k, default=None):
        return self.d.get(k, default)

    def set(self, k, v):
        self.d[k] = v


def _prepare(accept, android=False, **stubs):
    """Run prepare with stubs; (exit code, printed lines, the calls the stubs saw)."""
    import io
    calls = []
    base = dict(toolchain_ok=lambda P: True, project_ok=lambda P: True, generated_ok=lambda P, C, d: True,
                built_ok=lambda P, C: True, release_tag=lambda: None,
                install_toolchain=lambda P, log: calls.append("toolchain"),
                install_project=lambda P, C, log, force=False, want=None: calls.append(("project", want)),
                generate=lambda P, C, disc, log: calls.append("generate"),
                compile_game=lambda P, C, log, progress=None: (calls.append("compile"), progress(1, 1), log("linking")),
                ensure_sdl=lambda P, accept, log: None)
    base.update(stubs)
    out, real = io.StringIO(), sys.stdout
    sys.stdout = out
    try:
        with _Stubs(**base):
            code = bl.prepare(bl.Paths("root"), _FakeConfig(disc="game.cue"), accept, lambda s: print(s), android)
    finally:
        sys.stdout = real
    return code, out.getvalue().splitlines(), calls


@windows_flow
def test_prepare_needs_the_downloads_allowed(d):
    code, lines, calls = _prepare(False, toolchain_ok=lambda P: False)
    check(code == bl.NEEDS_DOWNLOADS == 10 and calls == [], (code, calls))
    check(any("--accept-downloads" in l for l in lines), lines)


def test_prepare_already_built(d):
    code, lines, calls = _prepare(False)
    check(code == 0 and lines[-1] == "progress 1.000 Already built" and calls == [], (code, lines, calls))


def test_prepare_android_failure_keeps_the_pc_game(d):
    def no_tools(P, C, disc, log, progress=None):
        raise bl.Fail("no clang for Android")
    code, lines, calls = _prepare(False, android=True, make_android_pack=no_tools)
    check(code == 0 and lines[-1] == "progress 1.000 Already built", (code, lines))
    check(any("Android game file not made: no clang for Android" in l for l in lines), lines)


def test_prepare_android_disk_error_keeps_the_pc_game(d):
    def full(P, C, disc, log, progress=None):
        raise OSError(28, "No space left on device")
    code, lines, calls = _prepare(False, android=True, make_android_pack=full)
    check(code == 0 and lines[-1] == "progress 1.000 Already built", (code, lines))
    check(any("Android game file not made:" in l and "No space left" in l for l in lines), lines)


def test_prepare_builds_its_release_version(d):
    code, lines, calls = _prepare(True, release_tag=lambda: "v1.2.3", built_ok=lambda P, C: False)
    check(code == 0 and calls == [("project", "v1.2.3"), "generate", "compile"], calls)
    check("progress 0.970 Linking" in lines and lines[-1] == "progress 1.000 Ready to play", lines)
    check(all(0 <= float(l.split()[1]) <= 1 for l in lines if l.startswith("progress ")), lines)


def test_prepare_wants_downloads_for_a_new_release(d):
    code, lines, calls = _prepare(False, release_tag=lambda: "v1.2.3", is_working_copy=lambda P: False)
    check(code == bl.NEEDS_DOWNLOADS and calls == [] and any("v1.2.3" in l for l in lines), (code, lines, calls))


def test_prepare_keeps_the_project_under_recomplauncher(d):
    old = os.environ.get("RECOMPLAUNCHER")
    os.environ["RECOMPLAUNCHER"] = "1"
    try:
        code, _lines, calls = _prepare(True)     # no release version packed in
    finally:
        if old is None:
            os.environ.pop("RECOMPLAUNCHER")
        else:
            os.environ["RECOMPLAUNCHER"] = old
    check(code == 0 and calls == [], calls)


def test_release_tag_reads_only_a_plain_version(d):
    old = getattr(sys, "_MEIPASS", None)
    sys._MEIPASS = d
    old_frozen, bl.FROZEN = bl.FROZEN, True
    try:
        for text, want in (("v0.2.0\n", "v0.2.0"), ("v1\n", "v1"), ("v0.2.0-beta1\n", None), ("\n", None)):
            with open(os.path.join(d, "release_tag.txt"), "w") as f:
                f.write(text)
            check(bl.release_tag() == want, (text, bl.release_tag()))
        bl.FROZEN = False
        check(bl.release_tag() is None, "run from source: no pin")
    finally:
        bl.FROZEN = old_frozen
        if old is None:
            del sys._MEIPASS
        else:
            sys._MEIPASS = old


@windows_flow
def test_packed_program_finds_chdread_beside_it(d):
    """The release zip ships chdread.exe next to the program, not packed inside it (virus scanners take a program that
    unpacks and runs another for a dropper); a program packed before that still finds its own copy."""
    exe_dir, packed = os.path.join(d, "install"), os.path.join(d, "meipass")
    os.makedirs(exe_dir)
    os.makedirs(packed)
    old = (getattr(sys, "_MEIPASS", None), sys.executable, bl.FROZEN)
    sys._MEIPASS, sys.executable, bl.FROZEN = packed, os.path.join(exe_dir, "Dave Mirra Freestyle BMX 2.exe"), True
    try:
        expect_fail(bl.chd_tool, "chdread.exe next to the launcher")
        inside = os.path.join(packed, "chdread.exe")
        open(inside, "wb").close()
        check(bl.chd_tool() == inside, ("packed copy", bl.chd_tool()))
        beside = os.path.join(exe_dir, "chdread.exe")
        open(beside, "wb").close()
        check(bl.chd_tool() == beside, ("beside first", bl.chd_tool()))
    finally:
        sys.executable, bl.FROZEN = old[1], old[2]
        if old[0] is None:
            del sys._MEIPASS
        else:
            sys._MEIPASS = old[0]


def test_packed_program_closes_the_game_when_its_starter_ends(d):
    """RecompLauncher's Close Game ends only the packed program's starter (PyInstaller's bootloader): the program under
    it asks the game to close then, and ends a game that does not close. A game that ends first is just waited for."""
    if os.name != "nt":
        print("skip test_packed_program_closes_the_game_when_its_starter_ends (needs Windows windows)")
        return
    import subprocess
    import threading
    import time
    game = "import tkinter as tk; r = tk.Tk(); r.after(60000, r.destroy); r.mainloop()"
    stuck = ("import tkinter as tk; r = tk.Tk(); r.protocol('WM_DELETE_WINDOW', lambda: None); "
             "r.after(60000, r.destroy); r.mainloop()")
    old = (os.getppid, bl.FROZEN, bl.CLOSE_WAIT)
    bl.FROZEN, bl.CLOSE_WAIT = True, 3
    try:
        cases = (("closes", game, 0, 1, "ends"),
                 ("does not close", stuck, None, 2, "ends"),
                 ("ends first", "import sys; sys.exit(3)", 3, 0, "stays"),
                 ("starter gone before the wait", game, 0, 1, "gone"),
                 ("starter gone, a game with no window", "import time; time.sleep(60)", None, 2, "gone"),
                 ("no one reads the output", game, 0, 0, "bad log"),
                 ("does not close, no one reads the output", stuck, None, 0, "bad log"))
        for name, code, want_rc, want_lines, how in cases:
            starter = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"])
            proc = subprocess.Popen([sys.executable, "-c", code])
            os.getppid = (lambda: 0xFFFFFFF0) if how == "gone" else (lambda: starter.pid)   # no such process
            lines = []
            log = lines.append
            if how == "bad log":
                def log(_text):
                    raise OSError(22, "Invalid argument")
            if how in ("ends", "bad log"):
                time.sleep(2)   # its window is up ("gone": not yet, so the program must ask again once it is)
                threading.Timer(0.5, starter.kill).start()
            t0 = time.time()
            rc = bl.wait_for_game(proc, log)
            took = time.time() - t0
            game_gone = proc.poll() is not None
            starter.kill()
            starter.wait()
            check(len(lines) == want_lines and (want_rc is None or rc == want_rc) and took < 8 and game_gone,
                  (name, rc, round(took, 1), lines))
    finally:
        os.getppid, bl.FROZEN, bl.CLOSE_WAIT = old


def test_one_folder_detection(d):
    old = (getattr(sys, "_MEIPASS", None), sys.executable, bl.FROZEN)
    exe = os.path.join(d, "Dave Mirra Freestyle BMX 2.exe")
    try:
        bl.FROZEN, sys.executable = True, exe
        sys._MEIPASS = os.path.join(d, "_internal")
        check(bl._one_folder(), "one-folder: _MEIPASS is _internal beside the exe")
        sys._MEIPASS = os.path.join(tempfile.gettempdir(), "_MEI12345")
        check(not bl._one_folder(), "one-file: _MEIPASS is a temporary folder")
        bl.FROZEN = False
        check(not bl._one_folder(), "a run from source")
    finally:
        if old[0] is None:
            del sys._MEIPASS
        else:
            sys._MEIPASS = old[0]
        sys.executable, bl.FROZEN = old[1], old[2]


def test_one_folder_does_not_watch_its_parent(d):
    # one-folder: the parent is whatever started the program (a shell, Explorer, RecompLauncher), not a starter;
    # its end (here: already gone) must neither close nor end the game
    import subprocess
    import time
    old = (os.getppid, bl.FROZEN, bl.ONE_FOLDER, bl.CLOSE_WAIT)
    bl.FROZEN, bl.ONE_FOLDER, bl.CLOSE_WAIT = True, True, 1
    os.getppid = lambda: 0xFFFFFFF0   # no such process
    try:
        proc = subprocess.Popen([sys.executable, "-c", "import time, sys; time.sleep(2.5); sys.exit(5)"])
        lines = []
        t0 = time.time()
        rc = bl.wait_for_game(proc, lines.append)
        check(rc == 5 and not lines and time.time() - t0 >= 2, (rc, lines, round(time.time() - t0, 1)))
    finally:
        os.getppid, bl.FROZEN, bl.ONE_FOLDER, bl.CLOSE_WAIT = old


def test_source_watches_only_with_the_watch_in_gs_gl(d):
    new, old, other = (os.path.join(d, n) for n in ("new", "old", "other"))
    for folder, text in ((new, b"getenv(\"BMX2_WATCH_PID\")"), (old, b"no watch here")):
        os.makedirs(folder)
        with open(os.path.join(folder, "gs_gl.c"), "wb") as f:
            f.write(text)
    os.makedirs(other)
    with open(os.path.join(other, "main.c"), "wb") as f:
        f.write(b"BMX2_WATCH_PID")   # only gs_gl.c counts
    check(bl._source_watches([os.path.join(other, "main.c"), os.path.join(new, "gs_gl.c")]), "the new source")
    check(not bl._source_watches([os.path.join(old, "gs_gl.c")]), "source from v0.2.4 or older")
    check(not bl._source_watches([os.path.join(other, "main.c")]), "no gs_gl.c")
    check(not bl._source_watches([os.path.join(d, "missing", "gs_gl.c")]), "an unreadable gs_gl.c")


def test_play_hands_the_watch_to_the_game_in_one_folder_mode(d):
    # one-folder: BMX2_WATCH_PID=<this pid> for the game, and no kill-on-close job (it would end the game before it
    # can close itself); one-file or from source: no BMX2_WATCH_PID, and on Windows the job
    P = bl.Paths(d)
    os.makedirs(P.game)
    open(P.exe, "w").close()
    iso = os.path.join(d, "game.iso")
    _make_iso(iso)

    class Proc:
        pid = 4242

        def wait(self, *a):
            return 0
    seen = {}

    def popen(args, **kw):
        seen["env"] = kw.get("env")
        return Proc()

    def job(proc):
        seen["job"] = True
        return None
    old = (bl.subprocess.Popen, bl.end_with_us, bl.ONE_FOLDER, bl.FROZEN)
    try:
        bl.subprocess.Popen, bl.end_with_us = popen, job
        # one-folder with a game that cannot watch (built from older source): the job stays, no BMX2_WATCH_PID
        seen.clear()
        bl.ONE_FOLDER, bl.FROZEN = True, True
        rc = bl.play(P, _FakeConfig(disc=iso), lambda s: None, wait=True)
        env = seen.get("env") or {}
        check(rc == 0 and "BMX2_WATCH_PID" not in env and seen.get("job", False) == bl.WIN,
              ("one-folder, old game", rc, env.get("BMX2_WATCH_PID"), seen.get("job")))
        for one_folder in (True, False):
            seen.clear()
            bl.ONE_FOLDER, bl.FROZEN = one_folder, one_folder
            rc = bl.play(P, _FakeConfig(disc=iso, build_watch=True), lambda s: None, wait=True)
            env = seen.get("env") or {}
            if one_folder:
                check(rc == 0 and env.get("BMX2_WATCH_PID") == str(os.getpid()) and "job" not in seen,
                      ("one-folder", rc, env.get("BMX2_WATCH_PID"), seen.get("job")))
            else:
                check(rc == 0 and "BMX2_WATCH_PID" not in env and seen.get("job", False) == bl.WIN,
                      ("one-file", rc, env.get("BMX2_WATCH_PID"), seen.get("job")))
    finally:
        bl.subprocess.Popen, bl.end_with_us, bl.ONE_FOLDER, bl.FROZEN = old


def test_play_keeps_the_last_10_logs(d):
    # each start moves bmx2.log to bmx2.1.log, .1 to .2 ... .8 to .9; the oldest (.9) goes; never a .10
    P = bl.Paths(d)
    os.makedirs(P.game)
    open(P.exe, "w").close()
    iso = os.path.join(d, "game.iso")
    _make_iso(iso)
    for n in range(0, 10):
        with open(os.path.join(P.game, "bmx2.log" if n == 0 else "bmx2.%d.log" % n), "w") as f:
            f.write("run-%d" % n)

    class Proc:
        pid = 4242

        def wait(self, *a):
            return 0
    old = (bl.subprocess.Popen, bl.end_with_us)
    try:
        bl.subprocess.Popen, bl.end_with_us = (lambda args, **kw: Proc()), (lambda proc: None)
        bl.play(P, _FakeConfig(disc=iso), lambda s: None)
    finally:
        bl.subprocess.Popen, bl.end_with_us = old

    def text(name):
        p = os.path.join(P.game, name)
        return open(p).read() if os.path.isfile(p) else None
    check(text("bmx2.log") == "", ("new log", text("bmx2.log")))
    check([text("bmx2.%d.log" % n) for n in range(1, 10)] == ["run-%d" % n for n in range(0, 9)],
          [text("bmx2.%d.log" % n) for n in range(1, 10)])
    check(text("bmx2.10.log") is None, "no 11th log")


def test_play_passes_the_built_version(d):
    # BMX2_VERSION = the tag the game was built from (build_tag), not a newer installed tag; empty when none; watch works
    P = bl.Paths(d)
    os.makedirs(P.game)
    open(P.exe, "w").close()
    iso = os.path.join(d, "game.iso")
    _make_iso(iso)
    seen = {}

    class Proc:
        pid = 4242

        def wait(self, *a):
            return 0

    def popen(args, **kw):
        seen["env"] = kw.get("env") or {}
        return Proc()
    old = (bl.subprocess.Popen, bl.end_with_us, bl.ONE_FOLDER, bl.FROZEN)
    try:
        bl.subprocess.Popen, bl.end_with_us = popen, (lambda proc: None)
        bl.ONE_FOLDER, bl.FROZEN = False, False
        bl.play(P, _FakeConfig(disc=iso, tag="v1.0.7", build_tag="v1.0.6"), lambda s: None)
        check(seen["env"].get("BMX2_VERSION") == "v1.0.6", seen["env"].get("BMX2_VERSION"))
        bl.play(P, _FakeConfig(disc=iso), lambda s: None)
        check(seen["env"].get("BMX2_VERSION") == "", ("no tag", seen["env"].get("BMX2_VERSION")))
        bl.ONE_FOLDER, bl.FROZEN = True, True
        bl.play(P, _FakeConfig(disc=iso, build_tag="main", build_watch=True), lambda s: None, wait=True)
        check(seen["env"].get("BMX2_VERSION") == "main" and seen["env"].get("BMX2_WATCH_PID") == str(os.getpid()),
              ("with the watch", seen["env"].get("BMX2_VERSION"), seen["env"].get("BMX2_WATCH_PID")))
    finally:
        bl.subprocess.Popen, bl.end_with_us, bl.ONE_FOLDER, bl.FROZEN = old


def test_parse_args_both_disc_forms(d):
    check(bl.parse_args(["--root", "R", "--disc=a b.cue", "run", "--frames", "600"]) ==
          ("R", "a b.cue", False, ["run", "--frames", "600"]), "disc= form")
    check(bl.parse_args(["--disc", "x.iso", "--accept-downloads", "prepare"]) == (None, "x.iso", True, ["prepare"]),
          "disc FILE form")


def test_run_passes_the_words_after_it(d):
    seen = {}

    def fake_play(P, C, log, wait=False, extra=()):
        seen.update(wait=wait, extra=list(extra))
        return 7
    with _Stubs(open_session=lambda root, disc: (None, _FakeConfig()), play=fake_play):
        code = bl.cli(["--disc=x.cue", "run", "--frames", "600"])
    check(code == 7 and seen == {"wait": True, "extra": ["--frames", "600"]}, (code, seen))


def test_no_command_uses_recomplauncher_data(d):
    """Easy Setup skipped: no --root, but RECOMPLAUNCHER_DATA names the folder with the build."""
    seen = {}
    keep = {k: os.environ.get(k) for k in ("RECOMPLAUNCHER_DATA", "RECOMPLAUNCHER")}
    os.environ["RECOMPLAUNCHER_DATA"], os.environ["RECOMPLAUNCHER"] = d, "1"

    def fake_play(P, C, log, wait=False, extra=()):
        seen.update(root=P.root, wait=wait, extra=list(extra))
        return 0
    try:
        with _Stubs(adopt_disc=lambda P, C: False, ready_to_play=lambda P, C: True, play=fake_play):
            code = bl.main(["--fast"])
    finally:
        for k, v in keep.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v
    check(code == 0 and seen == {"root": os.path.abspath(d), "wait": True, "extra": ["--fast"]}, (code, seen))


def _no_command_message(d, disc):
    """main() with no command, a built game in d and the chosen disc; the message box text."""
    os.makedirs(os.path.join(d, "game"), exist_ok=True)
    open(os.path.join(d, "game", bl.EXE_FILE), "w").close()
    boxes = []
    keep = os.environ.get("RECOMPLAUNCHER_DATA")
    os.environ["RECOMPLAUNCHER_DATA"] = d
    try:
        with _Stubs(open_session=lambda root, disc_: (bl.Paths(d), _FakeConfig(disc=disc)),
                    ready_to_play=lambda P, C: False, message_box=boxes.append):
            check(bl.main([]) == 1, "not 1")
    finally:
        if keep is None:
            os.environ.pop("RECOMPLAUNCHER_DATA", None)
        else:
            os.environ["RECOMPLAUNCHER_DATA"] = keep
    check(len(boxes) == 1, boxes)
    return boxes[0]


def test_no_command_says_what_is_wrong_with_the_disc(d):
    check("not where it was" in _no_command_message(d, os.path.join(d, "gone.cue")), "moved")
    here = os.path.join(d, "other.iso")
    open(here, "w").close()
    check("is no longer" in _no_command_message(d, here), "not this game's disc")
    check("no disc image is chosen" in _no_command_message(d, None), "none chosen")


@windows_flow
def test_download_progress_only_goes_up(d):
    def fake_toolchain(P, log):
        for s in ("  compiler: 0% of 190.0 MB", "  compiler: 100% of 190.0 MB", "  python: 0% of 11.0 MB",
                  "  python: 100% of 11.0 MB"):
            log(s)
    code, lines, _calls = _prepare(True, toolchain_ok=lambda P: False, project_ok=lambda P: False,
                                   install_toolchain=fake_toolchain, built_ok=lambda P, C: False)
    values = [float(l.split()[1]) for l in lines if l.startswith("progress ")]
    check(code == 0 and values == sorted(values), values)


@windows_flow
def test_prepare_keeps_an_installed_project_when_only_the_tools_are_missing(d):
    old = os.environ.get("RECOMPLAUNCHER")
    os.environ["RECOMPLAUNCHER"] = "1"
    try:
        code, _lines, calls = _prepare(True, toolchain_ok=lambda P: False)   # unpinned, project already there
    finally:
        if old is None:
            os.environ.pop("RECOMPLAUNCHER")
        else:
            os.environ["RECOMPLAUNCHER"] = old
    check(code == 0 and calls == ["toolchain"], calls)


def test_build_key_does_not_depend_on_the_folder(d):
    keys = []
    for name in ("one", "two place"):
        root = os.path.join(d, name)
        for sub, f in (("bmx2recomp/runtime", "main.c"), ("work/gen", "code.c"), ("work/gen_iop", "iop.c"),
                       ("work/gen_vu", "vu.h")):
            os.makedirs(os.path.join(root, sub), exist_ok=True)
            with open(os.path.join(root, sub, f), "w") as fh:
                fh.write("int x;\n")
        keys.append(bl.build_key(bl.Paths(root)))
    check(keys[0] == keys[1], "build_key changed with the folder")


def test_recomp_achievements_is_built_and_keyed(d):
    P = bl.Paths(d)
    rt, tp = os.path.join(P.project, "runtime"), os.path.join(P.project, "third_party")
    inc = os.path.join(tp, "rl_achievements", "include")
    for p in (rt, P.gen, P.gen_iop, P.gen_vu, inc):
        os.makedirs(p, exist_ok=True)
    ach, unity, hdr = os.path.join(rt, "achievements.c"), os.path.join(tp, "rl_achievements_all.c"), os.path.join(inc, "rl_achievements.h")
    for p in (ach, unity, hdr):
        with open(p, "w") as f:
            f.write("int x;\n")
    src, _ = bl._sources(P)
    check(unity in src and ach in src, "sources: %r" % src)
    f = bl._flags(P, unity)
    check("-DRC_DISABLE_LUA" in f and inc in f and "-w" in f, "library flags: %r" % f)
    check("-DRC_DISABLE_LUA" not in bl._flags(P, ach), "runtime flags got the library's")
    k1, a1, u1 = bl.build_key(P), bl.source_bytes(ach), bl.source_bytes(unity)
    with open(hdr, "w") as fh:
        fh.write("int y;\n")
    check(bl.source_bytes(ach) != a1 and bl.source_bytes(unity) != u1, "a new header does not rebuild its users")
    check(bl.build_key(P) != k1, "a new header does not change build_key")
    k2, real_flags = bl.build_key(P), bl._flags
    bl._flags = lambda P_, p: real_flags(P_, p) + (["-DNEW_LIB_OPTION"] if p.endswith("rl_achievements_all.c") else [])
    try:
        check(bl.build_key(P) != k2, "new compile flags for the achievements library do not change build_key")
    finally:
        bl._flags = real_flags


@windows_flow
def test_resources_add_the_manifest_with_or_without_the_icon(d):
    P = bl.Paths(d)
    rt = os.path.join(P.project, "runtime")
    os.makedirs(rt)
    os.makedirs(P.gen)
    rc, man, ico = os.path.join(rt, "bmx2.rc"), os.path.join(rt, "bmx2.manifest"), os.path.join(P.gen, "bmx2.ico")
    check(bl._resources(P) == [], "resources without bmx2.rc")
    for p in (rc, ico):
        open(p, "w").close()
    res = bl._resources(P)      # v0.1.9 to v0.2.0: no manifest, the rc names the icon unconditionally
    check(res == [rc, ico] and "-DBMX2_ICON" not in bl._res_args(P, res), "old project: %r" % res)
    open(man, "w").close()
    res = bl._resources(P)
    check(res == [rc, man, ico] and "-DBMX2_ICON" in bl._res_args(P, res), "manifest and icon: %r" % res)
    os.remove(ico)
    res = bl._resources(P)      # no icon made: the manifest is still added
    check(res == [rc, man] and "-DBMX2_ICON" not in bl._res_args(P, res), "manifest only: %r" % res)
    check(bl._res_args(P, res)[-4:-2] == ["-i", rc], "windres input: %r" % bl._res_args(P, res))


def test_an_unexpected_error_does_not_escape(d):
    def boom(argv):
        raise TypeError("odd data")
    boxes = []
    with _Stubs(main=boom, message_box=boxes.append):
        check(bl.guarded_main([]) == 1, "guarded_main did not return 1")
        check(len(boxes) == 1 and "odd data" in boxes[0], "no message box after a double click: %r" % boxes)
        check(bl.guarded_main(["prepare"]) == 1 and len(boxes) == 1, "a message box during prepare")


@contextlib.contextmanager
def no_compiler():
    """Linux paths on a system with Python 3 but no C compiler (the Steam Deck)."""
    old_cc, old_which = os.environ.pop("BMX2_CC", None), bl.shutil.which
    bl.shutil.which = lambda c, *a, **k: "/usr/bin/python3" if c == "python3" else None
    try:
        with linux_flow():
            yield
    finally:
        bl.shutil.which = old_which
        if old_cc is not None:
            os.environ["BMX2_CC"] = old_cc


def _tar(path, names):
    with tarfile.open(path, "w:gz") as t:
        for n in names:
            m = tarfile.TarInfo(n)
            m.size, m.mode = 1, 0o755
            t.addfile(m, io.BytesIO(b"x"))


def test_linux_without_a_compiler_gets_the_portable_one(d):
    P, fetched = bl.Paths(d), []

    def fetch(url, z, log, sha=None, label=None):
        fetched.append(url)
        os.makedirs(os.path.dirname(z), exist_ok=True)
        _tar(z, [bl.ZIG_NAME + "/zig", bl.ZIG_NAME + "/lib/std.zig"] if url == bl.ZIG_URL else
             [bl.SDL2_NAME + "/include/SDL.h", bl.SDL2_NAME + "/src/SDL.c"])
    with no_compiler(), _Stubs(fetch=fetch, linux_missing=lambda P: [] if P.clang else ["a C compiler"]):
        check(not P.clang and not P.portable and not bl.compiler_current(P), "no compiler at first")
        bl.install_toolchain(P, lambda s: None)
        check(fetched == [bl.ZIG_URL, bl.SDL2_URL], fetched)
        check(P.portable and bl.compiler_current(P), "the portable compiler is in use and current")
        check(files_under(P.zigdir) == sorted(["cc", "zig", "lib/std.zig", bl.TOOL_MARK, "sdl2/include/SDL.h"]
                                              + ["sdl2/include/" + n for n in bl.ZIG_HEADERS]), files_under(P.zigdir))
        check(os.listdir(P.dl) == [] and not os.path.exists(P.zigdir + ".tmp"), "the downloads are cleared away")
        check(b"\r" not in open(P.clang, "rb").read(), "the wrapper has Linux line ends")
        check("-l:libSDL2-2.0.so.0" in bl.link_args(P), bl.link_args(P))
        bl.install_toolchain(P, lambda s: None)
        check(len(fetched) == 2, "installed once")
        with _Stubs(ZIG_MARK="a newer one"):
            check(not bl.compiler_current(P), "a newer pin is downloaded again")
            check(bl.compiler_id(P) == "a newer one", "and everything is compiled again with it")
        os.environ["BMX2_CC"] = "/usr/bin/gcc"     # a compiler installed later wins
        try:
            check(not P.portable, "the system's compiler comes first")
        finally:
            del os.environ["BMX2_CC"]


def test_linux_without_a_compiler_downloads_only_with_consent(d):
    with no_compiler():
        code, _lines, calls = _prepare(False, toolchain_ok=lambda P: False)
    check(code == bl.NEEDS_DOWNLOADS and calls == [], (code, calls))


def test_linux_setup_names_the_missing_packages(d):
    old = os.environ.get("BMX2_CC")
    os.environ["BMX2_CC"] = "/usr/bin/gcc"
    try:
        _names_the_missing_packages()
    finally:
        os.environ.pop("BMX2_CC")
        if old is not None:
            os.environ["BMX2_CC"] = old


def _names_the_missing_packages():
    with linux_flow():
        try:
            _prepare(True, toolchain_ok=lambda P: False, install_toolchain=bl.install_toolchain,
                     linux_missing=lambda P: ["SDL2's development files"])
        except bl.Fail as e:
            check("SDL2's development files" in str(e) and "apt install" in str(e), str(e))
        else:
            check(False, "prepare went on without SDL2")


def test_linux_first_setup_from_a_chd_waits_for_the_project(d):
    # chdread is built from the project: before the first install the image is checked by prepare, not refused
    chd = os.path.join(d, "game.chd")
    with open(chd, "wb") as f:
        f.write(bl.CHD_MAGIC + b"\0" * 2040)
    with linux_flow():
        P, C = bl.open_session(os.path.join(d, "root"), chd)
    check(C.get("disc") == os.path.abspath(chd), C.get("disc"))


def test_linux_links_sdl2_opengl_and_egl(d):
    with linux_flow(), _Stubs(sdl2_flags=lambda kind: ["-lSDL2"] if kind == "libs" else ["-I/usr/include/SDL2"]):
        a = bl.link_args(bl.Paths(d))
        check(a[0] == "-lSDL2" and "-lGL" in a and "-lEGL" in a and "-static" not in a, a)
        f = bl._flags(bl.Paths(d), os.path.join(d, "bmx2recomp", "runtime", "x.c"))
        check("-I/usr/include/SDL2" in f, f)
        check(bl._resources(bl.Paths(d)) == [], "resources on Linux")


def test_linux_release_pins_through_its_program(d):
    old = os.environ.get("BMX2_RELEASE_TAG")
    old_frozen, bl.FROZEN = bl.FROZEN, False
    try:
        for value, want in (("v0.3.0", "v0.3.0"), ("v0.3.0-rc1", None), ("", None)):
            os.environ["BMX2_RELEASE_TAG"] = value
            check(bl.release_tag() == want, (value, bl.release_tag()))
    finally:
        bl.FROZEN = old_frozen
        if old is None:
            os.environ.pop("BMX2_RELEASE_TAG", None)
        else:
            os.environ["BMX2_RELEASE_TAG"] = old


def _sdl_zip(path, dll=b"MZ fake SDL3"):
    with zipfile.ZipFile(path, "w") as z:
        if dll is not None:
            z.writestr("SDL3.dll", dll)
        z.writestr("LICENSE.txt", "zlib")


@windows_flow
def test_sdl_is_downloaded_and_placed_next_to_the_game(d):
    P = bl.Paths(d)
    os.makedirs(P.game)
    got = []

    def fake_fetch(url, dest, log, sha256=None, label=None):
        got.append((url, sha256))
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        _sdl_zip(dest)
    lines = []
    with _Stubs(fetch=fake_fetch):
        bl.ensure_sdl(P, True, lines.append)
        bl.ensure_sdl(P, True, lines.append)          # again: nothing downloaded, nothing copied
    check(got == [(bl.SDL_URL, bl.SDL_SHA256)], got)
    with open(os.path.join(P.game, "SDL3.dll"), "rb") as f:
        check(f.read() == b"MZ fake SDL3", "copied")
    check(bl.sdl_current(P) and sum("placed next to the game" in l for l in lines) == 1, lines)


@windows_flow
def test_sdl_is_only_downloaded_when_allowed(d):
    P = bl.Paths(d)
    os.makedirs(P.game)
    lines = []

    def no_fetch(*a, **k):
        raise AssertionError("downloaded without --accept-downloads")
    with _Stubs(fetch=no_fetch):
        bl.ensure_sdl(P, False, lines.append)
    check(not os.path.exists(os.path.join(P.game, "SDL3.dll")) and any("Xbox-style pads only" in l for l in lines), lines)


@windows_flow
def test_a_failed_sdl_download_does_not_stop_the_setup(d):
    P = bl.Paths(d)
    os.makedirs(P.game)
    lines = []

    def bad_fetch(url, dest, log, sha256=None, label=None):
        raise bl.Fail("could not download SDL3: offline")

    def empty_fetch(url, dest, log, sha256=None, label=None):
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        _sdl_zip(dest, dll=None)
    for f in (bad_fetch, empty_fetch):
        with _Stubs(fetch=f):
            bl.ensure_sdl(P, True, lines.append)       # must not raise
        check(os.path.isfile(P.sdldir + ".failed"), "a failure is marked")
        os.remove(P.sdldir + ".failed")
    check(not os.path.exists(os.path.join(P.game, "SDL3.dll")) and not bl.sdl_current(P), lines)
    check(sum("could not be set up" in l for l in lines) == 2, lines)


@windows_flow
def test_a_failed_sdl_download_waits_a_day(d):
    P = bl.Paths(d)
    os.makedirs(P.game)
    tries = []

    def bad_fetch(url, dest, log, sha256=None, label=None):
        tries.append(1)
        raise bl.Fail("offline")

    def good_fetch(url, dest, log, sha256=None, label=None):
        tries.append(2)
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        _sdl_zip(dest)
    lines = []
    with _Stubs(fetch=bad_fetch):
        bl.ensure_sdl(P, True, lines.append)
        bl.ensure_sdl(P, True, lines.append)           # within a day: not tried again
    check(tries == [1] and any("less than a day ago" in l for l in lines), (tries, lines))
    old = os.path.getmtime(P.sdldir + ".failed") - 2 * 86400
    os.utime(P.sdldir + ".failed", (old, old))
    with _Stubs(fetch=good_fetch):
        bl.ensure_sdl(P, True, lines.append)           # a day later: tried, and the mark goes
    check(tries == [1, 2] and bl.sdl_current(P) and not os.path.exists(P.sdldir + ".failed"), (tries, lines))


def test_sdl_is_windows_only(d):
    with linux_flow():
        P = bl.Paths(d)
        lines = []
        bl.ensure_sdl(P, True, lines.append)
    check(lines == [] and not os.path.exists(P.sdldir), lines)


def test_sdl_unmarked_folder_is_not_current(d):
    P = bl.Paths(d)
    os.makedirs(P.sdldir)
    with open(os.path.join(P.sdldir, "SDL3.dll"), "wb") as f:
        f.write(b"x")
    check(not bl.sdl_current(P), "an unmarked SDL folder has no pinned version")


def test_dump_constants_match_the_manifest(d):
    import json
    with open(os.path.join(HERE, "..", "recomplauncher.json"), encoding="utf-8") as f:
        m = json.load(f)
    entries = []
    def walk(o):   # every "dumps" list, wherever the manifest keeps it
        if isinstance(o, dict):
            for k, v in o.items():
                if k == "dumps" and isinstance(v, list):
                    entries.extend(v)
                walk(v)
        elif isinstance(o, list):
            for v in o:
                walk(v)
    walk(m)
    redump = [e for e in entries if "Redump 12389" in e.get("name", "")]
    check(len(redump) == 1 and redump[0].get("size") == bl.DUMP_SIZE and int(redump[0].get("crc32", "0"), 16) == bl.DUMP_CRC32,
          "DUMP_SIZE / DUMP_CRC32 are the Redump 12389 entry's values in recomplauncher.json")


def test_dump_check_kinds(d):
    """match, modified (same size, other bytes), incomplete (other size), unchecked (.iso); cached per image"""
    C = bl.Config(os.path.join(d, "cfg.json"))
    sync = b"\x00" + b"\xff" * 10 + b"\x00"
    good = ((sync + bytes(range(256)) * 10)[:2352]) * 4    # 4 raw sectors, each with the sync bytes
    old = bl.DUMP_SIZE, bl.DUMP_CRC32
    bl.DUMP_SIZE, bl.DUMP_CRC32 = len(good), bl.zlib.crc32(good)
    try:
        def img(name, data):
            p = os.path.join(d, name)
            with open(p, "wb") as f:
                f.write(data)
            return p
        check(bl.dump_check(C, img("a.bin", good))[0] == "match", "the dump itself matches")
        check(bl.dump_check(C, img("b.bin", good[:-1] + b"\x01"))[0] == "modified", "one byte changed: modified")
        check(bl.dump_check(C, img("c.bin", good[:2352 * 3]))[0] == "incomplete", "a sector short: incomplete")
        check(bl.dump_check(C, img("d.iso", b"\0" * 2048 * 5))[0] == "unchecked", "a .iso cannot be compared")
        check(bl.dump_check(C, img("e.bin", b"\0" * 2352 * 4))[0] == "unchecked", "no sync bytes: not a raw image")
        with open(os.path.join(d, "two.cue"), "w") as f:
            f.write('FILE "a.bin" BINARY\n  TRACK 01 MODE2/2352\nFILE "b.bin" BINARY\n  TRACK 02 AUDIO\n')
        check(bl.dump_check(C, os.path.join(d, "two.cue"))[0] == "unchecked", "a two-file .cue is not compared")
        C.d["dumpcheck"] = None                              # a damaged cache is checked again, not an error
        check(bl.dump_check(C, os.path.join(d, "a.bin"))[0] == "match", "a damaged cache: checked again")
    finally:
        bl.DUMP_SIZE, bl.DUMP_CRC32 = old


def test_replaced_image_changes_every_cache_key(d):
    """a same-size image put in place of the old one with the old time: the generated code's key (regen_key, via
    image_fingerprint) and the Redump check's cache both see it (one fingerprint)"""
    C = bl.Config(os.path.join(d, "cfg.json"))
    p = os.path.join(d, "a.bin")
    with open(p, "wb") as f:
        f.write(b"\x01" * 4096)
    st = os.stat(p)
    fp1 = bl.image_fingerprint(p)
    bl.dump_check(C, p)
    tmp = os.path.join(d, "new.bin")
    with open(tmp, "wb") as f:
        f.write(b"\x02" * 4096)
    os.replace(tmp, p)
    os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))         # the old size and modification time
    fp2 = bl.image_fingerprint(p)
    check(fp1 != fp2, "a replaced image gets another fingerprint")
    check(fp2 not in C.get("dumpcheck") and fp1 in C.get("dumpcheck"), "the Redump cache is keyed by the same fingerprint")


def test_play_refuses_a_build_from_another_image(d):
    """play / run start the installed game only if it is from this image: a failed build after a new image was
    translated (the exe could not be replaced) keeps the old record, so play refuses; the same game files under
    another fingerprint start; a build from before the record (v1.0.5) starts unchecked"""
    P = bl.Paths(d)
    os.makedirs(P.game)
    open(P.exe, "w").close()
    iso = os.path.join(d, "game.iso")
    _make_iso(iso)
    fp = bl.image_fingerprint(iso)
    content = "content-of-iso"
    started = []

    class Proc:
        pid = 4242

        def wait(self, *a):
            return 0
    old = (bl.subprocess.Popen, bl.end_with_us, bl.disc_content_key)
    try:
        bl.subprocess.Popen, bl.end_with_us = (lambda args, **kw: started.append(1) or Proc()), (lambda proc: None)
        bl.disc_content_key = lambda read: content if read("SLUS_201.59") == b"slus!" else "other"
        # generation from this image succeeded (gen_image), the exe replacement failed: exe_image is the old game's
        C = _FakeConfig(disc=iso, gen_image=[fp, content], exe_image=["old-fp", "old-content"])
        expect_fail(lambda: bl.play(P, C, lambda s: None), "built from another disc image")
        check(not started, "the old game was not started")
        # a stop half-way through swapping the game files: refused
        expect_fail(lambda: bl.play(P, _FakeConfig(disc=iso, exe_image=["building", ""]), lambda s: None), "another disc image")
        check(not started, "a half-built game was not started")
        # the same game files under another fingerprint (moved, copied): starts; play writes no settings
        C = _FakeConfig(disc=iso, exe_image=["moved-fp", content])
        bl.play(P, C, lambda s: None)
        check(started and C.get("exe_image") == ["moved-fp", content], ("same game starts", C.get("exe_image")))
        # run's own words cannot point the game at another image
        started.clear()
        expect_fail(lambda: bl.play(P, _FakeConfig(disc=iso), lambda s: None, extra=["--image", iso]), "not --image")
        check(not started, "no start with --image in the words")
        # a build from before the record (updated from v1.0.5): starts unchecked
        started.clear()
        bl.play(P, _FakeConfig(disc=iso), lambda s: None)
        check(started, "an old build without a record starts")
    finally:
        bl.subprocess.Popen, bl.end_with_us, bl.disc_content_key = old


def test_built_ok_never_trusts_a_half_swapped_game(d):
    """a build that stopped between the exe and ELF swaps (exe_image "building") is built again"""
    P = bl.Paths(d)
    os.makedirs(P.game); os.makedirs(P.gen)
    open(P.exe, "w").close(); open(os.path.join(P.game, bl.GAME_EXE), "w").close()
    old = bl.build_key
    try:
        bl.build_key = lambda P: "k"
        check(bl.built_ok(P, _FakeConfig(build_key="k", exe_image=["fp", "c"])), "a finished build is up to date")
        check(not bl.built_ok(P, _FakeConfig(build_key="k", exe_image=["building", ""])), "a half swap is not")
    finally:
        bl.build_key = old


def test_up_to_date_game_takes_the_generated_image(d):
    """every "up to date" path (prepare's Already built, compile_game) brings the game's ELF and its disc record
    to the image the code was made from: a retry after a stop between the two is not left half done"""
    P = bl.Paths(d)
    os.makedirs(P.game); os.makedirs(P.discfiles)
    with open(os.path.join(P.game, bl.GAME_EXE), "wb") as f:
        f.write(b"old elf")
    with open(os.path.join(P.discfiles, bl.GAME_EXE), "wb") as f:
        f.write(b"new elf")
    C = _FakeConfig(gen_image=["fpB", "cB"], exe_image=["fpA", "cA"])
    bl.adopt_generated_image(P, C, lambda s: None)
    check(open(os.path.join(P.game, bl.GAME_EXE), "rb").read() == b"new elf", "the ELF is the new image's")
    check(C.get("exe_image") == ["fpB", "cB"], ("the record names it", C.get("exe_image")))
    os.remove(os.path.join(P.discfiles, bl.GAME_EXE))             # the extracted ELF gone: no record taken
    C = _FakeConfig(gen_image=["fpC", "cC"], exe_image=["fpA", "cA"])
    bl.adopt_generated_image(P, C, lambda s: None)
    check(C.get("exe_image") == ["fpA", "cA"], "no extracted ELF: the record stays")
    C = _FakeConfig(exe_image=["fpA", "cA"])                      # no generated record: nothing changes
    bl.adopt_generated_image(P, C, lambda s: None)
    check(C.get("exe_image") == ["fpA", "cA"], "no gen_image: the record stays")


def test_runner_release_words_and_python(d):
    # recomplauncher.json starts the release's Python with "-I {install}/bmx2launcher.py" first: main leaves them out
    seen = []
    old_cli, old_attach = bl.cli, bl.attach_std_streams
    bl.cli, bl.attach_std_streams = (lambda argv: seen.append(argv) or 0), (lambda: None)
    try:
        bl.main(["-I", os.path.join(d, "bmx2launcher.py"), "--root", d, "status"])
    finally:
        bl.cli, bl.attach_std_streams = old_cli, old_attach
    check(seen == [["--root", d, "status"]], "the -I and script words are left out: %r" % seen)
    # a release's renamed pythonw.exe runs the code translator with python.exe beside it
    py = os.path.join(d, "python")
    os.makedirs(py)
    for n in ("Dave Mirra Freestyle BMX 2.exe", "python.exe"):
        open(os.path.join(py, n), "wb").close()
    old_exe, old_frozen, old_win = sys.executable, bl.FROZEN, bl.WIN
    sys.executable, bl.FROZEN, bl.WIN = os.path.join(py, "Dave Mirra Freestyle BMX 2.exe"), False, True
    try:
        check(bl.Paths(d).tool_python == os.path.join(py, "python.exe"), "the console Python beside the runner")
    finally:
        sys.executable, bl.FROZEN, bl.WIN = old_exe, old_frozen, old_win


def test_mkrelease_refuses_a_changed_python_or_manifest(d):
    spec2 = importlib.util.spec_from_file_location("mkrelease", os.path.join(HERE, "mkrelease.py"))
    mk = importlib.util.module_from_spec(spec2)
    spec2.loader.exec_module(mk)
    pins = {"python.exe": bl.hashlib.sha256(b"py").hexdigest(), "python312._pth": bl.hashlib.sha256(b"x\n#import site\n").hexdigest()}
    pyd = os.path.join(d, "py")
    os.makedirs(pyd)
    with open(os.path.join(pyd, mk.MARK), "w") as f:
        f.write(mk.PY_NAME)
    with open(os.path.join(pyd, "python.exe"), "wb") as f:
        f.write(b"changed")
    with open(os.path.join(pyd, "python312._pth"), "wb") as f:
        f.write(b"x\n#import site\n")
    try:
        mk.python_files(["--python-dir", pyd], pins, lambda rel: b"")
        raise AssertionError("a changed python.exe was taken")
    except SystemExit as e:
        check("changed ['python.exe']" in str(e), "names the changed file: %s" % e)
    bad = b'{"start": {"program": ["x.exe"], "args": []}, "prepare": {"program": ["x.exe"], "args": []}}'
    try:
        mk.main(["v1.2.1", d, "c.exe", "n.txt", "--python-dir", pyd], pins, lambda rel: bad)
        raise AssertionError("a manifest that does not start the runner was packed")
    except SystemExit as e:
        check("does not run" in str(e), "says the manifest does not run the runner: %s" % e)


def main():
    tests = [v for k, v in sorted(globals().items()) if k.startswith("test_")]
    failed = 0
    for t in tests:
        d = tempfile.mkdtemp(prefix="bmx2lt-")
        try:
            t(d)
            print("ok   %s" % t.__name__)
        except Exception as e:      # report every test, then exit non-zero
            failed += 1
            print("FAIL %s: %r" % (t.__name__, e))
        finally:
            shutil.rmtree(d, ignore_errors=True)
    print("%d of %d passed" % (len(tests) - failed, len(tests)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
