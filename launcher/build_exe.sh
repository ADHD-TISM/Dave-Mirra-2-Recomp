#!/bin/sh
# Build the program: launcher/dist/Dave Mirra Freestyle BMX 2.exe with its _internal folder (Python and the
# packed files) next to it. It has no window: RecompLauncher runs it (recomplauncher.json), and it builds the game
# from the player's disc and starts it. One-folder mode, not one-file: a one-file program unpacks itself to a
# temporary folder at every start, which virus scanners read as a dropper (VirusTotal, v0.2.4: 4/68 one-file,
# 2/68 one-folder).
# Needs Python 3 and PyInstaller 6 or later (python -m pip install pyinstaller).
# DIST=<folder> builds into another folder.
# RELEASE_TAG=<version> (launcher/release.sh sets it) packs that project version in: the setup step ("prepare")
# then installs exactly it, not the newest one.
# PYI_SRC=<a PyInstaller source tree> builds with that PyInstaller and its bootloader, built from source by
# launcher/build_bootloader.sh (fewer false alarms from virus scanners than the prebuilt one). Without it, the
# installed PyInstaller is used, as before. Windows releases only; it replaces any PYTHONPATH.
set -e
if [ -n "$PYI_SRC" ] && [ "$TOOLS_ONLY" != 1 ]; then   # TOOLS_ONLY: no PyInstaller, so no bootloader check
    SRC_DIR=$(CDPATH= cd -- "$PYI_SRC" 2>/dev/null && pwd) || { echo "no folder $PYI_SRC" >&2; exit 2; }
    PYI_SRC=$SRC_DIR   # absolute: the build below runs from another folder
    [ -f "$PYI_SRC/PyInstaller/bootloader/Windows-64bit-intel/runw.exe" ] || { echo "no bootloader in $PYI_SRC (run launcher/build_bootloader.sh)" >&2; exit 2; }
    PYTHONPATH=$(cygpath -w "$PYI_SRC" 2>/dev/null || echo "$PYI_SRC")
    export PYTHONPATH
    # fail rather than quietly build with the installed PyInstaller and its prebuilt bootloader
    ${PYTHON:-python} -c 'import os, sys, PyInstaller; sys.exit(not os.path.samefile(os.path.dirname(PyInstaller.__file__), os.path.join(sys.argv[1], "PyInstaller")))' "$PYTHONPATH" \
      || { echo "PyInstaller is not taken from $PYI_SRC" >&2; exit 2; }
fi
OUT=${DIST:-$(dirname "$0")/dist}
mkdir -p "$OUT"
OUT=$(CDPATH= cd -- "$OUT" && pwd)
CDPATH= cd -- "$(dirname -- "$0")"
WORK=../work/launcher_pyi
mkdir -p "$WORK"
WORK=$(CDPATH= cd -- "$WORK" && pwd)
printf '%s\n' "$RELEASE_TAG" > "$WORK/release_tag.txt"   # empty without RELEASE_TAG: then the newest is taken
# chdread.exe reads CHD images for the program (Python cannot decode them). It goes next to the program in OUT
# (release.sh puts it in the zip), not packed inside it: a program that unpacks and runs another looks like a
# dropper to virus scanners. Also left next to bmx2launcher.py for runs from source.
# Needs clang for Windows (llvm-mingw); CC=<compiler> picks another.
R=../bmx2recomp
${CC:-clang} -O2 -w -municode -static "$R/tools/chdread.c" "$R/runtime/chd_disc.c" "$R/third_party/libchdr_all.c" \
  -o "$WORK/chdread.exe"
cp "$WORK/chdread.exe" chdread.exe
cp "$WORK/chdread.exe" "$OUT/chdread.exe"
# the licences of the code built into the program and chdread.exe (libchdr and its codecs, and Python), for
# THIRD_PARTY_NOTICES.txt: packed into the program's _internal folder and put next to it (release.sh adds it to the zip)
${PYTHON:-python} -I - "$R/third_party/libchdr" "$WORK/THIRD_PARTY_NOTICES.txt" "${TOOLS_ONLY:-0}" <<'EOF'
import os, re, sys
top, out, tools_only = sys.argv[1], sys.argv[2], sys.argv[3] == "1"
def read(*p):
    with open(os.path.join(top, *p), encoding="utf-8") as f:
        return f.read()
miniz = re.search(r"/\*{10,}(.*?)\*{10,}/", read("deps", "miniz-3.1.2", "miniz.c"), re.S).group(1)
miniz = "\n".join(l.strip(" *") for l in miniz.splitlines()).strip()
flac = read("include", "dr_libs", "dr_flac.h")
flac = flac[flac.index("This software is available as a choice"):]
flac = flac[:flac.index("*/")].strip()
giles = read("src", "libchdr_chd.c")   # libchdr's MAME-derived files: Aaron Giles's BSD-3, notice required in binaries
end = "POSSIBILITY OF SUCH DAMAGE."
giles = giles[giles.index("Copyright Aaron Giles"):giles.index(end) + len(end)]
giles = "\n".join(l[4:] if l.startswith("    ") else l for l in giles.splitlines())
parts = [("libchdr (CHD reading, in chdread.exe)", read("LICENSE.txt").strip()),
         ("libchdr's MAME code: chd, huffman, bitstream, cdrom, flac, avhuff (in libchdr)", giles),
         ("Zstandard 1.5.7 (in libchdr)", read("deps", "zstd-1.5.7", "LICENSE").strip()),
         ("miniz 3.1.2 (in libchdr)", miniz),
         ("LZMA SDK 26.02 (in libchdr)", read("deps", "lzma-26.02", "LICENSE").strip()),
         ("dr_flac (in libchdr)", flac)]
py = os.path.join(sys.base_prefix, "LICENSE.txt")
if tools_only:   # the release's own Python brings its licence (mkrelease.py adds it)
    py = None     # Python's, with the libraries it bundles (OpenSSL, bzip2, libffi, ...)
if py and not os.path.isfile(py):
    sys.exit("no %s: build with a full Python install, so its licences go in the notices" % py)
if py:
    with open(py, encoding="utf-8", errors="replace") as f:
        parts.append(("Python %d.%d (the program runs on it)" % sys.version_info[:2], f.read().strip()))
with open(out, "w", encoding="utf-8", newline="\r\n") as f:
    f.write("chdread.exe contains the following third-party code.\n" if tools_only else
            "Dave Mirra Freestyle BMX 2.exe, its _internal folder and chdread.exe contain the following third-party code.\n")
    for name, text in parts:
        f.write("\n" + "=" * 78 + "\n" + name + "\n" + "=" * 78 + "\n\n" + text + "\n")
EOF
cp "$WORK/THIRD_PARTY_NOTICES.txt" "$OUT/THIRD_PARTY_NOTICES.txt"
# release.sh: the Windows release runs bmx2launcher.py with its own Python (mkrelease.py), so no PyInstaller program
[ "$TOOLS_ONLY" = 1 ] && { echo "built chdread.exe and THIRD_PARTY_NOTICES.txt in $OUT"; exit 0; }
PROG="Dave Mirra Freestyle BMX 2"
# Windows version info (product, company, version) in the exe, as the PS1 games' launchers have: without it
# Microsoft Defender's machine-learning check flagged v1.2.0's program on VirusTotal. The numbers are RELEASE_TAG's
# first three (v1.2.1 -> 1.2.1.0), each 65535 at most (Windows' limit); without a tag, 0.0.0.0.
NUMS=$(printf '%s\n' "$RELEASE_TAG" | sed 's/^v//; s/[^0-9.].*//' | awk -F. '{for (i = 1; i <= 3; i++) if ($i > 65535) exit 1; printf "%d, %d, %d, 0", $1, $2, $3}') \
  || { echo "$RELEASE_TAG: Windows version numbers go up to 65535" >&2; exit 2; }
VER=$(printf '%s\n' "$NUMS" | sed 's/, /./g')
cat > "$WORK/version_info.txt" <<VEOF
VSVersionInfo(
  ffi=FixedFileInfo(filevers=($NUMS), prodvers=($NUMS), mask=0x3f, flags=0x0, OS=0x40004, fileType=0x1, subtype=0x0, date=(0, 0)),
  kids=[
    StringFileInfo([StringTable('040904B0', [
      StringStruct('CompanyName', 'ADHD-TISM'),
      StringStruct('FileDescription', '$PROG'),
      StringStruct('FileVersion', '$VER'),
      StringStruct('InternalName', '$PROG'),
      StringStruct('LegalCopyright', 'Copyright (c) 2026 ADHD-TISM. MIT License.'),
      StringStruct('OriginalFilename', '$PROG.exe'),
      StringStruct('ProductName', '$PROG'),
      StringStruct('ProductVersion', '$VER')])]),
    VarFileInfo([VarStruct('Translation', [1033, 1200])])
  ]
)
VEOF
# our own icon (make_icon.py draws it; no game art): an exe with none also looked suspect to Defender's check
${PYTHON:-python} -I make_icon.py "$WORK/icon.ico"
rm -rf "$WORK/onedir"
${PYTHON:-python} -m PyInstaller --onedir --windowed --noconfirm --clean --name "$PROG" \
  --version-file "$WORK/version_info.txt" --icon "$WORK/icon.ico" \
  --add-data "$WORK/release_tag.txt:." --add-data "$WORK/THIRD_PARTY_NOTICES.txt:." \
  --distpath "$WORK/onedir" --workpath "$WORK" --specpath "$WORK" bmx2launcher.py
# PyInstaller makes <dist>/<name>/<name>.exe + _internal; put both at the top of OUT, replacing an older build
[ -f "$WORK/onedir/$PROG/$PROG.exe" ] && [ -d "$WORK/onedir/$PROG/_internal" ] || { echo "PyInstaller made no $PROG.exe with _internal" >&2; exit 2; }
rm -rf "$OUT/_internal" "$OUT/$PROG.exe"
mv "$WORK/onedir/$PROG/$PROG.exe" "$WORK/onedir/$PROG/_internal" "$OUT/"
echo "built $OUT/$PROG.exe with _internal, and chdread.exe next to it"
