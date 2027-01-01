#!/bin/sh
# Pack a release: DaveMirraFreestyleBMX2-<version>-Windows-x64.zip (launcher/mkrelease.py: the signed embeddable
# Python runs bmx2launcher.py; with chdread.exe, recomplauncher.json and THIRD_PARTY_NOTICES.txt) and
# DaveMirraFreestyleBMX2-<version>-Linux-x86_64.tar.gz (see the end).
# For Windows pass the pinned embeddable Python: PY_EMBED_ZIP=<python-3.12.8-embed-amd64.zip from python.org> or
# PY_EMBED_DIR=<that zip unpacked, with python-version.txt> (mkrelease.py checks every file).
# Attach both to the GitHub release.
# usage: sh launcher/release.sh v1.2.3 [out folder]      (out folder: launcher/dist)
# Needs what build_exe.sh needs for chdread.exe (clang for Windows).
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
TOOLS_ONLY=1 RELEASE_TAG="$V" DIST="$OUT" sh "$HERE/build_exe.sh"     # chdread.exe and THIRD_PARTY_NOTICES.txt
if [ -n "$PY_EMBED_ZIP" ]; then PYOPT=--python-zip; PYPATH=$PY_EMBED_ZIP
elif [ -n "$PY_EMBED_DIR" ]; then PYOPT=--python-dir; PYPATH=$PY_EMBED_DIR
else echo "set PY_EMBED_ZIP or PY_EMBED_DIR (the pinned embeddable Python)" >&2; exit 2; fi
MKRELEASE_WORKTREE=$([ "$TRY_RELEASE" = 1 ] && echo 1 || echo 0) ${PYTHON:-python} -I "$HERE/mkrelease.py" "$V" "$OUT" "$OUT/chdread.exe" "$OUT/THIRD_PARTY_NOTICES.txt" "$PYOPT" "$PYPATH"
ZIP="$OUT/DaveMirraFreestyleBMX2-$V-Windows-x64.zip"
[ -f "$ZIP" ] || { echo "mkrelease.py made no $ZIP" >&2; exit 2; }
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
