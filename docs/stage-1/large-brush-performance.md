# Large-brush performance experiment

## Scope and limitations

The owner reported on a physical Redmi Pad SE that input history improved
smoothness but large brushes still lag and look more jagged. The following are
local Linux x86-64, `g++ -O2`, single-threaded synthetic measurements, not
Redmi timings, latency, or proof that the device symptom is fixed. The harnesses
call production CPU rasterization and compositing code, not a fake rasterizer.
They do not include the complete `CanvasViewport`/Qt scene graph, GPU upload,
frame presentation, physical input, power throttling, or end-to-end latency.
Input-to-render and render-to-display latency on the Redmi remain unmeasured.

`bench/brush_dab_bench.cpp` times 120 closely overlapping dabs on a small
figure-eight, outside the pixel-comparison scan. It records p50/p95, the ideal
circular footprint area, actual changed pixels (outside the timed region), tile
change notifications, allocations made during each dab, and a final pixel hash.
The footprint is an ideal area, not the exact number of sampled pixels. The test
is intentionally overlap-heavy and not a measurement of an entire stroke.
`bench/brush_bench.cpp` measures 700 input samples along a long curved stroke.
`bench/viewport_bench.cpp` measures the underlying CPU compositor and a memcpy
floor, not real GPU transfer or a whole viewport frame.

## Findings and change

In a combined x86 `gprof` run of the existing brush workload, 95% of sampled CPU
time was inside `BrushRasterizer::dab`; per-tile bookkeeping and allocation did
not dominate that aggregate profile. A 200 px round footprint covers about
31,416 pixels; a 400 px footprint covers about 125,664. Overlap can revisit most
of those pixels even when few actually change. Textured dabs additionally sample
and transform the grain per pixel. This is evidence for this workload, not a
claim about the Redmi's dominant cost or every brush configuration.

The change skips coverage/texture sampling **only** when a normal, non-smudge,
non-eraser opaque-colour dab encounters an already opaque pixel of the same
colour and no external pixel-mask callback or colour bitmap tip is involved.
Source-over cannot change such a pixel; exact integer rounding is preserved. It
does not change spacing, input delivery, sample counts, brush size, opacity,
texture, dirty tracking or blending. Less than roughly half-opacity dabs do not
use this optimization because their repeated source-over deposits generally do
not saturate 8-bit pixels; their cost remains. The material engine is unchanged.

| workload, p50 us/dab | before | after | changed pixels/dab | ideal footprint |
|---|---:|---:|---:|---:|
| 12px hard | 3.2 | 1.6 | 10 | 113 |
| 60px hard | 33.4 | 9.2 | 82 | 2,827 |
| 200px hard | 300.2 | 66.4 | 673 | 31,416 |
| 200px soft | 1,054.6 | 388.6 | 8,507 | 31,416 |
| 200px 40% opacity | 562.4 | 568.1 | 6,023 | 31,416 |
| 200px image texture | 2,313.1 | 181.1 | 4,382 | 31,416 |
| 400px hard | 1,182.3 | 258.6 | 2,508 | 125,664 |
| 400px image texture | 9,160.1 | 697.3 | 17,351 | 125,664 |

This reflects increasingly saturated overlap; the 200px image-texture p95 was
2,410us before and 1,812us after, so early/less-saturated dabs are still costly.
For 120 dabs, 200px hard generated 147 tile notifications and 13 allocations in
both runs; 400px hard generated 241 and 37 respectively. This count excludes
allocations outside the timed dab and is not a memory-usage or peak-memory
measurement. The 700-sample stroke harness, which has much less repeated overlap,
showed 200px hard p50 60.69ms before vs 52.10ms after, and 400px hard 111.25ms
vs 94.61ms; 200px soft and textured were roughly unchanged or noisy.

The separate four-layer CPU compositor harness measured 0.187ms for one dirty
tile and 0.261ms for four, and a 1920x1080 memory-copy floor of 0.539ms; these
are not actual viewport/GPU/display timing. The unmodified Realistic watercolour
harness measured a 102.88ms p50 stroke and 8.231ms p50 render of 22 material
tiles; its workload and engine differ from the digital dab test.

All 16 measured final pixel hashes, changed-pixel counts, allocations and tile
notifications matched exactly before and after. A separate regression compares
every pixel and dirty version after every dab against an unoptimized identity-mask
reference at 12/60/200px, several opacity/flow values, procedural and image
grain. Existing production stroke tests cover turns, spacing and sampling rates.
No visual changes are expected for this optimization, and it does not itself
correct geometric edge scalloping or undelivered input. A 15% spacing between
ideal hard circular dabs implies a theoretical overlap-edge sag of approximately
0.57% of diameter (about 1.13px at 200px and 2.26px at 400px), before
antialiasing; that is a geometry observation, not a measurement of the reported
Redmi jaggedness. Device capture is still required to distinguish this from input,
rendering load and presentation effects without guessing or simply adding dabs.

`bench/material_scale_bench.cpp` also runs the production material stroke and
renderer at 12, 60 and 200px, over a turn and a continuous curve, with low/high
speed sensor values and texture off/on. A single untuned local run (not a
statistical benchmark) gave the texture-off turn: 12px 21.54ms stroke/1.32ms
render, 60px 82.20ms/8.00ms, 200px 242.58ms/22.67ms; the 200px textured turn
was 321.62ms/29.95ms. The selected wash preset does not enable speed transfer,
so changing the speed sensor did not change its hash; this does not test a
speed-enabled material brush. The Realistic engine's physical deposit is not
identical to digital opacity, and this sweep does not establish its performance
on Android or exercise every material or texture. The optimization does not
alter any material-engine code.
