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
"$EMU" -avd voxel_test -port 5554 -no-window -no-audio -no-boot-anim -gpu swiftshader_indirect -memory 3072 -cores 2 -no-snapshot > /d/Android/emu_interactive.log 2>&1 &
EMU_PID=$!
cleanup() { $ADB -s $SERIAL emu kill >/dev/null 2>&1 || true; kill $EMU_PID >/dev/null 2>&1 || true; sleep 2; }
trap cleanup EXIT
BOOT=0
for i in $(seq 1 150); do
  boot=$($ADB -s $SERIAL shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')
  if [ "$boot" = "1" ]; then BOOT=1; echo BOOTED; break; fi
  sleep 2
done
[ "$BOOT" = "1" ] || { echo BOOT_FAILED; exit 1; }
$ADB -s $SERIAL shell settings put global window_animation_scale 0 >/dev/null 2>&1 || true
$ADB -s $SERIAL shell settings put global transition_animation_scale 0 >/dev/null 2>&1 || true
$ADB -s $SERIAL shell input keyevent KEYCODE_WAKEUP >/dev/null 2>&1 || true
$ADB -s $SERIAL install -r -d android/app/build/outputs/apk/debug/app-debug.apk 2>&1 | tail -3
printf '%s\n' '<?xml version="1.0" encoding="utf-8" standalone="yes" ?>' '<map>' '    <boolean name="gplAccepted" value="true" />' '</map>' > /tmp/voxel_prefs.xml
$ADB -s $SERIAL push /tmp/voxel_prefs.xml /data/local/tmp/voxel_prefs.xml >/dev/null 2>&1
$ADB -s $SERIAL shell run-as com.voxel.launcher mkdir -p shared_prefs
$ADB -s $SERIAL shell run-as com.voxel.launcher cp /data/local/tmp/voxel_prefs.xml shared_prefs/voxel_android.xml
$ADB -s $SERIAL shell run-as com.voxel.launcher cat shared_prefs/voxel_android.xml
$ADB -s $SERIAL shell am force-stop com.voxel.launcher
$ADB -s $SERIAL shell am start -n com.voxel.launcher/.MainActivity 2>&1 | tail -2
sleep 30
$ADB -s $SERIAL shell rm -f /sdcard/ui_check.xml >/dev/null 2>&1 || true
$ADB -s $SERIAL shell uiautomator dump /sdcard/ui_check.xml >/dev/null 2>&1 || true
$ADB -s $SERIAL shell cat /sdcard/ui_check.xml > /d/Android/emulator_home_ui.xml 2>/dev/null || true
$ADB -s $SERIAL exec-out screencap -p > /d/Android/emulator_home2.png
$ADB -s $SERIAL logcat -d -t 800 > /d/Android/emulator_logcat2.txt 2>&1 || true
echo '=== UI TEXT ==='
PYTHONIOENCODING=utf-8 python - <<'PY'
import xml.etree.ElementTree as ET,os
p=r'D:\\Android\\emulator_home_ui.xml'
if not os.path.exists(p) or not os.path.getsize(p):
    print('EMPTY_UI'); raise SystemExit
root=ET.parse(p).getroot(); print('rotation',root.attrib.get('rotation'))
for n in root.iter():
    t=n.attrib.get('text',''); d=n.attrib.get('content-desc',''); b=n.attrib.get('bounds',''); click=n.attrib.get('clickable','false')
    if t or d or click=='true': print(click, repr(t or d), b)
PY
ls -l /d/Android/emulator_home2.png /d/Android/emulator_home_ui.xml
