#!/bin/sh
# GS=null sh android/build_apk.sh: without the picture (phone_test.sh's exactness test needs that one)
# The test app: build/android/bmx2test.apk (no game code inside). Needs the two build_app.sh outputs.
#   sh android/build_apk.sh      SDK=<android sdk with build-tools 36 and platform 37>
set -e
cd "$(dirname "$0")/.."
SDK=${SDK:-$HOME/AppData/Local/Android/Sdk}
BT=$SDK/build-tools/36.0.0; JAR=$SDK/platforms/android-37.0/android.jar
O=build/android/apk; rm -rf $O; mkdir -p $O/classes $O/lib/arm64-v8a $O/lib/x86_64
for a in arm64-v8a x86_64; do cp build/android-$a${GS:+-$GS}/libbmx2.so $O/lib/$a/; done
[ -n "$JAVA_HOME" ] || { echo "set JAVA_HOME (JDK 21 or newer: Android Studio's jbr folder)"; exit 1; }
"$JAVA_HOME/bin/javac" -encoding UTF-8 -nowarn -source 11 -target 11 -classpath "$JAR" -d $O/classes android/app/src/bmx2/test/*.java
"$BT/d8.bat" --min-api 29 --lib "$JAR" --output $O $(find $O/classes -name '*.class')
"$BT/aapt2" link -o $O/a.apk --manifest android/app/AndroidManifest.xml -I "$JAR"
mkdir -p $O/assets; python -I android/notices.py $O/assets/NOTICES.txt   # the third-party licences (Licences button)
( cd $O && python -c "
import zipfile
z=zipfile.ZipFile('a.apk','a',zipfile.ZIP_DEFLATED); z.write('classes.dex'); z.write('assets/NOTICES.txt')
for a in ('arm64-v8a','x86_64'): z.write(f'lib/{a}/libbmx2.so')
z.close()" )
"$BT/zipalign" -f -P 16 4 $O/a.apk $O/b.apk
"$BT/apksigner.bat" sign --ks "$HOME/.android/debug.keystore" --ks-pass pass:android --out build/android/bmx2test.apk $O/b.apk
echo "built build/android/bmx2test.apk"
