# Workload benchmarks

Qt-free harnesses that stress the same core libraries the editor links, so the
numbers describe the real code path. They are enabled with
`-DKOMAPAINT_BUILD_BENCHMARKS=ON` and land in `build/bench/bin`. CI builds and
runs them as a smoke check; the numbers themselves are noisy on shared runners
and are not asserted.

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DKOMAPAINT_BUILD_BENCHMARKS=ON
cmake --build build
./build/bench/bin/bench_compositing
./build/bench/bin/bench_brush
./build/bench/bin/bench_material
```

Without a Qt install, the same harnesses build with a plain compiler, which is
how they were first measured:

```
g++ -std=c++20 -O2 -I src bench/compositing_bench.cpp \
    src/canvas/{TileGeometry,SparseTileStore,DirtyTileTracker,MemoryAvailability,CpuTileCompositor}.cpp \
    -o bench_compositing
```

## What each harness measures

**`bench_compositing`** — `CpuTileCompositor::composeInto` for one 256 px tile,
the unit the viewport re-composites when a stroke dirties a tile. Cases sweep
layer count, layer opacity, coverage and blend mode. Reported per-tile
percentiles and ns/px.

**`bench_brush`** — one continuous 700-sample stroke on a 2048x2048 canvas for
sizes from 12 px to 400 px, plus soft, textured and smudging variants. This is
the digital brush path including dab spacing, tile writes and per-stroke
allocation count.

**`bench_viewport`** — the two halves of a canvas update: compositing the dirty
tiles on the CPU, and the floor cost of uploading one frame (a memcpy of the same
size). Used to decide whether the painted item's whole-texture upload is worth
replacing with per-tile scene-graph textures.

**`bench_memory`** — resident memory through a long session, a large canvas with
many layers, repeated project open/close, and retained undo snapshots.

**`bench_material`** — the Traditional Material Engine twice over: a watercolour
wash stroke through the reservoir/deposition path (1600x1200, 22 active tiles),
and the render pass the viewport runs over the wet tiles the stroke dirtied.
The two are reported separately because they bottleneck differently.

## Reference numbers

Linux x86-64, g++ 13, `-O2`, single run — a laptop-class machine, useful for
relative comparisons, not a product claim. Windows Release numbers still have to
be taken on the target hardware.

| Harness | Workload | p50 | p95 | p99 |
| --- | --- | --- | --- | --- |
| compositing | 1 opaque layer, disc 12% of tile | 0.052 ms | 0.067 ms | 0.090 ms |
| compositing | 4 opaque layers, disc 12% | 0.144 ms | 0.173 ms | 0.213 ms |
| compositing | 4 half-alpha layers, disc 40% | 0.240 ms | — | — |
| compositing | 4 Multiply layers, disc 40% | 0.876 ms | — | — |
| brush | 12 px round, 700 samples | 6.74 ms | 8.28 ms | — |
| brush | 60 px round, 700 samples | 20.68 ms | 23.34 ms | — |
| brush | 200 px round, 700 samples | 51.8 ms | — | — |
| material | watercolour wash stroke, 1600x1200 | 122.3 ms | 125.3 ms | 126.6 ms |
| material | render pass over 22 wet tiles | 8.87 ms | 9.16 ms | 9.30 ms |

After the paper-tooth cache (`SurfaceToothCache`), the same wash stroke measures
97-100 ms p50 on this machine instead of 121 ms.

Percentiles are interpolated over the sample set; a dash means the case has not
been re-measured since the harness moved into the repository.

Windows MSVC Release on the CI runner (p50), for comparison:

| Harness | Workload | MSVC Release |
| --- | --- | --- |
| compositing | 1 opaque layer, disc 12% | 0.048 ms |
| compositing | 4 opaque layers, disc 12% | 0.184 ms |
| compositing | 4 half-alpha layers, disc 40% | 0.314 ms |
| compositing | 4 Multiply layers, disc 40% | 1.349 ms (4.054 ms before the rounding fix) |
| brush | 12 px / 60 px / 200 px / 400 px | 6.64 / 18.00 / 49.52 / 92.03 ms |
| material | wash stroke, 1600x1200 | 193.2 ms |
| material | render pass over 22 wet tiles | 8.58 ms |

The runner is a shared two-core VM, so treat these as "what the shipping
compiler does to this code", not as a statement about a workstation.

## Interpreting them

- Compositing is bandwidth-bound at roughly 2 ns per pixel except for Multiply,
  which costs more than three times as much per pixel.
- The material render pass is arithmetic-bound on 12-band Kubelka-Munk per
  distinct cell: `opticalResultPrepared` is about a third of the time,
  `linearToSrgbByte` about an eighth. Enlarging the optical cache was measured
  and did not help.
- The material stroke is limited by per-cell optical evaluation plus reservoir
  bookkeeping (`PaintBatch` state refreshes and cell validation show up in a
  `-pg` profile).

Never change a hot loop to make a number smaller at the cost of rendered
pixels. Brush changes were verified pixel-identical; anything that alters output
needs its own validation.

**`bench_curve_geometry`** — compares sparse circular paths with a dense
production-raster reference for round hard/soft and translucent/opaque brushes.
Its alpha error and CPU times are synthetic, not display or device metrics.

**`bench_edge_coverage`** — measures alpha variation along horizontal straight
strokes at different sizes and spacing. It isolates dab/coverage effects from
curve fitting and presentation, but does not identify a device symptom.

**`continuous_ink_bench.cpp`** compares the guarded experimental swept-ink
path against legacy dabs for 20, 200 and 600 events on the same sinusoidal path. It reports
seven-run median and range of CPU time and document-budget peak for a synthetic standalone store,
not frame time, input latency, or hardware/device measurements. Build with:

```
g++ -std=c++20 -O2 -Isrc bench/continuous_ink_bench.cpp \
  src/drawing/BrushEngine.cpp src/brush/{BrushTypes,BrushModel,BrushParameters}.cpp \
  src/canvas/{TileGeometry,SparseTileStore,DirtyTileTracker,MemoryAvailability}.cpp \
  -o continuous_ink_bench
```

### Reproducible swept baseline

The sandbox clock reported `2026-12-04T09:17:00Z` at capture. Repository started on branch `arena/5a5c9850-komapaint`, HEAD
`b93188d0aaa1282da0832ebb454d8af5b2e262b4`; `git status --porcelain -uall`
was empty. The baseline result `results/swept-baseline-b93188d.txt` was
collected after adding this benchmark matrix and the coordinate-safety change,
before further changes to swept rendering. Machine: Intel Xeon virtual CPU
2.60 GHz, Linux, Debian g++ 12.2.0. Build/run:

```
g++ -std=c++20 -O2 -DNDEBUG -Isrc bench/continuous_ink_bench.cpp src/drawing/BrushEngine.cpp src/brush/{BrushTypes,BrushModel,BrushParameters}.cpp src/canvas/{TileGeometry,SparseTileStore,DirtyTileTracker,MemoryAvailability}.cpp -o /tmp/koma-bench
/tmp/koma-bench
```

Each scenario feeds both renderers the same precomputed fractional, negative
coordinate sequence and brush, including pressure changes in the corner case.
The store crosses multiple tile boundaries. A fresh store and budget per run,
one untimed warm-up and seven measured runs are used; elapsed time includes
stroke construction, rasterization, and destruction, but excludes store/input
construction and output hashing. Output hashes ensure per-renderer deterministic
repeats, not equality between distinct rendering models. Dabs and sweeps use
different coverage models, so their timings do **not** compare identical pixels
or quality; correctness must be evaluated against the separate sampled oracle.
Peak bytes are budget-accounted, not process RSS. This is not device latency.
Prior gprof sampling identifies segment geometry, hash lookups, and tile/dirty
writes; it does not isolate allocation, cache misses, or compositing, and the
benchmarks do not yet independently time all requested cost categories.

The follow-up `results/swept-stationary-cache.txt` uses the same program,
compiler, machine and seven-run procedure with the experimental change that
avoids replaying an identical endpoint and reuses the first artwork read.
All per-mode hashes matched the baseline. The baseline and follow-up are
sequential rather than interleaved and show scheduling noise (for example the
64 px curve follow-up has a high median); they are directional measurements,
not a controlled speedup claim. A separate attempt to skip already-covered
subsamples was measured on this same matrix and abandoned: larger cases did
not show a consistent improvement, despite matching output hashes.

A `-pg` run of the full matrix (including hashing, warm-ups and both renderers)
had ~51% sampled self time in the combined sweep segment, ~7% in tile address,
~6% in pixel reads, ~4% in vector fill, and ~3% in deposit. These function
samples are not a clean separation of swept geometry, coverage, allocation,
compositing and traversal: inlining and benchmark overhead are included.
Independent component timing and cache/bandwidth measurements remain needed.

### Scanline architecture comparison

`bench_continuous_ink` now rotates the order of the dab, scalar sweep and
scanline sweep for each repeat on the same precomputed events. It includes a
texture/pressure/corner workload; the two sweep modes explicitly report that
texture as unsupported rather than pretending to compare it. Each mode must
produce a repeatable output hash and the two sweep modes must match. The dab
renderer has different coverage semantics, so equal inputs and settings do not
mean equal visual output. The measured range is seven samples after warm-up.
`results/span-comparison-b3596d0.txt` was taken on the local x86 Linux sandbox,
`g++ 12.2.0 -O2 -DNDEBUG`; it is not hardware/device latency. For the 200-event
200 px curve, dab/scalar/span were 1.868/27.674/46.287 ms. These are not
comparable to earlier runs made on another sandbox or harness.

`span_coverage_bench.cpp` is a coverage-only microbenchmark, deliberately
excluding tile traversal, storage, allocation, compositing and input. On this
machine its 200 px scalar/span medians were 483.928/179.544 ms. It evaluates a
whole rectangle without the production sweep's already-covered/full-chunk and
geometric rejection shortcuts, which explains why this apparent win does not
translate into a full-pipeline win. It is not a production performance claim.
Full attribution of allocation, reconstruction, cache and memory bandwidth
remains open. A production candidate objective is p95 no worse than 1.25x the
dab renderer on common supported workloads and no worse than 2x on any agreed
representative case, subject to identical output/quality requirements and
memory limits; current workloads have not met those gates. Results from
synthetic and physical devices must be reported separately.

The follow-up `results/span-quarter-comparison-b3596d0.txt` represents each
sample row as one quarter-pixel interval instead of four per-column intervals.
Under the same interleaved workload and machine, its 200 px curve medians were
1.817 ms dab, 28.999 ms scalar sweep and 32.864 ms span. The sweep hashes match.
This is an improvement over the preceding span design, not a controlled claim
about the dab/sweep ratio across runs. It remains far from the acceptance gate.

With quarter-pixel intervals, the same coverage-only microbenchmark measured
scalar/span medians of 2.394/2.523, 4.810/4.119, 71.046/26.196 and
478.573/97.241 ms for 2, 8, 64 and 200 px. Its geometry and hashes are the
same within each pair. It intentionally does not use the sweep's interior
skips, so these values cannot be extrapolated to whole-stroke performance.

The coverage-only harness now alternates renderer order per repeat. A later
run on the same sandbox reported scalar/span 2.263/2.376, 4.479/3.777,
62.095/21.703 and 483.540/99.518 ms (2, 8, 64, 200 px). These remain isolated
whole-rectangle coverage numbers, not end-to-end savings.

A later scanline variant (`results/span-empty-run-comparison.txt`) skips
zero-coverage runs before chunk lookups. In its interleaved 200-event 200 px
curve run, dab/scalar/span medians were 1.711/28.108/28.883 ms. The full
matrix and output hashes are retained; despite this improvement to the
candidate, large-stroke performance still fails the objective.
