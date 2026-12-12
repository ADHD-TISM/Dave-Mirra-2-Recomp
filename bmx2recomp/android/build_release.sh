#!/bin/sh
# The release APK (no game code inside): build/android/release/<APP_ID>-<VERSION>.apk, arm64 only.
#   APP_ID=<package name> VERSION=<x.y.z> CODE=<integer, higher each release> \
#   KEYSTORE=<file> KEY_ALIAS=<name> KS_PASS=<env var holding the password> sh android/build_release.sh
# Needs the two build_app.sh outputs first (arm64-v8a; x86_64 is left out of the release).
# WARNING: the signing key is the app's identity. Lose it and no player can install an update over
# the old app; keep two copies away from this PC. Never put it, or its password, in git.
set -e
cd "$(dirname "$0")/.."
: "${APP_ID:?set APP_ID, the package name}" "${VERSION:?set VERSION}" "${CODE:?set CODE}" "${KEYSTORE:?set KEYSTORE}" "${KEY_ALIAS:?set KEY_ALIAS}" "${KS_PASS:?set KS_PASS to the NAME of an environment variable that holds the password}"
[ -n "$(printenv "$KS_PASS")" ] || { echo "the environment variable $KS_PASS (the key password) is empty: set it first"; exit 1; }
SDK=${SDK:-$HOME/AppData/Local/Android/Sdk}
BT=$SDK/build-tools/36.0.0; JAR=$SDK/platforms/android-37.0/android.jar
[ -n "$JAVA_HOME" ] || { echo "set JAVA_HOME (Android Studio's jbr folder)"; exit 1; }
O=build/android/release; rm -rf $O/work; mkdir -p $O/work/classes $O/work/lib/arm64-v8a
cp build/android-arm64-v8a/libbmx2.so $O/work/lib/arm64-v8a/
# the test manifest without the debug flag, with this version and name
sed -e 's/android:debuggable="true"/android:debuggable="false"/' -e "s/android:versionCode=\"[0-9]*\"/android:versionCode=\"$CODE\"/" \
    -e "s/android:versionName=\"[^\"]*\"/android:versionName=\"$VERSION\"/" -e 's/android:label="BMX2 test"/android:label="Dave Mirra 2"/' -e "s/android:taskAffinity=\"bmx2.test.game\"/android:taskAffinity=\"$APP_ID.game\"/" \
    android/app/AndroidManifest.xml > $O/work/AndroidManifest.xml
grep -q 'debuggable="false"' $O/work/AndroidManifest.xml || { echo "the manifest's debug flag was not found"; exit 1; }
grep -q "taskAffinity=\"$APP_ID.game\"" $O/work/AndroidManifest.xml || { echo "the game's task name was not set"; exit 1; }   # not shared with the test app
"$JAVA_HOME/bin/javac" -encoding UTF-8 -nowarn -source 11 -target 11 -classpath "$JAR" -d $O/work/classes android/app/src/bmx2/test/*.java
"$BT/d8.bat" --release --min-api 29 --lib "$JAR" --output $O/work $(find $O/work/classes -name '*.class')
# the classes keep their package (bmx2.test: jni.c's names); only the app's id changes
"$BT/aapt2" link -o $O/work/a.apk --manifest $O/work/AndroidManifest.xml -I "$JAR" --rename-manifest-package "$APP_ID"
# the licences of the third-party code in libbmx2.so: they must ship with the app (the Licences button shows them)
mkdir -p $O/work/assets; python -I android/notices.py $O/work/assets/NOTICES.txt
( cd $O/work && python -c "
import zipfile
z=zipfile.ZipFile('a.apk','a',zipfile.ZIP_DEFLATED); z.write('classes.dex'); z.write('lib/arm64-v8a/libbmx2.so'); z.write('assets/NOTICES.txt'); z.close()" )
"$BT/zipalign" -f -P 16 4 $O/work/a.apk $O/work/b.apk
OUT=$O/$APP_ID-$VERSION.apk
"$BT/apksigner.bat" sign --ks "$KEYSTORE" --ks-key-alias "$KEY_ALIAS" --ks-pass "env:$KS_PASS" --out "$OUT" $O/work/b.apk
"$BT/apksigner.bat" verify --print-certs "$OUT" > $O/work/verify.txt || { echo "the signature does not verify"; rm -f "$OUT"; exit 1; }
head -3 $O/work/verify.txt
# nothing of the game may be inside
unzip -l "$OUT" | grep -iE 'libgame|SLUS|\.bin|\.chd|\.iso|pack' && { echo "GAME FILES IN THE APK: do not publish"; rm -f "$OUT"; exit 1; }
unzip -l "$OUT" | grep -q 'assets/NOTICES.txt' || { echo "the licence notices are not in the APK"; rm -f "$OUT"; exit 1; }
echo "built $OUT"
