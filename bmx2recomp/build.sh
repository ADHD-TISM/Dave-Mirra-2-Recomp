#!/bin/sh
# Build bmx2.exe (Windows, llvm-mingw clang) or bmx2 (Linux x86-64: gcc or clang
# + SDL2 + libGL; macOS arm64: clang + SDL2 + the OpenGL framework): generated EE code
# (gen/) + runtime. Objects cached in build/.
set -e
cd "$(dirname "$0")"
case "$(uname -s)" in Linux) LINUX=1 MAC= ;; Darwin) LINUX=1 MAC=1 ;; *) LINUX= MAC= ;; esac   # LINUX: any POSIX build
if [ -n "$LINUX" ]; then
  if [ -z "$CC" ]; then if command -v clang >/dev/null; then CC=clang; else CC=gcc; fi; fi
  if [ -n "$MAC" ] && [ -n "$SDL2_FW" ]; then   # macOS: a folder with SDL2.framework (the setup program's tools/sdl2)
    SDL_CFLAGS="-F$SDL2_FW -I$SDL2_FW/SDL2.framework/Headers";   # -F: its headers include <SDL2/...>
    SDL_LIBS="-F$SDL2_FW -framework SDL2 -Wl,-rpath,$SDL2_FW"
  else
    SDL_CFLAGS=$(sdl2-config --cflags 2>/dev/null || pkg-config --cflags sdl2) || { echo "SDL2 development files are missing (Debian/Ubuntu: apt install libsdl2-dev; macOS: set SDL2_FW to a folder with SDL2.framework)"; exit 1; }
    SDL_LIBS=$(sdl2-config --libs 2>/dev/null || pkg-config --libs sdl2)
  fi
  SDL_CFLAGS="$SDL_CFLAGS -Wno-misleading-indentation"   # gcc's style warning on one-line ifs the code uses throughout
else
  CC=${CC:-clang}
  SDL_CFLAGS=
fi
OPT=${OPT:--O2}
# objects per system: a Windows checkout used from WSL must not link Windows objects into a Linux build
if [ -n "$MAC" ]; then OBJ=build/obj-mac; elif [ -n "$LINUX" ]; then OBJ=build/obj-linux; else OBJ=build/obj; fi
export OBJ
mkdir -p $OBJ
# arm64: no fused multiply-add (results would differ from x86-64), and char signed as on x86-64
case "$(uname -m)" in arm64|aarch64) OPT="$OPT -ffp-contract=off -fsigned-char" ;; esac
CFLAGS="$OPT -g -fno-strict-aliasing -fwrapv -Wall -Wno-unused-but-set-variable -Iruntime -Igen -Igen_vu -Wno-unused-function $SDL_CFLAGS"
compile() {
  src=$1; obj=$OBJ/$(echo "$src" | tr '/' '_' | sed 's/\.c$/.o/')
  if [ ! -f "$obj" ] || [ "$src" -nt "$obj" ] || [ runtime/ee.h -nt "$obj" ]; then
    $CC $CFLAGS -c "$src" -o "$obj" || exit 1
  fi
}
[ -z "$BASH_VERSION" ] || export -f compile 2>/dev/null || true   # bash only (dash, Linux sh, stops at export -f)
export CC CFLAGS
ls gen/*.c gen_iop/*.c runtime/*.c | xargs -P 16 -I{} sh -c '
  src={}; obj=$OBJ/$(echo "$src" | tr "/" "_" | sed "s/\.c$/.o/")
  if [ ! -f "$obj" ] || [ "$src" -nt "$obj" ] || [ runtime/ee.h -nt "$obj" ] || [ runtime/rt.h -nt "$obj" ] || [ runtime/iop.h -nt "$obj" ] || { case "$src" in runtime/*) [ runtime/config.h -nt "$obj" ] || [ runtime/plat.h -nt "$obj" ] || { [ "$src" = runtime/font_posix.c ] && [ third_party/stb_truetype.h -nt "$obj" ]; } || [ runtime/gs.h -nt "$obj" ] || [ runtime/chd_disc.h -nt "$obj" ] || { [ "$src" = runtime/chd_disc.c ] && [ -n "$(find third_party/libchdr/include -newer "$obj" -name "*.h" | head -1)" ]; } || { [ "$src" = runtime/achievements.c ] && [ -n "$(find third_party/rl_achievements/include -newer "$obj" -name "*.h" | head -1)" ]; };; *) false;; esac; } || { [ "$src" = runtime/vu.c ] && [ -f gen_vu/vu1_rec.h ] && [ gen_vu/vu1_rec.h -nt "$obj" ]; }; then
    $CC $CFLAGS -c "$src" -o "$obj" || exit 255
  fi'
# libchdr (CHD images, runtime/chd_disc.c): third-party code, built once without warnings
if [ ! -f $OBJ/libchdr_all.o ] || [ -n "$(find third_party/libchdr third_party/libchdr_all.c -newer $OBJ/libchdr_all.o -name '*.[ch]' | head -1)" ]; then
  $CC $OPT -w -c third_party/libchdr_all.c -o $OBJ/libchdr_all.o
fi
# Recomp Achievements (runtime/achievements.c): third-party code, built once without warnings (both systems)
RLA=third_party/rl_achievements
if [ ! -f $OBJ/rl_achievements_all.o ] || [ -n "$(find $RLA third_party/rl_achievements_all.c -newer $OBJ/rl_achievements_all.o -name '*.[ch]' | head -1)" ]; then
  $CC $OPT -w -DRC_DISABLE_LUA -I$RLA/include -I$RLA/third_party/rcheevos/include -I$RLA/third_party/rcheevos/src -I$RLA/third_party/cjson \
    -c third_party/rl_achievements_all.c -o $OBJ/rl_achievements_all.o
fi
# drop objects whose source is gone (generated files are named by address): the link takes every object
for o in $OBJ/gen_code_*.o; do
  n=${o##*/gen_}; [ ! -f "$o" ] || [ -f "gen/${n%.o}.c" ] || rm -f "$o"
done
if [ -n "$LINUX" ]; then
  # no exe resources on Linux (the launcher's .desktop entry carries the icon)
  rm -f $OBJ/bmx2_res.o
  if [ -n "$MAC" ]; then   # the game runs on the first thread there (main.c): give it Windows' 64 MB stack
    $CC -g $OBJ/*.o -o build/bmx2 $SDL_LIBS -framework OpenGL -framework CoreFoundation -Wl,-stack_size,0x4000000 -lm -lpthread
  else
    $CC -g $OBJ/*.o -o build/bmx2 $SDL_LIBS -lGL -lEGL -lm -lpthread
  fi
  echo "built build/bmx2"
  exit 0
fi
# icon (from the disc's memory card icon) and name: runtime/bmx2.rc
if [ -f ../disc/ASSETS/ICON.DAT ] && { [ ! -f gen/bmx2.ico ] || [ tools/make_icon.py -nt gen/bmx2.ico ]; }; then
  python -I tools/make_icon.py ../disc/ASSETS/ICON.DAT gen/bmx2.ico
fi
# plus the manifest (UTF-8 paths: runtime/bmx2.manifest), with or without the icon; remade every build (fast)
if ! command -v "${WINDRES:-windres}" >/dev/null; then
  echo "no windres: building without the icon and the manifest"; rm -f $OBJ/bmx2_res.o
else
  icon=; [ -f gen/bmx2.ico ] && icon=-DBMX2_ICON
  ${WINDRES:-windres} -I gen -I runtime $icon -i runtime/bmx2.rc -O coff -o $OBJ/bmx2_res.o
fi
$CC -g $OBJ/*.o -o build/bmx2.exe -Wl,--stack,67108864 -lwinmm -lgdi32 -luser32 -lopengl32
echo "built build/bmx2.exe"
