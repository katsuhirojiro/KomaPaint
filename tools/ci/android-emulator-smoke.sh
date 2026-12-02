#!/usr/bin/env bash
# Install the emulator APK, run KomaPaint's in-app verification and leave the
# evidence next to the workspace. The workflow annotates any failure from these
# files, because the emulator action itself only reports "exit 1".
set -u

PKG="app.komapaint.koma"
ACTIVITY="$PKG/org.qtproject.qt.android.bindings.QtActivity"

stage() {
    printf '%s\n' "$*" | tee -a android-stage.txt
}

collect_logs() {
    adb devices > android-devices.txt 2>&1 || true
    adb shell pm list packages > android-packages.txt 2>&1 || true
    adb shell ps -A > android-processes.txt 2>&1 || true
    adb logcat -d -b crash -v threadtime > android-logcat-crash.txt 2>&1 || true
    adb logcat -d -v threadtime > android-logcat.txt 2>&1 || true
    # The unfiltered buffer is dominated by Play services; keep the lines that
    # belong to KomaPaint or to a native crash.
    # threadtime columns: time PID TID level tag. Keep every line the app
    # itself printed, including Qt's warnings and the QML engine's errors.
    if [ -n "${APP_PID:-}" ] && [ -s android-logcat.txt ]; then
        awk -v p="$APP_PID" '$3 == p' android-logcat.txt > android-app-log.txt || true
    fi
    if [ ! -s android-app-log.txt ]; then
        adb logcat -d -v threadtime 2>/dev/null \
            | grep -Ei 'KomaPaint|AndroidRuntime|FATAL|SIGSEGV|SIGABRT| QQml| Qt ' \
            > android-app-log.txt || true
    fi
    adb logcat -d -v threadtime 2>/dev/null \
        | grep -Ei -B5 -A30 'Fatal signal|beginning of crash|SIGSEGV|SIGABRT' \
        > android-crash-context.txt || true
    adb shell run-as "$PKG" ls -lR files > android-files.txt 2>&1 || true
    adb shell dumpsys package "$PKG" 2>/dev/null | grep -E 'dataDir|codePath|versionName' \
        > android-package-info.txt 2>&1 || true
    adb shell dumpsys activity exit-info "$PKG" > android-exit-info.txt 2>&1 || true
    timeout 30 adb exec-out screencap -p > android-screen.png 2>/dev/null || true
}

: > android-stage.txt

APK=$(find build-android -name '*.apk' -type f | head -1)
stage "apk=${APK:-<none>}"
if [ -z "$APK" ]; then
    collect_logs
    exit 1
fi

stage "install $(basename "$APK")"
adb install -r "$APK" > android-install.txt 2>&1
cat android-install.txt
if ! grep -q "Success" android-install.txt; then
    collect_logs
    exit 1
fi

# The first launch creates the app's private directory, which `run-as` needs.
stage "first launch"
adb shell am start -W -n "$ACTIVITY" > android-first-launch.txt 2>&1 || true
sleep 8
adb shell am force-stop "$PKG" >> android-first-launch.txt 2>&1 || true

stage "prepare verification marker"
adb shell run-as "$PKG" mkdir -p files/verification >> android-runas.txt 2>&1 || true
adb shell run-as "$PKG" rm -f files/verification/smoke-report.txt >> android-runas.txt 2>&1 || true
adb shell run-as "$PKG" touch files/android-verify.request >> android-runas.txt 2>&1 || true
cat android-runas.txt

stage "launch with verification marker"
adb shell am start -W -n "$ACTIVITY" > android-launch.txt 2>&1 || true
cat android-launch.txt
adb shell pidof "$PKG" >> android-launch.txt 2>&1 || true
APP_PID=$(adb shell pidof "$PKG" 2>/dev/null | tr -d '\r')
stage "app_pid=${APP_PID:-<none>}"
adb shell ps -A 2>/dev/null | grep -i komapaint > android-process.txt 2>&1 || true
sleep 10
adb shell ps -A 2>/dev/null | grep -i komapaint >> android-process.txt 2>&1 || true
pid=$(adb shell pidof "$PKG" 2>/dev/null | tr -d '\r')
if [ -n "${pid:-}" ]; then
    adb logcat -d --pid="$pid" > android-app-log.txt 2>&1 || true
fi
if [ ! -s android-app-log.txt ]; then
    adb logcat -d 2>/dev/null \
        | grep -Ei 'komapaint|AndroidRuntime|FATAL|DEBUG *:|linker|Qt ' \
        > android-app-log.txt || true
fi

found=0
for i in $(seq 1 90); do
    if adb shell run-as "$PKG" test -f files/verification/smoke-report.txt; then
        found=1
        break
    fi
    if ! adb shell pidof "$PKG" >/dev/null 2>&1; then
        stage "process exited while waiting (iteration $i)"
        break
    fi
    sleep 2
done
stage "report_found=$found"

pid=$(adb shell pidof "$PKG" 2>/dev/null | tr -d '\r')
stage "pid_after_wait=${pid:-<none>}"
if [ -n "${pid:-}" ]; then
    adb logcat -d --pid="$pid" > android-app-log-after.txt 2>&1 || true
fi

adb shell run-as "$PKG" cat files/verification/smoke-report.txt > android-smoke-report.txt 2>&1 || true
cat android-smoke-report.txt || true

collect_logs

if [ "$found" != "1" ]; then
    stage "the in-app verification report was not written"
    exit 1
fi
grep -q '^PASS:' android-smoke-report.txt || exit 1
grep -q '^7\. ' android-smoke-report.txt || exit 1
exit 0
