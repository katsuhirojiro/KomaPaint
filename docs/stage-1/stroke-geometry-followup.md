# Stroke geometry follow-up

The digital and material stroke engines place dabs by distance along straight
segments between accepted input samples, interpolating sensor values along each
segment. Thus they do not reconstruct a curved trajectory between sparse
samples. They also cannot tell from the points alone whether a direction change
is a genuine corner or a smooth curve: fitting an unconditional spline risks
cutting corners or inventing movement. A look-ahead fit would delay committed
paint or require safe replacement of already-painted pixels, which is not
trivial for translucent, textured, smudge, or material deposition. No general
curve reconstruction is enabled by this change. Physical device traces and
screen presentation timing are still needed to distinguish polygonal input,
dab-edge scalloping, antialiasing and frame stutter in the reported symptom.

One independently reproducible rotation defect was found: a barrel angle
crossing +pi to -pi was linearly interpolated through zero, causing a nearly
full turn of a directional tip. Both digital and material strokes now use the
short circular arc between finite angles, without delaying input or changing dab
spacing. The digital stroke also propagated pressure values but dropped the
`hasPressure` capability on interpolated dabs; pressure-sensitive texture gates
therefore missed genuine pen pressure on those dabs. This is now retained only
when both endpoint samples have genuine pressure. Mouse samples do not gain
pressure. Tests compare actual raster output for equivalent wrapped/unwrapped
angles, and digital stamp samples for pressure, tilt and speed. These fixes do
not prove the reported Redmi jaggedness is resolved. They do not modify the
opaque-overlap optimization, historical input, file opening or menu.

## Causal round-tip reconstruction experiment

For simple antialiased round Digital tips, the production stroke scheduler now
fits each eligible incoming segment using the previous segment's direction.
It visits every actual input point, uses no future samples, never repaints old
pixels, and feeds four short pieces to the existing distance-phase dab scheduler.
There is no blanket reduction in dab spacing. Near-straight motion remains
linear; turns above 40 degrees, inconsistent segment lengths and very short
movements stay linear as conservative corner/noise safeguards. Lateral
reconstruction is capped at 1.5 document pixels. This is a heuristic, not a way
of knowing the true trajectory: small intentional corners may be affected and
the first segment cannot be reconstructed. Textured, pixel-oriented, eraser,
masked, directional, multi-component and Realistic strokes retain their existing
paths. Translucent simple round strokes are supported without modifying earlier
paint. Pressure, tilt and speed are interpolated on the new pieces.

One local Linux x86-64 synthetic circular arc: eight samples versus a 128-sample
production-raster reference, 12px hard round, gave total absolute alpha error
39,601 before versus 14,378 after through `DocumentStroke`; a 90-degree corner
remained pixel-identical to the original. The `bench_curve_geometry` sweep
covers 12/60/200px, hard/soft, opacity 0.4/1.0. In one local run its error fell
in all 12 combinations (e.g. 200px hard opaque 97,825 to 30,757). In the same
run stroke CPU time was 1.59 to 1.54 ms for that case; these single noisy
measurements are not responsiveness percentiles or Redmi timings. The dense
reference is still an approximation and cannot prove visual quality. This
change does not establish Realistic-engine curve quality or physical-device
success.

Raster edges are a separate issue: an antialiased hard round tip uses a
one-pixel radial coverage band; pixel-oriented tips deliberately threshold that
band. Overlapping round dabs at nonzero spacing can still scallop the outline,
and pixel quantization and display scaling can add apparent aliasing. This
experiment does not change that coverage, raster sampling, or stamp spacing.
Android event cadence and render-to-display timing remain unmeasured on Redmi.
