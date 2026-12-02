# Offline evidence collection and builds

## Prerequisites and provenance

Use a clean checkout of the exact candidate commit. `git status --short` must be empty. Initialize a **new** build directory; do not reuse an unknown build directory. Record the source commit with `git rev-parse HEAD`, and compare it with the evidence JSON. Record the CMake configuration and command, selected Qt kit and version, actual compiler and SDK/NDK/JDK versions, target architecture, dependency versions, OS and device. `CMakeLists.txt` declares product version **0.1.0**, but that is not a unique build ID; use the full Git commit and artifact hash, not the About version alone. The recorder cannot prove a compiler's declaration or that an unrelated prebuilt artifact came from the checkout. Archive build logs, `CMakeCache.txt` and package hash together; inspect logs for stale paths. Clean reproducible source/version traceability is not necessarily a bit-for-bit reproducible binary.

Python 3.10+ and Git are required for the recorder; no third-party Python packages, network or cloud account. CMake 3.21+, Ninja, C++20 compiler and Qt 6.5+ are required for the actual app. The reproducibility reference is the existing CI selection: Qt 6.8.3, Windows MSVC 2022 x64; macOS arm64/x86_64 with deployment target 12.0; Android arm64-v8a with Android SDK platform 34, build-tools 34.0.0, NDK 26.1.10909125, JDK 17 and matching Qt host tools. These are reference values, not a promise of support for every SDK or OS. If dependencies cannot be obtained offline, prepare the installer/cache separately. CI pins some tools but runner images, SDK packages, Gradle transitive downloads and action tags are not a full lockfile; record the actual resolved versions.

## Recorder

`tools/evidence/evidence.py` stores an `evidence.json` and command logs in a **new directory outside the repository**, so logs do not dirty the source. `init` records branch, full commit, status, changed/untracked-content digest, host and declared toolchain. It warns on a dirty tree; dirty evidence is exploratory and cannot be described as a clean commit build. Every subsequent operation refuses a changed source state. This is an accidental-change guard, not cryptographic attestation of build inputs, compiler, submodules, ignored files or external dependencies. Commands that change source are marked failed. Do not run sessions concurrently. Logs may contain local paths/device information; inspect and redact a copy before sharing, preserving the original securely.

Use the exact same `--session` path for all commands; use absolute paths for session and JUnit output. On Windows use `python`, on macOS use `python3`. `run` returns the command's result as recorded pass/fail, including timeout or executable-not-found; it writes combined stdout/stderr to a file. It does not invoke a shell: pass the program and arguments after `--`. On Windows use `powershell -NoProfile -Command ...` only when shell features are necessary. The `--junit` file must **not already exist**: a stale report cannot be accepted. Test cases are extracted as passed/failed/skipped; an empty report or all-skipped suite is not a pass. CTest JUnit is per registered test executable, not automatically every QtTest assertion; preserve individual QTest logs where individual test-method coverage matters. Exit code zero without JUnit only records command success; coverage remains unknown.

Example PowerShell from repository root (replace the values with the actual ones, not guesses):

```powershell
$ev = Join-Path (Split-Path $PWD.Path -Parent) 'KomaPaint-evidence-Win-001'
python tools/evidence/evidence.py init --session $ev --target windows --arch x64 --config Release --compiler 'MSVC 2022 <actual version>' --qt 'Qt 6.8.3 msvc2022_64 <actual>' --sdk 'Windows SDK <actual>' --dependencies 'CMake <actual>; Ninja <actual>; Qt modules <actual>'
python tools/evidence/evidence.py record --session $ev --level physical-device --label 'physical Windows artist workflow' --status not-run --notes 'Not yet performed'
python tools/evidence/evidence.py run --session $ev --level compile --label 'configure Windows' -- cmake -S . -B build-stage1-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64 -DKOMAPAINT_BUILD_TESTS=ON -DKOMAPAINT_BUILD_BENCHMARKS=ON
python tools/evidence/evidence.py run --session $ev --level compile --label 'build Windows' -- cmake --build build-stage1-win --parallel
$env:QT_QPA_PLATFORM='offscreen'; $env:QT_QUICK_CONTROLS_STYLE='Basic'
$env:PATH='C:\Qt\6.8.3\msvc2022_64\bin;' + $env:PATH
python tools/evidence/evidence.py run --session $ev --level unit --label 'CTest executables' --junit "$ev/ctest.xml" -- ctest --test-dir build-stage1-win --output-on-failure --no-tests=error --output-junit "$ev/ctest.xml"
```

Run from an MSVC x64 developer PowerShell with the Qt kit installed. Use a new session and JUnit output for a rerun. Check **each** `$LASTEXITCODE` and `evidence.json`; PowerShell normally continues after a nonzero exit. A build failure blocks dependent tests: mark them `not-run`, do not infer success. `--no-tests=error` prevents a zero-test run from reporting success. The CMake cache may contain local paths; copy it to the evidence directory and record an artifact hash after review.

Benchmark examples (one entry per executable, configuration/paths may differ for multi-config generators):

```powershell
python tools/evidence/evidence.py run --session $ev --level benchmark --label 'compositing workload' -- .\build-stage1-win\bench\bin\bench_compositing.exe
python tools/evidence/evidence.py run --session $ev --level benchmark --label 'brush workload' -- .\build-stage1-win\bench\bin\bench_brush.exe
python tools/evidence/evidence.py run --session $ev --level benchmark --label 'material workload' -- .\build-stage1-win\bench\bin\bench_material.exe
```

For an initial local **test** package, run the following after a successful build (use a fresh staging path and adjust Qt/build paths). This is a smaller procedure than the existing CI package; it does not generate CI's artist sheets or claim signing, complete MSVC runtime redistribution, extracted-package smoke, or license compliance. The top-level README's historical claim that no `--qmldir` is required conflicts with the actual CI workflow; use `--qmldir`.

```powershell
$stage = Join-Path (Split-Path $PWD.Path -Parent) 'KomaPaint-Windows-stage-001'
if (Test-Path $stage) { throw 'Choose a new empty staging path; refusing to overwrite.' }
New-Item -ItemType Directory -Path $stage | Out-Null
Copy-Item .\build-stage1-win\bin\KomaPaint.exe (Join-Path $stage 'KomaPaint.exe')
Copy-Item LICENSE,THIRD_PARTY_NOTICES.md $stage
$deploy = 'C:\Qt\6.8.3\msvc2022_64\bin\windeployqt.exe'
python tools/evidence/evidence.py run --session $ev --level packaging --label 'windeployqt local test package' -- $deploy --release --qmldir "$PWD/ui" --dir $stage (Join-Path $stage 'KomaPaint.exe')
if ($LASTEXITCODE -ne 0) { throw 'Deployment failed; do not use package.' }
if (!(Test-Path (Join-Path $stage 'platforms/qwindows.dll'))) { throw 'Missing qwindows.dll' }
if (!(Get-ChildItem (Join-Path $stage 'imageformats') -Filter '*.dll' -ErrorAction SilentlyContinue)) { throw 'Missing imageformat plugins' }
if (Get-ChildItem $stage -Recurse -File | Where-Object { $_.Name -match '^test_.*\.exe$|^Qt6Test.*\.dll$' }) { throw 'Test files leaked into package' }
$zip = "$stage.zip"
if (Test-Path $zip) { throw 'ZIP exists; refusing to overwrite.' }
Compress-Archive -Path $stage -DestinationPath $zip
python tools/evidence/evidence.py artifact --session $ev --label 'Windows local test ZIP' --file $zip
```

Check whether the package actually includes the necessary Microsoft runtime DLLs for your compiler (`windeployqt` behavior depends on the toolchain); do not assume it does. Follow `.github/workflows/windows-build.yml` for its additional runtime copying and test-DLL checks. Extract the ZIP into a new folder and perform the manual launch test from the [platform checklist](platform-verification.md). Only mark packaging/deployment passed for the checks actually performed. For the full CI-equivalent package, reproduce all CI staging and extracted-smoke steps; otherwise label this as a local test package.

An artifact hash identifies bytes but does not prove signing, source origin, launch success or packaging completeness. Record package deployment and actual hands-on results as separate entries with report/photo/log references. `record --status passed` is a manual assertion and visibly labelled user-reported. Never include private artwork or credentials in logs.

## Android build from Windows

Install matching Qt for Windows host and `android_arm64_v8a`, Android SDK/NDK, JDK 17 and Ninja first; SDK/tool installation is a prerequisite, not an application/cloud service. The Windows-specific host kit is `msvc2022_64`, not the Linux `gcc_64` from the platform CI. From an MSVC developer PowerShell, adjust all paths to actual installed tools and check versions first:

```powershell
$qtHost='C:/Qt/6.8.3/msvc2022_64'
$qtAndroid='C:/Qt/6.8.3/android_arm64_v8a'
$env:ANDROID_SDK_ROOT='C:/Android/Sdk'
$env:ANDROID_NDK_ROOT="$env:ANDROID_SDK_ROOT/ndk/26.1.10909125"
$env:JAVA_HOME='C:/path/to/jdk-17'
$ev = Join-Path (Split-Path $PWD.Path -Parent) 'KomaPaint-evidence-Android-001'
python tools/evidence/evidence.py init --session $ev --target android --arch arm64-v8a --config Debug --compiler 'Android NDK 26.1.10909125 clang <actual>' --qt 'Qt 6.8.3 android_arm64_v8a and msvc2022_64 host' --sdk 'Android 34; build-tools 34.0.0; JDK 17 <actual>' --dependencies 'CMake <actual>; Ninja <actual>; Gradle <actual>'
python tools/evidence/evidence.py run --session $ev --level compile --label 'configure Android' -- cmake -S . -B build-stage1-android -G Ninja "-DCMAKE_TOOLCHAIN_FILE=$qtAndroid/lib/cmake/Qt6/qt.toolchain.cmake" "-DQT_HOST_PATH=$qtHost" "-DCMAKE_PREFIX_PATH=$qtAndroid" -DCMAKE_BUILD_TYPE=Debug -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 "-DANDROID_SDK_ROOT=$env:ANDROID_SDK_ROOT" "-DANDROID_NDK_ROOT=$env:ANDROID_NDK_ROOT" "-DANDROID_NDK=$env:ANDROID_NDK_ROOT" -DKOMAPAINT_BUILD_TESTS=OFF -DKOMAPAINT_ANDROID_ABIS=arm64-v8a
python tools/evidence/evidence.py run --session $ev --level packaging --label 'build debug APK' -- cmake --build build-stage1-android --target apk --parallel
Get-ChildItem build-stage1-android -Recurse -Filter '*.apk' | Select-Object FullName,Length
python tools/evidence/evidence.py artifact --session $ev --label 'Android debug APK' --file 'C:\actual\path\app-debug.apk'
python tools/evidence/evidence.py record --session $ev --level unit --label 'Android unit tests' --status not-run --notes 'Android app build configured tests OFF; APK compilation is not a unit test'
```

The repository's Android build document has Linux/macOS examples and describes app-private smoke. Actual Qt/Gradle/Android SDK installation layouts differ; record failures honestly rather than guessing success. Debug APK is not a signed production release. Transfer/install it only from a trusted local source and keep existing user data backed up. See [physical tablet steps](platform-verification.md).

## macOS local reference (for a volunteer/tester, not a requirement on the owner)

An external macOS tester can use `docs/platform/build-macos.md` and this recorder with a clean source checkout, Qt 6.8.3, a distinct arm64 or x86_64 build directory and actual Xcode/SDK versions. Existing CI builds with tests **off**, deploys via `macdeployqt` and launches a specific packaged smoke. To run unit tests, configure a separate desktop build with tests on and use CTest/JUnit as above; record any configuration failures. A successful hosted Mac build is automated platform evidence, not a physical artist/pen-device qualification. Do not claim notarization, signing or universal bundle from the documented CI.

## Useful manual records

```powershell
python tools/evidence/evidence.py record --session $ev --level artist-workflow --label 'tablet pen/save/reopen' --status not-run --notes 'Awaiting tablet test'
python tools/evidence/evidence.py record --session $ev --level release --label 'signing and qualification' --status not-run --notes 'Debug build; no signing or release qualification attempted'
```

Use `not-run` rather than `skipped` when no applicable step was actually skipped by a run. Attach a reviewer/date, device/OS, exact procedure, result and artifact hash in notes/reference. See [platform matrix](platform-verification.md) and [release register](release-register.md).
