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
