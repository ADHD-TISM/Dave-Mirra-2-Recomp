#!/bin/sh
# The app's native part (no game code): build/android-<abi>/libbmx2.so and the command-line start bmx2.
#   sh android/build_app.sh [arm64-v8a|x86_64]      NDK=<android-ndk folder>
set -e
cd "$(dirname "$0")/.."
ABI=${1:-arm64-v8a}
NDK=${NDK:-$HOME/Android/Sdk/ndk/30.0.16248370}
case $ABI in arm64-v8a) T=aarch64-linux-android${API:-26};; x86_64) T=x86_64-linux-android${API:-26};; *) echo "unknown ABI $ABI"; exit 1;; esac
case "$(uname -s)" in Linux) H=linux-x86_64; X=;; *) H=windows-x86_64; X=.exe;; esac
CC="$NDK/toolchains/llvm/prebuilt/$H/bin/clang$X"
[ -x "$CC" ] || { echo "no NDK clang at $CC (set NDK)"; exit 1; }
O=build/android-$ABI${GS:+-$GS}; rm -rf $O/obj; mkdir -p $O/obj
CF="--target=$T ${OPT:--O2} -g -fPIC -ffp-contract=off -fsigned-char -fno-strict-aliasing -fwrapv -DBMX2_GAME_HOST -Iruntime -Iandroid -Wall -Wno-unused-but-set-variable -Wno-unused-function -Wno-misleading-indentation -Wno-deprecated-declarations"
SRC="android/game_host.c android/plat_android.c android/adpf.c android/vu0_compat.c"
# GS=null: no picture, for the exactness test (android/gs_null.c); else runtime/gs_gl.c on OpenGL ES
SKIP=none; if [ "$GS" = null ]; then SRC="$SRC android/gs_null.c"; SKIP=gs_gl; fi
[ ! -f android/app/jni.c ] || SRC="$SRC android/app/jni.c"
for f in runtime/*.c; do case $f in */vu.c|*/$SKIP.c|*/plat_sdl.c|*/sdlpad_win.c|*/stubs.c) ;; *) SRC="$SRC $f";; esac; done
export CC CF O
echo $SRC | tr ' ' '\n' | xargs -P 16 -I{} sh -c '"$CC" $CF -c {} -o "$O/obj/$(echo {} | tr / _).o" || exit 255'
RLA=third_party/rl_achievements
[ -f $O/obj/chd.o ] || "$CC" --target=$T -O2 -fPIC -w -c third_party/libchdr_all.c -o $O/obj/chd.o
[ -f $O/obj/rla.o ] || "$CC" --target=$T -O2 -fPIC -w -DRC_DISABLE_LUA -I$RLA/include -I$RLA/third_party/rcheevos/include -I$RLA/third_party/rcheevos/src -I$RLA/third_party/cjson -c third_party/rl_achievements_all.c -o $O/obj/rla.o
"$CC" --target=$T -shared -Wl,-soname,libbmx2.so -Wl,-z,max-page-size=16384 -Wl,--no-undefined -o $O/libbmx2.so $O/obj/*.o -lm -ldl -llog -landroid -laaudio -lEGL -lGLESv3
"$CC" --target=$T $CF android/cli.c -o $O/bmx2 -L$O -lbmx2 '-Wl,-rpath,$ORIGIN' -Wl,-z,max-page-size=16384
echo "built $O"
