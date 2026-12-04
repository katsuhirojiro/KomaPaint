# Current rendering experiments

These are unpromoted probes against `817f699`; patches under `tools/investigation` are not built into the application.

## Small hard round dabs

The `small-dab-area-sampling.patch` experiment replaces the radial edge estimate of individual hard circular dabs up to 16 pixels with a 4×4 subpixel point count. `bench/results/small-dab-area-experiment.txt` compares the same opaque straight stroke against an 8×8 swept-disc oracle at three spacings. At 2 px, accumulated absolute alpha error dropped from 32,219 to 30,426 at 0.15 spacing and 18,027 to 15,829 at 0.30; at 8 px and 0.15 spacing it rose from 16,794 to 17,337, and at 16 px and 0.15 it rose from 9,191 to 9,788. Several edge rows also became less uniform. Area-correct *individual* dabs are still combined by repeated source-over, not a union of areas; a better isolated stamp does not establish a better continuous mark. The result depends on the model/reference and does not measure subjective quality, pressure, texture, performance, display or physical input. The candidate is not promoted. Earlier gated union coverage has lower error for its restricted opaque-ink model but changes the painting model and is too slow/limited to substitute for all brushes.

## Realistic contact bounds

`material-contact-bounds.patch` tests conservative ellipse culling around the actual contact calculation in the `MaterialTileStore` path, without changing the equations inside the ellipse. At 100 px/aspect 4, the same eight overlapping watercolor strokes and wet step produced digest `5f0f20e9b212dfd8` in all 28 runs, including cell quantities, composition, reservoir and dirty version. The two seven-round baseline groups ranged 223.03–275.81 and 229.07–269.17 ms; candidate groups ranged 210.37–233.62 and 211.34–242.52 ms. These ranges overlap, and this is one synthetic material workload without per-event state or failure comparison. Full results are in `bench/results/material-contact-bounds.txt`; `bench/material_pickup_compare.cpp 100 4` reproduces the workload. The patch remains unpromoted; more rigorous equivalence and a repeatable non-overlapping speed improvement are required.
