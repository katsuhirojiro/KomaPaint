# Android stroke fidelity investigation — incomplete

Owner tested candidate `645ff4dd709a84be082f91f64d1754bfbe3b2a22` on Redmi Pad SE and reports that strokes remain jagged. Do not treat previous synthetic passes as device validation. The owner separately confirms internal and external `.koma` opening work.

## Evidence from the shipping Qt 6.8.3 Android path

* `QtInputDelegate.sendTouchEvent` takes a `MotionEvent`, forwards only `event.getX/Y`, and does not iterate `getHistorySize()` / `getHistoricalX/Y`. It explicitly casts finger coordinates to `int`. Stylus `tabletEvent` gets floating point x/y, event time, and pressure, but no historical positions. Source: https://github.com/qt/qtbase/blob/v6.8.3/src/android/jar/src/org/qtproject/qt/android/QtInputDelegate.java
* Qt Android's `touchAdd` receives integer coordinates and creates a touch point. `touchEnd` calls the `QWindowSystemInterface::handleTouchEvent` overload without the Android event timestamp. That interface also has an overload accepting a timestamp. The stylus path passes its `time`. Source: https://github.com/qt/qtbase/blob/v6.8.3/src/plugins/platforms/android/androidjniinput.cpp and https://github.com/qt/qtbase/blob/v6.8.3/src/gui/kernel/qwindowsysteminterface.h
* Setting `Qt::AA_CompressHighFrequencyEvents` to false at startup avoids an additional Qt event-compression stage, but cannot recreate history and subpixel coordinates already discarded by the Android Qt integration.
* KomaPaint's Qt adapter translates current touch/tablet events; CanvasViewport maps view to document coordinates, then the arbiter normalizes pressure and computes view-space velocity. The digital brush interpolates piecewise linearly and uses spacing-phase dabs; the CPU rasterizer writes sparse tiles and the viewport schedules a coalesced refresh. No interpolation algorithm can infer a missing real turning point. Brush geometry deviation and display latency are distinct.
* Integer conversion truncates up to almost one Android-coordinate pixel per axis before Qt's transforms; the corresponding document-space error depends on device scaling, zoom and rotation. No tablet-specific magnitude is measured.

These are established **upstream data-path limitations**, not proof of the exact contribution to the reported tablet jaggedness or lag. We do not have an event recording from that tablet, a before/after Android sample count, a ground-truth path, an input-to-display latency measurement, or a physical retest of a historical-input implementation.

## Local experiment (synthetic, not a device measurement)

`tests/unit/TestStrokeFidelity.cpp` uses the production arbiter and document brush. It constructs a three-point turn and a two-point path with that actual middle point removed. Both paths process all samples supplied; the retained corner is painted and the omitted corner is not. The deliberately chosen missing corner is 110 pixels from the remaining straight segment. Three versus two is an artificial fixture, not a measured Redmi before/after sample count. This demonstrates irrecoverable geometry loss after a corner is discarded; it does not establish Android's real batching rate or prove all jaggedness arises from batching.

## Android integration risks and next work

Do not inject fabricated interpolated points and call them historical data. A correct design must:

1. Access actual `MotionEvent` history for all pointer IDs, timestamps, x/y and available pressure/axes; include current samples exactly once, chronologically. Preserve ACTION_DOWN, POINTER_DOWN, POINTER_UP, UP and CANCEL semantics and safe multi-touch navigation/palm rejection.
2. Preserve original Android timestamps through to `PointerStrokeArbiter` and use a single documented monotonic clock domain; verify clock reanchoring and no history being discarded as out-of-order. Qt's current finger bridge discards these times.
3. Preserve subpixel positions and transform from native surface/screen to the correct Qt window and canvas item in Qt logical coordinates; account for density, window/surface offsets, view rotation, zoom, multi-window and device rotation. Do not inject globally into the wrong canvas, Brush Studio pad, dialog, or a destroyed window.
4. Avoid duplicating the current Qt-delivered events, synthetic mouse events, or bypassing Qt Quick hit testing and pointer grabs. Avoid stealing events from controls, multi-finger navigation, stylus hover, or the working external VIEW activity.
5. Preserve ordering across Android's UI thread and Qt GUI thread without polling, unbounded queues, pointer reuse, stale samples on cancellation, or GUI object access from the Android thread.
6. Keep Windows/macOS on existing input paths and preserve `.koma` intent/picker handling. Exercise actual `MotionEvent` history, event lifecycle, active tool, cancellations, multiple pointers, and external/internal `.koma` openings in emulator and on physical hardware.

A Java-only approach that redispatches each historical entry as a synthetic MotionEvent to Qt is insufficient on its own: Qt's current finger adapter still truncates coordinates and drops original timestamps. A native bridge in parallel with Qt events risks double dispatch, wrong target, clock mismatch and input grab corruption. A patch to the Android Qt platform integration or a carefully scoped Qt-compatible input bridge needs an explicit design and real-device tests before shipping. No such bridge or Qt patch has been implemented in this commit.

Speed Dynamics: the global signed master and flags are separate from per-brush author weights; master 0 suppresses the latter. Synthetic production-engine tests show rendered differences under selected input/settings, but the real UI-to-finger/stylus path and the owner's settings remain unverified. Opacity/flow factors can saturate at the upper clamp. Physical confirmation is still needed.

Do not build or label a new acceptance APK until Android sample integration is implemented and automated regressions pass, as requested by the owner. Windows CI for `645ff4d` also failed at the unit-test step; its precise failure still needs diagnosis. Stage 2 and Bucket are outside this work.
