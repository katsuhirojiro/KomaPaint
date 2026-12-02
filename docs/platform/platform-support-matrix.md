# KomaPaint platform support matrix

KomaPaint is **one codebase** with a Windows-first workflow. macOS and Android
are supported through narrow platform adapters, not forks, separate renderers
or a backend-selection UI. This page separates *what the code is* from *what
has actually been run*: an Android APK that compiled is not a device-verified
build, and an emulator run is not a physical-tablet run.

## How to read the classifications

| Classification | Meaning |
| --- | --- |
| **Portable** | Same C++/QML implementation runs on every target. |
| **Adapted** | Shared code, with one documented platform boundary (for example a file picker result). |
| **Platform-only** | The platform requires its own implementation and cannot share the code path. |
| **Deferred** | Intentionally outside this foundation; no claim is made that it works. |
| **Blocked** | Cannot be completed or verified in the current environment (hardware, signing, store account). |

## Support matrix

| Area | Windows | macOS | Android | Classification | Notes / evidence |
| --- | --- | --- | --- | --- | --- |
| Application shell (Qt Quick, QML resources) | Supported | Supported | Supported | Portable | Same `MainWindow.qml` and resources; desktop menu band is hidden by the compact shell. |
| Document model, tiles, brush engine, undo | Supported | Supported | Supported | Portable | No platform branches in `src/canvas`, `src/drawing`, `src/layers`, `src/history`. |
| Rendering | Supported | Supported | Supported | Portable | Qt RHI/Quick chooses the platform backend. KomaPaint does not ship Vulkan/GL/Metal engines. |
| Local file open/save (`.koma`) | Supported | Supported | Supported in app-private storage | Portable | `QFile`/`QSaveFile` paths; desktop tests cover save/reopen. |
| User-selected document open/save | Supported | Supported | Supported through SAF (`content://`) | Adapted | `src/app/PlatformFileAccess.*`; SAF URI remains the document identity; save stages a `.koma` and publishes it. |
| Native file pickers | Win32 dialog | macOS panel | Android Storage Access Framework | Platform-only | Qt Quick `FileDialog`; KomaPaint does not implement a picker. |
| Image import (file and drop) | Supported | Supported | Supported through SAF | Adapted | SAF bytes are materialized into the app cache; provider display name is used for the layer/title. |
| Brush Studio file import/export (`.kb`) | Supported | Supported | Supported through SAF | Adapted | `BrushStudioModel` / `SubToolLibrary` use the same read/write boundary. |
| Drag and drop | Supported | Supported | Platform-dependent; Android usually offers system share/pick instead | Adapted | `openDroppedFiles` accepts paths and `content://` URIs. |
| Lifecycle / suspend / resume | Window close | App deactivate, window close, Finder open | Activity inactive/suspended | Adapted | `KomaPaintApp::applicationStateChanged` calls `WorkspaceState::prepareForBackground()`, which commits a live stroke, writes recovery and the session. |
| Recovery and session restore | Supported | Supported | Supported | Portable | Recovery snapshots and session JSON live under `AppDataLocation`; SAF tabs restore by URI when the grant survives. |
| Mouse / pen / tablet input | Supported | Supported | Stylus where Android delivers it; finger paints by default, two fingers navigate | Adapted | Existing input arbiter; Android defaults to `allow_all` once, two-finger pan/pinch/rotate is unchanged. |
| Memory-pressure checks | GlobalMemoryStatusEx + low-memory notification | Mach VM free/inactive/speculative pages | `/proc/meminfo` and cgroup v2 | Platform-only | `src/canvas/MemoryAvailability.cpp`; allocation failure remains the final guard. |
| Desktop menus and keyboard shortcuts | Supported | Supported | Compact command menu (no hardware keyboard assumed) | Adapted | `MainToolbar.compact` carries New/Open/Save/Save As/Import/Panels; `Shortcut`s remain available when a keyboard is present. |
| `.koma` file association | Registered opt-in via `--associate` | Declared document type + `QFileOpenEvent` | **Deferred** | Deferred | Android has no VIEW intent handler in this foundation; the in-app picker is the supported path. |
| App icon and store metadata | Existing executable icon behaviour | Generic bundle; no `.icns` asset yet | Generic launcher icon; no adaptive icon yet | Deferred | No invented branding. Packaging works; icon artwork is a separate deliverable. |
| Signed installers / Play Store / notarization | Unsigned CI ZIP | Unsigned CI `.app` | Debug/unsigned APK | Blocked | Requires signing identities, store accounts and release decisions. |
| CI compile and package | GitHub Windows job | GitHub macOS arm64 + x86_64 jobs | GitHub Android arm64 job | Platform-only | See the evidence table below. |
| Unit test suite | Full suite on Windows | Build-only smoke in this foundation | Disabled in Android builds | Adapted | Android does not link Qt Widgets; QML tests require a desktop platform. |

## Evidence levels

These levels are deliberately cumulative but **not interchangeable**. A row
may be compiled without being packaged, packaged without being launched, and
launched in an emulator without ever touching a physical device.

| Level | What it proves |
| --- | --- |
| **Compiled** | The compiler/linker produced the target binary for that architecture. |
| **Packaged** | Deployment tooling produced a runnable/deliverable bundle or APK. |
| **Emulator** | The packaged build was installed and exercised in a virtual Android device. |
| **Device** | The packaged build was installed and exercised on physical hardware. |
| **Unverified** | None of the above has been observed for this target. |

## Current evidence (honest status)

| Target | Compiled | Packaged | Launched from package | Emulator | Device | Evidence |
| --- | --- | --- | --- | --- | --- | --- |
| Windows x64 | Yes | Yes (staged ZIP + `windeployqt`) | Yes (packaged smoke) | n/a | Not claimed | `windows-build.yml` run [46814494256](https://github.com/katsuhirojiro/KomaPaint/actions/runs/46814494256) (2026-11-18): full test and benchmark suite, packaged launch, smoke verification. |
| macOS arm64 | Yes | Yes (`.app` after `macdeployqt`) | Yes (native Cocoa smoke `PASS:`) | n/a | Not claimed | `platform-builds.yml` run [46844300947](https://github.com/katsuhirojiro/KomaPaint/actions/runs/46844300947), artifact `KomaPaint-macOS-arm64` with the smoke log and report. |
| macOS x86_64 | Yes | Yes (`.app` after `macdeployqt`) | Yes (native Cocoa smoke `PASS:`) | n/a | Not claimed | Same run, artifact `KomaPaint-macOS-x86_64`. Built on an Intel runner, not as a universal binary. |
| Android arm64-v8a | Yes | Yes (debug APK) | Not launched on arm64 | Not claimed for arm64 | **Not claimed** | Same run, artifact `KomaPaint-Android-arm64-v8a`. Compile/package only; no physical arm64 device is attached to CI. |
| Android x86_64 | Yes | Yes (debug APK) | **Yes — emulator smoke `PASS:`** | **Yes** (API 34, Pixel 6 profile) | Not claimed | Same run, manual `workflow_dispatch`: `1.`–`7.` steps passed through the real QML window (411×914), brush, eraser, SAF-free app-private save, close/reopen with 4 painted tiles, and image import. Artifact `KomaPaint-Android-emulator-smoke`. |

The push-invoked runs that are green on every automated job are
[46814494545](https://github.com/katsuhirojiro/KomaPaint/actions/runs/46814494545)
(macOS/Android) and 46814494256 (Windows) on `733f921`, plus the manual
dispatch [46844300947](https://github.com/katsuhirojiro/KomaPaint/actions/runs/46844300947)
on `a46462e`, which is the first run where the Android emulator job was
invoked and passed. The emulator job is `workflow_dispatch`-only by design;
push runs skip it.

No universal macOS binary is produced or claimed. No physical Android device
run is claimed until a real tablet/phone run has actually been made.

## First Android milestone

The first milestone is deliberately small:

1. launch the packaged app;
2. create a blank illustration;
3. paint and erase (finger or stylus);
4. navigate with two-finger pan/pinch;
5. save a `.koma` through the Android document picker;
6. reopen that same document;
7. import an image.

`KomaPaintApp::runSmokeVerification()` performs these operations against the
live packaged QML window and writes a PASS/FAIL report. It is host-driven so
the same check can run on macOS and on the Android emulator without a second
test harness:

* desktop: `KOMAPAINT_VERIFY_SMOKE=1`
* Android debug build: create `files/android-verify.request` in the app's data
  directory (for example with `adb shell run-as app.komapaint.koma`), then launch.

The report goes to `KOMAPAINT_VERIFY_REPORT` when set; otherwise to
`AppDataLocation/verification/smoke-report.txt`. On Android that is
`/data/user/0/app.komapaint.koma/files/verification/smoke-report.txt`.
