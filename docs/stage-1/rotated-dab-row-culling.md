# Rotated dab row culling

The production rasterizer's unrotated procedural path already limits each row to an ellipse; rotated tips previously walked the full rectangular footprint. This change bounds eligible rotated rows by the analytic ellipse with a deliberately expanded two-pixel radius plus the existing extra-pixel guard. The original coverage, source-over compositor, tile edit, and notification logic remain authoritative. Extreme coordinates, aspect ratios, huge radii, bitmap tips, soft/texture brushes and ineligible compositing retain the original full-row route. `BrushDefinition::optimizeRotatedRows=false` selects that old route for internal comparison and rollback; it is not an artist setting or file-format change.

`bench/rotated_dab_bench.cpp` applies identical rotating dabs at fractional and signed coordinates, hashing every allocated tile, result and dirty version after every dab. `bench/results/rotated-dab-row-culling.txt` contains four alternated process runs on a virtual x86-64 Xeon, g++ 12.2 `-O2 -DNDEBUG`; all 192 paired scenario hashes matched. Median of the four per-run p50 times, in microseconds per dab for opaque hard tips:

| Size / aspect | Full rows | Culling |
| --- | ---: | ---: |
| 200 / 1.0 | 101.72 | 96.65 |
| 200 / 2.5 | 115.40 | 50.64 |
| 200 / 4.0 | 119.30 | 39.17 |
| 400 / 1.0 | 380.21 | 326.78 |
| 400 / 2.5 | 432.68 | 167.80 |
| 400 / 4.0 | 451.15 | 130.49 |

Individual run ranges are in the result file. Ineligible smaller rotated tips still encounter a branch/code-layout change: 64 / 2.5 p50 14.13 → 14.57 µs and 64 / 4.0 14.71 → 15.04 µs in this run. These are short noisy CPU microbenchmarks, not physical-device or input-to-visible measurements; assess the regression on all targets. No claim is made for unrotated or Realistic brushes.

`TestBrushEngine` compares 160 deterministic pressure-varying rotated dabs including negative/clipped positions and tile boundaries, plus history-capture failure injection, against the old route after every dab. Pixels, return codes, allocations, dirty versions and change notifications match. Local optimized and ASan/UBSan brush tests and the optimized stroke-fidelity suite passed. No visual difference is intended: this improves only a subset of large-brush CPU work; it does **not** solve small-brush jaggedness, sparse-input reconstruction or physical-device latency. On commit `817f699`, full Windows targeted regression `47372060088`, Ubuntu targeted regression `47372059648` and Android emulator smoke `47372059993` passed. macOS run `47372059912` passed Intel and remained queued on ARM at last inspection. The later Android emulator run `47373196541` at `e9ee722` also passed. No physical-device or macOS ARM claim follows.
