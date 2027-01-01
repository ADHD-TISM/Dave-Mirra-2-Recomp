#!/bin/sh
# The Windows PC reference for phone_test.sh: the game with the null GS back end (android/gs_null.c), which
# draws nothing and counts what would be drawn. Its EE memory and vertex hashes after a scripted run are
# phone_test.sh's WANT_EE and WANT_GS (run it with the same PAD_SCRIPT, frames, GS_HASH=1 and EE_DUMP=).
#   G=<folder holding gen/, gen_iop/ and gen_vu/ (the PC setup's output)> sh android/build_pc.sh
# Output: build/pcnull/bmx2null.exe. Needs llvm-mingw clang on PATH.
set -e
cd "$(dirname "$0")/.."
: "${G:?set G to the folder that holds gen/, gen_iop/ and gen_vu/}"
export G
O=build/pcnull; mkdir -p $O; rm -f $O/dxpresent.c.o   # not part of this build (a stale one breaks the link)
{ ls "$G"/gen/*.c "$G"/gen_iop/*.c; ls runtime/*.c | grep -vE 'gs_gl|stubs|dxpresent'; echo android/gs_null.c; } | tr '\n' '\0' |
  xargs -0 -P16 -I{} sh -c 'clang -O2 -fno-strict-aliasing -fwrapv -w -Iruntime -I"$G/gen" -I"$G/gen_vu" -c "$1" -o "build/pcnull/$(basename "$1").o" || exit 255' sh {}
RLA=third_party/rl_achievements
clang -O2 -w -c third_party/libchdr_all.c -o $O/chd.o
clang -O2 -w -DRC_DISABLE_LUA -I$RLA/include -I$RLA/third_party/rcheevos/include -I$RLA/third_party/rcheevos/src -I$RLA/third_party/cjson \
  -c third_party/rl_achievements_all.c -o $O/rla.o
clang $O/*.o -o $O/bmx2null.exe -Wl,--stack,67108864 -lwinmm -lgdi32 -luser32 -lopengl32
echo "built $O/bmx2null.exe"
