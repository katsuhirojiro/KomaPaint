#!/usr/bin/env bash
# Build the Android QPA plugin and Qt Java input class from the exact source
# version matching the installed Qt binaries. Never modify another platform.
set -euo pipefail
: "${QT_ANDROID:?}" "${QT_HOST:?}" "${ANDROID_NDK_ROOT:?}" "${ANDROID_SDK_ROOT:?}"
root=$(cd "$(dirname "$0")/../.." && pwd)
work=${1:?Pass an isolated build directory}
mkdir -p "$work"
work=$(cd "$work" && pwd)
curl -fsSL https://codeload.github.com/qt/qtbase/tar.gz/refs/tags/v6.8.3 -o "$work/qtbase.tar.gz"
tar -xzf "$work/qtbase.tar.gz" -C "$work"
src="$work/qtbase-6.8.3"
patch -d "$src" -p1 --batch --forward < "$root/packaging/android/qt-patches/qtbase-6.8.3-android-history.patch"
cmake -S "$root/tools/android/qt-platform" -B "$work/build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$QT_ANDROID/lib/cmake/Qt6/qt.toolchain.cmake" \
    -DQT_HOST_PATH="$QT_HOST" -DCMAKE_PREFIX_PATH="$QT_ANDROID" \
    -DCMAKE_BUILD_TYPE=Release -DANDROID_ABI="${ANDROID_ABI:-arm64-v8a}" \
    -DANDROID_PLATFORM=android-26 -DANDROID_NDK_ROOT="$ANDROID_NDK_ROOT" \
    -DANDROID_SDK_ROOT="$ANDROID_SDK_ROOT" -DQTBASE_SOURCE="$src" -DQT_ANDROID_PATH="$QT_ANDROID"
cmake --build "$work/build" --parallel 3
# Compile only QtInputDelegate and its nested classes against Qt's exact jar.
qtjar=""
while IFS= read -r jarpath; do
    if unzip -Z -1 "$jarpath" | grep -Fx 'org/qtproject/qt/android/QtInputDelegate.class' >/dev/null; then
        if [[ -n "$qtjar" ]]; then echo 'Multiple Qt Android jars found' >&2; exit 1; fi
        qtjar=$jarpath
    fi
done < <(find "$QT_ANDROID" -name '*.jar' -type f)
[[ -n "$qtjar" ]] || { echo 'Qt Android jar not found' >&2; exit 1; }
mkdir -p "$work/classes"
javac -source 11 -target 11 -classpath "$qtjar:$ANDROID_SDK_ROOT/platforms/android-34/android.jar" \
    -d "$work/classes" "$src/src/android/jar/src/org/qtproject/qt/android/QtInputDelegate.java"
[[ -f "$work/classes/org/qtproject/qt/android/QtInputDelegate.class" ]]
echo "Compiled platform plugin and Qt Android input class in $work"
echo "Qt Android jar: $qtjar"
