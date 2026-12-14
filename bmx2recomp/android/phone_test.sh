#!/bin/sh
# Step 1 on a device: install the test app, copy the game files, run the tests, bring the results back.
#   sh android/phone_test.sh <adb serial> <SLUS_201.59> <disc image .bin>     (adb devices lists the serials)
#   FRAMES=10000 by default; ABI=arm64-v8a forces arm64 on an x86 emulator; LIBGAME=<file>: another libgame.so (x86_64 on an x86 emulator)
# The game files go into the app's own folder; removing the app removes them:  adb -s <serial> uninstall bmx2.test
set -e
cd "$(dirname "$0")/.."
[ $# = 3 ] || { sed -n '2,5p' "$0"; exit 2; }
S=$1; ELF=$2; DISC=$3; FRAMES=${FRAMES:-10000}
# the PC build with the same null back end and 10000 frames (build/pcnull)
WANT_EE=034d16a4d9bbf16644f60489b5c76f9e670d0e2d5b7276520539bb698f96cea8
WANT_GS=2f0ebb8629b6cada
export MSYS_NO_PATHCONV=1
ADB=${ADB:-$HOME/Android/Sdk/platform-tools/adb.exe}
a() { "$ADB" -s "$S" "$@"; }
die() { echo "FAILED: $*"; exit 1; }
E=/sdcard/Android/data/bmx2.test/files
O=build/android/result-$(echo "$S" | tr -c 'A-Za-z0-9\n' _); rm -rf "$O"; mkdir -p "$O"
a shell 'echo "$(getprop ro.product.manufacturer) $(getprop ro.product.model), Android $(getprop ro.build.version.release), $(getprop ro.soc.model), abi $(getprop ro.product.cpu.abi)"; cat /sys/devices/system/cpu/cpu*/cpufreq/cpuinfo_max_freq 2>/dev/null' | tee "$O/device.txt"
a shell 'dumpsys SurfaceFlinger' | grep -E '^ *GLES|GL_EXT_' > "$O/gles.txt" || true
a install -r ${ABI:+--abi $ABI} build/android/bmx2test.apk
a shell am start -n bmx2.test/.MainActivity >/dev/null; sleep 4; a shell am force-stop bmx2.test
a push ${LIBGAME:-build/android-arm64-v8a/libgame.so} $E/libgame.so
a push "$ELF" $E/SLUS_201.59
a push "$DISC" $E/disc.bin
run() { # run <mode> <limit in seconds>
  a shell "am force-stop bmx2.test; rm -f $E/log.txt $E/speed.txt $E/ee.bin; am start -n bmx2.test/.MainActivity --es auto $1 --ei frames $FRAMES" >/dev/null
  n=0; ok=
  while [ $n -lt "$2" ]; do
    sleep 5; n=$((n + 5)); a shell "cat $E/log.txt 2>/dev/null" > "$O/$1-log.txt" || true
    if grep -q '^frames: ' "$O/$1-log.txt"; then ok=1; break; fi
    if grep -q '^RUN FAILED' "$O/$1-log.txt"; then break; fi
  done
  sleep 2; a shell "cat $E/log.txt" > "$O/$1-log.txt" || true; a shell "cat $E/speed.txt" > "$O/$1-speed.txt" || true
  echo "== $1"; grep '^riding' "$O/$1-speed.txt" | tail -1; grep -E '^frames: |^RUN FAILED' "$O/$1-log.txt" || true
  [ -n "$ok" ] || die "the $1 run did not finish (see $O/$1-log.txt)"
}
exact() { # exact <mode>: the game's memory and every vertex must be the PC's
  run "$1" 900
  ee=$(a shell "sha256sum $E/ee.bin" | cut -c1-64); gs=$(sed -n 's/^gs: vertex hash \([0-9a-f]*\).*/\1/p' "$O/$1-log.txt")
  [ "$FRAMES" = 10000 ] || { echo "memory $ee vertices $gs (no reference for $FRAMES frames)"; return; }
  [ "$ee" = $WANT_EE ] || die "$1: game memory differs from the PC: $ee"
  [ "$gs" = $WANT_GS ] || die "$1: vertices differ from the PC: $gs"
  echo "identical to the PC: game memory and every vertex"
}
a logcat -c || true; a shell am start -n bmx2.test/.MainActivity --es auto load >/dev/null; sleep 8; a logcat -d -s bmx2test | tee "$O/load.txt" | tail -6
grep -q 'Game code ready: OK' "$O/load.txt" || die "the phone did not load the game code"
run real 400
run turbo 600
exact exact
exact exactmt
echo "PASSED. Results in $O"
