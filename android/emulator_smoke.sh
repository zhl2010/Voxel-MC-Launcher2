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
"$EMU" -avd voxel_test -port 5554 -no-window -no-audio -no-boot-anim -gpu swiftshader_indirect -memory 3072 -cores 2 -no-snapshot > /d/Android/emu_smoke.log 2>&1 &
EMU_PID=$!
cleanup() { $ADB -s $SERIAL emu kill >/dev/null 2>&1 || true; kill $EMU_PID >/dev/null 2>&1 || true; sleep 2; }
trap cleanup EXIT
BOOT=0
for i in $(seq 1 150); do
  state=$($ADB -s $SERIAL get-state 2>/dev/null | tr -d '\r')
  boot=$($ADB -s $SERIAL shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')
  if [ "$boot" = "1" ]; then BOOT=1; echo "BOOTED in $((i*2))s"; break; fi
  sleep 2
done
if [ "$BOOT" != "1" ]; then echo "BOOT_FAILED"; $ADB devices; tail -20 /d/Android/emu_smoke.log; exit 1; fi
$ADB -s $SERIAL shell settings put global window_animation_scale 0 >/dev/null 2>&1 || true
$ADB -s $SERIAL shell settings put global transition_animation_scale 0 >/dev/null 2>&1 || true
$ADB -s $SERIAL shell wm dismiss-keyguard >/dev/null 2>&1 || true
$ADB -s $SERIAL shell input keyevent KEYCODE_WAKEUP >/dev/null 2>&1 || true
$ADB -s $SERIAL shell df -h /data | tail -2
$ADB -s $SERIAL install -r -d android/app/build/outputs/apk/debug/app-debug.apk 2>&1 | tail -5
echo INSTALL_RC=${PIPESTATUS[0]}
$ADB -s $SERIAL shell am start -n com.voxel.launcher/.MainActivity 2>&1 | tail -3
sleep 40
$ADB -s $SERIAL shell input tap 1935 963
sleep 18
$ADB -s $SERIAL shell input tap 1935 963
sleep 10
$ADB -s $SERIAL shell dumpsys window 2>/dev/null | grep -E 'mCurrentFocus|mFocusedApp' | head -4
$ADB -s $SERIAL shell wm size
$ADB -s $SERIAL shell dumpsys input 2>/dev/null | grep -E 'SurfaceOrientation' | head -2
$ADB -s $SERIAL shell rm -f /sdcard/ui_new.xml >/dev/null 2>&1 || true
$ADB -s $SERIAL shell uiautomator dump /sdcard/ui_new.xml 2>&1 | tail -3
$ADB -s $SERIAL shell cat /sdcard/ui_new.xml > /d/Android/emulator_ui.xml 2>/dev/null || true
$ADB -s $SERIAL exec-out screencap -p > /d/Android/emulator_home.png
$ADB -s $SERIAL logcat -d -t 500 > /d/Android/emulator_logcat.txt 2>&1 || true
$ADB -s $SERIAL shell dumpsys package com.voxel.launcher 2>/dev/null | grep -E 'versionName|lastUpdateTime|primaryCpuAbi' | head -5
ls -l /d/Android/emulator_ui.xml /d/Android/emulator_home.png /d/Android/emulator_logcat.txt
