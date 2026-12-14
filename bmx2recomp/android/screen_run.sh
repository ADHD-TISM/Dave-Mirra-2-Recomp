#!/bin/sh
# android/screen_run.sh <serial> <out> <scale> <frames> <script> [env...]: the ride on the phone's screen in real time; log, speed and a screenshot in build/android/<out>.*
cd "$(dirname "$0")/.."; export MSYS_NO_PATHCONV=1; S=$1; o=$2; sc=$3; n=$4; sp=$5; shift 5
A="$HOME/Android/Sdk/platform-tools/adb.exe -s $S"; E=/sdcard/Android/data/bmx2.test/files; B=build/android
$A shell "rm -f $E/log.txt $E/speed.txt; am force-stop bmx2.test; am start -n bmx2.test/.MainActivity --es auto picture --ei scale $sc --ei frames $n --es script '$sp' --es env 'GS_FRAME_TIMES=1 $*'" >/dev/null </dev/null
i=0; shot=; lim=$((n / 60 + 60))
while [ $i -lt $lim ]; do sleep 4; i=$((i + 4)); [ -z "$shot" ] && [ $i -gt $((n / 60 - 12)) ] && { $A exec-out screencap -p > $B/$o.png; shot=1; }; [ "$($A shell "grep -c '^frames: [0-9]* timed' $E/log.txt" </dev/null | tr -d '\r')" = 1 ] && break; done
$A shell "cat $E/log.txt" > $B/$o.log </dev/null; $A shell "cat $E/speed.txt" > $B/$o.speed </dev/null
grep -q '^frames: [0-9]* timed' $B/$o.log || { echo "NOT FINISHED: $B/$o.log"; exit 1; }
grep -E '^gs: (frame times|[0-9]+ presents)|^frames: [0-9]+ timed' $B/$o.log | cut -c1-330
grep 'present gap' $B/$o.log | awk '$NF>6900{n++; if($4>33)m++} END{print "ride (frame 6900+): gaps over 20 ms",n+0,"over 33 ms",m+0}'
awk '/\|/&&$2>6900{split($5,a,"@"); n++; s+=a[1]} END{print "ride: busiest thread CPU ms per frame",s/n}' $B/$o.speed
