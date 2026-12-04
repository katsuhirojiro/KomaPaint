# Graphics programme: initial production audit and research

2026-12-02. This is an initial audit, not a claim that the programme or platform validation is complete. Source baseline: `1c6e996d874de26ffe8ea3f73a9703d36955b7fd`. Experimental continuous ink remains disabled in normal builds.

## Actual boundaries

* `src/input/PointerInput.h` records double-precision view and document coordinates, nanosecond timestamps, axes, capabilities and device/phase metadata. `StrokeInputPipeline.h` produces a per-event canonical source plus filtered brush sample, but explicitly does **not** retain or serialize a replay. `CanvasViewport.cpp` owns stroke transactions and recovery; input, engine and undo semantics cannot be replaced independently without preserving cancellation and failure paths. The Android Qt patch forwards actual historical stylus frames and their timestamps; its emulator checks do not establish physical-device fidelity.
* `src/drawing/BrushEngine.cpp` is the production CPU dab engine with tip, texture, spacing, dynamics and compositing behavior. `BrushDocumentAdapter` integrates with tiles/transactions. Experimental continuous scalar and scanline coverage have restricted eligibility and must fall back; they are not equivalent to all dab brushes. Existing controlled comparisons in `bench/results/span-empty-run-comparison.txt` show a 200-event/200px curve at 1.711 ms for dabs, 28.108 ms scalar, 28.883 ms scanline, different dab output and equal experimental hashes. These are core-only x86 results, not input-to-display or Redmi numbers.
* The Realistic path is not a cosmetic raster brush: `MaterialEngine`, `MaterialTileStore` and `MaterialStroke` implement reservoir transfer and pickup, pigment composition, separate pigment/water/binder/filler quantities, substrate and wetness/drying/settling state, pairwise wet flow and 12-band approximate Kubelka–Munk optical rendering. The pigment library explicitly marks spectral estimates versus verified measurements. This is a practical model, not a full Navier–Stokes, SPH, or measured physical reproduction. `advanceWetMaterial` processes active tiles; neighbor flow and drying dependencies mean simply skipping tiles or changing step order is not automatically conservative or equivalent.
* `Layer.h` contains raster and material stores, not a native vector object store; `ui/panels/LayersPanel.qml` marks New vector layer unavailable. `DocumentFile.cpp` persists raster/material records and extensions, not editable paths. A geometric brush implementation is not a native vector document. A complete vector feature needs explicit paths, fill rules, joins/caps, edit/hit testing, transactions, serialization/versioning and zoom-independent rendering before the UI can honestly expose it.
* `CanvasViewport` is a `QQuickPaintedItem`; it renders tiles using CPU compositing and material rendering before Qt presentation. A GPU-backed Qt scene graph does not establish GPU brush simulation or per-tile GPU rendering. A GPU route must be optional, measured end-to-end and have a CPU fallback. `BrushLibraryStore.cpp`, `brush/BrushFormat` and `BrushSettings` are existing native brush and UI boundaries; slider batching and resource reuse must not be bypassed.
* `SparseTileStore`, `MaterialTileStore`, `TileGeometry` and `UndoStack` are existing storage and transactional boundaries. Signed tile origins are supported and snapshots use stable tile coordinates. `.koma` compatibility and failed/cancelled opens need separate integration validation; no file-format changes are introduced here.

## Reproducible profile, not a device benchmark

On the sandbox x86-64 virtual Xeon, g++ 12.2, `-O2 -pg`, baseline source above:

```
g++ -std=c++20 -O2 -pg -Isrc bench/material_bench.cpp \
  src/material/{MaterialEngine,MaterialTileStore,PaintMixerModel,BrushPresets}.cpp \
  src/brush/{BrushTypes,BrushModel,BrushParameters}.cpp \
  src/canvas/{TileGeometry,SparseTileStore,DirtyTileTracker,MemoryAvailability}.cpp \
  -o /tmp/koma-material-prof
/tmp/koma-material-prof
gprof /tmp/koma-material-prof gmon.out
```

The 12-round watercolour wash stroke was p50 207.13 ms, p95 218.71 ms, p99 227.25 ms; the 40-pass 22-active-tile render p50 9.761 ms, p95 9.824 ms, p99 9.837 ms. Instrumentation changes execution cost. The 0.89 seconds sampled by gprof attributed 37.08% self time to material dab application, 10.11% to prepared optical evaluation, 5.62% to tile patching and 5.62% to renderTile; calls and timing are approximate with `-pg` and inlining. The harness does not isolate pickup, wet flow, memory or display latency. The findings justify profiling these stages further, not changing physical equations or claiming device speedups.

## Signed-origin correctness finding

`MaterialStroke::stamp` and segment clipping used `[0,width]` rather than the actual storage bounds, and material dab center wetness lookup did the same. For a negative-origin material store this could skip strokes or sample the wrong prior surface, changing real wet-on-wet behavior. A controlled translation regression first failed on the baseline in reservoir mass and material cells; the correction uses the existing signed geometry edges. It changes neither simulation equations nor zero-origin bounds. The regression disables coordinate-anchored paper variation so translated cells are legitimately comparable and exercises pickup/deposition. Qt-free material tests and ASan/UBSan pass locally; platform and physical-device validation remain outstanding.

## Research and design implications

* [Ciallo (SIGGRAPH 2024)](https://dl.acm.org/doi/fullHtml/10.1145/3641519.3657418) describes length-parameterized polylines with radius, articulated geometry and fragment coverage, along with stamp and airbrush approaches. GPU results and zoom limits do not prove suitability for low-end devices or for every existing brush. Its [repository](https://github.com/ShenCiao/Ciallo) is AGPL-3.0 with additional shader restrictions; no implementation is copied.
* [Curvature-guided quadratic strokes (2025)](https://www.sciencedirect.com/science/article/pii/S1524070325000426) describes adaptive subdivision and arc-length estimation, potentially relevant to editable vector geometry and texture spacing. Its reported speedups compare its authors' systems, not KomaPaint. Review licenses before using code.
* [Viscous Paint](http://gamma.cs.unc.edu/viscous/viscouspaint.pdf) uses an incompressible viscous solver and spectral optics; [You et al.](https://onlinelibrary.wiley.com/doi/10.1002/cav.1500) describe pigment, binder, solvent and paper interactions with SPH and mass transfer, at offline costs in the reported setup. Neither is a drop-in low-end real-time replacement.
* [Thin-film dripping (2026)](https://eliemichel.github.io/dripping-thin-films/documents/herson26dripping_thin_films.pdf) describes a heightfield and conservative flux clamping. Investigate its stability, boundaries and representation independently before applying any idea to the existing wet solver.
* [Detail-preserving paint pickup](https://www.microsoft.com/en-us/research/wp-content/uploads/2010/06/PaintModel_NPAR_2010.pdf) discusses a pickup map and snapshots excluding the current contact. Applying it requires explicit comparisons of self-intersection, pigment mass, resampling and undo; do not silently replace current pickup.

## Work still required

1. Establish retained/replayable input with explicit timestamp provenance, transaction boundaries, versioning and bounded memory, without adding latency or fabricating input; validate on all input backends.
2. Add equivalent-quality interleaved Digital workload, allocation and full input-to-visible measurements, including corners, textures and large strokes; explore incremental geometry under the existing experimental gate and retain the production dab fallback.
3. Measure material pickup, deposition, wet simulation and rendering separately, including cross-tile transport, pigment/water accounting and temporal stability. Any optimization must preserve outcomes and failure/undo behavior, including budget accounting.
4. Design native vector data and safe versioned persistence before editing tools or GPU acceleration; compare CPU rendering at multiple zooms and establish editing and hit-test invariants.
5. Measure actual Windows, macOS Intel/ARM, Android and target low-end hardware, including frame latency, memory, slider/preview interactions and offline behavior. No commercial superiority or physical Redmi quality claim follows from these measurements.
