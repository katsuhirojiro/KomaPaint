# Building KomaPaint for Android

The supported deployment ABI is **arm64-v8a**. `x86_64` is built only for the
CI emulator (or by a developer who needs it) and is not a second architecture
fork.

## Prerequisites

* Qt 6.8.3 for Android (`android_arm64_v8a`) and the matching host Qt
  (`gcc_64` on Linux, `macos` on macOS, `msvc2022_64` on Windows).
* Android SDK platform 34, build-tools 34.0.0, platform-tools and **NDK
  26.1.10909125** (the Qt 6.8 NDK).
* JDK 17, CMake 3.21+, Ninja.
* The `.koma` project does not request `INTERNET`, storage or media
  permissions. Files are reached through the Storage Access Framework after the
  artist explicitly picks them.

## Configure and build (Linux/macOS host)

```bash
export QT_ROOT="$HOME/Qt/6.8.3"
export QT_HOST="$QT_ROOT/gcc_64"                  # macos on a macOS host
export QT_ANDROID="$QT_ROOT/android_arm64_v8a"
export ANDROID_SDK_ROOT="$HOME/Android/Sdk"
export ANDROID_NDK_ROOT="$ANDROID_SDK_ROOT/ndk/26.1.10909125"

cmake -S . -B build-android -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$QT_ANDROID/lib/cmake/Qt6/qt.toolchain.cmake" \
  -DQT_HOST_PATH="$QT_HOST" \
  -DCMAKE_PREFIX_PATH="$QT_ANDROID" \
  -DCMAKE_BUILD_TYPE=Debug \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-26 \
  -DKOMAPAINT_BUILD_TESTS=OFF \
  -DKOMAPAINT_ANDROID_ABIS=arm64-v8a

cmake --build build-android --target apk --parallel
```

The APK is under `build-android/android-build/build/outputs/apk/`. The CI job
uploads the **debug** APK, which is installable without a signing identity.
Production signing is deliberately not part of this foundation.

The APK target is verified by CI, not just configured: run
[46814494545](https://github.com/katsuhirojiro/KomaPaint/actions/runs/46814494545)
compiled and packaged `android-build/build/outputs/apk/debug/*.apk` for
arm64-v8a and uploaded it as `KomaPaint-Android-arm64-v8a`. It has not been
installed on a physical device.

The x86_64 build is additionally launched in CI's emulator job. Run
[46844300947](https://github.com/katsuhirojiro/KomaPaint/actions/runs/46844300947)
installed the APK on an API 34 Pixel 6 image and the in-app verification
printed `PASS:` after opening the real QML window, painting, erasing, saving,
closing/reopening and importing an image. Trigger it with
`gh workflow run "macOS and Android Platform Builds" --ref <branch>`; it is
skipped on push runs.

### Two Android-specific requirements

* `apps/desktop/CMakeLists.txt` sets `QT_QML_ROOT_PATH` to `ui/`. The QML is
  compiled into the executable, so without that hint `androiddeployqt` scans
  no QML and ships QtQuick.Controls' libraries without its QML module or
  plugin — `MainWindow.qml` then fails to load and the process exits with
  code 255.
* `apps/desktop/main.cpp` routes the Qt message handler to `liblog` on
  Android. stderr is invisible there, so `adb logcat -s KomaPaint` is the
  supported way to read startup and QML diagnostics.

## Runtime smoke verification

The packaged app contains a host-triggered check that launches the real QML
window, creates a 512 × 512 illustration, paints, erases, saves a `.koma`,
closes and reopens it, and imports a PNG. On Android the trigger is a file in
the app's own data directory:

```bash
adb install -r build-android/android-build/build/outputs/apk/debug/*.apk
adb shell run-as app.komapaint.koma mkdir -p files/verification
adb shell run-as app.komapaint.koma touch files/android-verify.request
adb shell am force-stop app.komapaint.koma
adb shell am start -W -n app.komapaint.koma/org.qtproject.qt.android.bindings.QtActivity
adb shell run-as app.komapaint.koma cat files/verification/smoke-report.txt
```

The report ends in `PASS: ...` on success. The marker is removed after use.
This is an emulator/device runtime check, not a substitute for the Windows unit
test suite.

## File access

Native Qt Quick `FileDialog` returns Android `content://` URIs. They are kept as
the document identity; reads are staged into the app cache and saves are staged
and then published through the provider. See
[`portability-architecture.md`](portability-architecture.md).

## Deferred

* `.koma` VIEW-intent association (the picker is supported);
* adaptive launcher icon and Play Store metadata;
* signed release APKs/AABs and device-farm testing;
* UI automation of native Android pickers (the in-app smoke check deliberately
  uses app-private files so it can run unattended).
