# Android Bucket investigation — incomplete, 2026-12-02

## Owner observation, not generalized
On a Redmi Pad SE with 6 GB RAM, the owner installed the Android debug APK built from `0e983a2c4a1bb479e0f8bfdfcb4b17c5d59f8582`. It launched and ordinary painting felt exceptionally responsive, with virtually no noticeable lag. Desktop-style top menus were absent. Bucket froze and eventually crashed. Canvas size, region, settings, state of document/layers/selection and crash log are unknown. This is physical-device evidence for this one session only; it is not a latency measurement, endurance test, or proof of the failure mechanism.

## Status
**Unfixed.** We cannot attribute the reported process death to a particular cause without reproducing it or collecting a system crash/ANR/low-memory record. The findings below explain plausible sources of the freeze and establish a separate clipping defect; they do not prove why the OS/app terminated. A safe responsive, failure-atomic fill for both digital and material paths has not been implemented or validated. Do not treat any APK as a Bucket fix. No Stage 2 work was started.

## Input through output
- `CanvasViewport::handleInteractiveToolSample` invokes `applyFillAt` on pointer-up. It builds references for the active, visible, selected or excluded layers and passes the document's selection into conventional or smart region computation. The computation and subsequent write/undo commit occur synchronously on the GUI thread; this can block event handling and rendering throughout the operation.
- `RegionEngine` composes reference layers (including material rendering where present), derives analysis features in 64-pixel tiles, runs the fill and produces coverage. For large documents it silently restricts analysis to a window of at most 2048 by 2048 pixels around the seed; selection bounds can also restrict the window. This is a correctness defect, not an acceptable safety fix. Flood fill marks pixels as visited on enqueue, so it is not an unbounded enqueue loop.
- `CanvasToolExecutor::applyRegionFill` checks active layer editability, starts history when provided, then loops over region pixels. Digital uses premultiplied source-over color and `SparseTileStore::setPixel`; material constructs and deposits paint per covered pixel. Both run on the caller thread. Store changes drive dirty tracking and batched layer notifications/render invalidation. Region coverage incorporates selection. Smart preview holds a result/overlay and applies it later.
- Undo captures before-images per touched tile and commits after-images; digital writes invoke capture per changed pixel, with a linear scan for already captured tiles. Failure returns attempt cancellation if history exists. With no history, failure can leave partial writes; exceptional paths and material rollback require further testing. Catching allocation failure alone does not ensure transaction safety, and Android low-memory termination may not produce a catchable exception.
- A 2048-square analysis may allocate multiple full-window byte buffers, an eight-byte-per-entry flood queue and cached per-pixel features, in addition to result masks, document tiles, compositing, material and history. Scratch and cache can remain retained for reuse. Repeated composition of 256-pixel document tiles for 64-pixel analysis tiles and unnecessary feature work are performance opportunities, not proven individual crash causes.

## Reproducible limited local measurement
Qt-free x86-64 Linux optimized standalone probe, one blank sparse 256-tile layer, default `FillParams`, centered seed, fresh process for each size; time is `computeConventionalFill` only, not the UI or write/undo/render. The reported process maximum RSS includes other process memory. Python's cumulative child high-water marks happen to rise for this run; they are not Android measurements.

| Canvas | Returned pixels / bounds | compute ms | child max RSS KiB |
|---|---:|---:|---:|
| 512 × 512 | 262,144 / 512 × 512 | 28 | 10,336 |
| 1024 × 1024 | 1,048,576 / 1024 × 1024 | 99 | 25,956 |
| 2048 × 2048 | 4,194,304 / 2048 × 2048 | 385 | 93,740 |
| 2550 × 2550 | 4,194,304 / 2048 × 2048 | 448 | 95,828 |

Reproduce from repository root (Linux with g++):

```
g++ -std=c++20 -O2 -I src tools/investigation/region_fill_probe.cpp src/region/RegionEngine.cpp src/region/SelectionMask.cpp src/canvas/{TileGeometry,DirtyTileTracker,SparseTileStore,CpuTileCompositor,MemoryAvailability}.cpp -o /tmp/koma-fill-probe
/tmp/koma-fill-probe 2550
```

Existing `TestRegionEngine.cpp` compiled with the same library sources and passed locally. Its examples cover selection operations, conventional vs smart, colored/multi-layer references and cache invalidation, protected region/lasso and a smart-fill 256-tile-store example. It does not establish full end-to-end behavior on the tablet, prove rollback under failures, or cover the >2048 full-canvas expectation. No local Qt development SDK, Android SDK, adb or emulator was available. PySide's wheel was installed in a temporary environment but does not supply the needed Qt C++ development CMake package. A manually triggered existing platform CI run is `46916701370` on Stage 1 commit `e7d5e29787b65eab397ba8d3d39d49d1a9386279`; consult its actual job/step results, especially emulator skip status. Even a passing generic packaged smoke is not a Bucket reproduction.

## Compact versus desktop navigation: source review, not physical accessibility proof
`MainWindow.qml` deliberately sets compact mode on every Android device (`App.isMobile`) or a window narrower than 900 logical units; the desktop menu bar is hidden in compact mode. This is not conditional on debug/release. The compact toolbar supplies a dots menu, file actions, panels and fit/actual; tool rail, panels, gestures and configured keyboard shortcuts may provide other routes. Narrow layout, touch targets, keyboard availability and every alternate route still need device testing.

| Desktop category | Compact/tablet source-level routes and gaps |
|---|---|
| File | New, open, save, save as, import in compact menu; open/save toolbar, document tabs. Recover Unsaved Work, Recovery settings, Koma Settings, file association and Exit are not in that menu; other touch routes not established. Export is disabled on desktop too. File chooser behavior is platform-dependent. |
| Edit | Undo/redo toolbar and shortcuts; Levels has a keyboard shortcut, but touch-menu route not established. Clear Artwork History, Brush Studio, create brush tip, keyboard shortcuts and Preferences are not in compact menu; some brush/panel alternatives may exist and need verification. Cut/copy/paste are disabled desktop placeholders. |
| Select | Selection tools in tool rail; select all, deselect, invert have shortcuts. Expand, contract, feather and equivalent touch access require verification; not in compact menu. |
| View | Fit and actual size in compact menu, navigation gestures and tools; individual panels can be shown/hidden. Desktop offers zoom, color panels, panel-area controls, dock all/reset and workspace presets. Compact exposes show left/right panels, not the full desktop menu; check other touch routes. Full Screen menu item is disabled desktop; Android window is fullscreen by platform condition. |
| Image | Image Size, Canvas Size and Rotate Canvas are disabled desktop placeholders; missing compact menu is not loss of enabled commands. View rotation gesture is a separate operation. |
| Layer | New/delete have layer-panel controls and new-layer shortcut; verify exact parity and conditions on tablet. Desktop duplicate and layer properties menu items are disabled, although panel may expose individual properties. |
| Brush | No separate top-level Brush menu; Edit has Brush Studio and create-tip commands; tools, subtools, brush settings and panels are shared. Exact touch access to Studio/create-tip requires testing, not assumed. |
| Animation | Desktop New Frame, Onion Skin, Playback menu items disabled; no claim of working animation parity. |
| Window | New Window disabled on desktop; document tabs are shared, not equivalent to multiple windows. |
| Help | About exists on desktop menu; no compact-menu equivalent identified. |

## Remaining verification and safe-fix work
Reproduce on disposable documents with size/settings and a crash/ANR or OS low-memory record; cover bounded/empty regions, document edges, selections including feathered masks, active/visible/selected reference layers, transparency and blend modes, digital and material, repeated fills, large canvases, undo/redo and save/reopen. Measure complete pointer-to-visible-result latency, responsiveness and peak/retained memory on target hardware. Exercise allocation failure and cancellation at every stage and verify original artwork, undo/redo, dirty state and resource accounting. A solution needs bounded/chunked or otherwise resource-aware computation without silently clipping, responsive execution and consistent snapshots of changing document state, plus atomic commit/rollback for both fill modes; do not introduce arbitrary artist-facing caps. Do not ask the owner to set up developer tooling. A separate independent macOS tester and Windows/tablet evidence remain needed for Stage 1 acceptance; Android subjective painting feedback is encouraging but does not close K01 or resolve the previously noted Android SAF save interruption blocker.
