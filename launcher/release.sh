#!/bin/sh
# Pack a release: DaveMirraFreestyleBMX2-<version>-Windows-x64.zip with "Dave Mirra Freestyle BMX 2.exe" and its
# _internal folder (the program needs both), chdread.exe (reads CHD images; beside the program, not packed inside
# it), recomplauncher.json (RecompLauncher installs from it) and THIRD_PARTY_NOTICES.txt (the licences of the code
# in them) at the top, and DaveMirraFreestyleBMX2-<version>-Linux-x86_64.tar.gz (see the end).
# For Windows, build PyInstaller's bootloader from source first (launcher/build_bootloader.sh) and pass
# PYI_SRC=<its source tree>: virus scanners flag the prebuilt one less often then.
# Attach both to the GitHub release.
# usage: sh launcher/release.sh v1.2.3 [out folder]      (out folder: launcher/dist)
# Needs what build_exe.sh needs.
set -e
V=${1:?usage: sh launcher/release.sh <version, like v1.2.3> [out folder]}
# the packed program only takes a version of this form (release_tag and version_tuple in bmx2launcher.py)
if ! printf '%s\n' "$V" | grep -Eq '^v[0-9]+(\.[0-9]+)*$'; then
    echo "the version must look like v1.2.3, not $V" >&2; exit 2
fi
# players' setup step downloads the project at this tag, so it must be this commit, here and on GitHub
# (TRY_RELEASE=1 skips these checks, for a test zip that is never published)
if [ "$TRY_RELEASE" != 1 ]; then
    REPO_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
    G() { git -C "$REPO_DIR" "$@"; }   # the repository, wherever this is run from (its path may have spaces)
    HEAD=$(G rev-parse HEAD)
    [ -z "$(G status --porcelain --untracked-files=no)" ] || { echo "the working tree has changes: commit them first" >&2; exit 2; }
    [ "$(G rev-parse "$V^{commit}" 2>/dev/null)" = "$HEAD" ] || { echo "tag $V is not on HEAD" >&2; exit 2; }
    # on GitHub the tag must name this commit too (^{} is an annotated tag's commit; a plain tag has none)
    REFS=$(G ls-remote --tags origin)   # matched exactly: ls-remote's own patterns also match the end of longer names
    REMOTE=$(printf '%s\n' "$REFS" | awk -v r="refs/tags/$V^{}" '$2 == r { print $1 }')
    [ -n "$REMOTE" ] || REMOTE=$(printf '%s\n' "$REFS" | awk -v r="refs/tags/$V" '$2 == r { print $1 }')
    [ "$REMOTE" = "$HEAD" ] || { echo "tag $V on origin is ${REMOTE:-missing}, not HEAD: push the tag" >&2; exit 2; }
fi
OUT=${2:-$(dirname -- "$0")/dist}
mkdir -p "$OUT"
OUT=$(CDPATH= cd -- "$OUT" && pwd)
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
RELEASE_TAG="$V" DIST="$OUT" sh "$HERE/build_exe.sh"
ZIP="$OUT/DaveMirraFreestyleBMX2-$V-Windows-x64.zip"
${PYTHON:-python} -c '
import os, sys, zipfile
out, internal, files = sys.argv[1], sys.argv[2], sys.argv[3:]
with zipfile.ZipFile(out + ".tmp", "w", zipfile.ZIP_DEFLATED) as z:
    for f in files:
        z.write(f, os.path.basename(f))
    n = 0
    for r, ds, fs in os.walk(internal):
        ds.sort()
        for f in sorted(fs):
            p = os.path.join(r, f)
            z.write(p, "_internal/" + os.path.relpath(p, internal).replace(os.sep, "/"))
            n += 1
if not n:
    os.remove(out + ".tmp")
    sys.exit("%s is empty" % internal)
os.replace(out + ".tmp", out)
' "$ZIP" "$OUT/_internal" "$OUT/Dave Mirra Freestyle BMX 2.exe" "$OUT/chdread.exe" "$HERE/../recomplauncher.json" "$OUT/THIRD_PARTY_NOTICES.txt" "$HERE/../LICENSE"
echo "packed $ZIP"
# Linux: DaveMirraFreestyleBMX2-<version>-Linux-x86_64.tar.gz with the program "Dave Mirra Freestyle BMX 2"
# (linux_program.sh: runs bmx2launcher.py with the system's Python 3), bmx2launcher.py, release_tag.txt (the pinned
# project version), recomplauncher.json and the project's LICENSE. No binaries: the game and chdread are built
# on the player's PC.
TGZ="$OUT/DaveMirraFreestyleBMX2-$V-Linux-x86_64.tar.gz"
${PYTHON:-python} -c '
import io, os, sys, tarfile, time
out, tag, prog, launcher, manifest, lic = sys.argv[1:]
def add(t, name, data, mode):
    i = tarfile.TarInfo(name); i.size = len(data); i.mode = mode; i.mtime = int(time.time())
    t.addfile(i, io.BytesIO(data))
def read(p):
    with open(p, "rb") as f:
        return f.read().replace(b"\r\n", b"\n")     # a Windows checkout may have CRLF: sh and python want LF
with tarfile.open(out + ".tmp", "w:gz") as t:
    add(t, "Dave Mirra Freestyle BMX 2", read(prog), 0o755)
    add(t, "bmx2launcher.py", read(launcher), 0o644)
    add(t, "release_tag.txt", (tag + "\n").encode(), 0o644)
    add(t, "recomplauncher.json", read(manifest), 0o644)
    add(t, "LICENSE", read(lic), 0o644)              # the project licence (the in-game Licences page points here)
os.replace(out + ".tmp", out)
' "$TGZ" "$V" "$HERE/linux_program.sh" "$HERE/bmx2launcher.py" "$HERE/../recomplauncher.json" "$HERE/../LICENSE"
echo "packed $TGZ"
