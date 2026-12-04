# Stroke quality and responsiveness: controlled baseline

2026-12-02. Baseline source `c2ad495`. Physical observations remain those reported by the owner: fast strokes were more jagged, small strokes remained jagged after earlier fixes, large strokes were somewhat jagged with uncertain history, and large brushes and size-slider changes could lag. No new physical-device test has been performed. Synthetic data below cannot reproduce the actual stylus, OS scheduling, display scaling or human perception.

## Controlled acquisition/reconstruction experiment

`bench/stroke_quality_bench.cpp` sends synthetic double-precision fractional, signed-coordinate paths through the real `PointerStrokeArbiter`, zero-strength `StrokeInputPipeline`, and production `BrushStroke`/`BrushRasterizer` into 64px tiles. It uses 241 dense samples versus 41 samples selected from the **same** path, deliberately withholding intermediate points to model a possible lost-history scenario. A separate dense replay changes only timestamp interval (1 ms vs 8 ms), with Speed Dynamics neutral, and asserts pixel identity. It does not assert actual Android sample loss, model Qt coalescing, or recover unobserved movement. Straight, smooth curve, sharp corner, circle and rapid sinusoidal scribble; 2, 8, 64, 200px; hard, soft and translucent cases are recorded. The output compares sparse to dense dab alpha, not to ideal artwork. Inputs have constant pressure and no tilt or texture; mouse/touch, pressure transitions, directional and textured cases, zoom and physical capture remain separate work.

Build and run:

```
g++ -std=c++20 -O2 -DNDEBUG -Isrc bench/stroke_quality_bench.cpp \
  src/drawing/{BrushEngine,StrokeStabilizer}.cpp src/input/PointerInput.cpp \
  src/brush/{BrushTypes,BrushParameters,BrushModel,BrushEvaluator}.cpp \
  src/canvas/{TileGeometry,SparseTileStore,DirtyTileTracker,MemoryAvailability}.cpp \
  -o /tmp/koma-stroke-quality
/tmp/koma-stroke-quality
```

The same program is also registered as `bench_stroke_quality` in the opt-in CMake benchmark suite. Full single-run x86-64 g++ 12.2 output: `bench/results/stroke-quality-c2ad495.txt` and `bench/results/stroke-quality-endpoint-fix.txt`. Per-event timings include arbiter, pipeline and CPU raster-to-store, **not** GUI scheduling, tile compositing, GPU upload, frame presentation, end-to-end latency, memory or allocations. Sparse timestamps span 6 ms per delivered event. The speed comparison is not a physical speed-dynamics test: the master is neutral. This is one virtual-machine run with no statistical comparison; timings cannot establish an improvement.

Examples:

| Case | Before: dense/sparse dabs | Before: alpha difference, changed pixels | After: dense/sparse dabs | After: alpha difference, changed pixels |
|---|---:|---:|---:|---:|
| 2px hard straight | 1000/1001 | 228, 5 | 1001/1001 | 0, 0 |
| 2px hard scribble | 5478/5197 | 546294, 4399 | 5478/5197 | 546294, 4399 |

For the 200px soft scribble, after-fix sparse event CPU p50/p95/p99 in that one run was 1.23/1.78/1.83 ms; these numbers exclude presentation and aren't Redmi results. Dense slow and dense fast output matched for this neutral-speed synthetic matrix, but deliberately removing points substantially changes the scribble. This is evidence that geometry depends on the information received, not proof that real Android events were lost. The raster remains affected by spacing/coverage/opacity as demonstrated by the independent sampled-reference harness `bench/edge_coverage_bench.cpp`. Its ideal solid coverage reference does not establish that textured or translucent dabs should have union semantics.

## Root causes separated

* **Acquisition and history:** Android's existing Qt patch forwards MotionEvent history with historical timestamps and coordinates; emulator tests validate a synthetic route. The arbiter rejects genuinely out-of-order move/up timestamps and records rejection; this is not proof that every physical event is received. No raw physical trace has been acquired. Device timestamp epochs, historical batching, cancellation and coalescing require separate instrumentation.
* **Precision:** pointer source and document coordinates use doubles; conversion and display transforms still need measured device-to-document and zoom comparisons. No conclusion about actual digitizer quantization follows.
* **Reconstruction:** eligible round dabs use causal bounded curve interpolation with a corner guard, and stabilization is optional and can trail movement. Sparse input can discard real turns permanently. The reference is synthetic and high-density, not ground truth of real hand motion.
* **Spacing and overlaps:** the production stroke schedules dabs and source-over accumulation. The 2px straight baseline revealed a release-phase rounding defect: when the next scheduled dab lay infinitesimally after the endpoint, a near-zero remaining phase suppressed the final dab. A sink-based regression verifies actual release placement under both event segmentations. An independent release-sink failure regression verifies errors are returned to the caller for transactional rollback. This narrow fix does not resolve broader edge aliasing, accumulation or scribble geometry.
* **Pressure metadata:** nonzero stabilization retained the first sample's `hasPressure` flag even after a capability transition. The flag now follows each valid sample; pressure values still use the existing smoothing. This corrects provenance for e.g. pressure-gated textures without claiming an observed Redmi cause. A regression fails before and passes after.
* **Invalidation and presentation:** stroke calls synchronously update CPU stores; `changedTile` invalidates a tile and schedules a zero-delay `refreshNow`, which composes into a QImage; `paint` draws the resulting frame. Queue delay, CPU composition, rendering/upload and actual presentation are not measured by this harness. Preview scaling, animation and physical scanout can be separate causes and remain unmeasured.
* **Realistic:** material strokes and wet simulation remain distinct and unchanged; local CPU material performance harnesses measure cell updates, not real input-to-visible latency. The negative-origin correction remains in place.

## Acceptance still open

Instrument comparable monotonic timestamps across acquisition, processing, invalidation, compositing and presentation without blocking UI or storing unbounded raw histories. Use frame timing and physical-device traces while respecting timestamp clock domains. Add controlled historical input, mouse/touch/pen, pressure/tilt, textured/directional, preview/commit, zoom, tiles, slider, GPU, memory and allocation tests. Evaluate quality against geometric references and image inspection separately from performance. Test Windows, macOS Intel/ARM, Android emulator, low-end machines and Redmi Pad SE. Preserve undo/cancel/recovery and material mass throughout any asynchronous work. No experimental renderer is promoted, and the release fix is not evidence that the physical jaggedness is solved.
