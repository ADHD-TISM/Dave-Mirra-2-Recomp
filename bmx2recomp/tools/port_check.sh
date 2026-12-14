#!/bin/sh
# Builds tools/port_check.c with the whole runtime (macOS or Linux; a C compiler and SDL2) and runs its checks.
# No game code or game data is used.
# usage: sh tools/port_check.sh [folder]     (builds in <folder>/port_check; default: build)
set -e
cd "$(dirname "$0")/.."
OUT=${1:-build}/port_check
mkdir -p "$OUT"
CC=${CC:-cc}
if [ -n "$SDL2_FW" ]; then   # macOS: the SDL2.framework the setup step installs (tools/sdl2), as players build
  SDL_CFLAGS="-F$SDL2_FW -I$SDL2_FW/SDL2.framework/Headers";   # -F: its headers include <SDL2/...>
  SDL_LIBS="-F$SDL2_FW -framework SDL2 -Wl,-rpath,$SDL2_FW"
else
  SDL_CFLAGS=$(sdl2-config --cflags); SDL_LIBS=$(sdl2-config --libs)
fi
# -ffp-contract=off: no fused multiply-add (arm64 would use it, and results would differ from x86-64)
CFLAGS="-O2 -g -fno-strict-aliasing -fwrapv -ffp-contract=off -fsigned-char -Wall -Wno-unused-but-set-variable -Wno-unused-function -Wno-misleading-indentation -Iruntime $SDL_CFLAGS"
RLA=third_party/rl_achievements
rm -f "$OUT"/*.o
BAD=   # every file is compiled, so one run shows all the errors
for f in runtime/*.c; do
  case $f in runtime/gs_gl.c) continue ;; runtime/main.c) D=-Dmain=unused_main ;; *) D= ;; esac   # port_check.c has gs_gl.c in it, and its own main
  $CC $CFLAGS $D -c "$f" -o "$OUT/$(basename "$f" .c).o" || BAD="$BAD $f"
done
$CC -O2 -w -c third_party/libchdr_all.c -o "$OUT/libchdr_all.o" || BAD="$BAD libchdr_all.c"
$CC -O2 -w -DRC_DISABLE_LUA -I$RLA/include -I$RLA/third_party/rcheevos/include -I$RLA/third_party/rcheevos/src \
  -I$RLA/third_party/cjson -c third_party/rl_achievements_all.c -o "$OUT/rl_achievements_all.o" || BAD="$BAD rl_achievements_all.c"
$CC $CFLAGS -c tools/port_check.c -o "$OUT/port_check.o" || BAD="$BAD tools/port_check.c"
[ -z "$BAD" ] || { echo "did not compile:$BAD"; exit 1; }
case "$(uname -s)" in
  Darwin) GL="-framework OpenGL -framework CoreFoundation -Wl,-stack_size,0x4000000" ;;   # the game's link: its first thread runs the game
  *) GL="-lGL -lEGL" ;;
esac
$CC -g "$OUT"/*.o -o "$OUT/port_check" $SDL_LIBS $GL -lm -lpthread
R=0
for t in cpu "gl 1" "gl 2" "window noresize" window; do
  "$OUT/port_check" $t || { echo "port_check $t: FAILED"; R=1; }
done
exit $R
