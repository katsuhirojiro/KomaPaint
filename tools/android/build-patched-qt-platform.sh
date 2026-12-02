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
echo "cea5c8f2c20d9cbd684f8a402721e63b87a2886e906f6ec7e0f7e1ff69c83206  $work/qtbase.tar.gz" | sha256sum --check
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

# Replacing Qt files is explicitly opt-in, and only permitted in a disposable
# Qt installation. Stage the complete jar first; never leave a partial jar.
if [[ ${2:-} == --install ]]; then
    [[ ${KOMAPAINT_DISPOSABLE_QT_ROOT:-} == 1 ]] || { echo 'Refusing to modify a non-disposable Qt installation' >&2; exit 1; }
    mapfile -t original_plugins < <(find "$QT_ANDROID/plugins/platforms" -name '*qtforandroid*.so' -type f)
    mapfile -t built_plugins < <(find "$work/build" -name 'libkomapaint_qtforandroid*.so' -type f)
    [[ ${#original_plugins[@]} == 1 && ${#built_plugins[@]} == 1 ]] || { echo 'Unexpected Qt platform plugin layout' >&2; exit 1; }
    python3 - "$qtjar" "$work/classes" "$work/patched.jar" <<'PYCODE'
import pathlib, sys, zipfile
original, classes, result = map(pathlib.Path, sys.argv[1:])
prefix = 'org/qtproject/qt/android/QtInputDelegate'
with zipfile.ZipFile(original) as old, zipfile.ZipFile(result, 'w') as new:
    entries = old.infolist()
    assert sum(i.filename == prefix + '.class' for i in entries) == 1
    assert not any(i.filename.startswith('META-INF/') and i.filename.endswith(('.SF', '.RSA', '.DSA')) for i in entries)
    for entry in entries:
        if entry.filename == prefix + '.class' or entry.filename.startswith(prefix + '$'):
            continue
        new.writestr(entry, old.read(entry))
    compiled = sorted((classes / 'org/qtproject/qt/android').glob('QtInputDelegate*.class'))
    assert compiled
    for item in compiled:
        new.write(item, 'org/qtproject/qt/android/' + item.name, compress_type=zipfile.ZIP_DEFLATED)
with zipfile.ZipFile(result) as patched:
    assert patched.testzip() is None
    assert patched.namelist().count(prefix + '.class') == 1
PYCODE
    cp "${built_plugins[0]}" "${original_plugins[0]}.komapaint-tmp"
    cp "$work/patched.jar" "$qtjar.komapaint-tmp"
    mv -f "${original_plugins[0]}.komapaint-tmp" "${original_plugins[0]}"
    mv -f "$qtjar.komapaint-tmp" "$qtjar"
    echo "Installed matched Qt Android plugin and input class into disposable Qt: $QT_ANDROID"
fi
