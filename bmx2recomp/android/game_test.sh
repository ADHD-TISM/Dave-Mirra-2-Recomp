#!/bin/sh
# Step 3 on a phone: install the app, import a game pack zip, play the scripted ride with sound,
# go to the home screen and come back, and check the log and a screenshot after it.
#   sh android/game_test.sh <adb serial> <pack zip, as the PC setup makes it>      (use C:/... paths on Windows)
#   PACK=keep: the app already has the pack (no import)
#   PKG=<package> APK=<file>: test another build (the release one), default bmx2.test
# The pack holds the game: it goes only to the app's own folders, and the zip copy is deleted after the import.
set -e
cd "$(dirname "$0")/.."
[ $# = 2 ] || { sed -n '2,6p' "$0"; exit 2; }
S=$1; ZIP=$2
export MSYS_NO_PATHCONV=1
ADB=${ADB:-$HOME/AppData/Local/Android/Sdk/platform-tools/adb.exe}
a() { "$ADB" -s "$S" "$@" </dev/null; }
die() { echo "FAILED: $*"; exit 1; }
PKG=${PKG:-bmx2.test}; APK=${APK:-build/android/bmx2test.apk}
E=/sdcard/Android/data/$PKG/files
O=build/android/game-$(echo "$S" | tr -c 'A-Za-z0-9\n' _); rm -rf "$O"; mkdir -p "$O"
a shell 'echo "$(getprop ro.product.manufacturer) $(getprop ro.product.model), Android $(getprop ro.build.version.release)"' | tee "$O/device.txt"
a install -r "$APK" >/dev/null
a shell am force-stop $PKG
if [ "$PACK" != keep ]; then
  a shell "mkdir -p $E"
  a push "$ZIP" $E/pack.zip >/dev/null
  a logcat -c || true   # Android 8 can refuse to clear the main log
  a shell am start -n $PKG/bmx2.test.MainActivity --es auto importzip >/dev/null
  n=0; while [ $n -lt 400 ]; do sleep 5; n=$((n + 5)); a logcat -d -s bmx2test > "$O/import.txt"; grep -q 'import: ' "$O/import.txt" && break; done
  a shell "rm -f $E/pack.zip"
  grep 'import: ' "$O/import.txt" || die "the import did not finish in 400 s"
  grep -q 'import: Game pack imported' "$O/import.txt" || die "the import failed"
fi
# the scripted Woodward ride (RunActivity.RIDE), 4500 frames, sound at 5%
RIDE="1000:start,1010:-,2600:x,2610:-,3000:x,3010:-,3400:x,3410:-,4000:x,4010:-,4400:x,4410:-"
a shell "am force-stop $PKG; rm -f $E/log.txt $E/speed.txt"
a shell "am start -n $PKG/bmx2.test.MainActivity --es auto play --ei frames 4500 --es script '$RIDE' --es env 'SPU_VOLUME=5'" >/dev/null
log() { a shell "cat $E/log.txt 2>/dev/null" > "$O/log.txt" || true; }
frame() { a shell "tail -1 $E/speed.txt 2>/dev/null" | awk '{print $2}'; }
sleep 30; log
grep -q '^RUN FAILED' "$O/log.txt" && die "$(cat "$O/log.txt")"
grep -E '^spu2: audio out' "$O/log.txt" || die "no sound output: $(grep '^spu2:' "$O/log.txt" | head -3)"
a exec-out screencap -p > "$O/before.png"
f1=$(frame); echo "frame before the home screen: $f1"
a shell input keyevent KEYCODE_HOME; sleep 8; log
f2=$(frame); sleep 3; f3=$(frame); echo "frames while away: $f2, 3 s later $f3"
grep -E '^app: paused|^gs: no surface' "$O/log.txt" || die "no pause in the log"
[ "$f2" = "$f3" ] || die "the game ran on in the background ($f2 -> $f3)"
a shell "am start -n $PKG/bmx2.test.MainActivity --es auto play" >/dev/null; sleep 6; log
grep -E '^gs: drawing on the new surface|^app: resumed' "$O/log.txt" || die "no resume in the log"
a exec-out screencap -p > "$O/after.png"
f4=$(frame); sleep 3; f5=$(frame); echo "frames after coming back: $f4, 3 s later $f5"
[ "$f5" -gt "$f4" ] || die "the game did not run again"
# the phone's Back button opens the in-game menu, and closes it again
a shell input keyevent KEYCODE_BACK; sleep 2; a exec-out screencap -p > "$O/menu.png"; a shell input keyevent KEYCODE_BACK; sleep 3; log
grep -E '^menu: (opened|closed)' "$O/log.txt" | head -2
grep -q '^menu: closed' "$O/log.txt" || die "Back did not open and close the menu"
n=0; while [ $n -lt 200 ]; do sleep 5; n=$((n + 5)); log; grep -q '^frames: [0-9]* timed' "$O/log.txt" && break; done
grep -q '^frames: [0-9]* timed' "$O/log.txt" || die "the ride did not finish in 200 s"
grep -E '^frames: |^spu2: [0-9]+ frames mixed|^pad: ' "$O/log.txt" | cut -c1-200
python - "$O/after.png" <<'P'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert('L'); h = im.histogram(); n = sum(h)
lit = sum(h[40:]) / n
print('after coming back: %.0f%% of the screen lit' % (100 * lit))
sys.exit(0 if lit > 0.05 else 1)
P
echo "PASSED. Results in $O"
