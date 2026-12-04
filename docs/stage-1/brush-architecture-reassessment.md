# Brush and stroke architecture reassessment

## Status and licensing

This is an active migration, not a claim that the Redmi symptom is solved.
KomaPaint's current license is proprietary source-available. The following
comparison is based on reading implementations, not copying their code. Krita
and GIMP are GPL projects; importing their code into this project would require
license compatibility analysis and is not proposed. libmypaint's top-level
COPYING is an ISC-style permissive license; OpenToonz's top-level LICENSE.txt
is BSD-3-Clause but explicitly excludes or separately identifies third-party
parts. Any future dependency or code reuse requires file-level license and notice
review. No external code is incorporated here.

The referenced commits are snapshots, not assertions about the projects' latest
releases:

* Krita [freehand helper](https://github.com/KritaFoundation/krita/blob/873b8a563cbf666538eb6933669c9c1b2a146d14/libs/ui/tool/kis_tool_freehand_helper.cpp), [spacing](https://github.com/KritaFoundation/krita/blob/873b8a563cbf666538eb6933669c9c1b2a146d14/libs/image/kis_distance_information.cpp), [transaction strategy](https://github.com/KritaFoundation/krita/blob/873b8a563cbf666538eb6933669c9c1b2a146d14/libs/ui/tool/strokes/kis_painter_based_stroke_strategy.cpp).
* libmypaint [brush simulation](https://github.com/mypaint/libmypaint/blob/d5a88fbe6649d5ec776bc42ec8c1f4bb29d7fd7f/mypaint-brush.c), [tiled surface](https://github.com/mypaint/libmypaint/blob/d5a88fbe6649d5ec776bc42ec8c1f4bb29d7fd7f/mypaint-tiled-surface.c).
* OpenToonz [raster stroke generator](https://github.com/opentoonz/opentoonz/blob/7dc554613a3a2254128cc854c61d0db152143743/toonz/sources/toonzlib/rasterstrokegenerator.cpp), [vector stroke generator](https://github.com/opentoonz/opentoonz/blob/7dc554613a3a2254128cc854c61d0db152143743/toonz/sources/toonzlib/strokegenerator.cpp).
* GIMP [brush core](https://github.com/GNOME/gimp/blob/8ea9dcd691a53bd5fa5915d00bed7093d76c34ca/app/paint/gimpbrushcore.c).

## Source comparison

| System | Observed implementation | Trade-off for KomaPaint |
|---|---|---|
| Krita | Separate freehand input helper, optional line/Bezier/smoothing and timer-based stabilizer, paint operations and distance/timing accumulators; painting strategy wraps a transaction and reverts on cancellation. | Mature engine separation, spatial **and temporal** scheduling. Smoothing/stabilization has a latency/corner trade-off; its GPL code cannot simply be transplanted. |
| libmypaint | `stroke_to` consumes position, pressure, tilt, barrel rotation and elapsed time, evolves dynamic states and distributes steps over distance and time. Its surface queues dabs by tile with atomic boundaries, optional parallel tile work, and subpixel mask calculations. | Proven separation of simulation from surface. Dabs and premultiplied blending remain valid for textured/physical marks, but input rate, elapsed-time policy and dabs do affect appearance. Its actual pigment/paint modes are not a substitute for KomaPaint's material state. |
| OpenToonz | Vector generator retains thick points and fits strokes; raster generator inserts midpoints and renders pieces into a temporary raster before compositing. Pencil and antialiased rendering are separate choices. | Editable vector geometry and buffered compositing are useful alternate strategies, but temporary coverage memory, buffering/latency and differing opacity semantics matter. Raster and vector are not interchangeable. |
| GIMP | Brush core interpolates sensor coordinates and schedules brush marks with dynamic spacing; its stripe/spacing logic explicitly addresses thin-line/grid behavior. | Sample and grid alignment can matter independently of curve reconstruction. Do not copy GPL implementation or assume pixel-aligned spacing suits textured marks. |

No conclusion here is that one application's brush is universally superior.
Krita and GIMP sources reviewed are primarily CPU painting/transaction paths;
OpenToonz includes vector rendering paths using OpenGL, and libmypaint's tile
backend can parallelize eligible tile requests. This comparison does not measure
GPU responsiveness on either target device.

## KomaPaint: observations and controlled isolation

The patched Android bridge sends history with fractional X/Y and event times;
the arbiter orders and normalizes accepted input. `PointerSample` retains view
and document doubles, timing, device, axes and pressure, but its coordinates
have already passed Qt and calibration: it is not a raw hardware recording.
The existing Digital and Material schedulers then interpolate/stamp directly
and do not retain a replayable canonical timed path. The previous small bounded
causal fit applies only to selected round Digital tips. It did not resolve the
owner's primary Redmi symptom; do not infer that the remaining problem is curve
fitting.

Two concrete independent mechanisms warrant testing, not assumptions about the
Redmi's cause:

1. At unrotated view zoom, `CanvasViewport::refreshNow` draws composed tiles
   without `SmoothPixmapTransform`; rotated views enable it. The frame is a
   view-size image drawn by `QQuickPaintedItem`. Thus scaling policy can alter
   the *displayed* raster without changing stored pixels. Bilinear filtering is
   not automatically a fix: independent tiles can develop seams, downsampling
   needs proper filtering, pixel art may require nearest-neighbor, and a view
   frame is not the physical display. The viewport classification test compares
   its actual frame against nearest and filtered references at fractional zoom.
2. `bench_edge_coverage` paints a straight horizontal line with no curve fitting
   and measures the alpha range along its edge. One local x86 run for a 4px hard
   tip at 30% spacing observed 64–80 alpha on one edge row, versus 124–126 at
   15%; a 64px hard tip at 15% showed an edge row ranging 0–64. These numbers
   isolate dab phase/overlap/raster coverage; they are not an image-quality
   score or physical evidence. Repeated source-over coverage is not equivalent
   to a single antialiased swept outline, and brush spacing/opacity are authored
   behavior. Replacing it globally would change existing presets.

The analytical radial rim is sampled at pixel centers with a one-pixel coverage
band, not exact pixel-area integration. Device scaling, scene graph sampling,
presentation timing, input-coordinate quantization and physical sample cadence
remain to be measured independently. We do not yet know whether the owner's
uniform jaggedness exists in geometry, exported pixels, preview, or several of
these. Capture matched source input, layer pixels, frame and physical screenshot
at known zoom/DPR before assigning root cause. The per-event canonical value
introduced in this milestone preserves the already accepted pointer metadata and
separately exposes the filtered brush input, without recording private device
traces or adding per-sample allocations. It is not yet a retained path, replay
format, temporal resampler or telemetry recorder.

## Migration contract

1. **Acquisition:** keep platform adapters and arbiter, preserve source clocks,
   coordinates and axes; retain cancellation and mixed-input ownership.
2. **Canonical stream:** immutable accepted samples with original and filtered
   values; add a bounded, opt-in recorder and deterministic replay harness
   before persisting any new representation. Explicit timestamps and lifecycle
   commands must survive, and failures must not consume the undo budget.
3. **Path and simulation:** separate geometry and scheduler policy from brush
   material state. Preserve old stamp scheduler as compatibility strategy;
   compare causal, delayed and explicit corner models using ground-truth paths,
   pressure/speed and device captures. Do not assume geometry can reconstruct
   samples hardware never supplied.
4. **Rendering strategies:** retain dabs for existing presets and material
   transfer; evaluate a separate swept-coverage renderer for solid ink with a
   transaction-safe temporary coverage mask. Compare exact output, incremental
   preview, subpixel edge and performance. A global switch would silently change
   deposited opacity/texture and risks damaging compositing semantics; no such
   switch is made. GPU acceleration must be optional and output-consistent,
   with CPU/tile fallback on constrained devices.
5. **Document/undo:** retain sparse tiles, allocation admission, stroke rollback,
   and snapshot history. Preview must read the same state as committed artwork;
   overlays or replacement buffers must not alter committed pixels prematurely.
   Never exchange deterministic history for an unbounded input list.
6. **Presentation:** classify scaling and seam behavior at several zooms, DPRs,
   transparency and tile edges. Consider an explicitly selected sampling mode
   only after tests, with padded tiles or a seam-safe composition strategy.
7. **Gates:** compare existing `.kb` presets and `.koma` rendering against the
   legacy path, cover Digital/Realistic, small/large, dynamics, cancellation,
   OOM, Windows/macOS/Android; measure CPU/memory and physical Redmi screenshots
   and latency. Keep the old renderer until compatibility and quality are proven.

## Experimental swept-ink production path (not migration completion)

Only a developer build configured with `-DKOMAPAINT_EXPERIMENTAL_CONTINUOUS_INK=ON`,
then launched with `KOMAPAINT_EXPERIMENTAL_CONTINUOUS_INK=1`, opts the canvas into an incremental,
CPU 4×4 subpixel union of linearly varying-radius swept discs for a strictly
eligible solid legacy Digital brush. The default remains the original renderer.
Native `.kb`, textured, pixel, translucent, pressure-opacity/flow, smudge,
selection, speed-opacity/flow/spacing, taper, directional and Realistic brushes fall back.
Size-only signed Speed Dynamics can alter the swept radius at accepted samples.
This is intentionally not a replacement for those simulations. Existing preset
appearance changes even for eligible brushes when explicitly enabled: the new
model deposits one union of coverage rather than accumulating source-over dabs;
spacing no longer creates characteristic overlap. A path is piecewise linear
through accepted stabilized samples: no future turns or missing input are
invented, but time-based simulation and a retained canonical replay stream are
not implemented. Radius is linearly interpolated between sensor evaluations;
nonlinear pressure and tilt between events are therefore not equivalent to the
old scheduler.

Incremental and final writes use the same tile store and the existing viewport
undo transaction. Per-stroke sparse 32×32 coverage chunks store the baseline
pixel plus 16 fixed sample bits, charged approximately to the document staging
budget and released on destruction; failed admission or writes return failure to
the viewport rollback path. The budget does not precisely account allocator or
hash-table overhead. CPU-only, no GPU path or persistent stroke history is
provided. Tests compare the 4×4 sample model, self-overlap, pressure/tilt,
segmented replay and the existing renderer; these do not prove physical visual
quality. This mode is unsuitable as a default until performance, brush coverage,
recovery, cross-platform and physical validation are complete. The canvas route is compiled out of normal builds while the replacement remains
incomplete and too slow for large brushes. Do not ship an experimental-enabled
build until all regression and performance gates pass.

For a synthetic x86 200-event curved path, seven-run medians (`-O2`, no
UI or device) before optimization were dab/sweep 1.357/1.023 ms (2 px),
0.778/2.804 ms (8 px), 1.412/31.631 ms (64 px), 3.201/205.459 ms (200 px).
After geometry rejection, full-chunk skipping, a row-local chunk cache,
conservative reuse of the prior endpoint disc, and tile-row writes, a separate
run measured 1.596/1.064, 1.058/2.092, 1.633/12.880 and 3.577/46.247 ms
respectively. For 20 and 600 events, the 200 px dab/sweep medians were
0.824/7.738 and 8.244/128.278 ms. These noisy runs are not device latency. At 200 events, peak
accounted memory was 3,552 KiB swept versus 2,048 KiB dabs (the same 2,048 KiB
artwork). A local gprof sample of the earlier baseline attributed 66% self time
to segment evaluation and 9.5% to coverage chunk hash lookup, with millions of
per-pixel tile and dirty operations. It is a sampled synthetic profile, not
hardware profiling.
The severe large-tip
cost rules out shipping this mode as a general replacement; no size threshold
is silently introduced. Further optimization and real hardware measurements are
required. The nearest-vs-filtered viewport test isolates a presentation
sampling difference from unchanged layer pixels; filtering still requires seam,
downsampling, pixel-art and actual display-scale validation before any default
changes.

At CI Ubuntu offscreen software Quick, the rendered window was also compared
with a separately scaled logical viewport frame at scale factors 1.25 and 2.0.
In the sampled interior, the grab had 0 differing pixels versus nearest at both
scales; it differed from the bilinear image at 748/44,944 pixels for 1.25 and
1,874/114,244 for 2.0. The original diagonal layer pixels remained unchanged.
This characterizes the tested software scene graph only; it does not establish
how Android GPU presentation or a physical screen samples. No display policy
was changed, so pixel-art sharpness and tile seams cannot silently regress.

Against the separate 8×8 sampled swept-disc reference for a straight 200 px
path at 30% spacing, summed alpha error for old dabs / experimental 4×4 sweep
was 18,027/0 (2 px), 9,165/96 (4 px), 5,196/112 (8 px), 9,619/238 (16 px),
and 47,775/887 (64 px). This independently sampled geometric reference favors
that specific solid-union model; it is not a test of authored dab appearance or
proof that the physical Redmi symptom improves.

Windows isolation: the original optimized MSVC build mapped document x=-64
to chunk -3 instead of -2. The resulting local x=32 indexed into the next
coverage row and at some positions exceeded the allocation, corrupting memory;
the negative-coordinate reproducer returned an invalid-pixel failure and the
larger fidelity test crashed. The previous signed quotient/remainder adjustment
was replaced by an overflow-safe negative floor-division formulation and a
checked local-index guard. The exact failing fractional path and exact signed
chunk-boundary cases pass in the same optimized Windows configuration, including
the full fidelity executable. A reduced-inlining build and ASan had passed
before the change; they were not accepted as a fix. The behavior of the old
expression in that optimized configuration is observed, but whether an MSVC
code-generation defect or another interaction caused that behavior is not
established. Experimental mode remains excluded from normal builds.

### Follow-up coordinate audit

The previous quotient/remainder expression is mathematically correct under
C++ signed-division rules for a positive divisor. A noinline isolated MSVC /O2
check of the old expression for -65 through zero and nearby boundaries passed
(run 47305577038), whereas the former inlined sweep context produced chunk -3
for -64. This does not identify compiler miscompilation versus another
interaction in the old context. Do not infer that the whole defect class is
resolved. The tile geometry division now uses the same overflow-safe negative
formula; exhaustive representative negative ranges, non-power-of-two tile
sizes, INT64_MIN origins, and out-of-range tile indices are tested. The audit
also found independent signed-overflow risks in snapping origins, multiplying
caller-supplied tile indices and subtracting extreme rectangle edges. Those
paths now reject unrepresentable storage spans or use checked/saturating
arithmetic. Local optimized UBSan geometry and store tests passed; Windows full
regression run 47307767054 passed with the first coordinate hardening. Further
platform runs cover the later span changes. This is not a proof for every
coordinate use in the entire application.

### macOS interaction investigation

An offscreen ARM run showed a nonmodal Qt Quick ToolTip, owned by the “Add to
Mixer” button, overlapping the Paint Mixer tab and taking the window's mouse
grab; the button still had mouse focus despite no hover. The previous policy
showed its tooltip for any active focus, so the popup persisted after the
pointer left. The button now shows focus-triggered help for non-mouse focus,
while retaining hover and press help. This corrects an actual UI policy that
can obstruct another control; whether the offscreen delivery exactly matches
physical macOS still requires verification. The existing tab assertion remains
in place, and keyboard versus mouse focus is separately tested. The intermittent
menu failure has not yet been independently classified. Full macOS offscreen suites passed on Intel and ARM in run 47309458220 after
the fix. The menu case also passed in that run, but its intermittent failure
was not independently classified; a single green run does not establish that
it is resolved. Real macOS interaction has not been tested.

### Span-oriented comparative architecture

The candidate separates sampled geometry from stroke input, brush simulation,
and tile compositing: `SampledSpanCoverage` emits sample-mask spans for the
convex hull of linearly interpolated circular tips. `ContinuousInkStroke`
can select this implementation explicitly for tests and benchmarks, while the
canvas continues to use the existing scalar experimental path only behind its
build and runtime gates. The production dab renderer remains unchanged. The
geometry uses scalar fallback for uncertain cases and must not yet be treated
as a proven mathematical replacement; sampled differential tests exercise
random fractional, signed, varying-radius and incremental tile cases.

An initial four-column-per-row span design and a revised quarter-pixel interval
design were measured in the interleaved full-stroke harness. The revised design
reduces span setup but remains slower than scalar sweep and much slower than dabs for large brushes. A
coverage-only rectangle benchmark instead favors spans at large sizes; its
failure to predict whole-stroke results shows that repeated per-row span setup,
existing-coverage skips, tile traversal and compositing dominate in combination.
Do not promote the candidate based on the microbenchmark. Future work should
consider incremental boundary updates across samples and tile-local spans,
measure cache/bandwidth and allocation separately, and retain exact fallback
and transactional semantics. SIMD may accelerate a proven CPU kernel but does
not address avoidable visits. GPU composition adds synchronization/readback,
portability and recovery complexity; CPU remains authoritative until measured
end-to-end evidence justifies otherwise. Textured, pixel, directional and
material brushes retain their own simulations and are not mapped onto this
solid union. Native presets, input, tile ownership and undo remain unchanged.

### Historical compiler and menu follow-ups

The guarded historical source at `11ac8c22f71e6593c5ce342eaefc0d9bf35d5894`
was rebuilt in Windows Release `/O2` in run 47321897595: the original again
mapped x=-64 to chunk -3 and failed safely. The alternate floor-division
formula passed in that same source/build. An additional recomputation trace
changed the optimized context and moved the failure to y=-32, so that trace
was not a reliable observation of the original instruction stream. A second,
slightly larger trace eliminated reproduction entirely (run 47322292304).
This confirms optimizer/context sensitivity, but does not distinguish a compiler
code-generation defect from another undefined-behavior interaction. No broad
root-cause claim is justified yet; the bounded guard remains important.

The separate intermittent menu test had clicked while the menu reveal was
still animating. In the recorded failure the file-entry center was at scene
y=25.187, above its clipped reveal whose top was y=26. The test now waits for
the actual full reveal height and asserts the intended point is inside the
clip before performing the unchanged menu-open assertion. Both macOS UI suites
passed in run 47321768755. This classifies the recorded failure as a test timing
race, not proof that all real-world menu interactions are correct.

For internal transaction testing, the alternate span rasterizer can now flow
through `DocumentStroke` and the actual canvas transaction path, but only if
CMake `KOMAPAINT_EXPERIMENTAL_CONTINUOUS_INK=ON`, runtime
`KOMAPAINT_EXPERIMENTAL_CONTINUOUS_INK=1` and the additional runtime variable
`KOMAPAINT_EXPERIMENTAL_CONTINUOUS_SPANS=1` are all set. With either runtime
opt-in missing, it is not selected; production builds exclude the entire route.
The same viewport regression runs both strategies through live rendering,
commit, undo, redo, cancel and forced memory failure. Unsupported brush types
still use dabs. This is an internal engineering path, not a release candidate.

Run 47325499553 also captured the optimized MSVC 14.44.35207 listing for the
historical guarded context. In the x-index calculation, the compiler masks the
low five bits into `rcx`, then for every negative x subtracts 32 from `rcx`;
it decrements the quotient when that value is negative. For x=-64, the masked
bits are zero, so this generates a negative value (-32) and decrements the
correct quotient -2 to -3. The corresponding y sequence has the same shape.
That observed instruction sequence explains the bad index and subsequent
out-of-bounds write; it is not how C++ signed remainder behaves for an exact
multiple. A forced-inline standalone runtime loop passed, and extra tracing
changes the generated behavior. This is concrete evidence of incorrect code
generation in the original context, but it does not yet exclude preceding UB
as a contributor. The checked index and safe replacement formula remain in
place. The recorded failure and same-build fix were reproduced with `/O2`.

Focused Ubuntu run 47326449918 passed the span/scalar differential and both
canvas transaction cases. Windows Release run 47329473830 explicitly required
and passed both transaction rows, as well as fidelity and signed-coordinate
tests. The full Windows production-default run 47327001466 and Android emulator
run 47327011256 passed; full macOS Intel and ARM suites with the experimental
canvas compiled in passed in run 47327675246. These are automated/offscreen or
emulator results, not physical-device verification. The span design remains
noncompetitive and its numerical fallbacks and wider brush compatibility need
further verification. Do not switch the default or distribute a test APK on
this evidence.
