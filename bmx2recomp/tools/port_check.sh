#!/bin/sh
# Builds tools/port_check.c with the whole runtime (macOS or Linux; a C compiler and SDL2) and runs its checks.
# No game code or game data is used.
# usage: sh tools/port_check.sh [folder]     (builds in <folder>/port_check; default: build)
set -e
cd "$(dirname "$0")/.."
OUT=${1:-build}/port_check
mkdir -p "$OUT"
CC=${CC:-cc}
SDL_CFLAGS=$(sdl2-config --cflags); SDL_LIBS=$(sdl2-config --libs)
# -ffp-contract=off: no fused multiply-add (arm64 would use it, and results would differ from x86-64)
CFLAGS="-O2 -g -fno-strict-aliasing -fwrapv -ffp-contract=off -fsigned-char -Wall -Wno-unused-but-set-variable -Wno-unused-function -Wno-misleading-indentation -Iruntime $SDL_CFLAGS"
RLA=third_party/rl_achievements
rm -f "$OUT"/*.o
for f in runtime/*.c; do
  case $f in runtime/gs_gl.c) continue ;; runtime/main.c) D=-Dmain=unused_main ;; *) D= ;; esac   # port_check.c has gs_gl.c in it, and its own main
  $CC $CFLAGS $D -c "$f" -o "$OUT/$(basename "$f" .c).o"
done
$CC -O2 -w -c third_party/libchdr_all.c -o "$OUT/libchdr_all.o"
$CC -O2 -w -DRC_DISABLE_LUA -I$RLA/include -I$RLA/third_party/rcheevos/include -I$RLA/third_party/rcheevos/src \
  -I$RLA/third_party/cjson -c third_party/rl_achievements_all.c -o "$OUT/rl_achievements_all.o"
$CC $CFLAGS -c tools/port_check.c -o "$OUT/port_check.o"
case "$(uname -s)" in
  Darwin) GL="-framework OpenGL" ;;
  *) GL="-lGL -lEGL" ;;
esac
$CC -g "$OUT"/*.o -o "$OUT/port_check" $SDL_LIBS $GL -lm -lpthread
R=0
for t in cpu "gl 1" "gl 2" window; do
  "$OUT/port_check" $t || { echo "port_check $t: FAILED"; R=1; }
done
exit $R
