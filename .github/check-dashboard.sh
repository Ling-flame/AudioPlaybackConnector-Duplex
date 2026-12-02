#!/usr/bin/env bash
set -euo pipefail
# Install a separately signed instrumentation package. No test entry point ships in BlueDuplex.
tmp="$(mktemp -d)"
tools="$ANDROID_HOME/build-tools/35.0.0"
platform="$ANDROID_HOME/platforms/android-35/android.jar"
pkg=org.audioplaybackconnector.receiver
mkdir -p "$tmp/classes" "$tmp/dex"
javac -encoding UTF-8 -source 8 -target 8 -bootclasspath "$platform:$tools/core-lambda-stubs.jar" \
    -d "$tmp/classes" android/src/org/audioplaybackconnector/receiver/*.java .github/DashboardCheck.java
jar cf "$tmp/check.jar" -C "$tmp/classes" org/audioplaybackconnector/receiver/DashboardCheck.class
"$tools/d8" --min-api 26 --lib "$platform" --classpath "$tmp/classes" --output "$tmp/dex" "$tmp/check.jar"
cat > "$tmp/AndroidManifest.xml" <<'XML'
<manifest xmlns:android="http://schemas.android.com/apk/res/android" package="org.blueduplex.uicheck">
  <uses-sdk android:minSdkVersion="26" android:targetSdkVersion="35"/>
  <application android:label="BlueDuplex UI check"/>
  <instrumentation android:name="org.audioplaybackconnector.receiver.DashboardCheck" android:targetPackage="org.audioplaybackconnector.receiver"/>
</manifest>
XML
"$tools/aapt2" link -I "$platform" --manifest "$tmp/AndroidManifest.xml" -o "$tmp/check.apk"
(cd "$tmp/dex" && zip -q "$tmp/check.apk" classes.dex)
"$tools/apksigner" sign --ks "$RUNNER_TEMP/test.jks" --ks-pass pass:android "$tmp/check.apk"
adb install "$tmp/check.apk"
adb shell am instrument -w org.blueduplex.uicheck/"$pkg".DashboardCheck | tee "$tmp/result"
grep -q 'dashboard=passed' "$tmp/result"
adb pull "/sdcard/Android/data/$pkg/files/dashboard.png" ui-captures/dashboard.png
