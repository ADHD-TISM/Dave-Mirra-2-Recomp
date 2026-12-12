#!/bin/sh
# libgame.so: the translated game code, for a phone. It holds game code: never publish it.
# Needs only clang + ld.lld (the llvm-mingw the PC setup already downloads), no NDK.
#   sh android/build_game.sh [arm64-v8a|x86_64]     GEN_ROOT=<folder with gen, gen_iop, gen_vu>
set -e
cd "$(dirname "$0")/.."
ABI=${1:-arm64-v8a}
G=${GEN_ROOT:-.}
CC=${CC:-clang}
case $ABI in arm64-v8a) T=aarch64-linux-android29;; x86_64) T=x86_64-linux-android29;; *) echo "unknown ABI $ABI"; exit 1;; esac
O=build/android-$ABI; rm -rf $O/gobj; mkdir -p $O/gobj
RES=$($CC -print-resource-dir | tr '\\' '/')
CF="--no-default-config --target=$T -nostdinc -isystem android/inc"
CFLAGS2="${OPT:--O2} -fPIC -ffp-contract=off -fsigned-char -fno-strict-aliasing -fwrapv -fno-stack-protector -DBMX2_GAME_SO -Iruntime -Iandroid -w"
export CC CF CFLAGS2 O RES G
{ ls "$G"/gen/*.c "$G"/gen_iop/*.c; echo runtime/vu.c; echo android/game_abi.c; } | tr '\n' '\0' | xargs -0 -P 16 -I{} sh -c '
  $CC $CF -isystem "$RES/include" $CFLAGS2 -I"$G/gen" -I"$G/gen_vu" -c "$1" -o "$O/gobj/$(basename "$1").o" || exit 255' sh {}
# a stand-in for the app's library, so the loader binds libgame.so to it by name
echo 'int bmx2_stub;' > $O/gobj/stub.c
$CC $CF -fPIC -c $O/gobj/stub.c -o $O/stub.o
ld.lld -shared -soname libbmx2.so -o $O/gobj/libbmx2.so $O/stub.o
cat > $O/gobj/exports.txt <<'X'
{ global: bmx2_game_abi; bmx2_game_layout; ee_table; ee_table_count; ee_entry; iop_mod_zcddvd; iop_mod_zaudio; vu1_start; vu_init; vu_micro_run; vu_stats; local: *; };
X
ld.lld -shared -soname libgame.so -z max-page-size=16384 -z now -Bsymbolic --strip-debug --no-as-needed --version-script $O/gobj/exports.txt -o $O/libgame.so $O/gobj/*.o $O/gobj/libbmx2.so
echo "built $O/libgame.so"
