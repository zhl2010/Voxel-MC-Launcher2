#!/bin/bash
set -u
ADB=/d/Android/sdk/platform-tools/adb.exe
EMU=/d/Android/sdk/emulator/emulator.exe
export ANDROID_HOME='D:/Android/sdk'
export ANDROID_SDK_ROOT='D:/Android/sdk'
export ANDROID_AVD_HOME='D:/Android/avd'
SERIAL=emulator-5554
$ADB kill-server >/dev/null 2>&1 || true
$ADB start-server >/dev/null 2>&1 || true
"$EMU" -avd voxel_test -port 5554 -no-window -no-audio -no-boot-anim -gpu swiftshader_indirect -memory 3072 -cores 2 -no-snapshot > /d/Android/emu_game.log 2>&1 &
EMU_PID=$!
cleanup() { $ADB -s $SERIAL emu kill >/dev/null 2>&1 || true; kill $EMU_PID >/dev/null 2>&1 || true; sleep 2; }
trap cleanup EXIT
for i in $(seq 1 150); do
  boot=$($ADB -s $SERIAL shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')
  if [ "$boot" = "1" ]; then break; fi
  sleep 2
done
$ADB -s $SERIAL shell settings put global window_animation_scale 0 >/dev/null 2>&1 || true
$ADB -s $SERIAL shell input keyevent KEYCODE_WAKEUP >/dev/null 2>&1 || true
$ADB -s $SERIAL install -r -d android/app/build/outputs/apk/debug/app-debug.apk 2>&1 | tail -3
printf '%s\n' '<?xml version="1.0" encoding="utf-8" standalone="yes" ?>' '<map>' '    <boolean name="gplAccepted" value="true" />' '    <string name="accountType">offline</string>' '    <string name="offlineName">Steve</string>' '</map>' > /tmp/voxel_prefs.xml
$ADB -s $SERIAL push /tmp/voxel_prefs.xml /data/local/tmp/voxel_prefs.xml >/dev/null 2>&1
$ADB -s $SERIAL shell run-as com.voxel.launcher mkdir -p shared_prefs
$ADB -s $SERIAL shell run-as com.voxel.launcher cp /data/local/tmp/voxel_prefs.xml shared_prefs/voxel_android.xml
echo PUSH_START
$ADB -s $SERIAL shell mkdir -p /data/local/tmp/mc-test
$ADB -s $SERIAL push D:/Android/mc-test/minecraft /data/local/tmp/mc-test/ 2>&1 | tail -2
$ADB -s $SERIAL push D:/Android/mc-test/runtime /data/local/tmp/mc-test/ 2>&1 | tail -2
echo PUSH_DONE
$ADB -s $SERIAL shell run-as com.voxel.launcher sh -c 'rm -rf files/minecraft files/runtime; mkdir -p files; cp -r /data/local/tmp/mc-test/minecraft files/minecraft; cp -r /data/local/tmp/mc-test/runtime files/runtime'
$ADB -s $SERIAL shell run-as com.voxel.launcher chmod -R 755 files/runtime/java/jre17/bin
$ADB -s $SERIAL shell run-as com.voxel.launcher chmod 755 files/runtime/java/jre17/lib/jspawnhelper 2>/dev/null || true
echo COPY_DONE
$ADB -s $SERIAL shell run-as com.voxel.launcher ls files/minecraft/versions/1.20.1 files/runtime/java/jre17/bin/java
$ADB -s $SERIAL logcat -c
$ADB -s $SERIAL shell am start -n com.voxel.launcher/.GameActivity --es versionId 1.20.1 2>&1 | tail -3
sleep 150
$ADB -s $SERIAL shell dumpsys window 2>/dev/null | grep -E 'mCurrentFocus|mFocusedApp' | head -4
$ADB -s $SERIAL exec-out screencap -p > /d/Android/emulator_game.png
$ADB -s $SERIAL logcat -d -t 4000 > /d/Android/emulator_game_logcat.txt 2>&1 || true
$ADB -s $SERIAL shell run-as com.voxel.launcher sh -c 'ls -l files/logs; cat files/logs/game-latest.log' > /d/Android/emulator_game_native.log 2>&1 || true
echo GAME_LOG_BYTES=$(wc -c < /d/Android/emulator_game_native.log)
echo '=== native log tail ==='
tail -40 /d/Android/emulator_game_native.log | cat -v
echo '=== logcat markers ==='
grep -aE 'voxel|Voxel|pojav|SDL|AndroidRuntime|FATAL|libc |JVM|OpenJDK|Knot|Minecraft' /d/Android/emulator_game_logcat.txt | tail -80
