# Platform verification matrix and hands-on runbook

A status entry belongs to the exact commit and package hash. This matrix describes **possible** evidence, not a claim these tests have been run. A test in one row does not implicitly satisfy another row. Each artifact/run requires OS version, architecture, Qt/toolchain, configuration, commit and UTC date; device-specific entries additionally require model, RAM, input device and relevant driver/Android version. Use the [recorder](evidence-and-builds.md), or fill in the table below and attach logs.

| Evidence category | Windows x64 | macOS arm64 / x86_64 | Android arm64 tablet |
|---|---|---|---|
| 1 Source inspection | portable code, WinTab and packaging inspected | Qt Cocoa paths/Info.plist inspected; no claim of device execution | Qt Android/SAF paths inspected; truncation risk noted |
| 2 Compile | local MSVC/Qt; existing Windows CI | local Mac or existing macOS CI, separate architectures | host cross-compile with Android Qt/NDK; existing APK CI |
| 3 Unit | local CTest with JUnit; CI invokes test executables | possible with a Mac and tests enabled; current platform CI disables tests | tests default off for APK; separate Android test setup required, not supplied |
| 4 Integration | existing deployed smoke and selected CTest scenarios | deployed-bundle smoke in existing CI; selected CTest only if separately run | app-private in-app smoke on emulator or physical tablet, if explicitly run |
| 5 Package/deploy | deploy Qt/MSVC, verify ZIP contents and launch extracted package | macdeployqt and launch deployed app; separate architectures | APK packaging; install and launch are separate evidence |
| 6 Emulator/simulator | not required as substitute for PC checks | not established by current workflow | optional existing x86_64 emulator smoke, workflow_dispatch only; not an ARM tablet |
| 7 Physical device | user can run desktop/tablet and supported pen checks | independent volunteer/tester needed before release; owner need not own Mac | user can install a debug APK on their own Android tablet and exercise pen/touch/SAF |
| 8 Manual artist workflow | user performs disposable painting and records results | independent artist or tester on actual hardware needed | user performs a separate tablet painting workflow and records results |
| 9 Release qualification | clean install, recovery, package integrity, legal/signing/independent sign-off | physical hardware, architecture coverage, signatures/notarization, clean install and sign-off | real tablet, SAF failure/recovery, low memory, signing/upgrade and sign-off |

## Windows hands-on checklist

1. Obtain a **known-hash** build for the chosen exact commit; use the local build/package instructions or optionally an existing CI artifact **only if the run's `headSha` matches**. A source link alone is not a binary. Extract the ZIP to a new folder. Never use an unknown build for irreplaceable work.
2. Write down source commit, package SHA-256, Windows version, RAM, CPU/GPU, pen/driver and monitor scaling. Launch the extracted application with networking disconnected if practical. Record startup and any warning or crash.
3. Create a small disposable illustration. Draw with mouse and pen if available, vary pressure and use eraser. Create and reorder layers, select an area, move/transform supported raster content and undo/redo. Record actual behavior; do not infer unsupported features.
4. Save the **test** document locally under a new name; close and reopen it, inspect pixels/layers. Import a small test PNG and save a separate copy. Close and relaunch. Do not test by overwriting your real projects. Note that export is currently disabled.
5. Record observed result as manual/physical evidence with exact steps, elapsed times and screenshots only if desired. A quick workflow is not a professional artist acceptance or full fault/recovery test.

## Android tablet hands-on checklist

1. Check the tablet is arm64-v8a, Android 8/API 26 or later (actual device support still requires testing). Use a debug APK you built from the chosen revision, or optionally an existing CI APK whose exact source and hash are verified. Record commit, APK SHA-256, tablet model/OS/RAM, input/stylus and provider used. Keep existing data backed up; a debug signature may not match an existing install. Do **not** uninstall an existing installation to work around a signature mismatch without a verified backup—uninstalling can delete application data.
2. Transfer the APK locally by USB or equivalent. Install using Android's file manager after explicitly allowing installation from that source, or with Android SDK Platform Tools: `adb devices` then `adb install -r path/to/app-debug.apk`. Developer options/USB debugging are optional; an adb install failure is not a pass. Verify the installed package version and make sure the tested file hash corresponds to the APK transferred.
3. Launch offline and create a small disposable illustration. Draw with finger and stylus if available, vary pressure, lift and erase, pan/zoom, add a layer, undo/redo. Note touch/pen behavior, crashes, rotation and suspend/resume separately.
4. Save to a **new disposable filename** using the system document picker and reopen it. Try another provider only with disposable test data and a separate verified backup. The current code truncates an existing SAF destination before copying; interruption can damage it. Do not overwrite a valued existing file and do not claim fault-safe saving from a successful normal save.
5. Record save/reopen, screen captures if safe, app/OS version and exact observations. A debug APK build or install alone is not equivalent to an application workflow, physical pen test or release qualification.

Optional automated app-private smoke requires adb and a debuggable build: follow `docs/platform/build-android.md` and use `tools/ci/android-emulator-smoke.sh` only after reading its fixed `build-android` path, output files and assumptions. The script exercises the app-private area, **not** the real SAF picker/provider. Check the final report and script exit status, and record whether the target was an emulator or physical tablet.

## macOS path without requiring the owner to own a Mac

A trusted independent tester or maintainer with an actual Mac can use the macOS local instructions, record separate architecture, OS, graphics and stylus, and supply a signed-off test record and package hash. Existing CI can supply build and packaged smoke evidence; it is not automatically proof of physical Mac hardware, pen input, artist workflow, notarization or installation on a user Mac. If no tester is available, those scenarios remain `not-run` and release qualification is blocked or explicitly deferred by the responsible release decision-maker; do not transfer that responsibility to the owner.

## Record template (one row per scenario)

| Date UTC | commit + artifact SHA-256 | platform / device / OS | category | scenario / steps | pass, fail, skipped, not-run | logs / measurements | tester / blocker |
|---|---|---|---|---|---|---|---|
| pending | pending | Windows | physical / artist | disposable paint, undo, save/reopen | not-run | none | owner when available |
| pending | pending | Android tablet | physical / artist | pen/touch, new SAF file, reopen | not-run | none | owner when available |
| pending | pending | macOS | physical / artist | clean install, pen and normal workflow | not-run | none | independent tester required |
