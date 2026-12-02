# Building KomaPaint for macOS

macOS uses the same Qt Quick shell and the same `apps/desktop` entry point as
Windows. The bundle is built for one architecture at a time; a universal binary
is **not** produced or claimed by this foundation.

## Build (arm64 example)

```bash
export QT_MAC="$HOME/Qt/6.8.3/macos"   # aqt: 6.8.3/macos
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$QT_MAC" \
  -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0 \
  -DKOMAPAINT_BUILD_TESTS=OFF
cmake --build build --parallel
"$QT_MAC/bin/macdeployqt" build/bin/KomaPaint.app \
  -verbose=1 -always-overwrite -qmldir="$PWD/ui"
```

Use `-DCMAKE_OSX_ARCHITECTURES=x86_64` (ideally on an Intel runner) for the
Intel build. CI does exactly that for `macos-15-intel`.

## Runtime smoke verification

```bash
KOMAPAINT_VERIFY_SMOKE=1 \
KOMAPAINT_VERIFY_REPORT="$PWD/smoke-report.txt" \
QT_QUICK_BACKEND=software \
build/bin/KomaPaint.app/Contents/MacOS/KomaPaint
cat smoke-report.txt
```

Run the check on the normal macOS (Cocoa) platform. Forcing
`QT_QPA_PLATFORM=offscreen` on a `macdeployqt`-packaged bundle aborts during
platform startup (exit 134) before the report is written, so CI uses the
default platform and treats a missing `PASS:` line as a failure.

The same check runs on the deployed `.app` before CI uploads it: launch, blank
document, brush, eraser, save, close/reopen and image import. Both
architectures pass it in CI (run
[46814494545](https://github.com/katsuhirojiro/KomaPaint/actions/runs/46814494545));
the smoke log and report are uploaded with the bundle.

## Platform integration

* `packaging/macos/Info.plist.in` declares the bundle identifier,
  `LSMinimumSystemVersion` 12.0, the `.koma` document type and an exported UTI.
* Finder double-clicks arrive as `QEvent::FileOpen`, not argv. `KomaPaintApp`
  queues the path until the QML window exists, then opens it through the normal
  workspace path.
* The menu band is rendered inside the Qt Quick window (KomaPaint's existing
  design); this foundation does not add a native `NSMenuBar` mirror.

## Not claimed

* notarization, Developer ID signing or a DMG installer;
* a universal (arm64 + x86_64) bundle;
* physical-Mac device testing beyond the GitHub macOS runners.
