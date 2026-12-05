#!/usr/bin/env bash
# Test the exact arm64 artifact, installed normally into a clean emulator.
set -euo pipefail
apk=${1:?signed APK required}
pkg=app.komapaint.koma
activity="$pkg/app.komapaint.koma.KomaPaintActivity"
trap 'adb logcat -d -b crash -v threadtime > test-apk-crash.log || true; adb logcat -d -v threadtime > test-apk-logcat.log || true' EXIT
adb shell getprop ro.product.cpu.abilist | tee test-apk-emulator-abis.txt
grep -q 'arm64-v8a' test-apk-emulator-abis.txt
adb shell getprop ro.dalvik.vm.native.bridge | tee test-apk-emulator-bridge.txt
adb install "$apk" | tee test-apk-install.txt
grep -q '^Success' test-apk-install.txt
adb shell dumpsys package "$pkg" > test-apk-package.txt
grep -q 'primaryCpuAbi=arm64-v8a' test-apk-package.txt
adb shell am start -W -n "$activity" | tee test-apk-launch.txt
grep -q 'Status: ok' test-apk-launch.txt
# Give Qt and QML time to load; a transient PID is not enough.
sleep 35
pid=$(adb shell pidof "$pkg" | tr -d '\r')
test -n "$pid"
adb shell dumpsys activity activities > test-apk-activity.txt
grep -q "$pkg/.*KomaPaintActivity" test-apk-activity.txt
adb shell ps -A | grep "$pkg" | tee test-apk-process.txt
printf 'PASS: normal adb install and launch of the signed arm64 APK; pid=%s\n' "$pid" | tee test-apk-install-result.txt

if [[ "${KOMAPAINT_EXPECT_CAUSAL_DEFAULT:-0}" == 1 ]]; then
    adb logcat -d --pid="$pid" > test-apk-causal-default.txt
    grep -q 'Android causal test mode=1' test-apk-causal-default.txt
    printf 'PASS: normal launch enabled causal curves in the test APK\n' | tee -a test-apk-install-result.txt
    adb shell am force-stop "$pkg"
    # Base64 is KOMAPAINT_CAUSAL_CURVES=0; verify the rollback route still works.
    adb shell am start -W -n "$activity" --es extraenvvars S09NQVBBSU5UX0NBVVNBTF9DVVJWRVM9MA== > test-apk-causal-rollback.txt
    grep -q 'Status: ok' test-apk-causal-rollback.txt
    sleep 20
    rollback_pid=$(adb shell pidof "$pkg" | tr -d '\r')
    test -n "$rollback_pid"
    adb logcat -d --pid="$rollback_pid" >> test-apk-causal-rollback.txt
    grep -q 'Android causal test mode=0' test-apk-causal-rollback.txt
    printf 'PASS: explicit opt-out launched the previous trajectory path\n' | tee -a test-apk-install-result.txt
fi

# Qt accepts base64-encoded environment variables in the launch intent only
# for debuggable builds. Exercise that documented test-only launch path as
# well as the default launch above; this is not a physical rendering test.
if grep -q '^application-debuggable' signed-apk-badging.txt; then
    adb shell am force-stop "$pkg"
    adb shell am start -W -n "$activity" --es extraenvvars S09NQVBBSU5UX05BVElWRV9EUFJfRlJBTUU9MQ== | tee test-apk-native-dpr-launch.txt
    grep -q 'Status: ok' test-apk-native-dpr-launch.txt
    sleep 20
    pid=$(adb shell pidof "$pkg" | tr -d '\r')
    test -n "$pid"
    printf 'PASS: debuggable arm64 APK also launched with Qt native-DPR flag intent; pid=%s\n' "$pid" | tee -a test-apk-install-result.txt
fi
