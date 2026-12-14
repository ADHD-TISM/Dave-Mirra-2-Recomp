"""The licence notices of the third-party code built into libbmx2.so, for the APK (assets/NOTICES.txt).
   python -I android/notices.py <out file>      (run from bmx2recomp/)"""
import os, re, sys

TP = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "third_party")


def read(*p):
    with open(os.path.join(TP, *p), encoding="utf-8") as f:
        return f.read()


def main(out):
    chd = ("libchdr",)
    miniz = re.search(r"/\*{10,}(.*?)\*{10,}/", read(*chd, "deps", "miniz-3.1.2", "miniz.c"), re.S).group(1)
    miniz = "\n".join(l.strip(" *") for l in miniz.splitlines()).strip()
    flac = read(*chd, "include", "dr_libs", "dr_flac.h")
    flac = flac[flac.index("This software is available as a choice"):]
    flac = flac[:flac.index("*/")].strip()
    stb = read("stb_truetype.h")
    stb = stb[stb.index("ALTERNATIVE A - MIT License"):]
    stb = stb[:stb.index("*/")].strip()
    rla = ("rl_achievements",)
    md5 = read(*rla, "third_party", "rcheevos", "src", "util", "md5.c")   # zlib-style licence, not rcheevos's MIT
    md5 = md5[md5.index("Copyright (C)"):]
    md5 = md5[:md5.index("*/")].strip()
    # libchdr's MAME-derived files (chd, huffman, bitstream, cdrom, flac, avhuff): Aaron Giles's BSD-3
    giles = read(*chd, "src", "libchdr_chd.c")
    end = "POSSIBILITY OF SUCH DAMAGE."
    giles = giles[giles.index("Copyright Aaron Giles"):giles.index(end) + len(end)]
    giles = "\n".join(l[4:] if l.startswith("    ") else l for l in giles.splitlines())
    parts = [("libchdr (CHD disc images)", read(*chd, "LICENSE.txt")),
             ("libchdr's MAME code: chd, huffman, bitstream, cdrom, flac, avhuff (in libchdr)", giles),
             ("Zstandard 1.5.7 (in libchdr)", read(*chd, "deps", "zstd-1.5.7", "LICENSE")),
             ("miniz 3.1.2 (in libchdr)", miniz),
             ("LZMA SDK 26.02 (in libchdr)", read(*chd, "deps", "lzma-26.02", "LICENSE")),
             ("dr_flac (in libchdr)", flac),
             ("stb_truetype (the menu's font)", stb),
             ("Recomp Achievements", read(*rla, "LICENSE")),
             ("rcheevos (in Recomp Achievements)", read(*rla, "third_party", "rcheevos", "LICENSE")),
             ("rcheevos's md5.c (in Recomp Achievements)", md5),
             ("cJSON (in Recomp Achievements)", read(*rla, "third_party", "cjson", "LICENSE"))]
    with open(os.path.join(TP, "..", "..", "LICENSE"), encoding="utf-8") as f:   # the project's own MIT licence
        own = f.read()
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("This app: Dave Mirra Freestyle BMX 2 recomp\n" + "=" * 60 + "\n\n" + own.strip() + "\n\n")
        f.write("This app contains the following third-party code.\n")
        for name, text in parts:
            f.write("\n" + "=" * 60 + "\n" + name + "\n" + "=" * 60 + "\n\n" + text.strip() + "\n")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
